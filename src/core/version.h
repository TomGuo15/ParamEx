#pragma once

#define PX_RELEASE_VERSION(format) format(2,1,4)
#define PX_VERSION_TEXT(major,minor,patch) #major "." #minor "." #patch

#ifndef RC_INVOKED
#include <string_view>
namespace px {
using Str = std::string_view;
inline constexpr Str appVersion = PX_RELEASE_VERSION(PX_VERSION_TEXT);
bool validSemVer(Str version);
// Both arguments must be valid X.Y.Z versions.
int compareSemVer(Str left, Str right);
}
#endif
