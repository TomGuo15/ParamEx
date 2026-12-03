#pragma once
#include "test.h"
#include "ui/studio_impl.h"
#include <filesystem>

namespace px {
struct StudioTestAccess {
    static Studio::Impl& layout(Studio& s, Workspace& w) {
        s.impl->build(w);
        return *s.impl;
    }
};
}

namespace px::test {
namespace fs = std::filesystem;
Text pathText(const fs::path& path);

struct Fixture {
    fs::path dir;
    Workspace work;
    explicit Fixture(bool preview = false);
    ~Fixture();
};

bool separate(const StudioRect& a, const StudioRect& b);
StudioAction click(Studio& view, Workspace& work, float x, float y);
StudioRect target(Studio& view, Workspace& work, ui::Act act, size_t index = Text::npos);
StudioAction press(Studio& view, Workspace& work, ui::Act act, size_t index = Text::npos);

void checkWorkbench(Workspace& work);
void checkControls(const Workspace& fixture);
void checkTextLayout(const Workspace& fixture);
void checkPlotCases();
void checkSweepIdentity(const fs::path& directory);
void checkCapacitance(Workspace work);
} // namespace px::test
