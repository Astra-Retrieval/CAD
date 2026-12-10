// Protocol state machine tests, including the M0 negative tests of
// SECURITY.md section 13 that do not need a socket.
#include <gtest/gtest.h>

#include <string>

#include "astra/cad/v1/envelope.pb.h"
#include "broker/session.h"

namespace {

using namespace astra;
namespace pb = ::astra::cad::v1;

const char* const kHex = "a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf";

std::string tokenBytes() {
  std::string t(32, '\0');
  for (std::size_t i = 0; i < 32; ++i) t[i] = static_cast<char>(0xa0 + i);
  return t;
}

class SessionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(cryptoInit());
    config_.token = std::move(*SessionToken::fromHex(kHex));
    engine_ = engine::makeInProcessEngine();
  }
  static std::span<const std::uint8_t> bytes(const std::string& s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
  }
  static pb::ServerMessage parse(const broker::Reply& r) {
    pb::ServerMessage m;
    EXPECT_TRUE(m.ParseFromString(r.bytes));
    return m;
  }
  static pb::ClientMessage hello(const std::string& token, std::uint32_t major = broker::kProtocolMajor) {
    pb::ClientMessage m;
    m.set_request_id(1);
    m.mutable_hello()->set_protocol_major(major);
    m.mutable_hello()->set_token(token);
    m.mutable_hello()->add_codecs(pb::MESH_CODEC_ZSTD);
    m.mutable_hello()->add_codecs(pb::MESH_CODEC_RAW);
    return m;
  }
  broker::Reply send(broker::Session& s, const pb::ClientMessage& m) { return s.onMessage(bytes(m.SerializeAsString())); }
  void expectRejected(const pb::ClientMessage& first, pb::Error::Code code) {
    broker::Session s(config_, *engine_);
    const auto r = send(s, first);
    EXPECT_TRUE(r.close);
    EXPECT_FALSE(s.authenticated());
    const auto m = parse(r);
    ASSERT_TRUE(m.has_error());
    EXPECT_EQ(m.error().code(), code);
  }

  broker::Config config_;
  std::unique_ptr<engine::EngineHost> engine_;
};

TEST_F(SessionTest, HandshakeThenCube) {
  broker::Session s(config_, *engine_);
  const auto ack = parse(send(s, hello(tokenBytes())));
  ASSERT_TRUE(ack.has_hello_ack());
  EXPECT_EQ(ack.request_id(), 1U);
  EXPECT_EQ(ack.hello_ack().protocol_major(), broker::kProtocolMajor);
  EXPECT_EQ(ack.hello_ack().session_id().size(), 32U);
  EXPECT_EQ(ack.hello_ack().mode(), pb::CORE_MODE_SIDECAR);
  EXPECT_EQ(ack.hello_ack().codec(), pb::MESH_CODEC_RAW);  // loopback never compresses
  EXPECT_FALSE(ack.hello_ack().kernel_version().empty());
  EXPECT_TRUE(s.authenticated());

  pb::ClientMessage rq;
  rq.set_request_id(2);
  rq.mutable_request_scene()->set_scene("builtin:cube");
  rq.mutable_request_scene()->set_lod(1);
  const auto reply = send(s, rq);
  EXPECT_FALSE(reply.close);
  const auto mesh = parse(reply);
  ASSERT_TRUE(mesh.has_mesh_update());
  EXPECT_EQ(mesh.request_id(), 2U);
  ASSERT_EQ(mesh.mesh_update().upserted_size(), 1);
  EXPECT_EQ(mesh.mesh_update().upserted(0).faces_size(), 6);
  EXPECT_EQ(mesh.mesh_update().upserted(0).edges_size(), 12);
  EXPECT_EQ(mesh.mesh_update().upserted(0).vertices_size(), 8);

  pb::ClientMessage ping;
  ping.set_request_id(3);
  ping.mutable_ping()->set_nonce(42);
  EXPECT_EQ(parse(send(s, ping)).pong().nonce(), 42U);
}

TEST_F(SessionTest, ServerModeNegotiatesZstd) {
  config_.mode = broker::Mode::Server;
  broker::Session s(config_, *engine_);
  const auto ack = parse(send(s, hello(tokenBytes())));
  ASSERT_TRUE(ack.has_hello_ack());
  EXPECT_EQ(ack.hello_ack().codec(), pb::MESH_CODEC_ZSTD);
  EXPECT_EQ(ack.hello_ack().mode(), pb::CORE_MODE_SERVER);
  pb::ClientMessage rq;
  rq.mutable_request_scene()->set_scene("builtin:cube");
  const auto mesh = parse(send(s, rq));
  ASSERT_TRUE(mesh.has_mesh_update());
  EXPECT_EQ(mesh.mesh_update().upserted(0).codec(), pb::BUFFER_CODEC_ZSTD);
}

