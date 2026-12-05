#include "harness.h"
#include "core/Hashing.h"
#include "core/PathSafety.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace mo;
namespace fs = std::filesystem;

static void t_sha256_vectors() {
    BEGIN_TEST("sha256 known vectors");
    // NIST test vectors.
    CHECK_W(wideFromUtf8(sha256Hex(reinterpret_cast<const uint8_t*>(""), 0)),
            L"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const char* abc = "abc";
    CHECK_W(wideFromUtf8(sha256Hex(reinterpret_cast<const uint8_t*>(abc), 3)),
            L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // 56-byte input: padding spills into a second block (NIST vector).
    const char* two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK_W(wideFromUtf8(sha256Hex(reinterpret_cast<const uint8_t*>(two), 56)),
            L"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // 1,000,000 x 'a' (verified against Get-FileHash and certutil).
    std::vector<uint8_t> big(1000000, 'a');
    CHECK_W(wideFromUtf8(sha256Hex(big)),
            L"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void t_quick_hash() {
    BEGIN_TEST("quick hash");
    const fs::path tmp = fs::temp_directory_path() / (L"mo_hash_" + nowReportStamp());
    fs::create_directories(tmp);

    // Small file: quick hash == full SHA-256.
    {
        std::ofstream out(tmp / "small.bin", std::ios::binary);
        out << "hello world";
    }
    const std::string qh = quickHash((tmp / "small.bin").wstring());
    const std::string full = sha256Hex(reinterpret_cast<const uint8_t*>("hello world"), 11);
    CHECK_W(wideFromUtf8(qh), wideFromUtf8(full));

    // Large file: head+tail hashing differs from full SHA but is deterministic
    // and size-dependent.
    {
        std::ofstream out(tmp / "big.bin", std::ios::binary);
        std::vector<char> block(65536, 'x');
        for (int i = 0; i < 32; ++i) out.write(block.data(), block.size()); // 2 MB
    }
    const std::string qh1 = quickHash((tmp / "big.bin").wstring(), 1000, 1000);
    const std::string qh2 = quickHash((tmp / "big.bin").wstring(), 1000, 1000);
    CHECK(!qh1.empty() && qh1 == qh2);
    CHECK(qh1.size() == 64);

    // Missing file -> empty.
    CHECK(quickHash((tmp / "does-not-exist.bin").wstring()).empty());

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_hash() {
    t_sha256_vectors();
    t_quick_hash();
}
