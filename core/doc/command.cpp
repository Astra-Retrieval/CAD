#include "doc/command.h"

#include <array>
#include <map>

#include "doc/json_util.h"

namespace astra::doc {

namespace {

using detail::idFromJson;
using detail::idToString;
using detail::invalid;
using detail::Json;

constexpr std::array<std::string_view, 4> kOutcomes{"ok", "rejected", "conflict", "denied"};

struct Handled {
  CommitInfo info;
  Json result = Json::object();
};
using Handler = Result<Handled> (*)(const Json& args, Document& doc);

Error badArgs(std::string detail) { return invalid("The command is not valid.", std::move(detail)); }

// Every key of `args` must be listed, and every required key present.
Result<void> expectKeys(const Json& args, std::initializer_list<std::string_view> required,
                        std::initializer_list<std::string_view> optional = {}) {
  for (const std::string_view key : required) {
    if (!args.contains(key)) return badArgs("missing argument " + std::string(key));
  }
  for (auto it = args.begin(); it != args.end(); ++it) {
    const std::string& key = it.key();
    bool known = false;
    for (const std::string_view k : required) known = known || k == key;
    for (const std::string_view k : optional) known = known || k == key;
    if (!known) return badArgs("unknown argument");
  }
  return {};
}

Result<PropertyMap> propsFrom(const Json& j) {
  if (!j.is_object()) return badArgs("props must be an object");
  PropertyMap props;
  for (const auto& [name, value] : j.items()) {
    auto v = detail::valueFromJson(value);
    if (!v) return v.error();
    props.emplace(name, std::move(v).value());
  }
  return props;
}

Result<std::string> stringArg(const Json& args, std::string_view key) {
  const auto it = args.find(key);
  if (it == args.end()) return std::string{};
  if (!it->is_string()) return badArgs(std::string(key) + " must be a string");
  return it->get<std::string>();
}

Result<Handled> finish(Result<CommitInfo> info) {
  if (!info) return info.error();
  return Handled{std::move(info).value(), Json::object()};
}

Result<Handled> createObject(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {"type"}, {"name", "props"}); !ok) return ok.error();
  auto type = stringArg(args, "type");
  auto name = stringArg(args, "name");
  if (!type) return type.error();
  if (!name) return name.error();
  PropertyMap props;
  if (args.contains("props")) {
    auto p = propsFrom(args["props"]);
    if (!p) return p.error();
    props = std::move(p).value();
  }
  auto tx = doc.begin();
  const auto id = tx.create(type.value(), name.value(), props);
  if (!id) return id.error();
  auto info = doc.commit(std::move(tx), "Create " + type.value());
  if (!info) return info.error();
  return Handled{std::move(info).value(), Json{{"id", idToString(id.value())}}};
}

Result<Handled> deleteObjects(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {"ids"}); !ok) return ok.error();
  if (!args["ids"].is_array() || args["ids"].empty()) return badArgs("ids must be a non-empty array");
  auto tx = doc.begin();
  for (const Json& j : args["ids"]) {
    const auto id = idFromJson(j);
    if (!id) return id.error();
    if (auto ok = tx.remove(id.value()); !ok) return ok.error();
  }
  return finish(doc.commit(std::move(tx), "Delete"));
}

// Shared by SetProperties and Preview.
Result<Transaction> propertyEdit(const Json& args, const Document& doc) {
  if (auto ok = expectKeys(args, {"id", "props"}); !ok) return ok.error();
  const auto id = idFromJson(args["id"]);
  if (!id) return id.error();
  auto props = propsFrom(args["props"]);
  if (!props) return props.error();
  auto tx = doc.begin();
  if (tx.find(id.value()) == nullptr) {
    return Error{ErrorCode::NotFound, "The object does not exist.", "object " + idToString(id.value())};
  }
  for (auto& [name, value] : props.value()) {
    if (auto ok = tx.set(id.value(), name, std::move(value)); !ok) return ok.error();
  }
  return tx;
}

Result<Handled> setProperties(const Json& args, Document& doc) {
  auto tx = propertyEdit(args, doc);
  if (!tx) return tx.error();
  return finish(doc.commit(std::move(tx).value(), "Edit properties"));
}

Result<Handled> renameObject(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {"id", "name"}); !ok) return ok.error();
  const auto id = idFromJson(args["id"]);
  auto name = stringArg(args, "name");
  if (!id) return id.error();
  if (!name) return name.error();
  auto tx = doc.begin();
  if (auto ok = tx.rename(id.value(), name.value()); !ok) return ok.error();
  return finish(doc.commit(std::move(tx), "Rename"));
}

