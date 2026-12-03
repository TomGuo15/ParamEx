#pragma once
#include <memory>
#include "core/types.h"
#include <string_view>

namespace px {
class Painter;
class DirectWriteMeasurer;
struct Workspace;
enum class StudioAction { none, loadFiles, loadFolder, save, bundle, xlsx, csv, edit, cleared, checkUpdate, restartUpdate };
enum class UpdateView { idle, checking, current, failed, notWritable };

struct StudioRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const;
};
struct StudioLayout {
    StudioRect bar, rail, stage, inspector, drawer;
};
struct Studio {
    Studio();
    ~Studio();
    DirectWriteMeasurer& measurer();
    bool tlm = false, guideOpen = false, readOnly = false;
    size_t selected = 0, mode = 0; // Transfer, Output, TLM
    size_t guideTab = 0;
    Text message, sessionName;
    UpdateView updateState = UpdateView::idle;
    Text updateVersion; // Installed version awaiting restart, without a leading v.
    StudioRect editRect;
    Text editValue;
    StudioLayout layout;
    void resize(float width, float height);
    void invalidate(); // Call after replacing the workspace or changing public presentation state.
    void paint(Painter&, Workspace&);
    bool hover(float x, float y);
    StudioAction down(Workspace&, float x, float y);
    StudioAction move(Workspace&, float x, float y);
    StudioAction up(Workspace&, float x, float y);
    StudioAction key(Workspace&, unsigned vk, bool ctrl, bool shift = false);
    void wheel(Workspace&, float x, float y, int notches);
    void cancel();
    StudioRect handle(std::string_view metric, bool upper) const;
    bool editingReason() const;
    bool commit(Workspace&, std::string_view value, Text& error);
    struct Impl;

private:
    friend struct StudioTestAccess;
    std::unique_ptr<Impl> impl;
};
} // namespace px
