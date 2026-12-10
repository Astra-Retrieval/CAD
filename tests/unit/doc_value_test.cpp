// M1-01: property values, validation, and the JSON and protobuf codecs.
#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "astra/cad/v1/document.pb.h"
#include "doc/value.h"

namespace {

using namespace astra;
using namespace astra::doc;
namespace api = ::astra::cad::v1;

const double kInf = std::numeric_limits<double>::infinity();
const double kNaN = std::numeric_limits<double>::quiet_NaN();

std::vector<Value> samples() {
  return {
      Value{true},
      Value{false},
      Value{std::int64_t{0}},
      Value{std::int64_t{-42}},
      Value{std::int64_t{9007199254740992}},   // 2^53: still a JSON number
      Value{std::int64_t{9007199254740993}},   // 2^53 + 1: a decimal string
      Value{std::numeric_limits<std::int64_t>::max()},
      Value{std::numeric_limits<std::int64_t>::min()},
      Value{0.0},
      Value{-0.0},
      Value{0.1},
      Value{1.0},
      Value{-1.5e300},
      Value{std::numeric_limits<double>::max()},
      Value{std::numeric_limits<double>::denorm_min()},
      Value{std::string{}},
      Value{std::string{"Träger №7 — 梁 🛰 \"quoted\" \\ \n tab\t"}},
      Value{EnumValue{"Blind"}},
      Value{Quantity{25.4, Dimension::Length, "in", "width * 2"}},
      Value{Quantity{0.5235987755982988, Dimension::Angle, "deg", ""}},
      Value{geom::Vec3{1.5, -2.25, 1e-9}},
      Value{Placement{{10, 20, 30}, {0, 0, 0.7071067811865476, 0.7071067811865476}}},
      Value{ObjectRef{0}},
      Value{ObjectRef{18446744073709551615ULL}},
      Value{ObjectRefList{{1, 2, 9007199254740993ULL}}},
      Value{ObjectRefList{}},
      Value{TopoRef{7, "Face:extrude#3;top"}},
      Value{TopoRef{}},
      Value{TopoRefList{{{7, "Edge:α"}, {8, ""}}}},
      Value{Table{{"Größe", "d"}, {{"M3", "3"}, {"M4", "4"}}}},
      Value{Table{}},
      Value{JsonValue{R"({"a":[1,2.5,"x",null,true],"b":{"c":"é"}})"}},
      Value{JsonValue{}},
  };
}

TEST(DocValue, VariantOrderMatchesPropertyType) {
  EXPECT_EQ(typeOf(Value{true}), PropertyType::Bool);
  EXPECT_EQ(typeOf(Value{std::int64_t{1}}), PropertyType::Int);
  EXPECT_EQ(typeOf(Value{1.0}), PropertyType::Float);
  EXPECT_EQ(typeOf(Value{std::string{}}), PropertyType::String);
  EXPECT_EQ(typeOf(Value{EnumValue{"a"}}), PropertyType::Enum);
  EXPECT_EQ(typeOf(Value{Quantity{}}), PropertyType::Quantity);
  EXPECT_EQ(typeOf(Value{geom::Vec3{}}), PropertyType::Vec3);
  EXPECT_EQ(typeOf(Value{Placement{}}), PropertyType::Placement);
  EXPECT_EQ(typeOf(Value{ObjectRef{}}), PropertyType::ObjectRef);
  EXPECT_EQ(typeOf(Value{ObjectRefList{}}), PropertyType::ObjectRefList);
  EXPECT_EQ(typeOf(Value{TopoRef{}}), PropertyType::TopoRef);
  EXPECT_EQ(typeOf(Value{TopoRefList{}}), PropertyType::TopoRefList);
  EXPECT_EQ(typeOf(Value{Table{}}), PropertyType::Table);
  EXPECT_EQ(typeOf(Value{JsonValue{}}), PropertyType::Json);
  EXPECT_EQ(typeName(PropertyType::TopoRefList), "TopoRefList");
}

TEST(DocValue, JsonRoundTripIsExactForEveryType) {
  for (const Value& v : samples()) {
    ASSERT_TRUE(validate(v).ok()) << toJson(v);
    const std::string text = toJson(v);
    const auto back = fromJson(text);
    ASSERT_TRUE(back.ok()) << text << ": " << back.error().detail;
    EXPECT_TRUE(identical(v, back.value())) << text;
    EXPECT_EQ(toJson(back.value()), text);
    EXPECT_EQ(hashValue(v, kHashSeed), hashValue(back.value(), kHashSeed));
  }
}

TEST(DocValue, ProtobufRoundTripIsExactForEveryType) {
  for (const Value& v : samples()) {
    api::PropertyValue message;
    toProto(v, message);
    std::string wire;
    ASSERT_TRUE(message.SerializeToString(&wire));
    api::PropertyValue parsed;
    ASSERT_TRUE(parsed.ParseFromString(wire));
    const auto back = fromProto(parsed);
    ASSERT_TRUE(back.ok()) << toJson(v) << ": " << back.error().detail;
    EXPECT_TRUE(identical(v, back.value())) << toJson(v);
  }
}

TEST(DocValue, LargeIntegersAndIdsAreWrittenAsStrings) {
  EXPECT_EQ(toJson(Value{std::int64_t{9007199254740992}}), R"({"type":"Int","value":9007199254740992})");
  EXPECT_EQ(toJson(Value{std::int64_t{9007199254740993}}), R"({"type":"Int","value":"9007199254740993"})");
  EXPECT_EQ(toJson(Value{std::int64_t{-9007199254740993}}), R"({"type":"Int","value":"-9007199254740993"})");
  EXPECT_EQ(toJson(Value{ObjectRef{5}}), R"({"type":"ObjectRef","value":"5"})");
}

TEST(DocValue, NonFiniteNumbersAreRejectedEverywhere) {
  for (const double bad : {kNaN, kInf, -kInf}) {
    const std::vector<Value> values{
        Value{bad},
        Value{Quantity{bad, Dimension::Length, "mm", ""}},
        Value{geom::Vec3{0, bad, 0}},
        Value{Placement{{bad, 0, 0}, {0, 0, 0, 1}}},
        Value{Placement{{0, 0, 0}, {0, 0, bad, 1}}},
    };
    for (const Value& v : values) {
      const auto ok = validate(v);
      ASSERT_FALSE(ok.ok());
      EXPECT_EQ(ok.error().code, ErrorCode::InvalidInput);
      api::PropertyValue message;
      toProto(v, message);
      EXPECT_FALSE(fromProto(message).ok());
    }
  }
  for (const char* text : {R"({"type":"Float","value":NaN})", R"({"type":"Float","value":Infinity})",
                           R"({"type":"Float","value":1e999})", R"({"type":"Float","value":"NaN"})",
                           R"({"type":"Float","value":null})", R"({"type":"Vec3","value":[0,null,0]})"}) {
    EXPECT_FALSE(fromJson(text).ok()) << text;
  }
}

TEST(DocValue, MalformedJsonIsRejected) {
  const std::vector<std::string> bad{
      "",
      "{",
      R"({"type":"Bool"})",
      R"({"type":"Bool","value":true,"extra":1})",
      R"({"type":"Bool","value":1})",
      R"({"type":"Nope","value":1})",
      R"({"type":"Bool","value":true} trailing)",
      R"({"type":"Bool","type":"Int","value":true})",              // duplicate key
      R"({"type":"Json","value":{"a":1,"a":2}})",                  // duplicate key, nested
      R"({"type":"Int","value":9007199254740993})",                // would lose precision in other readers
      R"({"type":"Int","value":1.0})",
      R"({"type":"Int","value":"007"})",
      R"({"type":"Int","value":"9223372036854775808"})",
      R"({"type":"Int","value":"12x"})",
      R"({"type":"ObjectRef","value":5})",
      R"({"type":"ObjectRef","value":"05"})",
      R"({"type":"ObjectRef","value":"-1"})",
      R"({"type":"ObjectRefList","value":["0"]})",
      R"({"type":"Vec3","value":[1,2]})",
      R"({"type":"Placement","value":{"position":[0,0,0],"rotation":[0,0,0,2]}})",
      R"({"type":"Quantity","value":{"value":1,"dimension":"Time","unit":"s","expression":""}})",
      R"({"type":"Quantity","value":{"value":1,"dimension":"Length","unit":"mm"}})",
      R"({"type":"Table","value":{"columns":["a","b"],"rows":[["1"]]}})",
      R"({"type":"TopoRef","value":{"object":"0","name":"x"}})",
      std::string("{\"type\":\"String\",\"value\":\"\xC3\x28\"}"),  // invalid UTF-8
      std::string("{\"type\":\"String\",\"value\":\"\xED\xA0\x80\"}"),  // surrogate
  };
  for (const std::string& text : bad) {
    const auto r = fromJson(text);
    ASSERT_FALSE(r.ok()) << text;
    EXPECT_EQ(r.error().code, ErrorCode::InvalidInput);
  }
}

TEST(DocValue, DeepNestingIsRejectedWithoutCrashing) {
  std::string deep = R"({"type":"Json","value":)";
  deep += std::string(100000, '[') + std::string(100000, ']') + "}";
  EXPECT_FALSE(fromJson(deep).ok());
  const std::string justOk = R"({"type":"Json","value":)" + std::string(60, '[') + std::string(60, ']') + "}";
  EXPECT_TRUE(fromJson(justOk).ok());
}

TEST(DocValue, CanonicalJsonSortsKeysAndStripsWhitespace) {
  const auto c = canonicalJson(" { \"b\" : 1 ,\n \"a\" : [ 1 , 2 ] } ");
  ASSERT_TRUE(c.ok());
  EXPECT_EQ(c.value(), R"({"a":[1,2],"b":1})");
  EXPECT_FALSE(validate(Value{JsonValue{R"({"b":1,"a":2})"}}).ok());  // not canonical
  EXPECT_TRUE(validate(Value{JsonValue{R"({"a":2,"b":1})"}}).ok());
}

TEST(DocValue, StructuralValidation) {
  EXPECT_FALSE(validate(Value{Placement{{0, 0, 0}, {0, 0, 0, 0}}}).ok());
  EXPECT_FALSE(validate(Value{Placement{{0, 0, 0}, {1, 1, 1, 1}}}).ok());
  EXPECT_FALSE(validate(Value{Table{{"a"}, {{"1", "2"}}}}).ok());
  EXPECT_FALSE(validate(Value{EnumValue{""}}).ok());
  EXPECT_FALSE(validate(Value{std::string("\xFF")}).ok());
  EXPECT_FALSE(validate(Value{std::string(kMaxStringBytes + 1, 'a')}).ok());
  EXPECT_TRUE(validate(Value{std::string(kMaxStringBytes, 'a')}).ok());
  EXPECT_FALSE(validate(Value{ObjectRefList{{1, 0}}}).ok());
  EXPECT_FALSE(validate(Value{TopoRef{0, "orphan"}}).ok());
  api::PropertyValue empty;
  EXPECT_FALSE(fromProto(empty).ok());
  api::PropertyValue badDimension;
  badDimension.mutable_quantity()->set_value(1);
  EXPECT_FALSE(fromProto(badDimension).ok());  // DIMENSION_UNSPECIFIED
}

TEST(DocValue, Utf8Validator) {
  EXPECT_TRUE(isValidUtf8(""));
  EXPECT_TRUE(isValidUtf8("plain"));
  EXPECT_TRUE(isValidUtf8("é 梁 🛰 \xF4\x8F\xBF\xBF"));
  for (const char* bad : {"\x80", "\xC0\x80", "\xC1\xBF", "\xE0\x80\x80", "\xED\xA0\x80", "\xF0\x80\x80\x80",
                          "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xE2\x82", "\xF0\x9F\x9B"}) {
    EXPECT_FALSE(isValidUtf8(bad)) << bad;
  }
}

TEST(DocValue, Names) {
  EXPECT_TRUE(validateName("Träger №7 — 梁").ok());
  EXPECT_FALSE(validateName("").ok());
  EXPECT_FALSE(validateName(std::string(kMaxNameBytes + 1, 'a')).ok());
  EXPECT_FALSE(validateName("a\nb").ok());
  EXPECT_FALSE(validateName(std::string_view("a\0b", 3)).ok());
  EXPECT_FALSE(validateName("\xFF").ok());
}

TEST(DocValue, IdentityIsBitwise) {
  EXPECT_FALSE(identical(Value{0.0}, Value{-0.0}));
  EXPECT_TRUE(identical(Value{0.1}, Value{0.1}));
  EXPECT_FALSE(identical(Value{std::int64_t{1}}, Value{1.0}));
  EXPECT_FALSE(identical(Value{ObjectRef{1}}, Value{ObjectRef{2}}));
  EXPECT_NE(hashValue(Value{0.0}, kHashSeed), hashValue(Value{-0.0}, kHashSeed));
  EXPECT_NE(hashValue(Value{std::string{"ab"}}, kHashSeed), hashValue(Value{EnumValue{"ab"}}, kHashSeed));
}

}  // namespace
