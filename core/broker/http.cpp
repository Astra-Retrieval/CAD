#include "broker/http.h"

#include <algorithm>
#include <system_error>

namespace astra::broker {

std::vector<std::pair<std::string, std::string>> securityHeaders(bool tls, bool immutableAsset) {
  std::vector<std::pair<std::string, std::string>> h = {
      {"Content-Security-Policy",
       "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; "
       "img-src 'self' blob: data:; font-src 'self'; connect-src 'self'; worker-src 'self'; "
       "frame-ancestors 'none'; base-uri 'none'; form-action 'self'; "
       "require-trusted-types-for 'script'"},
      {"X-Content-Type-Options", "nosniff"},
      {"Referrer-Policy", "no-referrer"},
      {"Cross-Origin-Opener-Policy", "same-origin"},
      {"Cross-Origin-Embedder-Policy", "require-corp"},
      {"Cross-Origin-Resource-Policy", "same-origin"},
      {"Permissions-Policy", "camera=(), microphone=(), geolocation=(), usb=(), serial=(), payment=()"},
      {"Cache-Control", immutableAsset ? "public, max-age=31536000, immutable" : "no-store"},
  };
  if (tls) h.emplace_back("Strict-Transport-Security", "max-age=63072000; includeSubDomains");
  return h;
}

std::optional<std::filesystem::path> resolveStatic(const std::filesystem::path& root, std::string_view target) {
  if (root.empty() || target.empty() || target.front() != '/') return std::nullopt;
  if (const auto q = target.find('?'); q != std::string_view::npos) target = target.substr(0, q);
  if (target.size() > 512) return std::nullopt;
  // Our bundle uses only [A-Za-z0-9._-/] in file names. Rejecting everything
  // else removes percent-encoding, backslashes, and NULs from consideration.
  for (const char c : target) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '_' || c == '-' || c == '/';
    if (!ok) return std::nullopt;
  }
  if (target.find("..") != std::string_view::npos || target.find("//") != std::string_view::npos) {
    return std::nullopt;
  }
  std::string rel(target.substr(1));
  if (rel.empty()) rel = "index.html";
  std::error_code ec;
  const auto canonicalRoot = std::filesystem::canonical(root, ec);
  if (ec) return std::nullopt;
  const auto file = std::filesystem::canonical(canonicalRoot / rel, ec);
  if (ec || !std::filesystem::is_regular_file(file, ec) || ec) return std::nullopt;
  // After resolving symlinks the file must still be inside the root.
  const auto mismatch = std::mismatch(canonicalRoot.begin(), canonicalRoot.end(), file.begin(), file.end());
  if (mismatch.first != canonicalRoot.end()) return std::nullopt;
  return file;
}

std::string_view mimeType(const std::filesystem::path& file) {
  const std::string ext = file.extension().string();
  if (ext == ".html") return "text/html; charset=utf-8";
  if (ext == ".js") return "text/javascript; charset=utf-8";
  if (ext == ".css") return "text/css; charset=utf-8";
  if (ext == ".wasm") return "application/wasm";
  if (ext == ".json") return "application/json";
  if (ext == ".svg") return "image/svg+xml";
  if (ext == ".png") return "image/png";
  if (ext == ".woff2") return "font/woff2";
  if (ext == ".txt") return "text/plain; charset=utf-8";
  return "application/octet-stream";
}

bool originAllowed(const Config& config, std::string_view origin, std::string_view host, bool tls) {
  if (origin.empty()) return false;
  if (std::find(config.allowedOrigins.begin(), config.allowedOrigins.end(), origin) !=
      config.allowedOrigins.end()) {
    return true;
  }
  if (config.mode == Mode::Server && !host.empty()) {
    const std::string own = std::string(tls ? "https://" : "http://") + std::string(host);
    return origin == own;
  }
  return false;
}

}  // namespace astra::broker
