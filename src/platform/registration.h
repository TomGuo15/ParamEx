#pragma once
#include "core/types.h"
#include <windows.h>

namespace px {
// Called from the Studio's initialized COM apartment.
void saveStudioShortcut(const Text& exe, const Text& menuDirectory);
// True when the default open command was successfully changed.
bool registerSessionType(HKEY classes, const Text& exe);
}