TEST_F(SessionTest, RejectsMissingToken) { expectRejected(hello(""), pb::Error::CODE_UNAUTHENTICATED); }

TEST_F(SessionTest, RejectsWrongToken) {
  std::string wrong = tokenBytes();
  wrong[31] = static_cast<char>(wrong[31] ^ 1);
  expectRejected(hello(wrong), pb::Error::CODE_UNAUTHENTICATED);
  expectRejected(hello(tokenBytes().substr(0, 31)), pb::Error::CODE_UNAUTHENTICATED);
  expectRejected(hello(tokenBytes() + "x"), pb::Error::CODE_UNAUTHENTICATED);
  expectRejected(hello(kHex), pb::Error::CODE_UNAUTHENTICATED);  // hex text instead of bytes
}

TEST_F(SessionTest, RejectsAnyMessageBeforeHello) {
  pb::ClientMessage rq;
  rq.mutable_request_scene()->set_scene("builtin:cube");
  expectRejected(rq, pb::Error::CODE_UNAUTHENTICATED);
  pb::ClientMessage ping;
  ping.mutable_ping()->set_nonce(1);
  expectRejected(ping, pb::Error::CODE_UNAUTHENTICATED);
  expectRejected(pb::ClientMessage(), pb::Error::CODE_INVALID_MESSAGE);  // empty frame
}

TEST_F(SessionTest, RejectsUnsupportedProtocolVersion) {
  expectRejected(hello(tokenBytes(), broker::kProtocolMajor + 1), pb::Error::CODE_UNSUPPORTED_VERSION);
  expectRejected(hello(tokenBytes(), 0), pb::Error::CODE_UNSUPPORTED_VERSION);
}

TEST_F(SessionTest, RejectsGarbageAndOversizedFrames) {
  {
    broker::Session s(config_, *engine_);
    const std::string garbage = "\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff";
    const auto r = s.onMessage(bytes(garbage));
    EXPECT_TRUE(r.close);
    EXPECT_EQ(parse(r).error().code(), pb::Error::CODE_INVALID_MESSAGE);
  }
  {
    config_.maxMessageBytes = 64;
    broker::Session s(config_, *engine_);
    auto big = hello(tokenBytes());
    big.mutable_hello()->mutable_token()->append(100, 'x');
    const auto r = send(s, big);
    EXPECT_TRUE(r.close);
    EXPECT_FALSE(s.authenticated());
  }
}

TEST_F(SessionTest, SecondHelloClosesTheSession) {
  broker::Session s(config_, *engine_);
  ASSERT_TRUE(parse(send(s, hello(tokenBytes()))).has_hello_ack());
  const auto r = send(s, hello(tokenBytes()));
  EXPECT_TRUE(r.close);
  EXPECT_EQ(parse(r).error().code(), pb::Error::CODE_INVALID_MESSAGE);
}

TEST_F(SessionTest, InvalidSceneRequestsAreRefusedButKeepTheSession) {
  broker::Session s(config_, *engine_);
  ASSERT_TRUE(parse(send(s, hello(tokenBytes()))).has_hello_ack());
  pb::ClientMessage rq;
  rq.mutable_request_scene()->set_scene("nope");
  auto r = send(s, rq);
  EXPECT_FALSE(r.close);
  EXPECT_EQ(parse(r).error().code(), pb::Error::CODE_NOT_FOUND);
  rq.mutable_request_scene()->set_scene("builtin:cube");
  rq.mutable_request_scene()->set_lod(99);
  r = send(s, rq);
  EXPECT_FALSE(r.close);
  EXPECT_EQ(parse(r).error().code(), pb::Error::CODE_INVALID_MESSAGE);
  rq.mutable_request_scene()->set_scene(std::string(1000, 'a'));
  rq.mutable_request_scene()->set_lod(0);
  EXPECT_EQ(parse(send(s, rq)).error().code(), pb::Error::CODE_INVALID_MESSAGE);
}

TEST_F(SessionTest, ErrorsNeverEchoTheToken) {
  broker::Session s(config_, *engine_);
  std::string wrong = tokenBytes();
  wrong[0] = 'z';
  const auto r = send(s, hello(wrong));
  EXPECT_EQ(r.bytes.find(tokenBytes()), std::string::npos);
  EXPECT_EQ(r.bytes.find(wrong), std::string::npos);
}

}  // namespace
