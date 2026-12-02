#pragma once
#include "core/text.h"
#include "core/vector.h"

struct HWND__;
namespace px {
enum class Picker { files, folder, session, xlsx, csv };
Vector<Text> pickPaths(HWND__* owner, Picker kind, Text& error);
// Successful conversions include the terminating NUL for Win32 calls.
Vector<wchar_t> widePath(std::string_view text, Text& error);
Vector<wchar_t> wideText(std::string_view text, Text& error);
Text narrowPath(std::wstring_view text, Text& error);
} // namespace px
