#include "fingerprint.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>

namespace px {
Text sha256(std::string_view bytes,Text& error) {
    if (!error.empty()) return {};
    struct Hash {
        BCRYPT_HASH_HANDLE handle = nullptr;
        ~Hash() { if (handle) BCryptDestroyHash(handle); }
    } h;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&h.handle,nullptr,0,nullptr,0,0)<0)
        { error="cannot initialize SHA-256"; return {}; }
    while (!bytes.empty()) {
        auto count=static_cast<ULONG>((std::min)(bytes.size(),size_t{0x40000000}));
        auto data=reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data()));
        if (BCryptHashData(h.handle,data,count,0)<0) { error="SHA-256 update failed"; return {}; }
        bytes.remove_prefix(count);
    }
    unsigned char digest[32];
    if (BCryptFinishHash(h.handle,digest,sizeof digest,0)<0) { error="SHA-256 finish failed"; return {}; }
    static constexpr char hex[]="0123456789abcdef";
    Text result;
    for (auto b:digest) { result+=hex[b>>4]; result+=hex[b&15]; }
    return result;
}
}
