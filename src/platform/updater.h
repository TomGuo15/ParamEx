#pragma once
#include "core/version.h"
#include "core/text.h"
#include <windows.h>

namespace px {
enum class UpdateResult { Current, Installed, Failed, NotWritable };
// A successful fetch supplies a complete HTTP 200 body. The optional manual-reset
// event stays valid for the duration of checkUpdate and interrupts pending I/O.
using UpdateFetch = bool (*)(std::string_view url, size_t cap, HANDLE cancel, Text& bytes);
UpdateResult checkUpdate(const Text& target, HANDLE cancel, Text& version,
                         std::string_view current = appVersion, UpdateFetch fetch = nullptr);
Text updateExePath();
void cleanupUpdate(const Text& target);
}
