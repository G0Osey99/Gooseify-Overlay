#include "util/secret.h"

#include <windows.h>

#include <wincrypt.h>  // brings in dpapi.h

#pragma comment(lib, "crypt32.lib")

namespace goose::secret {

std::optional<std::string> Protect(const std::string& plain) {
    DATA_BLOB in{(DWORD)plain.size(), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))}, out{};
    if (!CryptProtectData(&in, L"Gooseify", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::nullopt;
    constexpr DWORD kFormat = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    DWORD size = 0;
    std::string text;
    bool ok = CryptBinaryToStringA(out.pbData, out.cbData, kFormat, nullptr, &size) != FALSE;  // size: with the final 0
    if (ok) {
        text.resize(size);
        ok = CryptBinaryToStringA(out.pbData, out.cbData, kFormat, text.data(), &size) != FALSE;  // size: without it
        text.resize(size);
    }
    LocalFree(out.pbData);
    if (!ok) return std::nullopt;
    return text;
}

std::optional<std::string> Unprotect(const std::string& base64) {
    DWORD size = 0;
    if (!CryptStringToBinaryA(base64.data(), (DWORD)base64.size(), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) return std::nullopt;
    std::string raw(size, '\0');
    if (!CryptStringToBinaryA(base64.data(), (DWORD)base64.size(), CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(raw.data()), &size, nullptr, nullptr))
        return std::nullopt;
    DATA_BLOB in{size, reinterpret_cast<BYTE*>(raw.data())}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::nullopt;
    std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

}  // namespace goose::secret
