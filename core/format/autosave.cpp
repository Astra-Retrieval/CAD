#include "format/autosave.h"

#include <algorithm>
#include <charconv>

#include "base/fs.h"

namespace astra::format {

namespace {

constexpr std::string_view kSuffix = ".autosave";
constexpr std::string_view kStateEntry = "autosave.json";

bool validId(const std::string& id) { return id.size() == 32 && crypto::fromHex(id, 16).ok(); }

}  // namespace

Result<AutosaveStore> AutosaveStore::open(std::filesystem::path directory, const crypto::KeyService& keys) {
  std::error_code ec;
  std::filesystem::create_directories(directory, ec);
  if (ec) return Error{ErrorCode::Io, "The recovery folder could not be created.", "create autosave directory"};
  std::filesystem::permissions(directory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, ec);
  if (ec) return Error{ErrorCode::Io, "The recovery folder could not be made private.", "autosave directory permissions"};
  return AutosaveStore{std::move(directory), keys};
}

std::filesystem::path AutosaveStore::pathFor(const std::string& documentId) const {
  return directory_ / (documentId + std::string(kSuffix));
}

Result<void> AutosaveStore::write(const std::string& documentId, const doc::Model& model, std::uint64_t revision) const {
  if (!validId(documentId)) return Error{ErrorCode::InvalidInput, "The document identifier is not valid.", "autosave id"};
  Protect protect;
  protect.keystore = keys_;
  protect.documentId = documentId;
  const std::string state = "{\"revision\":" + std::to_string(revision) + "}";
  auto file = serialize(model, protect, {Entry{std::string(kStateEntry), Bytes(state.begin(), state.end())}});
  if (!file) return file.error();
  return fs::replaceFileAtomic(pathFor(documentId), file.value(), false);
}

std::vector<Recoverable> AutosaveStore::pending() const {
  std::vector<Recoverable> out;
  std::error_code ec;
  for (const auto& item : std::filesystem::directory_iterator(directory_, ec)) {
    const std::filesystem::path& path = item.path();
    if (path.extension() != kSuffix || !item.is_regular_file(ec)) continue;
    const auto file = fs::readFile(path, kMaxFileBytes);
    if (!file) continue;
    const auto info = inspect(file.value());
    if (!info || info.value().documentId != path.stem().string()) continue;
    out.push_back({path, info.value().documentId});
  }
  std::sort(out.begin(), out.end(), [](const Recoverable& a, const Recoverable& b) { return a.path < b.path; });
  return out;
}

Result<Recovered> AutosaveStore::recover(const std::filesystem::path& path, const doc::TypeRegistry& registry) const {
  Unlock unlock;
  unlock.keystore = keys_;
  auto loaded = openFile(path, unlock, registry);
  if (!loaded) return loaded.error();
  Recovered out;
  out.model = std::move(loaded.value().model);
  out.documentId = loaded.value().info.documentId;
  for (const Entry& e : loaded.value().extra) {
    if (e.name != kStateEntry) continue;
    // Written by write() above as {"revision":N}; anything else is refused.
    const std::string_view text(reinterpret_cast<const char*>(e.data.data()), e.data.size());  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    static constexpr std::string_view kPrefix = "{\"revision\":";
    if (text.size() < kPrefix.size() + 2 || text.substr(0, kPrefix.size()) != kPrefix || text.back() != '}') break;
    const char* first = text.data() + kPrefix.size();
    const char* last = text.data() + text.size() - 1;
    const auto [end, err] = std::from_chars(first, last, out.revision);
    if (err != std::errc{} || end != last) break;
    return out;
  }
  return Error{ErrorCode::Tampered, "The recovery data is damaged and cannot be used.", "autosave state entry"};
}

Result<void> AutosaveStore::discard(const std::string& documentId) const {
  if (!validId(documentId)) return Error{ErrorCode::InvalidInput, "The document identifier is not valid.", "autosave id"};
  std::error_code ec;
  std::filesystem::remove(pathFor(documentId), ec);
  if (ec) return Error{ErrorCode::Io, "The recovery data could not be removed.", "remove autosave"};
  return {};
}

}  // namespace astra::format
