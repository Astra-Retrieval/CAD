// Protobuf codec of property values. Kept apart from value.cpp so that the
// generated headers and the JSON library never meet in one translation unit.
#include "astra/cad/v1/document.pb.h"

#include "doc/value.h"

namespace astra::doc {

namespace {

namespace api = ::astra::cad::v1;

api::Dimension toProto(Dimension d) {
  // DIMENSION_UNSPECIFIED is 0, so the wire value is ours plus one.
  return static_cast<api::Dimension>(static_cast<int>(d) + 1);
}

void put(const geom::Vec3& v, api::Vec3& out) {
  out.set_x(v.x);
  out.set_y(v.y);
  out.set_z(v.z);
}
geom::Vec3 get(const api::Vec3& v) { return {v.x(), v.y(), v.z()}; }

void put(const TopoRef& r, api::TopoRefValue& out) {
  out.set_object_id(r.object);
  out.set_name(r.name);
}

struct ToProto {
  api::PropertyValue& out;  // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  void operator()(bool v) const { out.set_bool_value(v); }
  void operator()(std::int64_t v) const { out.set_int_value(v); }
  void operator()(double v) const { out.set_float_value(v); }
  void operator()(const std::string& v) const { out.set_string_value(v); }
  void operator()(const EnumValue& v) const { out.set_enum_value(v.value); }
  void operator()(const Quantity& v) const {
    auto& q = *out.mutable_quantity();
    q.set_value(v.value);
    q.set_dimension(toProto(v.dimension));
    q.set_display_unit(v.displayUnit);
    q.set_expression(v.expression);
  }
  void operator()(const geom::Vec3& v) const { put(v, *out.mutable_vec3()); }
  void operator()(const Placement& v) const {
    auto& p = *out.mutable_placement();
    put(v.position, *p.mutable_position());
    p.set_qx(v.rotation[0]);
    p.set_qy(v.rotation[1]);
    p.set_qz(v.rotation[2]);
    p.set_qw(v.rotation[3]);
  }
  void operator()(const ObjectRef& v) const { out.set_object_ref(v.id); }
  void operator()(const ObjectRefList& v) const {
    auto& l = *out.mutable_object_refs();
    for (const ObjectId id : v.ids) l.add_ids(id);
  }
  void operator()(const TopoRef& v) const { put(v, *out.mutable_topo_ref()); }
  void operator()(const TopoRefList& v) const {
    auto& l = *out.mutable_topo_refs();
    for (const TopoRef& r : v.refs) put(r, *l.add_refs());
  }
  void operator()(const Table& v) const {
    auto& t = *out.mutable_table();
    for (const auto& c : v.columns) t.add_columns(c);
    for (const auto& row : v.rows) {
      auto& r = *t.add_rows();
      for (const auto& cell : row) r.add_cells(cell);
    }
  }
  void operator()(const JsonValue& v) const { out.set_json(v.text); }
};

Result<Value> decode(const api::PropertyValue& in) {
  using K = api::PropertyValue::KindCase;
  switch (in.kind_case()) {
    case K::kBoolValue: return Value{in.bool_value()};
    case K::kIntValue: return Value{static_cast<std::int64_t>(in.int_value())};
    case K::kFloatValue: return Value{in.float_value()};
    case K::kStringValue: return Value{in.string_value()};
    case K::kEnumValue: return Value{EnumValue{in.enum_value()}};
    case K::kQuantity: {
      const auto& q = in.quantity();
      const int dim = static_cast<int>(q.dimension()) - 1;
      if (dim < 0 || dim > static_cast<int>(Dimension::Density)) {
        return Error{ErrorCode::InvalidInput, "The value is not valid.", "unknown dimension"};
      }
      return Value{Quantity{q.value(), static_cast<Dimension>(dim), q.display_unit(), q.expression()}};
    }
    case K::kVec3: return Value{get(in.vec3())};
    case K::kPlacement: {
      const auto& p = in.placement();
      return Value{Placement{get(p.position()), {p.qx(), p.qy(), p.qz(), p.qw()}}};
    }
    case K::kObjectRef: return Value{ObjectRef{in.object_ref()}};
    case K::kObjectRefs: {
      ObjectRefList l;
      l.ids.assign(in.object_refs().ids().begin(), in.object_refs().ids().end());
      return Value{std::move(l)};
    }
    case K::kTopoRef: return Value{TopoRef{in.topo_ref().object_id(), in.topo_ref().name()}};
    case K::kTopoRefs: {
      TopoRefList l;
      for (const auto& r : in.topo_refs().refs()) l.refs.push_back(TopoRef{r.object_id(), r.name()});
      return Value{std::move(l)};
    }
    case K::kTable: {
      Table t;
      t.columns.assign(in.table().columns().begin(), in.table().columns().end());
      for (const auto& row : in.table().rows()) t.rows.emplace_back(row.cells().begin(), row.cells().end());
      return Value{std::move(t)};
    }
    case K::kJson: return Value{JsonValue{in.json()}};
    case K::KIND_NOT_SET: break;
  }
  return Error{ErrorCode::InvalidInput, "The value is not valid.", "PropertyValue without a kind"};
}

}  // namespace

void toProto(const Value& value, api::PropertyValue& out) {
  out.Clear();
  std::visit(ToProto{out}, value);
}

Result<Value> fromProto(const api::PropertyValue& in) {
  auto v = decode(in);
  if (!v) return v;
  if (auto ok = validate(v.value()); !ok) return ok.error();
  return v;
}

}  // namespace astra::doc
