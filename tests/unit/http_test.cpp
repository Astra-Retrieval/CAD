#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>

#include "broker/http.h"

namespace {

using namespace astra::broker;
namespace fs = std::filesystem;

// NT: the exact header set of SECURITY.md section 8.
TEST(SecurityHeaders, ExactSet) {
  std::map<std::string, std::string> h;
  for (const auto& [k, v] : securityHeaders(true, false)) EXPECT_TRUE(h.emplace(k, v).second) << k;
  EXPECT_EQ(h.size(), 9U);
  EXPECT_EQ(h["Content-Security-Policy"],
            "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; "
            "img-src 'self' blob: data:; font-src 'self'; connect-src 'self'; worker-src 'self'; "
            "frame-ancestors 'none'; base-uri 'none'; form-action 'self'; "
            "require-trusted-types-for 'script'");
  EXPECT_EQ(h["Strict-Transport-Security"], "max-age=63072000; includeSubDomains");
  EXPECT_EQ(h["X-Content-Type-Options"], "nosniff");
  EXPECT_EQ(h["Referrer-Policy"], "no-referrer");
  EXPECT_EQ(h["Cross-Origin-Opener-Policy"], "same-origin");
  EXPECT_EQ(h["Cross-Origin-Embedder-Policy"], "require-corp");
  EXPECT_EQ(h["Cross-Origin-Resource-Policy"], "same-origin");
  EXPECT_EQ(h["Permissions-Policy"], "camera=(), microphone=(), geolocation=(), usb=(), serial=(), payment=()");
  EXPECT_EQ(h["Cache-Control"], "no-store");
  EXPECT_EQ(h["Content-Security-Policy"].find("unsafe-inline"), std::string::npos);
  EXPECT_EQ(h["Content-Security-Policy"].find("'unsafe-eval'"), std::string::npos);
}

TEST(SecurityHeaders, HstsOnlyOverTlsAndImmutableAssets) {
  bool hsts = false;
  for (const auto& [k, v] : securityHeaders(false, true)) {
    hsts = hsts || k == "Strict-Transport-Security";
    if (k == "Cache-Control") { EXPECT_EQ(v, "public, max-age=31536000, immutable"); }
  }
  EXPECT_FALSE(hsts);
}

class StaticFiles : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() / ("astra_http_test_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) +
                                         "_" + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "www" / "assets");
    std::ofstream(root_ / "www" / "index.html") << "<!doctype html>";
    std::ofstream(root_ / "www" / "assets" / "app-1a2b.js") << "1";
    std::ofstream(root_ / "secret.txt") << "secret";
    fs::create_symlink(root_ / "secret.txt", root_ / "www" / "link.txt");
  }
  void TearDown() override { fs::remove_all(root_); }
  fs::path root_;
};

TEST_F(StaticFiles, ServesOnlyFilesInsideTheRoot) {
  const fs::path www = root_ / "www";
  ASSERT_TRUE(resolveStatic(www, "/").has_value());
  EXPECT_EQ(resolveStatic(www, "/")->filename(), "index.html");
  EXPECT_TRUE(resolveStatic(www, "/index.html?x=1").has_value());
  EXPECT_TRUE(resolveStatic(www, "/assets/app-1a2b.js").has_value());
  for (const char* bad : {"", "index.html", "/../secret.txt", "/assets/../../secret.txt", "/%2e%2e/secret.txt",
                          "/..%2fsecret.txt", "/assets", "/missing.js", "//etc/passwd", "/assets\\..\\x",
                          "/link.txt", "/index.html%00.js", "/a b"}) {
    EXPECT_FALSE(resolveStatic(www, bad).has_value()) << bad;
  }
  EXPECT_FALSE(resolveStatic({}, "/index.html").has_value());
  EXPECT_FALSE(resolveStatic(www, "/" + std::string(600, 'a')).has_value());
}

TEST(Mime, KnownTypes) {
  EXPECT_EQ(mimeType("a.js"), "text/javascript; charset=utf-8");
  EXPECT_EQ(mimeType("a.wasm"), "application/wasm");
  EXPECT_EQ(mimeType("a.unknown"), "application/octet-stream");
}

TEST(Origin, SidecarAllowsOnlyListedOrigins) {
  Config c;
  c.mode = Mode::Sidecar;
  c.allowedOrigins = {"tauri://localhost"};
  EXPECT_TRUE(originAllowed(c, "tauri://localhost", "127.0.0.1:5000", false));
  EXPECT_FALSE(originAllowed(c, "", "127.0.0.1:5000", false));
  EXPECT_FALSE(originAllowed(c, "http://127.0.0.1:5000", "127.0.0.1:5000", false));  // own origin is not enough
  EXPECT_FALSE(originAllowed(c, "http://evil.example", "127.0.0.1:5000", false));
  EXPECT_FALSE(originAllowed(c, "tauri://localhost.evil.example", "127.0.0.1:5000", false));
  EXPECT_FALSE(originAllowed(c, "null", "127.0.0.1:5000", false));
}

TEST(Origin, ServerAllowsSameOriginOnly) {
  Config c;
  c.mode = Mode::Server;
  EXPECT_TRUE(originAllowed(c, "https://cad.example:8443", "cad.example:8443", true));
  EXPECT_FALSE(originAllowed(c, "http://cad.example:8443", "cad.example:8443", true));   // scheme downgrade
  EXPECT_FALSE(originAllowed(c, "https://cad.example", "cad.example:8443", true));       // different port
  EXPECT_FALSE(originAllowed(c, "https://evil.example", "cad.example:8443", true));
  EXPECT_FALSE(originAllowed(c, "", "cad.example:8443", true));
  EXPECT_FALSE(originAllowed(c, "https://", "", true));
}

}  // namespace
