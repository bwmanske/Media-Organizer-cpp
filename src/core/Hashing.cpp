#include "core/Hashing.h"
#include "core/PathSafety.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace mo {

// ---------------------------------------------------------------------------
// Minimal SHA-256 (FIPS 180-4)
// ---------------------------------------------------------------------------
namespace {

constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

class Sha256 {
public:
    Sha256() { reset(); }

    void reset() {
        h_ = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
               0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        totalBytes_ = 0;
        bufLen_ = 0;
    }

    void update(const uint8_t* data, size_t len) {
        totalBytes_ += len;
        while (len) {
            const size_t take = std::min(len, size_t(64) - bufLen_);
            std::memcpy(buf_.data() + bufLen_, data, take);
            bufLen_ += take;
            data += take;
            len -= take;
            if (bufLen_ == 64) { transform(buf_.data()); bufLen_ = 0; }
        }
    }

    std::array<uint8_t, 32> finish() {
        const uint64_t bitLen = totalBytes_ * 8;
        const uint8_t pad = 0x80;
        update(&pad, 1);
        const uint8_t zero = 0x00;
        while (bufLen_ != 56) update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) lenBytes[i] = static_cast<uint8_t>(bitLen >> (56 - 8 * i));
        // bufLen_==56: write length directly, then transform.
        std::memcpy(buf_.data() + 56, lenBytes, 8);
        transform(buf_.data());
        bufLen_ = 0;
        std::array<uint8_t, 32> out{};
        for (int i = 0; i < 8; ++i)
            for (int b = 0; b < 4; ++b)
                out[i * 4 + b] = static_cast<uint8_t>(h_[i] >> (24 - 8 * b));
        return out;
    }

private:
    void transform(const uint8_t* block) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
                   (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }

    std::array<uint32_t, 8> h_{};
    std::array<uint8_t, 64> buf_{};
    size_t bufLen_ = 0;
    uint64_t totalBytes_ = 0;
};

} // namespace

std::string sha256Hex(const uint8_t* data, size_t len) {
    Sha256 ctx;
    ctx.update(data, len);
    const auto digest = ctx.finish();
    std::string out;
    out.reserve(64);
    for (uint8_t b : digest) {
        char hex[3];
        std::snprintf(hex, sizeof(hex), "%02x", b);
        out += hex;
    }
    return out;
}

std::string sha256Hex(const std::vector<uint8_t>& data) {
    return sha256Hex(data.data(), data.size());
}

std::string quickHash(const std::wstring& path, size_t headBytes, size_t tailBytes) {
    // Same \\?\ rule as the PathSafety helpers: a video file deeper than 260
    // characters in the library exists and probes fine, but MSVC's stream open
    // refuses the unprefixed path, and the row would end up with no hash.
    std::ifstream in(std::filesystem::path(apiPath(path)), std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    in.seekg(0, std::ios::beg);
    if (size < 0) return {};

    Sha256 ctx;
    std::vector<uint8_t> chunk(65536);

    size_t remaining = std::min<size_t>(headBytes, static_cast<size_t>(size));
    while (remaining) {
        const size_t want = std::min(chunk.size(), remaining);
        in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(want));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        ctx.update(chunk.data(), static_cast<size_t>(got));
        remaining -= static_cast<size_t>(got);
    }

    if (static_cast<size_t>(size) > headBytes + tailBytes) {
        in.clear();
        in.seekg(size - static_cast<std::streamoff>(tailBytes), std::ios::beg);
        remaining = tailBytes;
        while (remaining) {
            const size_t want = std::min(chunk.size(), remaining);
            in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(want));
            const std::streamsize got = in.gcount();
            if (got <= 0) break;
            ctx.update(chunk.data(), static_cast<size_t>(got));
            remaining -= static_cast<size_t>(got);
        }
    }

    const auto digest = ctx.finish();
    std::string out;
    out.reserve(64);
    for (uint8_t b : digest) {
        char hex[3];
        std::snprintf(hex, sizeof(hex), "%02x", b);
        out += hex;
    }
    return out;
}

} // namespace mo
