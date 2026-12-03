#pragma once
#include "studio.h"
#include "workspace.h"
#include "platform/paint.h"
#include "platform/dwrite_measurer.h"
#include <algorithm>
#include <cmath>

namespace px {
namespace ui {
using R = StudioRect;
struct BoxOffset {
    short x, y, w, h;
};
R itemRect(const R&, BoxOffset, bool right = false);
R insetRect(const R&, BoxOffset margins);
using Str = std::string_view;
using Color = uint32_t;
enum Ink : uint8_t {
    bg,
    raised,
    edge,
    grid,
    primary,
    muted,
    accent,
    accentBg,
    red,
    violet,
    white,
    deep,
    shade,
    gray,
    green,
    mat,
    selectedFill,
    okFill,
    okInk,
    reviewFill,
    reviewInk,
    warnFill,
    warnInk,
    errorFill,
    errorInk,
    inkCount
};
enum class Plot { threshold, log, length, contact, output, input, cv, linear };
enum class Act {
    none,
    open,
    files,
    save,
    workspace,
    guide,
    guideTab,
    checkUpdate,
    restartUpdate,
    exports,
    sweep,
    device,
    member,
    row,
    group,
    fold,
    branch,
    gate,
    gateStep,
    reset,
    edit,
    apply,
    applyCi,
    source,
    choice,
    clear,
    remove,
    estimate,
    bound,
    reason
};
enum class Field { none, width, length, ci, area, epsilon, thickness, reason, lower, upper, gateValue, fallback, referenceHz };
enum class Mark {
    fill,
    stroke,
    line,
    dot,
    text,
    clip,
    endClip,
    window,
    trace,
    fit,
    fitText,
    boundText,
    equation,
    tft,
    downChevron,
    rightChevron,
    close
};
struct Item {
    Mark mark;
    R r;
    Color color;
    float size;
    int flags;
    Text text;
};
struct Target {
    R r;
    Act act;
    size_t index;
    size_t series = 0;
};
struct Band {
    R frame;
    double left, right, lo, hi;
    Text metric, branch;
    double slope = missing, intercept = missing, yLo = 0, yHi = 1, scale = 1;
    double value = missing;
    bool absX = false, logFrequency = false;
    Vector<double> samples;
    float screenX(double rawX) const;
};
struct Trace {
    Vector<Point> points;
    bool dots = false, dashed = false;
};
struct DeviceRow {
    size_t first, end;
};
struct TreeRow {
    Act act;
    size_t row;
    size_t tags[2]{Str::npos, Str::npos}; // Output and capacitance companions
};
struct Range {
    double lo = missing, hi = missing;
    void add(double v);
    void finish();
    double f(double v) const { return (v - lo) / (hi - lo); }
};
Text fmt(double v, int precision = 4, bool zeros = false);
Text quality(double);
Text branchName(Str);
Text pairName(size_t branchIndex);
Text boundValue(double);
Text middle(DirectWriteMeasurer&, Str, float width, float size, bool bold);
Text diagnosticText(Str);
Str metricName(Str key);
Str metricUnit(Str key);
const Metric* findMetric(const Result& r, Str key, Str branch);
bool isFrequencySweep(const Result&);
bool sameDevice(const Result& a, const Result& b);
enum class State { ok, reviewed, warn, error };
State status(const Result&);
} // namespace ui
struct Studio::Impl {
    using R = StudioRect;
    using Str = std::string_view;
    Studio& s;
    explicit Impl(Studio& studio) : s(studio) {}
    float width = 1280, height = 800;
    bool dirty = true;
    int railScroll = 0, tableScroll = 0;
    size_t gate = 0, branchIndex = 0;
    bool stackOpen = false, both = false, sweep = false;
    size_t boundIndex = 0;
    float pointerX = -1, pointerY = -1;
    bool pressed = false;
    R guideBox{};
    float guideScroll = 0, guideScrollMax = 0;
    ui::Act menu = ui::Act::none;
    ui::Field field = ui::Field::none;
    int dragging = -1;
    float dragStartX = 0;
    bool upper = false, scrubbing = false, dragMoved = false;
    Override draft;
    Metric preview;
    Text previewLabel;
    size_t lastSelected = static_cast<size_t>(-1);
    Vector<size_t> folded;
    Vector<ui::Item> items;
    Vector<ui::Target> targets;
    Vector<ui::Trace> traces;
    Vector<ui::Band> bands;
    Vector<ui::DeviceRow> devices;
    Vector<ui::TreeRow> tree;
    Vector<Str> branches;
    static const ui::Color colors[ui::inkCount];
    DirectWriteMeasurer measure;
    R scrub{}, reason{}, menuBox{};
    size_t activeDevice = 0;
    int railCapacity = 0, tableCapacity = 0;
    void geometry();
    void build(Workspace&);
    void lists(Workspace&);
    void rail(Workspace&);
    void header(Workspace&);
    void guide();
    void drawEquation(Painter&, const ui::Item&);
    R guideClose() const { return ui::itemRect(guideBox, {12, 12, 28, 28}, true); }
    void selectDevice(Workspace&, size_t);
    void setTab(Workspace&, size_t);
    StudioAction dataAction(Workspace&, const ui::Target&);
    bool commitData(Workspace&, Str, Text&);
    void inspector(Workspace&);
    void drawer(Workspace&);
    void stage(Workspace&);
    void inspect(Workspace&, const Result&, R);
    void chart(const Result&, R, ui::Plot kind, Str branch, const Geometry* geometry = nullptr);
    void dropdown();
    void present(Painter&);
    void select(size_t row);
    void scrollSelection();
    void touch() {
        dirty = true;
    }
    void change();
    ui::Item& add(ui::Mark, R, ui::Color = 0, float size = 0, int flags = 0);
    void add(ui::Mark mark, R r, ui::Color c, float size, int flags, Str value) {
        add(mark, r, c, size, flags).text = value;
    }
    void plate(R, ui::Ink fill, ui::Ink outline, float radius);
    void box(R, ui::Ink, float radius = 0);
    void border(R, ui::Ink, float radius = 0);
    void line(float x, float y, float ex, float ey, ui::Ink, float thickness = 1);
    struct LabelStyle {
        float size;
        ui::Ink ink;
        bool bold;
        uint8_t alignment;
        constexpr LabelStyle(float height, ui::Ink color = ui::primary, bool strong = false, int align = 0)
            : size(height), ink(color), bold(strong), alignment(static_cast<uint8_t>(align)) {}
    };
    void label(R, Str, LabelStyle);
    void label(R, const char*, LabelStyle);
    void hit(R, ui::Act, size_t index = 0);
    void badge(R, ui::State, Str title = {});
    void button(R, Str, ui::Act, size_t index = 0, bool active = false);
    void link(R, Str, ui::Act, size_t index = 0);
    void segment(R, Str, ui::Act, size_t index, bool active);
    void setField(ui::Field, R, Text value);
    StudioAction activate(Workspace&, const ui::Target&);
};
} // namespace px
