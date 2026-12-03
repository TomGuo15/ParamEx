#pragma once
#include "core/types.h"
#include <string_view>

namespace px {
inline constexpr char32_t invalidCode = 0x110000;
inline constexpr char invalidUnicode[] = "invalid Unicode sequence";
char32_t nextUtf8(std::string_view text, size_t& offset);
bool validUtf8(std::string_view text);
bool appendUtf8(Text& out, char32_t code);
std::u16string utf16(std::string_view text, Text& error);
Text utf8(std::u16string_view text, Text& error);
}
