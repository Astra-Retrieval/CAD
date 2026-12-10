// File helpers for security-sensitive files: private permissions, exclusive
// creation, durable writes, and atomic replacement (ARCHITECTURE.md 15.4).
#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include "base/result.h"

namespace astra::fs {

// Reads a regular file of at most `maxBytes`.
Result<std::vector<std::uint8_t>> readFile(const std::filesystem::path& path, std::size_t maxBytes);

// Creates a new file readable and writable by its owner only, writes the
// data, and flushes it to stable storage. Fails if the path already exists.
Result<void> writeNewPrivateFile(const std::filesystem::path& path, std::span<const std::uint8_t> data);

// Replaces `path` atomically: the data is written to a temporary file in the
// same directory, flushed, and renamed over the target, so a crash leaves
// either the old file or the new one, never a mixture. With `keepBackup`, the
// previous version stays available as "<path>.bak" until the next save.
Result<void> replaceFileAtomic(const std::filesystem::path& path, std::span<const std::uint8_t> data, bool keepBackup);

// True when nobody but the owner can read or write the file. On Windows,
// where POSIX modes do not apply, this is always true (the file inherits the
// ACL of the user's profile directory); see RISKS.md.
bool isPrivateFile(const std::filesystem::path& path);

std::filesystem::path backupPathOf(const std::filesystem::path& path);

}  // namespace astra::fs
