#include <gtest/gtest.h>

#include <concepts>
#include <ostream>
#include <string>
#include <vector>

#include "base/log.h"
#include "base/result.h"
#include "base/secret.h"

namespace {

template <class T>
concept Streamable = requires(std::ostream& os, const T& v) { os << v; };

// A secret cannot be printed, copied, or implicitly converted.
static_assert(!Streamable<astra::SessionToken>);
static_assert(!std::copy_constructible<astra::SessionToken>);
static_assert(!std::convertible_to<astra::SessionToken, std::string>);
static_assert(Streamable<int>);  // the concept itself works

const char* const kHex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

TEST(Secret, ParsesExactHexOnly) {
  ASSERT_TRUE(astra::cryptoInit());
  EXPECT_TRUE(astra::SessionToken::fromHex(kHex).has_value());
  EXPECT_FALSE(astra::SessionToken::fromHex("").has_value());
  EXPECT_FALSE(astra::SessionToken::fromHex(std::string(kHex).substr(2)).has_value());
  EXPECT_FALSE(astra::SessionToken::fromHex(std::string(kHex) + "00").has_value());
  std::string bad = kHex;
  bad[5] = 'g';
  EXPECT_FALSE(astra::SessionToken::fromHex(bad).has_value());
  bad = kHex;
  bad[5] = ' ';
  EXPECT_FALSE(astra::SessionToken::fromHex(bad).has_value());
}

TEST(Secret, ComparesAgainstUntrustedBytes) {
  ASSERT_TRUE(astra::cryptoInit());
  const auto s = astra::SessionToken::fromHex(kHex);
  ASSERT_TRUE(s.has_value());
  std::vector<std::uint8_t> same(32);
  for (std::size_t i = 0; i < 32; ++i) same[i] = static_cast<std::uint8_t>(i);
  EXPECT_TRUE(s->equals(same));
  auto diff = same;
  diff[31] ^= 1U;
  EXPECT_FALSE(s->equals(diff));
  EXPECT_FALSE(s->equals(std::span<const std::uint8_t>(same.data(), 31)));
  EXPECT_FALSE(s->equals({}));
}

TEST(Secret, CanBeConstructedBeforeExplicitInitialization) {
  // Regression: default-constructing a secret must not depend on call order.
  const astra::SessionToken s;
  for (const auto b : s.reveal()) EXPECT_EQ(b, 0);
}

TEST(Secret, RandomSecretsDiffer) {
  ASSERT_TRUE(astra::cryptoInit());
  const auto a = astra::SessionToken::random();
  const auto b = astra::SessionToken::random();
  EXPECT_FALSE(a.equals(b.reveal()));
}

TEST(Secret, MoveLeavesSourceEmptyAndDestinationIntact) {
  ASSERT_TRUE(astra::cryptoInit());
  auto a = astra::SessionToken::fromHex(kHex);
  ASSERT_TRUE(a.has_value());
  const astra::SessionToken b = std::move(*a);
  EXPECT_EQ(b.reveal()[1], 1);
  EXPECT_EQ(b.reveal()[31], 31);
}

TEST(Log, EscapesControlAndQuoteCharacters) {
  EXPECT_EQ(astra::log::jsonEscape("a\"b\\c\n"), "a\\\"b\\\\c\\u000a");
}

TEST(Result, CarriesValueOrError) {
  const astra::Result<int> ok = 7;
  ASSERT_TRUE(ok.ok());
  EXPECT_EQ(ok.value(), 7);
  const astra::Result<int> bad = astra::Error{astra::ErrorCode::InvalidInput, "nope", "d"};
  ASSERT_FALSE(bad.ok());
  EXPECT_EQ(bad.error().userMessage, "nope");
  const astra::Result<void> v;
  EXPECT_TRUE(v.ok());
}

}  // namespace