Result<Handled> setSuppressed(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {"id", "suppressed"}); !ok) return ok.error();
  const auto id = idFromJson(args["id"]);
  if (!id) return id.error();
  if (!args["suppressed"].is_boolean()) return badArgs("suppressed must be a boolean");
  auto tx = doc.begin();
  if (auto ok = tx.setSuppressed(id.value(), args["suppressed"].get<bool>()); !ok) return ok.error();
  return finish(doc.commit(std::move(tx), "Suppress"));
}

Result<Handled> undo(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {}); !ok) return ok.error();
  return finish(doc.undo());
}

Result<Handled> redo(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {}); !ok) return ok.error();
  return finish(doc.redo());
}

Result<Handled> preview(const Json& args, Document& doc) {
  auto tx = propertyEdit(args, doc);
  if (!tx) return tx.error();
  return finish(doc.preview(std::move(tx).value()));
}

Result<Handled> acceptPreview(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {}); !ok) return ok.error();
  return finish(doc.acceptPreview("Edit properties"));
}

Result<Handled> discardPreview(const Json& args, Document& doc) {
  if (auto ok = expectKeys(args, {}); !ok) return ok.error();
  return finish(doc.discardPreview());
}

const std::map<std::string_view, Handler>& handlers() {
  static const std::map<std::string_view, Handler> table{
      {"AcceptPreview", acceptPreview}, {"CreateObject", createObject},   {"DeleteObjects", deleteObjects},
      {"DiscardPreview", discardPreview}, {"Preview", preview},           {"Redo", redo},
      {"RenameObject", renameObject},   {"SetProperties", setProperties}, {"SetSuppressed", setSuppressed},
      {"Undo", undo},
  };
  return table;
}

Json idsJson(const std::vector<ObjectId>& ids) {
  Json a = Json::array();
  for (const ObjectId id : ids) a.push_back(idToString(id));
  return a;
}

Result<std::vector<ObjectId>> idsFrom(const Json& j) {
  if (!j.is_array()) return invalid("The event is not valid.", "ids not an array");
  std::vector<ObjectId> out;
  for (const Json& e : j) {
    auto id = idFromJson(e);
    if (!id) return id.error();
    out.push_back(id.value());
  }
  return out;
}

Outcome outcomeOf(ErrorCode code) {
  if (code == ErrorCode::Conflict) return Outcome::Conflict;
  if (code == ErrorCode::Denied) return Outcome::Denied;
  return Outcome::Rejected;
}

}  // namespace

std::string_view outcomeName(Outcome outcome) { return kOutcomes.at(static_cast<std::size_t>(outcome)); }

std::string_view errorCodeName(ErrorCode code) {
  switch (code) {
    case ErrorCode::InvalidInput: return "invalid_input";
    case ErrorCode::OperationFailed: return "operation_failed";
    case ErrorCode::InvalidResult: return "invalid_result";
    case ErrorCode::Cancelled: return "cancelled";
    case ErrorCode::Unsupported: return "unsupported";
    case ErrorCode::ResourceLimit: return "resource_limit";
    case ErrorCode::Unauthenticated: return "unauthenticated";
    case ErrorCode::Denied: return "denied";
    case ErrorCode::NotFound: return "not_found";
    case ErrorCode::Io: return "io";
    case ErrorCode::Conflict: return "conflict";
    case ErrorCode::Tampered: return "tampered";
  }
  return "unknown";
}

// --- Event -----------------------------------------------------------------
std::string Event::toJson() const {
  Json j{{"v", schemaVersion},
         {"seq", sequence},
         {"actor", actor},
         {"command", command},
         {"outcome", outcomeName(outcome)},
         {"code", errorCode},
         {"message", message},
         {"rev_before", revisionBefore},
         {"rev_after", revisionAfter},
         {"created", idsJson(created)},
         {"changed", idsJson(changed)},
         {"removed", idsJson(removed)},
         {"request", Json::parse(request, nullptr, false)}};
  if (j["request"].is_discarded()) j["request"] = nullptr;
  return j.dump();
}

