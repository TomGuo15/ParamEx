#include "utf.h"

namespace px {

char32_t nextUtf8(std::string_view text, size_t& offset) {
    if (offset >= text.size()) return invalidCode;
    auto first = static_cast<unsigned char>(text[offset++]);
    if (first < 128) return first;
    unsigned count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
    if (first < 0xc2 || first > 0xf4 || count > text.size()-offset) return invalidCode;
    char32_t code = first & (0x7f >> (count+1));
    for (unsigned i=0; i<count; ++i) {
        auto byte = static_cast<unsigned char>(text[offset++]);
        if ((byte & 0xc0) != 0x80) return invalidCode;
        code = (code << 6) | (byte & 63);
    }
    if ((count == 2 && code < 0x800) || (count == 3 && code < 0x10000) ||
        code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return invalidCode;
    return code;
}

bool validUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();)
        if (nextUtf8(text, i) == invalidCode) return false;
    return true;
}

bool appendUtf8(Text& out, char32_t code) {
    if (code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    if (code < 128) { out += static_cast<char>(code); return true; }
    unsigned count = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
    out += static_cast<char>((0xff << (7-count)) | (code >> (6*count)));
    while (count) { --count; out += static_cast<char>(0x80 | ((code >> (6*count)) & 63)); }
    return true;
}

std::u16string utf16(std::string_view text, Text& error) {
    error.clear();
    std::u16string out;
    for (size_t i=0; i<text.size();) {
        auto code = nextUtf8(text,i);
        if (code == invalidCode) { error = invalidUnicode; return {}; }
        if (code < 0x10000) out += static_cast<char16_t>(code);
        else {
            code -= 0x10000;
            out += static_cast<char16_t>(0xd800 + (code >> 10));
            out += static_cast<char16_t>(0xdc00 + (code & 1023));
        }
    }
    return out;
}
Text utf8(std::u16string_view text, Text& error) {
    error.clear();
    Text out;
    for (size_t i=0;i<text.size();++i) {
        char32_t code = text[i];
        if (code >= 0xd800 && code <= 0xdbff) {
            if (++i == text.size() || text[i] < 0xdc00 || text[i] > 0xdfff) { error = invalidUnicode; return {}; }
            code = 0x10000 + ((code-0xd800)<<10) + (text[i]-0xdc00);
        }
        if (!appendUtf8(out,code)) { error = invalidUnicode; return {}; }
    }
    return out;
}
}
