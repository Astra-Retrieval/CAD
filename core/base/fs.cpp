#include "base/fs.h"

#include <array>
#include <fstream>
#include <random>
#include <string>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace astra::fs {

namespace {

Error io(std::string user, std::string detail) { return Error{ErrorCode::Io, std::move(user), std::move(detail)}; }

std::string randomSuffix() {
  // Uniqueness only (the file is created exclusively); not a secret.
  std::random_device rd;
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < 4; ++i) {
    const unsigned v = rd();
    for (unsigned s = 0; s < 32; s += 4) out.push_back(kHex[(v >> s) & 0xFU]);
  }
  return out;
}

#if !defined(_WIN32)
Result<void> writeAll(int fd, std::span<const std::uint8_t> data) {
  std::size_t done = 0;
  while (done < data.size()) {
    const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
    if (n < 0) {
      if (errno == EINTR) continue;
      return io("The file could not be written.", "write");
    }
    done += static_cast<std::size_t>(n);
  }
  if (::fsync(fd) != 0) return io("The file could not be written.", "fsync");
  return {};
}

Result<void> createPrivate(const std::filesystem::path& path, std::span<const std::uint8_t> data) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);  // NOLINT(cppcoreguidelines-pro-type-vararg)
  if (fd < 0) return io(errno == EEXIST ? "The file already exists." : "The file could not be created.", "open");
  auto written = writeAll(fd, data);
  if (::close(fd) != 0 && written) written = io("The file could not be written.", "close");
  if (!written) ::unlink(path.c_str());
  return written;
}

void syncDirectory(const std::filesystem::path& dir) {
  const int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_CLOEXEC);  // NOLINT(cppcoreguidelines-pro-type-vararg)
  if (fd < 0) return;
  (void)::fsync(fd);  // best effort: not every file system supports it on directories
  (void)::close(fd);
}
#endif

}  // namespace

std::filesystem::path backupPathOf(const std::filesystem::path& path) {
  std::filesystem::path out = path;
  out += ".bak";
  return out;
}

Result<std::vector<std::uint8_t>> readFile(const std::filesystem::path& path, std::size_t maxBytes) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return Error{ErrorCode::NotFound, "The file does not exist.", "not a regular file"};
  const auto size = std::filesystem::file_size(path, ec);
  if (ec) return io("The file could not be read.", "size");
  if (size > maxBytes) return Error{ErrorCode::ResourceLimit, "The file is too large.", "file size limit"};
  std::ifstream in(path, std::ios::binary);  // NOLINT(misc-const-correctness)
  std::vector<std::uint8_t> out(static_cast<std::size_t>(size));
  in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  if (!in || static_cast<std::size_t>(in.gcount()) != out.size()) return io("The file could not be read.", "read");
  return out;
}

#if !defined(_WIN32)

Result<void> writeNewPrivateFile(const std::filesystem::path& path, std::span<const std::uint8_t> data) {
  auto ok = createPrivate(path, data);
  if (ok) syncDirectory(path.parent_path());
  return ok;
}

Result<void> replaceFileAtomic(const std::filesystem::path& path, std::span<const std::uint8_t> data, bool keepBackup) {
  std::filesystem::path temp = path;
  temp += ".tmp-" + randomSuffix();
  if (auto ok = createPrivate(temp, data); !ok) return ok;
  std::error_code ec;
  if (keepBackup && std::filesystem::exists(path, ec)) {
    const std::filesystem::path backup = backupPathOf(path);
    std::filesystem::remove(backup, ec);
    // A hard link keeps the old bytes reachable without a moment in which
    // `path` does not exist. Where links are unsupported, copy instead.
    if (::link(path.c_str(), backup.c_str()) != 0) {
      std::filesystem::copy_file(path, backup, std::filesystem::copy_options::overwrite_existing, ec);
      if (ec) {
        ::unlink(temp.c_str());
        return io("The previous version could not be kept as a backup, so nothing was saved.", "backup");
      }
    }
  }
  if (::rename(temp.c_str(), path.c_str()) != 0) {
    ::unlink(temp.c_str());
    return io("The file could not be saved.", "rename");
  }
  syncDirectory(path.parent_path());
  return {};
}

bool isPrivateFile(const std::filesystem::path& path) {
  struct stat st {};
  return ::lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 077U) == 0;
}

#else  // _WIN32. Not yet built or run on Windows (PROGRESS.md).

Result<void> writeNewPrivateFile(const std::filesystem::path& path, std::span<const std::uint8_t> data) {
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) return io("The file already exists.", "exists");
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  out.flush();
  if (!out) return io("The file could not be written.", "write");
  return {};
}

Result<void> replaceFileAtomic(const std::filesystem::path& path, std::span<const std::uint8_t> data, bool keepBackup) {
  std::filesystem::path temp = path;
  temp += ".tmp-" + randomSuffix();
  if (auto ok = writeNewPrivateFile(temp, data); !ok) return ok;
  std::error_code ec;
  if (keepBackup && std::filesystem::exists(path, ec)) {
    std::filesystem::copy_file(path, backupPathOf(path), std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
      std::filesystem::remove(temp, ec);
      return io("The previous version could not be kept as a backup, so nothing was saved.", "backup");
    }
  }
  std::filesystem::rename(temp, path, ec);
  if (ec) {
    std::filesystem::remove(temp, ec);
    return io("The file could not be saved.", "rename");
  }
  return {};
}

bool isPrivateFile(const std::filesystem::path&) { return true; }

#endif

}  // namespace astra::fs
