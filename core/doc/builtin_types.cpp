// Built-in object types of M1. Part.Box and Part.Cylinder are primitive
// stand-ins for real features (M3); they exist so that the document model,
// recompute, and replay can be exercised with real kernel geometry.
#include "doc/document.h"
#include "geom/ops.h"

namespace astra::doc {

namespace {

Quantity length(double mm) { return Quantity{mm, Dimension::Length, "mm", ""}; }

PropertyDescriptor lengthProperty(std::string name, double mm) {
  return PropertyDescriptor{std::move(name), PropertyType::Quantity, Value{length(mm)}, Dimension::Length, {}};
}

PropertyDescriptor placementProperty() {
  return PropertyDescriptor{"placement", PropertyType::Placement, Value{Placement{}}, std::nullopt, {}};
}

double number(const ObjectData& object, std::string_view property) {
  return std::get<Quantity>(object.props.find(property)->second).value;
}

Result<Output> placedOutput(const ObjectData& object, Result<geom::Shape> shape) {
  if (!shape) return shape.error();
  const Value& placementValue = object.props.find("placement")->second;
  const auto& placement = std::get<Placement>(placementValue);
  auto moved = geom::placed(shape.value(), placement.position, placement.rotation);
  if (!moved) return moved.error();
  // The kernel hash covers the shape as built; the placement is mixed in so
  // that moving a body is seen as a change.
  const std::uint64_t hash = hashValue(placementValue, moved.value().contentHash() ^ kHashSeed);
  return Output{std::move(moved).value(), hash};
}

Result<Output> executeBox(const ExecuteContext& ctx) {
  return placedOutput(ctx.self, geom::makeBox(number(ctx.self, "length"), number(ctx.self, "width"),
                                              number(ctx.self, "height")));
}

Result<Output> executeCylinder(const ExecuteContext& ctx) {
  return placedOutput(ctx.self, geom::makeCylinder(number(ctx.self, "radius"), number(ctx.self, "height")));
}

Result<Output> executeParameter(const ExecuteContext& ctx) {
  return Output{{}, hashValue(ctx.self.props.find("value")->second, kHashSeed)};
}

Result<Output> executeGroup(const ExecuteContext& ctx) {
  std::uint64_t hash = kHashSeed;
  for (const ObjectId id : std::get<ObjectRefList>(ctx.self.props.find("members")->second).ids) {
    const Output* member = ctx.input(id);
    hash = hashValue(Value{static_cast<std::int64_t>(member != nullptr ? member->hash : 0)}, hash);
  }
  return Output{{}, hash};
}

TypeRegistry makeBuiltin() {
  TypeRegistry r;
  // The built-in descriptors are constants; a failure here is a programming
  // error caught by the registry unit test.
  (void)r.add({"Core.Parameter",
               {{"value", PropertyType::Quantity, Value{Quantity{}}, std::nullopt, {}}},
               executeParameter});
  (void)r.add({"Core.Group", {{"members", PropertyType::ObjectRefList, Value{ObjectRefList{}}, std::nullopt, {}}},
               executeGroup});
  (void)r.add({"Part.Box",
               {lengthProperty("length", 10), lengthProperty("width", 10), lengthProperty("height", 10),
                placementProperty()},
               executeBox});
  (void)r.add({"Part.Cylinder", {lengthProperty("radius", 5), lengthProperty("height", 10), placementProperty()},
               executeCylinder});
  return r;
}

}  // namespace

std::shared_ptr<const TypeRegistry> TypeRegistry::builtin() {
  static const std::shared_ptr<const TypeRegistry> instance = std::make_shared<const TypeRegistry>(makeBuiltin());
  return instance;
}

}  // namespace astra::doc
