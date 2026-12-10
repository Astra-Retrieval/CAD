// The document: objects with typed properties, the dependency graph derived
// from them, transactions with undo and redo, and recompute
// (ARCHITECTURE.md 6 and 7).
//
// Threading: one writer at a time (the command pipeline serializes writers).
// snapshot() may be called from any thread; a Snapshot is immutable.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/result.h"
#include "doc/value.h"
#include "geom/shape.h"

namespace astra::doc {

enum class Status : std::uint8_t { UpToDate, Dirty, Failed, SuppressedByUser, SuppressedByUpstream, RolledBack };
std::string_view statusName(Status status);

struct ObjectData {
  ObjectId id = 0;
  std::string type;
  std::string name;
  PropertyMap props;
  bool suppressed = false;
};
using ObjectPtr = std::shared_ptr<const ObjectData>;

// Sorted, unique ids of the objects that `object` references through its
// properties. This is the only source of dependency edges.
std::vector<ObjectId> references(const ObjectData& object);

// What an object produces when it executes.
struct Output {
  geom::Shape shape;       // null for objects without geometry
  std::uint64_t hash = 0;  // content hash, drives early cut-off
};

struct ObjectState {
  Status status = Status::Dirty;
  bool touched = true;  // own data changed since the last execution
  std::shared_ptr<const Output> output;
  std::string error;    // user-facing message when Failed
  std::vector<std::pair<ObjectId, std::uint64_t>> inputs;  // dependency hashes at the last execution
};

// --- Types -----------------------------------------------------------------
struct PropertyDescriptor {
  std::string name;
  PropertyType type = PropertyType::Bool;
  Value defaultValue;
  std::optional<Dimension> dimension;   // enforced for Quantity when set
  std::vector<std::string> enumValues;  // allowed values for Enum
};

struct ExecuteContext {
  const ObjectData& self;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  // Output of a referenced object; null when it has none.
  std::function<const Output*(ObjectId)> input;
  const std::atomic<bool>* cancel = nullptr;
  bool cancelled() const { return cancel != nullptr && cancel->load(std::memory_order_relaxed); }
};
using ExecuteFn = std::function<Result<Output>(const ExecuteContext&)>;

struct TypeDescriptor {
  std::string name;
  std::vector<PropertyDescriptor> properties;
  ExecuteFn execute;
  const PropertyDescriptor* property(std::string_view name) const;
  // Whether `value` may be stored in the property `name` of this type.
  Result<void> accepts(std::string_view name, const Value& value) const;
};

class TypeRegistry {
 public:
  Result<void> add(TypeDescriptor type);
  const TypeDescriptor* find(std::string_view name) const;
  std::vector<std::string> names() const;
  // Core.Parameter, Core.Group, Part.Box, Part.Cylinder.
  static std::shared_ptr<const TypeRegistry> builtin();

 private:
  std::map<std::string, TypeDescriptor, std::less<>> types_;
};

// --- Snapshot --------------------------------------------------------------
struct Model {
  std::map<ObjectId, ObjectPtr> objects;
  std::vector<ObjectId> order;  // feature-tree order
  ObjectId nextId = 1;          // never decreases, also not on undo
};

// An immutable view of the document at one instant. Observers and readers get
// a shared_ptr<const Snapshot>; nothing reachable from it can be modified.
struct Snapshot {
  std::uint64_t revision = 0;  // increases with every model change
  Model model;
  std::map<ObjectId, ObjectState> states;
  std::map<ObjectId, std::vector<ObjectId>> dependents;

  const ObjectData* find(ObjectId id) const;
  const ObjectState* state(ObjectId id) const;
};
using SnapshotPtr = std::shared_ptr<const Snapshot>;

// True when both hold the same objects, in the same order, with identical
// ids, types, names, and property values.
bool sameModel(const Model& a, const Model& b);
// Hash of everything sameModel compares.
std::uint64_t modelHash(const Model& model);

// --- Transactions ----------------------------------------------------------
class Document;

// A set of edits against one base revision. Each edit is validated when it is
// made; cross-object rules are checked at commit. Nothing is visible to the
// document until commit succeeds.
class Transaction {
 public:
  // An empty name gets a default made from the type and the id.
  Result<ObjectId> create(std::string_view type, std::string_view name = {}, const PropertyMap& props = {});
  Result<void> remove(ObjectId id);
  Result<void> set(ObjectId id, std::string_view property, Value value);
  Result<void> rename(ObjectId id, std::string_view name);
  Result<void> setSuppressed(ObjectId id, bool suppressed);
  const ObjectData* find(ObjectId id) const;

