// The command pipeline: the only way to change a document from outside the
// core (ARCHITECTURE.md 7). Every command, whatever its outcome, produces
// exactly one versioned Event, which is recorded and published to observers.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "base/result.h"
#include "doc/document.h"

namespace astra::doc {

inline constexpr int kEventSchemaVersion = 1;
inline constexpr std::size_t kMaxCommandBytes = 4U << 20U;

struct Actor {
  std::string id;  // stable identifier of the user or service
};

enum class Outcome : std::uint8_t { Ok, Rejected, Conflict, Denied };
std::string_view outcomeName(Outcome outcome);
std::string_view errorCodeName(ErrorCode code);

// One per command. Schema version 1; fields are only ever added.
struct Event {
  int schemaVersion = kEventSchemaVersion;
  std::uint64_t sequence = 0;  // starts at 1, no gaps
  std::string actor;
  std::string command;         // empty when the request could not be read
  Outcome outcome = Outcome::Ok;
  std::string errorCode;       // empty when Ok
  std::string message;         // user-facing, empty when Ok
  std::uint64_t revisionBefore = 0;
  std::uint64_t revisionAfter = 0;
  std::vector<ObjectId> created, changed, removed;
  std::string request;         // canonical JSON of the command; "null" when unreadable

  // One line of JSON, no trailing newline.
  std::string toJson() const;
  static Result<Event> fromJson(std::string_view line);
};

struct CommandResult {
  Outcome outcome = Outcome::Ok;
  Error error;         // meaningful unless Ok
  std::string result;  // JSON, "{}" when the command returns nothing
  Event event;
  bool ok() const { return outcome == Outcome::Ok; }
};

// What an observer receives: the event and a read-only view of the document
// after it. The view is a snapshot; nothing reachable from it can be changed.
using DocumentView = std::shared_ptr<const Snapshot>;
struct Notification {
  Event event;
  DocumentView view;
};

// Delivers notifications to observers, each on its own thread through its own
// bounded queue. publish() never waits for an observer. When a queue is full
// the notification is dropped for that observer; it sees the gap in
// Event::sequence and resynchronizes from the next view.
class EventBus {
 public:
  using Handler = std::function<void(const Notification&)>;
  EventBus() = default;
  ~EventBus();
  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;

  std::size_t subscribe(Handler handler, std::size_t capacity = 1024);
  // Returns after the observer's thread has stopped. Not callable from the
  // observer's own handler.
  void unsubscribe(std::size_t id);
  void publish(const Notification& notification);
  // Blocks until every queue is empty and every handler has returned.
  void flush();
  std::uint64_t dropped(std::size_t id) const;

 private:
  struct Subscriber {
    std::size_t id = 0;
    Handler handler;
    std::size_t capacity = 0;
    std::mutex mutex;
    std::condition_variable wake, idle;
    std::deque<Notification> queue;
    bool busy = false;
    bool stop = false;
    std::uint64_t dropped = 0;
    std::thread thread;
  };
  static void run(Subscriber& s);
  static void stop(Subscriber& s);

  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<Subscriber>> subscribers_;
  std::size_t nextId_ = 1;
};

struct PipelineOptions {
  // Policy hook. Called for every well-formed command before it runs; an
  // error makes the outcome Denied. Unset: everything is allowed (the policy
  // service arrives in M1-13).
  std::function<Result<void>(const Actor&, std::string_view command)> authorize;
  // Receives one line per event, in order, before observers are notified.
  // The line contains model data: the sink must treat it as such.
  std::function<void(std::string_view line)> record;
  bool autoRecompute = true;
  RecomputeOptions recompute;
};

class CommandPipeline {
 public:
  explicit CommandPipeline(Document& document, PipelineOptions options = {});

  // Thread-safe; commands run one at a time. Never throws.
  CommandResult execute(std::string_view commandJson, const Actor& actor);

  EventBus& events() { return bus_; }
  static std::vector<std::string> commandNames();

 private:
  Document& doc_;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  PipelineOptions options_;
  std::mutex mutex_;
  std::uint64_t sequence_ = 0;
  EventBus bus_;
};

struct ReplayReport {
  std::size_t commands = 0;
};

// Re-executes a recorded session (the lines given to PipelineOptions::record)
// against `target`, which must wrap an empty document with the same type
// registry. Fails at the first event whose outcome, revision, or object ids
// differ from the recording.
Result<ReplayReport> replay(std::string_view log, CommandPipeline& target);

}  // namespace astra::doc
