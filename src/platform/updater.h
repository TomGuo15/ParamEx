#pragma once
#include "core/version.h"
#include "core/text.h"
#include "core/vector.h"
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
bool stripPortable(int& argc, wchar_t** argv);
bool inBuildTree(const Text& exe);
Text studioCommand(const Text& exe, const Vector<Text>& arguments);
bool launchStudio(const Text& exe, const Vector<Text>& arguments);
Text installStudio(const Text& sourceExe, const Text& localAppData);
// True when the canonical Studio has taken over the launch.
bool handoffStudio(const Text& exe, const Vector<Text>& arguments);
}
