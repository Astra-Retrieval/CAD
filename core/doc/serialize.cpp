#include "doc/serialize.h"

#include "doc/json_util.h"

namespace astra::doc {

namespace {

using detail::invalid;
using detail::Json;

Error bad(std::string detail) { return invalid("The document data is not valid.", std::move(detail)); }

bool hasExactly(const Json& j, std::initializer_list<std::string_view> keys) {
  if (!j.is_object() || j.size() != keys.size()) return false;
  for (const std::string_view k : keys) {
    if (!j.contains(k)) return false;
  }
  return true;
}

}  // namespace

std::string modelToJson(const Model& model) {
  Json objects = Json::array();
  for (const ObjectId id : model.order) {
    const ObjectData& o = *model.objects.at(id);
    Json props = Json::object();
    for (const auto& [name, value] : o.props) props[name] = detail::valueToJson(value);
    objects.push_back(Json{{"id", detail::idToString(o.id)},
                           {"type", o.type},
                           {"name", o.name},
                           {"suppressed", o.suppressed},
                           {"props", std::move(props)}});
  }
  return Json{{"schema_version", kModelSchemaVersion},
              {"next_id", detail::idToString(model.nextId)},
              {"objects", std::move(objects)}}
      .dump();
}

Result<Model> modelFromJson(std::string_view text, const TypeRegistry& registry) {
  auto parsed = detail::parseStrict(text);
  if (!parsed) return parsed.error();
  const Json& j = parsed.value();
  if (!hasExactly(j, {"schema_version", "next_id", "objects"}) || !j["objects"].is_array() ||
      !j["schema_version"].is_number_integer()) {
    return bad("document.json layout");
  }
  if (j["schema_version"].get<std::int64_t>() != kModelSchemaVersion) return bad("document.json schema version");
  Model model;
  const auto nextId = detail::idFromJson(j["next_id"]);
  if (!nextId) return nextId.error();
  model.nextId = nextId.value();
  if (j["objects"].size() > kMaxListItems * 16U) return bad("too many objects");
  for (const Json& o : j["objects"]) {
    if (!hasExactly(o, {"id", "type", "name", "suppressed", "props"}) || !o["type"].is_string() ||
        !o["name"].is_string() || !o["suppressed"].is_boolean() || !o["props"].is_object()) {
      return bad("object layout");
    }
    const auto id = detail::idFromJson(o["id"]);
    if (!id) return id.error();
    auto object = std::make_shared<ObjectData>();
    object->id = id.value();
    object->type = o["type"].get<std::string>();
    object->name = o["name"].get<std::string>();
    object->suppressed = o["suppressed"].get<bool>();
    if (auto ok = validateName(object->name); !ok) return ok.error();
    const TypeDescriptor* type = registry.find(object->type);
    if (type == nullptr) {
      return Error{ErrorCode::Unsupported,
                   "The file uses an object type that this version does not know: \"" +
                       object->type.substr(0, kMaxNameBytes) + "\".",
                   "unregistered type"};
    }
    for (const PropertyDescriptor& p : type->properties) object->props.emplace(p.name, p.defaultValue);
    for (auto it = o["props"].begin(); it != o["props"].end(); ++it) {
      auto value = detail::valueFromJson(it.value());
      if (!value) return value.error();
      if (auto ok = type->accepts(it.key(), value.value()); !ok) return ok.error();
      object->props.insert_or_assign(it.key(), std::move(value).value());
    }
    if (object->id == 0 || !model.objects.emplace(object->id, object).second) return bad("duplicate or null object id");
    model.order.push_back(object->id);
  }
  return model;
}

}  // namespace astra::doc
