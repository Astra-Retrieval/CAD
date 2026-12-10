// HTTP helpers that do not depend on the network stack: security headers,
// static-file path resolution, and Origin checks. Unit-tested directly.
#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "broker/config.h"

namespace astra::broker {

// The exact header set of SECURITY.md section 8. `tls` adds HSTS.
std::vector<std::pair<std::string, std::string>> securityHeaders(bool tls, bool immutableAsset);

// Maps a request target to a file inside `root`. Returns nullopt for anything
// that is not a plain, safe, relative path to an existing regular file.
std::optional<std::filesystem::path> resolveStatic(const std::filesystem::path& root, std::string_view target);

std::string_view mimeType(const std::filesystem::path& file);

// True when `origin` may open the API WebSocket. In server mode the page's own
// origin (scheme + Host) is always allowed; everything else must be listed.
bool originAllowed(const Config& config, std::string_view origin, std::string_view host, bool tls);

}  // namespace astra::broker