 private:
  friend class Document;
  Transaction(std::shared_ptr<const TypeRegistry> registry, std::uint64_t baseRevision, Model model);
  Result<std::shared_ptr<ObjectData>> edit(ObjectId id);

  std::shared_ptr<const TypeRegistry> registry_;
  std::uint64_t baseRevision_;
  Model model_;
  std::map<ObjectId, std::shared_ptr<ObjectData>> edited_;  // private copies, not yet shared
};

struct CommitInfo {
  std::uint64_t revision = 0;
  std::vector<ObjectId> created, changed, removed;
};

struct RecomputeOptions {
  unsigned threads = 0;  // 0: one per hardware thread
  const std::atomic<bool>* cancel = nullptr;
};

struct RecomputeReport {
  std::vector<ObjectId> executed;    // execute() ran and succeeded
  std::vector<ObjectId> cutOff;      // inputs unchanged: marked up to date without running
  std::vector<ObjectId> failed;
  std::vector<ObjectId> suppressed;  // by the user or by an upstream failure
  bool cancelled = false;            // some objects were left Dirty
};

class Document {
 public:
  explicit Document(std::shared_ptr<const TypeRegistry> registry);

  SnapshotPtr snapshot() const;
  const TypeRegistry& registry() const { return *registry_; }

  // Loads a complete model into a new, empty document (file open, recovery).
  // The model is checked like a transaction: unknown types, invalid values,
  // dangling references, and cycles are refused. Not an undo step.
  Result<CommitInfo> restore(Model model);

  Transaction begin() const;
  // Consumes the transaction.
  // Fails with Conflict when the transaction was begun on an older revision,
  // and with InvalidInput (naming the objects) for dangling references and
  // dependency cycles. On failure the document is unchanged.
  Result<CommitInfo> commit(Transaction&& tx, std::string label);

  bool canUndo() const { return !undo_.empty(); }
  bool canRedo() const { return !redo_.empty(); }
  std::size_t undoDepth() const { return undo_.size(); }
  Result<CommitInfo> undo();
  Result<CommitInfo> redo();

  // Provisional transactions, for live previews such as dragging. A preview is
  // visible like a commit but is not an undo step. A new preview replaces the
  // previous one; accept turns it into exactly one undo step; discard removes
  // it. While a preview is active, begin() starts from the state before it,
  // and commit, undo, and redo are refused.
  bool previewActive() const { return preview_.has_value(); }
  Result<CommitInfo> preview(Transaction&& tx);
  Result<CommitInfo> acceptPreview(std::string label);
  Result<CommitInfo> discardPreview();

  // Executes Dirty objects in dependency order; independent objects run in
  // parallel. Never throws; failures become object states.
  RecomputeReport recompute(const RecomputeOptions& options = {});

 private:
  struct Change {
    ObjectId id = 0;
    ObjectPtr before, after;  // null: absent
  };
  struct Delta {
    std::string label;
    std::vector<Change> changes;
    std::vector<ObjectId> orderBefore, orderAfter;  // both empty when the order did not change
  };
  struct Preview {
    Model base;
    std::uint64_t baseRevision = 0;
    Delta delta;
  };

  static Result<Delta> check(const Transaction& tx, const Model& base, std::uint64_t baseRevision);
  // Makes `model` current, marks `touched` and everything downstream Dirty.
  CommitInfo install(Model model, const std::vector<ObjectId>& touched);
  CommitInfo applyDelta(const Delta& delta, bool forward);
  void publish(std::shared_ptr<const Snapshot> next);

  std::shared_ptr<const TypeRegistry> registry_;
  mutable std::mutex mutex_;  // guards current_ only
  SnapshotPtr current_;
  std::vector<Delta> undo_, redo_;
  std::optional<Preview> preview_;
};

}  // namespace astra::doc
