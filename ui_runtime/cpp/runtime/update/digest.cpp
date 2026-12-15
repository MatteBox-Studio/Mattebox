#include "signature.h"
#include <array>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif

std::string UpdateSignature::sha256Data(std::string_view data) {
    std::array<unsigned char, 32> digest{};
#ifdef _WIN32
    if (data.size() > (std::numeric_limits<ULONG>::max)()) return {};
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    const bool valid = BCryptHash(algorithm, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char *>(data.data())), ULONG(data.size()), digest.data(), ULONG(digest.size())) >= 0;
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!valid) return {};
#else
    unsigned length = 0;
    if (EVP_Digest(data.data(), data.size(), digest.data(), &length, EVP_sha256(), nullptr) != 1 || length != digest.size()) return {};
#endif
    std::string result; result.reserve(64);
    for (const auto value : digest) { result += "0123456789abcdef"[value >> 4]; result += "0123456789abcdef"[value & 15]; }
    return result;
}