Result<Event> Event::fromJson(std::string_view line) {
  const auto bad = [](std::string detail) { return invalid("The session recording is not valid.", std::move(detail)); };
  if (line.size() > 2 * kMaxCommandBytes) return bad("event too long");
  auto parsed = detail::parseStrict(line);
  if (!parsed) return bad("event is not JSON");
  const Json& j = parsed.value();
  if (!j.is_object() || !j.contains("v") || !j["v"].is_number_integer()) return bad("event without version");
  if (j["v"].get<std::int64_t>() != kEventSchemaVersion) {
    return Error{ErrorCode::Unsupported, "The session recording was made by a different version.", "event schema"};
  }
  for (const char* key : {"seq", "rev_before", "rev_after"}) {
    if (!j.contains(key) || !j[key].is_number_unsigned()) return bad(std::string("event field ") + key);
  }
  for (const char* key : {"actor", "command", "outcome", "code", "message"}) {
    if (!j.contains(key) || !j[key].is_string()) return bad(std::string("event field ") + key);
  }
  for (const char* key : {"created", "changed", "removed", "request"}) {
    if (!j.contains(key)) return bad(std::string("event field ") + key);
  }
  Event e;
  e.sequence = j["seq"].get<std::uint64_t>();
  e.actor = j["actor"].get<std::string>();
  e.command = j["command"].get<std::string>();
  const auto& outcome = j["outcome"].get_ref<const std::string&>();
  const auto* found = std::find(kOutcomes.begin(), kOutcomes.end(), outcome);
  if (found == kOutcomes.end()) return bad("event outcome");
  e.outcome = static_cast<Outcome>(found - kOutcomes.begin());
  e.errorCode = j["code"].get<std::string>();
  e.message = j["message"].get<std::string>();
  e.revisionBefore = j["rev_before"].get<std::uint64_t>();
  e.revisionAfter = j["rev_after"].get<std::uint64_t>();
  for (const auto& [key, target] : {std::pair{"created", &e.created}, std::pair{"changed", &e.changed},
                                    std::pair{"removed", &e.removed}}) {
    auto ids = idsFrom(j[key]);
    if (!ids) return bad(std::string("event field ") + key);
    *target = std::move(ids).value();
  }
  e.request = j["request"].dump();
  return e;
}

// --- EventBus --------------------------------------------------------------
EventBus::~EventBus() {
  std::vector<std::shared_ptr<Subscriber>> all;
  {
    const std::scoped_lock lock(mutex_);
    all.swap(subscribers_);
  }
  for (const auto& s : all) stop(*s);
}

void EventBus::run(Subscriber& s) {
  std::unique_lock lock(s.mutex);
  for (;;) {
    s.wake.wait(lock, [&] { return s.stop || !s.queue.empty(); });
    if (s.stop) return;
    const Notification n = std::move(s.queue.front());
    s.queue.pop_front();
    s.busy = true;
    lock.unlock();
    try {
      s.handler(n);
    } catch (...) {  // NOLINT(bugprone-empty-catch): an observer must not take the core down
    }
    lock.lock();
    s.busy = false;
    if (s.queue.empty()) s.idle.notify_all();
  }
}

void EventBus::stop(Subscriber& s) {
  {
    const std::scoped_lock lock(s.mutex);
    s.stop = true;
  }
  s.wake.notify_all();
  if (s.thread.joinable()) s.thread.join();
}

std::size_t EventBus::subscribe(Handler handler, std::size_t capacity) {
  auto s = std::make_shared<Subscriber>();
  s->handler = std::move(handler);
  s->capacity = capacity == 0 ? 1 : capacity;
  const std::scoped_lock lock(mutex_);
  s->id = nextId_++;
  s->thread = std::thread([raw = s.get()] { run(*raw); });
  subscribers_.push_back(s);
  return s->id;
}

void EventBus::unsubscribe(std::size_t id) {
  std::shared_ptr<Subscriber> found;
  {
    const std::scoped_lock lock(mutex_);
    const auto it = std::find_if(subscribers_.begin(), subscribers_.end(), [&](const auto& s) { return s->id == id; });
    if (it == subscribers_.end()) return;
    found = *it;
    subscribers_.erase(it);
  }
  stop(*found);
}

void EventBus::publish(const Notification& notification) {
  std::vector<std::shared_ptr<Subscriber>> all;
  {
    const std::scoped_lock lock(mutex_);
    all = subscribers_;
  }
  for (const auto& s : all) {
    {
      const std::scoped_lock lock(s->mutex);
      if (s->queue.size() >= s->capacity) {
        ++s->dropped;
        continue;
      }
      s->queue.push_back(notification);
    }
    s->wake.notify_one();
  }
}

void EventBus::flush() {
  std::vector<std::shared_ptr<Subscriber>> all;
  {
    const std::scoped_lock lock(mutex_);
    all = subscribers_;
  }
  for (const auto& s : all) {
    std::unique_lock lock(s->mutex);
    s->idle.wait(lock, [&] { return s->stop || (s->queue.empty() && !s->busy); });
  }
}

std::uint64_t EventBus::dropped(std::size_t id) const {
  const std::scoped_lock lock(mutex_);
  for (const auto& s : subscribers_) {
    if (s->id != id) continue;
    const std::scoped_lock inner(s->mutex);
    return s->dropped;
  }
  return 0;
}

