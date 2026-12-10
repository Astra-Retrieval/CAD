#include "doc/document.h"

#include <algorithm>
#include <set>
#include <thread>

namespace astra::doc {

namespace {

Error invalid(std::string user, std::string detail) {
  return Error{ErrorCode::InvalidInput, std::move(user), std::move(detail)};
}
Error notFound(ObjectId id) {
  return Error{ErrorCode::NotFound, "The object does not exist.", "object " + std::to_string(id)};
}

struct RefCollector {
  std::vector<ObjectId>& out;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  void add(ObjectId id) const {
    if (id != 0) out.push_back(id);
  }
  void operator()(const ObjectRef& v) const { add(v.id); }
  void operator()(const ObjectRefList& v) const {
    for (const ObjectId id : v.ids) add(id);
  }
  void operator()(const TopoRef& v) const { add(v.object); }
  void operator()(const TopoRefList& v) const {
    for (const TopoRef& r : v.refs) add(r.object);
  }
  template <class T>
  void operator()(const T&) const {}
};

Result<void> checkProperty(const TypeDescriptor& type, std::string_view name, const Value& value) {
  const PropertyDescriptor* d = type.property(name);
  if (d == nullptr) {
    return invalid("The object has no property named \"" + std::string(name) + "\".", "unknown property");
  }
  if (typeOf(value) != d->type) {
    return invalid("The property \"" + d->name + "\" needs a value of type " + std::string(typeName(d->type)) + ".",
                   "property type mismatch");
  }
  if (auto ok = validate(value); !ok) return ok;
  if (const auto* q = std::get_if<Quantity>(&value); q != nullptr && d->dimension && q->dimension != *d->dimension) {
    return invalid("The property \"" + d->name + "\" needs a " + std::string(dimensionName(*d->dimension)) + " value.",
                   "quantity dimension mismatch");
  }
  if (const auto* e = std::get_if<EnumValue>(&value); e != nullptr &&
      std::find(d->enumValues.begin(), d->enumValues.end(), e->value) == d->enumValues.end()) {
    return invalid("\"" + e->value + "\" is not an allowed value of \"" + d->name + "\".", "enum value");
  }
  return {};
}

std::string label(const Model& model, ObjectId id) {
  const auto it = model.objects.find(id);
  return it == model.objects.end() ? "#" + std::to_string(id) : "\"" + it->second->name + "\"";
}

// Depth-first search along references from every id in `starts`, sharing the
// visited set so that the whole search is linear in the reachable graph.
// Returns the first cycle found as a list of ids (first == last).
std::vector<ObjectId> findCycle(const Model& model, const std::vector<ObjectId>& starts) {
  struct Frame {
    ObjectId id;
    std::vector<ObjectId> refs;
    std::size_t next = 0;
  };
  constexpr std::size_t kDone = static_cast<std::size_t>(-1);
  std::map<ObjectId, std::size_t> position;  // index on the stack, or kDone
  std::vector<Frame> stack;
  const auto push = [&](ObjectId id) {
    const auto it = model.objects.find(id);
    position[id] = stack.size();
    stack.push_back({id, it == model.objects.end() ? std::vector<ObjectId>{} : references(*it->second)});
  };
  for (const ObjectId start : starts) {
    if (position.contains(start)) continue;
    push(start);
    while (!stack.empty()) {
      Frame& top = stack.back();
      if (top.next == top.refs.size()) {
        position[top.id] = kDone;
        stack.pop_back();
        continue;
      }
      const ObjectId next = top.refs[top.next++];
      const auto seen = position.find(next);
      if (seen == position.end()) {
        push(next);
      } else if (seen->second != kDone) {
        std::vector<ObjectId> cycle;
        for (std::size_t i = seen->second; i < stack.size(); ++i) cycle.push_back(stack[i].id);
        cycle.push_back(next);
        return cycle;
      }
    }
  }
  return {};
}

}  // namespace

std::string_view statusName(Status status) {
  switch (status) {
    case Status::UpToDate: return "UpToDate";
    case Status::Dirty: return "Dirty";
    case Status::Failed: return "Failed";
    case Status::SuppressedByUser: return "SuppressedByUser";
    case Status::SuppressedByUpstream: return "SuppressedByUpstream";
    case Status::RolledBack: return "RolledBack";
  }
  return "Unknown";
}

std::vector<ObjectId> references(const ObjectData& object) {
  std::vector<ObjectId> out;
  for (const auto& [name, value] : object.props) std::visit(RefCollector{out}, value);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// --- Types -----------------------------------------------------------------
Result<void> TypeDescriptor::accepts(std::string_view propertyName, const Value& value) const {
  return checkProperty(*this, propertyName, value);
}

const PropertyDescriptor* TypeDescriptor::property(std::string_view propertyName) const {
  for (const PropertyDescriptor& p : properties) {
    if (p.name == propertyName) return &p;
  }
  return nullptr;
}

Result<void> TypeRegistry::add(TypeDescriptor type) {
  if (auto ok = validateName(type.name); !ok) return ok;
  if (!type.execute) return invalid("The object type has no behaviour.", "type without execute");
  std::set<std::string_view> seen;
  for (const PropertyDescriptor& p : type.properties) {
    if (auto ok = validateName(p.name); !ok) return ok;
    if (!seen.insert(p.name).second) return invalid("The object type repeats a property.", "duplicate property");
    if (auto ok = checkProperty(type, p.name, p.defaultValue); !ok) return ok;
  }
  std::string key = type.name;
  if (!types_.emplace(std::move(key), std::move(type)).second) {
    return invalid("The object type is already registered.", "duplicate type");
  }
  return {};
}

const TypeDescriptor* TypeRegistry::find(std::string_view name) const {
  const auto it = types_.find(name);
  return it == types_.end() ? nullptr : &it->second;
}

std::vector<std::string> TypeRegistry::names() const {
  std::vector<std::string> out;
  out.reserve(types_.size());
  for (const auto& [name, type] : types_) out.push_back(name);
  return out;
}

// --- Snapshot --------------------------------------------------------------
const ObjectData* Snapshot::find(ObjectId id) const {
  const auto it = model.objects.find(id);
  return it == model.objects.end() ? nullptr : it->second.get();
}

const ObjectState* Snapshot::state(ObjectId id) const {
  const auto it = states.find(id);
  return it == states.end() ? nullptr : &it->second;
}

bool sameModel(const Model& a, const Model& b) {
  if (a.order != b.order || a.objects.size() != b.objects.size()) return false;
  for (auto ia = a.objects.begin(), ib = b.objects.begin(); ia != a.objects.end(); ++ia, ++ib) {
    const ObjectData& x = *ia->second;
    const ObjectData& y = *ib->second;
    if (ia->first != ib->first || x.id != y.id || x.type != y.type || x.name != y.name ||
        x.suppressed != y.suppressed || x.props.size() != y.props.size()) {
      return false;
    }
    for (auto px = x.props.begin(), py = y.props.begin(); px != x.props.end(); ++px, ++py) {
      if (px->first != py->first || !identical(px->second, py->second)) return false;
    }
  }
  return true;
}

std::uint64_t modelHash(const Model& model) {
  std::uint64_t h = kHashSeed;
  for (const ObjectId id : model.order) h = hashValue(Value{ObjectRef{id}}, h);
  for (const auto& [id, object] : model.objects) {
    h = hashValue(Value{ObjectRef{id}}, h);
    h = hashBytes(object->type, h);
    h = hashBytes(object->name, h);
    h = hashValue(Value{object->suppressed}, h);
    for (const auto& [name, value] : object->props) {
      h = hashBytes(name, h);
      h = hashValue(value, h);
    }
  }
  return h;
}

// --- Transaction -----------------------------------------------------------
Transaction::Transaction(std::shared_ptr<const TypeRegistry> registry, std::uint64_t baseRevision, Model model)
    : registry_(std::move(registry)), baseRevision_(baseRevision), model_(std::move(model)) {}

const ObjectData* Transaction::find(ObjectId id) const {
  const auto it = model_.objects.find(id);
  return it == model_.objects.end() ? nullptr : it->second.get();
}

Result<std::shared_ptr<ObjectData>> Transaction::edit(ObjectId id) {
  if (const auto it = edited_.find(id); it != edited_.end()) return it->second;
  const auto it = model_.objects.find(id);
  if (it == model_.objects.end()) return notFound(id);
  auto copy = std::make_shared<ObjectData>(*it->second);
  it->second = copy;
  edited_.emplace(id, copy);
  return copy;
}

Result<ObjectId> Transaction::create(std::string_view type, std::string_view name, const PropertyMap& props) {
  const TypeDescriptor* desc = registry_->find(type);
  if (desc == nullptr) {
    return invalid("Unknown object type \"" + std::string(type.substr(0, kMaxNameBytes)) + "\".", "unknown type");
  }
  auto object = std::make_shared<ObjectData>();
  object->id = model_.nextId;
  object->type = desc->name;
  if (name.empty()) {
    const auto dot = desc->name.rfind('.');
    object->name = desc->name.substr(dot == std::string::npos ? 0 : dot + 1) + std::to_string(object->id);
  } else {
    if (auto ok = validateName(name); !ok) return ok.error();
    object->name = std::string(name);
  }
  for (const PropertyDescriptor& p : desc->properties) object->props.emplace(p.name, p.defaultValue);
  for (const auto& [propName, value] : props) {
    if (auto ok = checkProperty(*desc, propName, value); !ok) return ok.error();
    object->props.insert_or_assign(propName, value);
  }
  const ObjectId id = object->id;
  ++model_.nextId;
  model_.objects.emplace(id, object);
  model_.order.push_back(id);
  edited_.emplace(id, std::move(object));
  return id;
}

Result<void> Transaction::remove(ObjectId id) {
  if (model_.objects.erase(id) == 0) return notFound(id);
  edited_.erase(id);
  std::erase(model_.order, id);
  return {};
}

Result<void> Transaction::set(ObjectId id, std::string_view property, Value value) {
  const ObjectData* current = find(id);
  if (current == nullptr) return notFound(id);
  const TypeDescriptor* desc = registry_->find(current->type);
  if (desc == nullptr) return invalid("The type of the object is not available.", "unregistered type");
  if (auto ok = checkProperty(*desc, property, value); !ok) return ok;
  if (const auto it = current->props.find(property); it != current->props.end() && identical(it->second, value)) {
    return {};
  }
  auto object = edit(id);
  if (!object) return object.error();
  object.value()->props.insert_or_assign(std::string(property), std::move(value));
  return {};
}

Result<void> Transaction::rename(ObjectId id, std::string_view name) {
  if (auto ok = validateName(name); !ok) return ok;
  const ObjectData* current = find(id);
  if (current == nullptr) return notFound(id);
  if (current->name == name) return {};
  auto object = edit(id);
  if (!object) return object.error();
  object.value()->name = std::string(name);
  return {};
}

Result<void> Transaction::setSuppressed(ObjectId id, bool suppressed) {
  const ObjectData* current = find(id);
  if (current == nullptr) return notFound(id);
  if (current->suppressed == suppressed) return {};
  auto object = edit(id);
  if (!object) return object.error();
  object.value()->suppressed = suppressed;
  return {};
}

// --- Document --------------------------------------------------------------
Document::Document(std::shared_ptr<const TypeRegistry> registry)
    : registry_(std::move(registry)), current_(std::make_shared<const Snapshot>()) {}

SnapshotPtr Document::snapshot() const {
  const std::scoped_lock lock(mutex_);
  return current_;
}

void Document::publish(std::shared_ptr<const Snapshot> next) {
  const std::scoped_lock lock(mutex_);
  current_ = std::move(next);
}

Result<CommitInfo> Document::restore(Model model) {
  if (current_->revision != 0 || !undo_.empty() || !redo_.empty() || preview_) {
    return invalid("A model can only be loaded into a new document.", "restore into a used document");
  }
  std::vector<ObjectId> ids;
  ObjectId highest = 0;
  for (const auto& [id, object] : model.objects) {
    if (id == 0 || object == nullptr || object->id != id) return invalid("The model is not valid.", "object id");
    const TypeDescriptor* type = registry_->find(object->type);
    if (type == nullptr) {
      return Error{ErrorCode::Unsupported,
                   "The model uses an object type that this version does not know: \"" +
                       object->type.substr(0, kMaxNameBytes) + "\".",
                   "unregistered type"};
    }
    if (auto ok = validateName(object->name); !ok) return ok.error();
    if (object->props.size() != type->properties.size()) return invalid("The model is not valid.", "property set");
    for (const auto& [name, value] : object->props) {
      if (auto ok = type->accepts(name, value); !ok) return ok.error();
    }
    ids.push_back(id);
    highest = id;
  }
  std::vector<ObjectId> ordered = model.order;
  std::sort(ordered.begin(), ordered.end());
  if (ordered != ids) return invalid("The model is not valid.", "order does not list every object once");
  if (model.nextId <= highest) return invalid("The model is not valid.", "next id");
  // Reference and cycle rules are the same as for any other change.
  const Transaction all{registry_, 0, model};
  auto delta = check(all, Model{}, 0);
  if (!delta) return delta.error();
  return install(std::move(model), ids);
}

Transaction Document::begin() const {
  Model model = preview_ ? preview_->base : current_->model;
  model.nextId = current_->model.nextId;  // ids shown in a preview are not reused
  return Transaction{registry_, preview_ ? preview_->baseRevision : current_->revision, std::move(model)};
}

Result<Document::Delta> Document::check(const Transaction& tx, const Model& base, std::uint64_t baseRevision) {
  if (tx.baseRevision_ != baseRevision) {
    return Error{ErrorCode::Conflict, "The document changed in the meantime. Please try again.",
                 "transaction base " + std::to_string(tx.baseRevision_) + ", document " + std::to_string(baseRevision)};
  }
  const Model& next = tx.model_;
  Delta delta;
  // Merge walk over both object maps.
  auto ib = base.objects.begin();
  auto in = next.objects.begin();
  while (ib != base.objects.end() || in != next.objects.end()) {
    if (in == next.objects.end() || (ib != base.objects.end() && ib->first < in->first)) {
      delta.changes.push_back({ib->first, ib->second, nullptr});
      ++ib;
    } else if (ib == base.objects.end() || in->first < ib->first) {
      delta.changes.push_back({in->first, nullptr, in->second});
      ++in;
    } else {
      if (ib->second != in->second) delta.changes.push_back({ib->first, ib->second, in->second});
      ++ib;
      ++in;
    }
  }
  if (base.order != next.order) {
    delta.orderBefore = base.order;
    delta.orderAfter = next.order;
  }

  const bool anyRemoved = std::any_of(delta.changes.begin(), delta.changes.end(),
                                      [](const Change& c) { return c.after == nullptr; });
  const auto checkRefs = [&](const ObjectData& object) -> Result<void> {
    for (const ObjectId ref : references(object)) {
      if (next.objects.contains(ref)) continue;
      const bool wasRemoved = base.objects.contains(ref);
      return invalid(wasRemoved ? label(base, ref) + " cannot be deleted because \"" + object.name + "\" uses it."
                                : "\"" + object.name + "\" refers to an object that does not exist.",
                     "dangling reference " + std::to_string(object.id) + " -> " + std::to_string(ref));
    }
    return {};
  };
  if (anyRemoved) {
    for (const auto& [id, object] : next.objects) {
      if (auto ok = checkRefs(*object); !ok) return ok.error();
    }
  } else {
    for (const Change& c : delta.changes) {
      if (auto ok = checkRefs(*c.after); !ok) return ok.error();
    }
  }
  // A new cycle must pass through a changed object, so the search starts there.
  std::vector<ObjectId> starts;
  for (const Change& c : delta.changes) {
    if (c.after != nullptr) starts.push_back(c.id);
  }
  if (const std::vector<ObjectId> cycle = findCycle(next, starts); !cycle.empty()) {
    std::string path;
    std::string ids;
    for (const ObjectId id : cycle) {
      if (!path.empty()) { path += " → "; ids += " -> "; }
      path += label(next, id);
      ids += std::to_string(id);
    }
    return invalid("This change would make objects depend on each other in a loop: " + path + ".", "cycle " + ids);
  }
  return delta;
}

CommitInfo Document::install(Model model, const std::vector<ObjectId>& touched) {
  auto next = std::make_shared<Snapshot>();
  next->revision = current_->revision + 1;
  next->states = current_->states;
  CommitInfo info;
  info.revision = next->revision;
  for (const ObjectId id : touched) {
    const auto before = current_->model.objects.find(id);
    const auto after = model.objects.find(id);
    const bool was = before != current_->model.objects.end();
    const bool is = after != model.objects.end();
    if (!is) {
      next->states.erase(id);
      if (was) info.removed.push_back(id);
      continue;
    }
    if (was && before->second == after->second) continue;
    (was ? info.changed : info.created).push_back(id);
    ObjectState& state = next->states[id];
    state.status = Status::Dirty;
    state.touched = true;
  }
  for (const auto& [id, object] : model.objects) {
    for (const ObjectId ref : references(*object)) next->dependents[ref].push_back(id);
  }
  // Everything downstream of a changed object is Dirty.
  std::vector<ObjectId> queue = info.changed;
  queue.insert(queue.end(), info.created.begin(), info.created.end());
  std::set<ObjectId> seen(queue.begin(), queue.end());
  while (!queue.empty()) {
    const ObjectId id = queue.back();
    queue.pop_back();
    const auto it = next->dependents.find(id);
    if (it == next->dependents.end()) continue;
    for (const ObjectId dep : it->second) {
      if (!seen.insert(dep).second) continue;
      next->states[dep].status = Status::Dirty;
      queue.push_back(dep);
    }
  }
  next->model = std::move(model);
  publish(std::move(next));
  return info;
}

Result<CommitInfo> Document::commit(Transaction&& tx, std::string label) {
  const Transaction owned = std::move(tx);
  if (preview_) return invalid("Finish or cancel the current edit first.", "commit during preview");
  auto delta = check(owned, current_->model, current_->revision);
  if (!delta) return delta.error();
  if (delta.value().changes.empty()) return CommitInfo{current_->revision, {}, {}, {}};
  delta.value().label = std::move(label);
  std::vector<ObjectId> touched;
  for (const Change& c : delta.value().changes) touched.push_back(c.id);
  CommitInfo info = install(owned.model_, touched);
  undo_.push_back(std::move(delta).value());
  redo_.clear();
  return info;
}

CommitInfo Document::applyDelta(const Delta& delta, bool forward) {
  Model model = current_->model;
  std::vector<ObjectId> touched;
  for (const Change& c : delta.changes) {
    const ObjectPtr& target = forward ? c.after : c.before;
    if (target) {
      model.objects.insert_or_assign(c.id, target);
    } else {
      model.objects.erase(c.id);
    }
    touched.push_back(c.id);
  }
  if (!delta.orderBefore.empty() || !delta.orderAfter.empty()) {
    model.order = forward ? delta.orderAfter : delta.orderBefore;
  }
  return install(std::move(model), touched);
}

Result<CommitInfo> Document::undo() {
  if (preview_) return invalid("Finish or cancel the current edit first.", "undo during preview");
  if (undo_.empty()) return invalid("There is nothing to undo.", "undo stack empty");
  Delta delta = std::move(undo_.back());
  undo_.pop_back();
  CommitInfo info = applyDelta(delta, false);
  redo_.push_back(std::move(delta));
  return info;
}

Result<CommitInfo> Document::redo() {
  if (preview_) return invalid("Finish or cancel the current edit first.", "redo during preview");
  if (redo_.empty()) return invalid("There is nothing to redo.", "redo stack empty");
  Delta delta = std::move(redo_.back());
  redo_.pop_back();
  CommitInfo info = applyDelta(delta, true);
  undo_.push_back(std::move(delta));
  return info;
}

Result<CommitInfo> Document::preview(Transaction&& tx) {
  const Transaction owned = std::move(tx);
  const Model& base = preview_ ? preview_->base : current_->model;
  const std::uint64_t baseRevision = preview_ ? preview_->baseRevision : current_->revision;
  auto delta = check(owned, base, baseRevision);
  if (!delta) return delta.error();
  std::vector<ObjectId> touched;
  for (const Change& c : delta.value().changes) touched.push_back(c.id);
  if (preview_) {
    for (const Change& c : preview_->delta.changes) touched.push_back(c.id);  // objects the old preview changed
  }
  Preview next;
  if (preview_) {
    next.base = std::move(preview_->base);
  } else {
    next.base = current_->model;
  }
  next.baseRevision = baseRevision;
  next.delta = std::move(delta).value();
  CommitInfo info = install(owned.model_, touched);
  preview_ = std::move(next);
  return info;
}

Result<CommitInfo> Document::acceptPreview(std::string label) {
  if (!preview_) return invalid("There is no edit in progress.", "accept without preview");
  CommitInfo info;
  info.revision = current_->revision;
  for (const Change& c : preview_->delta.changes) {
    (c.before == nullptr ? info.created : c.after == nullptr ? info.removed : info.changed).push_back(c.id);
  }
  if (!preview_->delta.changes.empty()) {
    preview_->delta.label = std::move(label);
    undo_.push_back(std::move(preview_->delta));
    redo_.clear();
  }
  preview_.reset();
  return info;
}

Result<CommitInfo> Document::discardPreview() {
  if (!preview_) return invalid("There is no edit in progress.", "discard without preview");
  Model model = std::move(preview_->base);
  model.nextId = current_->model.nextId;
  std::vector<ObjectId> touched;
  for (const Change& c : preview_->delta.changes) touched.push_back(c.id);
  preview_.reset();
  if (touched.empty()) return CommitInfo{current_->revision, {}, {}, {}};
  return install(std::move(model), touched);
}

// --- Recompute -------------------------------------------------------------
namespace {

std::shared_ptr<const Output> outputOf(const std::map<ObjectId, ObjectState>& states, ObjectId id) {
  const auto it = states.find(id);
  return it == states.end() ? nullptr : it->second.output;
}

Result<Output> runGuarded(const TypeDescriptor& type, const ExecuteContext& ctx) {
  try {
    return type.execute(ctx);
  } catch (const std::exception&) {
    return Error{ErrorCode::OperationFailed, "The object could not be computed.", "execute threw"};
  } catch (...) {
    return Error{ErrorCode::OperationFailed, "The object could not be computed.", "execute threw (unknown)"};
  }
}

}  // namespace

RecomputeReport Document::recompute(const RecomputeOptions& options) {
  RecomputeReport report;
  const SnapshotPtr base = current_;
  const Model& model = base->model;
  auto states = base->states;
  const auto cancelled = [&] { return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed); };

  // Kahn levels over the Dirty sub-graph.
  std::map<ObjectId, std::size_t> pending;  // number of Dirty dependencies not yet processed
  for (const auto& [id, state] : states) {
    if (state.status != Status::Dirty || !model.objects.contains(id)) continue;
    std::size_t n = 0;
    for (const ObjectId ref : references(*model.objects.at(id))) {
      const auto it = states.find(ref);
      if (it != states.end() && it->second.status == Status::Dirty) ++n;
    }
    pending[id] = n;
  }
  if (pending.empty()) return report;
  std::vector<ObjectId> level;
  for (const auto& [id, n] : pending) {
    if (n == 0) level.push_back(id);
  }
  unsigned threads = options.threads != 0 ? options.threads : std::thread::hardware_concurrency();
  if (threads == 0) threads = 1;

  while (!level.empty()) {
    struct Job {
      ObjectId id = 0;
      const ObjectData* object = nullptr;
      const TypeDescriptor* type = nullptr;
      std::vector<std::pair<ObjectId, std::uint64_t>> inputs;
      std::optional<Result<Output>> result;
    };
    std::vector<Job> jobs;
    for (const ObjectId id : level) {
      const ObjectData& object = *model.objects.at(id);
      ObjectState& state = states[id];
      if (cancelled()) {
        report.cancelled = true;
        continue;  // stays Dirty
      }
      if (object.suppressed) {
        state = ObjectState{Status::SuppressedByUser, true, nullptr, {}, {}};
        report.suppressed.push_back(id);
        continue;
      }
      bool upstreamDirty = false;
      bool upstreamBroken = false;
      std::vector<std::pair<ObjectId, std::uint64_t>> inputs;
      for (const ObjectId ref : references(object)) {
        const ObjectState& dep = states[ref];
        upstreamDirty = upstreamDirty || dep.status == Status::Dirty;
        upstreamBroken = upstreamBroken || (dep.status != Status::Dirty && dep.status != Status::UpToDate);
        inputs.emplace_back(ref, dep.output ? dep.output->hash : 0);
      }
      if (upstreamBroken) {
        state = ObjectState{Status::SuppressedByUpstream, true, nullptr, {}, {}};
        report.suppressed.push_back(id);
        continue;
      }
      if (upstreamDirty) {  // only after a cancellation
        report.cancelled = true;
        continue;
      }
      if (!state.touched && state.output && state.inputs == inputs) {
        state.status = Status::UpToDate;  // early cut-off
        report.cutOff.push_back(id);
        continue;
      }
      const TypeDescriptor* type = registry_->find(object.type);
      if (type == nullptr) {
        state = ObjectState{Status::Failed, true, nullptr, "The type of this object is not available.", {}};
        report.failed.push_back(id);
        continue;
      }
      jobs.push_back({id, &object, type, std::move(inputs), std::nullopt});
    }

    // Jobs of one level are independent: they read outputs of earlier levels
    // only, and `states` is not written until all of them have finished.
    std::atomic<std::size_t> nextJob{0};
    const auto work = [&] {
      for (std::size_t i = nextJob.fetch_add(1); i < jobs.size(); i = nextJob.fetch_add(1)) {
        Job& job = jobs[i];
        if (cancelled()) continue;
        const ExecuteContext ctx{*job.object,
                                 [&states](ObjectId ref) { return outputOf(states, ref).get(); }, options.cancel};
        job.result = runGuarded(*job.type, ctx);
      }
    };
    const std::size_t workers = std::min<std::size_t>(threads, jobs.size());
    if (workers <= 1) {
      work();
    } else {
      std::vector<std::thread> pool;
      pool.reserve(workers - 1);
      for (std::size_t i = 1; i < workers; ++i) pool.emplace_back(work);
      work();
      for (std::thread& t : pool) t.join();
    }
    for (Job& job : jobs) {
      ObjectState& state = states[job.id];
      if (!job.result || (!job.result->ok() && job.result->error().code == ErrorCode::Cancelled)) {
        report.cancelled = true;  // stays Dirty
        continue;
      }
      if (job.result->ok()) {
        state = ObjectState{Status::UpToDate, false, std::make_shared<const Output>(std::move(*job.result).value()),
                            {}, std::move(job.inputs)};
        report.executed.push_back(job.id);
      } else {
        state = ObjectState{Status::Failed, true, nullptr, job.result->error().userMessage, {}};
        report.failed.push_back(job.id);
      }
    }

    std::vector<ObjectId> nextLevel;
    for (const ObjectId id : level) {
      const auto it = base->dependents.find(id);
      if (it == base->dependents.end()) continue;
      for (const ObjectId dep : it->second) {
        const auto p = pending.find(dep);
        if (p != pending.end() && --p->second == 0) nextLevel.push_back(dep);
      }
    }
    std::sort(nextLevel.begin(), nextLevel.end());
    level = std::move(nextLevel);
  }

  auto next = std::make_shared<Snapshot>(*base);
  next->states = std::move(states);
  publish(std::move(next));
  return report;
}

}  // namespace astra::doc
