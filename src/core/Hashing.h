// src/core/Hashing.h - SHA-256 and the quick duplicate hash
#pragma once

#include "core/common.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mo {

// Hex (lowercase) SHA-256 of a byte buffer.
std::string sha256Hex(const uint8_t* data, size_t len);
std::string sha256Hex(const std::vector<uint8_t>& data);

// SHA-256 over the first and last 1 MB of a file (identical strategy to the
// Python quick_hash: fast for multi-TB libraries, strong when combined with
// the file size). Returns "" on I/O failure.
std::string quickHash(const std::wstring& path,
                      size_t headBytes = 1000000, size_t tailBytes = 1000000);

} // namespace mo