// --- CommandPipeline -------------------------------------------------------
CommandPipeline::CommandPipeline(Document& document, PipelineOptions options)
    : doc_(document), options_(std::move(options)) {}

std::vector<std::string> CommandPipeline::commandNames() {
  std::vector<std::string> names;
  for (const auto& [name, handler] : handlers()) names.emplace_back(name);
  return names;
}

CommandResult CommandPipeline::execute(std::string_view commandJson, const Actor& actor) {
  const std::scoped_lock lock(mutex_);
  CommandResult out;
  Event& event = out.event;
  event.sequence = ++sequence_;
  event.actor = actor.id;
  event.request = "null";
  event.revisionBefore = doc_.snapshot()->revision;

  const auto run = [&]() -> Result<Handled> {
    if (commandJson.size() > kMaxCommandBytes) {
      return Error{ErrorCode::ResourceLimit, "The command is too large.", "command size"};
    }
    auto parsed = detail::parseStrict(commandJson);
    if (!parsed) return parsed.error();
    const Json& j = parsed.value();
    if (!j.is_object() || !j.contains("command") || !j["command"].is_string()) {
      return badArgs("a command needs a name");
    }
    const auto& name = j["command"].get_ref<const std::string&>();
    const auto handler = handlers().find(name);
    if (handler == handlers().end()) return invalid("Unknown command.", "unknown command");
    event.command = name;
    if (auto ok = expectKeys(j, {"command"}, {"args", "base_revision"}); !ok) return ok.error();
    static const Json kNoArgs = Json::object();
    const Json& args = j.contains("args") ? j["args"] : kNoArgs;
    if (!args.is_object()) return badArgs("args must be an object");
    if (j.contains("base_revision") && !j["base_revision"].is_number_unsigned()) {
      return badArgs("base_revision must be a non-negative integer");
    }
    event.request = j.dump();
    if (options_.authorize) {
      if (auto allowed = options_.authorize(actor, name); !allowed) {
        return Error{ErrorCode::Denied, "You are not allowed to do this.", allowed.error().detail};
      }
    }
    if (j.contains("base_revision") && j["base_revision"].get<std::uint64_t>() != event.revisionBefore) {
      return Error{ErrorCode::Conflict, "The document changed in the meantime. Please try again.",
                   "base_revision mismatch"};
    }
    return handler->second(args, doc_);
  };

  Result<Handled> handled = Error{};
  try {
    handled = run();
  } catch (const std::exception&) {
    handled = Error{ErrorCode::OperationFailed, "The command failed.", "handler threw"};
  }
  if (handled) {
    out.result = handled.value().result.dump();
    event.created = handled.value().info.created;
    event.changed = handled.value().info.changed;
    event.removed = handled.value().info.removed;
    if (options_.autoRecompute) (void)doc_.recompute(options_.recompute);
  } else {
    out.error = handled.error();
    out.outcome = outcomeOf(out.error.code);
    out.result = "{}";
    event.outcome = out.outcome;
    event.errorCode = std::string(errorCodeName(out.error.code));
    event.message = out.error.userMessage;
  }
  const DocumentView view = doc_.snapshot();
  event.revisionAfter = view->revision;
  if (options_.record) options_.record(event.toJson());
  bus_.publish(Notification{event, view});
  return out;
}

// --- Replay ----------------------------------------------------------------
Result<ReplayReport> replay(std::string_view log, CommandPipeline& target) {
  ReplayReport report;
  std::size_t lineNumber = 0;
  while (!log.empty()) {
    const std::size_t end = log.find('\n');
    const std::string_view line = log.substr(0, end);
    log = end == std::string_view::npos ? std::string_view{} : log.substr(end + 1);
    ++lineNumber;
    if (line.empty()) continue;
    auto recorded = Event::fromJson(line);
    if (!recorded) return recorded.error();
    const Event& want = recorded.value();
    // An unreadable request is replayed as one: it must be rejected again.
    const CommandResult got = target.execute(want.request == "null" ? std::string_view{} : want.request, Actor{want.actor});
    const Event& have = got.event;
    // The text of an unreadable request is not recorded, so its exact error
    // code (too large, malformed, unknown) cannot be reproduced; the outcome can.
    const bool sameCode = want.request == "null" || have.errorCode == want.errorCode;
    if (have.sequence != want.sequence || have.outcome != want.outcome || !sameCode ||
        have.revisionBefore != want.revisionBefore || have.revisionAfter != want.revisionAfter ||
        have.created != want.created || have.changed != want.changed || have.removed != want.removed) {
      return Error{ErrorCode::InvalidResult, "The session recording does not replay to the same result.",
                   "replay diverged at line " + std::to_string(lineNumber)};
    }
    ++report.commands;
  }
  return report;
}

}  // namespace astra::doc
