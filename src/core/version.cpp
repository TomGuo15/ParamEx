#include "core/version.h"

namespace px {
static Str nextComponent(Str& version) {
    const size_t dot = version.find('.');
    const Str part = version.substr(0, dot);
    version.remove_prefix(dot == Str::npos ? version.size() : dot + 1);
    return part;
}

bool validSemVer(Str version) {
    if (version.ends_with('.')) return false;
    for (int i = 0; i < 3; ++i) {
        const Str part = nextComponent(version);
        if (part.empty() || (part.size() > 1 && part.front() == '0')) return false;
        for (char c : part) if (c < '0' || c > '9') return false;
    }
    return version.empty();
}

int compareSemVer(Str left, Str right) {
    for (int i = 0; i < 3; ++i) {
        const Str a = nextComponent(left), b = nextComponent(right);
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        if (const int result = a.compare(b)) return result;
    }
    return 0;
}
}
