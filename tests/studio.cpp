#include "test.h"
#include "core/version.h"
#include "ui/studio.h"
#include "ui/studio_impl.h"
#include "ui/workspace.h"
#include "platform/dwrite_measurer.h"
#include "platform/surface.h"
#include "platform/files.h"
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <vector>

namespace px {
struct StudioTestAccess {
    static Studio::Impl& layout(Studio& s, Workspace& w) {
        s.impl->build(w);
        return *s.impl;
    }
};
}
namespace {
using namespace px;
namespace fs = std::filesystem;
px::Text pathText(const fs::path& p) {
    const auto text = p.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
struct Fixture {
    fs::path dir;
    Workspace work;
    explicit Fixture(bool preview = false) {
        dir = fs::temp_directory_path() /
              ("paramex-studio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        CHECK(fs::create_directory(dir));
        px::Text error;
        Session session;
        session.extra = R"("tlmFallbackVds":0.1)";
        auto& cohort = session.cohorts.emplace_back();
        cohort.name = "IGZO · Lot 07";
        cohort.geometry.widthUm = 200;
        cohort.geometry.lengthUm = 20;
        cohort.geometry.areaCm2 = .0025;
        auto& wafer = cohort.substrates.emplace_back();
        wafer.name = "Substrate A";
        auto source = [&](Device& d, const px::Text& name, const char* family, const px::Text& contents) {
            d.files.push_back({name, {}, family, {}});
            CHECK(writeBytes(pathText(dir) + "/" + name, contents, error));
        };
        for (int i = 1; i <= 7; ++i) {
            auto& d = wafer.devices.emplace_back();
            d.name = "TFT A0" + std::to_string(i);
            d.reviewed = i == 2 || i == 5;
            if (i == 4) {
                source(d, "A04-transfer.xlsx", "Transfer", "Synthetic truncated workbook");
                continue;
            }
            px::Text csv = "SetupTitle,Transfer\nMeasurement.Bias,VDS,-20\nDataName,VG [V],ID [A],IG [A]\n";
            const int steps = preview ? 320 : 64;
            for (int k = 0; k <= steps * 2; ++k) {
                const double v = 6 - (preview ? .05 : .25) * (k <= steps ? k : steps * 2 - k);
                const double t = -v + .12 * i - (k > steps ? (preview ? .46 + .005 * i : .48) : 0);
                const double scale = (.75 + .08 * i) * 1e-7;
                const double amps = preview
                                        ? scale * (t < 1 ? std::pow(10., (t - 1) / (.64 + .022 * i) - .006 * (t - 1) * (t - 1))
                                                         : t * t / (1 + .005 * t)) +
                                              1.1e-13
                                        : scale * (t < 1 ? std::pow(10., t - 1) : t * t);
                const double leakage = (i == 3 ? 1.8e-6 : (preview ? 2.2e-13 : 1.6e-12)) * (1 + .025 * std::abs(v));
                csv += "DataValue," + number(v) + "," + number(-amps) + "," + number(leakage) + "\n";
            }
            source(d, "A0" + std::to_string(i) + "-transfer.csv", "Transfer", csv);
            if (i == 1) {
                csv = "SetupTitle,Output\nDataName,VG [V],VD [V],ID [A]\n";
                for (int g = 0; g <= 5; ++g)
                    for (int j = 0; j <= (g == 5 ? 18 : 36); ++j) {
                        double vd = -.5 * j;
                        const double amps =
                            2e-7 * (g * g + 1) * (1 - std::exp(vd / (1 + .55 * g))) * (1 - .012 * vd);
                        csv += "DataValue," + number(-2 * g) + "," + number(vd) + "," + number(-amps) + "\n";
                    }
                source(d, "A01-output.csv", "Output", csv);
            }
        }
        px::Text cf = "SetupTitle,MIM C-f\nDataName,Frequency [Hz],C [pF]\n";
        for (int decade = 10; decade <= 1000000; decade *= 10)
            for (int multiplier : {1, 2, 3, 5, 7}) {
                const int hz = decade * multiplier;
                if (hz < 20 || hz > 1000000) continue;
                const double pf = 98 - 3 * std::log10(hz / 20.) - 12 * hz / (hz + 80000.);
                cf += "DataValue," + number(hz) + "," + number(pf) + "\n";
            }
        source(wafer.devices.front(), "A01-Cf.csv", "CV", cf);
        auto& sub = cohort.substrates.emplace_back();
        sub.name = "Contact array";
        for (int length : {10, 20, 40, 80}) {
            auto& d = sub.devices.emplace_back();
            d.name = "L" + std::to_string(length);
            d.geometry.lengthUm = length;
            px::Text csv = "SetupTitle,Gated TLM\n";
            if (length != 80) csv += "Measurement.Bias,VDS,0.1\n";
            csv += "DataName,VG [V],ID [A],IS [A]\n";
            for (int j = 1; j <= 10; ++j) {
                const double resistance = 1600. + 35 * (10 - j) + length / 200. * 1.8e5 / j;
                csv += "DataValue," + number(j) + "," + number(.101 / resistance) + "," +
                       number(-.10 / resistance) + "\n";
            }
            source(d, d.name + ".csv", "TLM", csv);
        }
        auto& failed = sub.devices.emplace_back();
        failed.name = "Contact B05";
        source(failed, "B05.csv", "TLM", "Synthetic read failure\nUnknown,Columns\n");
        const auto path = pathText(dir / "Lot 07.paramex");
        auto bytes = writeSession(session, error);
        CHECK(error.empty() && writeBytes(path, bytes, error));
        CHECK(work.load({&path, 1}, error));
        if (preview) {
            for (size_t i = 0; i < work.results.size(); ++i) {
                const auto& r = work.results[i];
                if (r.family != "Transfer" || (r.device != "TFT A02" && r.device != "TFT A05")) continue;
                const auto* fit = ui::findMetric(r,"VT","Forward");
                CHECK(fit && work.review(i,{"VT","Forward",fit->xMin,fit->xMax,"Stable slope"},error));
            }
        }
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
bool separate(const StudioRect& a, const StudioRect& b) {
    return a.x + a.w <= b.x + .01f || b.x + b.w <= a.x + .01f || a.y + a.h <= b.y + .01f ||
           b.y + b.h <= a.y + .01f;
}
void layoutChecks(const StudioLayout& l) {
    const StudioRect zones[] = {l.bar, l.rail, l.stage, l.inspector, l.drawer};
    for (size_t i = 0; i < std::size(zones); ++i) {
        CHECK(zones[i].w > 0 && zones[i].h > 0);
        for (size_t j = 0; j < i; ++j) CHECK(separate(zones[i], zones[j]));
    }
    CHECK(l.bar.h == 48 && l.rail.x == 0 && l.rail.y == 48);
    CHECK(l.stage.x == l.rail.x + l.rail.w && l.stage.y == l.rail.y);
    CHECK(l.rail.w == l.inspector.w && l.stage.w == l.drawer.w);
    CHECK(l.inspector.y == l.rail.y + l.rail.h && l.drawer.y == l.stage.y + l.stage.h);
    CHECK(l.drawer.y + l.drawer.h == l.inspector.y + l.inspector.h);
}
StudioAction click(Studio& view, Workspace& w, float x, float y) {
    const auto action = view.down(w, x, y);
    view.up(w, x, y);
    return action;
}
StudioRect target(Studio& view, Workspace& w, ui::Act act, size_t index = Text::npos) {
    const auto& hits = StudioTestAccess::layout(view,w).targets;
    for (const auto& t : hits)
        if (t.act == act && (index == Text::npos || index == t.index)) return t.r;
    std::fprintf(stderr, "Missing Studio target %d / %zu\n", int(act), index);
    CHECK(false);
    return {};
}
StudioAction press(Studio& view, Workspace& w, ui::Act act, size_t index = Text::npos) {
    auto r = target(view,w,act,index);
    return click(view,w,r.x + r.w / 2,r.y + r.h / 2);
}
void tabularFigures(DirectWriteMeasurer& fonts) {
    for (bool semibold : {false, true}) {
        auto measured = fonts.layout("0123456789", 12, semibold);
        CHECK(measured.layout);
        CHECK(measured.layout->GetFontWeight() ==
              (semibold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL));
        Microsoft::WRL::ComPtr<IDWriteTypography> typography;
        DWRITE_TEXT_RANGE applied{};
        CHECK(SUCCEEDED(measured.layout->GetTypography(9, &typography, &applied)) && typography);
        CHECK(applied.startPosition == 0 && applied.length == 10 && typography->GetFontFeatureCount() == 1);
        DWRITE_FONT_FEATURE feature{};
        CHECK(SUCCEEDED(typography->GetFontFeature(0, &feature)));
        CHECK(feature.nameTag == DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES && feature.parameter == 1);
        DWRITE_CLUSTER_METRICS digits[10]{};
        UINT32 count = 0;
        CHECK(SUCCEEDED(measured.layout->GetClusterMetrics(digits, 10, &count)) && count == 10);
        for (const auto& digit : digits) CHECK(std::abs(digit.width - digits[0].width) < .01f);
        CHECK(std::abs(fonts.layout("W", 12, semibold).advance -
                       fonts.layout("i", 12, semibold).advance) > .5);
    }
}
float textWidth(DirectWriteMeasurer& fonts, const ui::Item& item) {
    ui::Str value = item.text;
    double advance = 0;
    const bool bold = (item.flags & 1) != 0;
    while (!value.empty()) {
        const auto pos = value.find_first_of("_^");
        auto plain = value.substr(0, pos);
        if (!plain.empty()) advance += fonts.layout(plain, item.size, bold).advance;
        if (pos == value.npos) break;
        CHECK(pos + 1 < value.size() && value[pos + 1] == '{');
        const auto end = value.find('}', pos);
        CHECK(end != value.npos);
        auto script = value.substr(pos + 2, end - pos - 2);
        advance += fonts.layout(script, item.size * .75f, bold).advance;
        value.remove_prefix(end + 1);
    }
    return float(advance);
}
double contrastOnWhite(ui::Color color) {
    double alpha = color >> 24 ? double(color >> 24) / 255 : 1;
    auto linear = [&](unsigned shift) {
        double channel = std::lerp(1., ((color >> shift) & 255) / 255., alpha);
        return channel <= .04045 ? channel / 12.92 : std::pow((channel + .055) / 1.055, 2.4);
    };
    return 1.05 / (.05 + .2126 * linear(16) + .7152 * linear(8) + .0722 * linear(0));
}
void checkControls(const Workspace& fixture) {
    using ui::Act;
    using ui::Field;
    Studio view;
    Workspace empty, w = fixture;
    view.resize(1024, 680);
    auto& emptyUI = StudioTestAccess::layout(view, empty);
    for (auto action : {Act::save, Act::exports, Act::clear, Act::estimate})
        CHECK(std::none_of(emptyUI.targets.begin(), emptyUI.targets.end(),
                           [&](const auto& t) { return t.act == action; }));
    CHECK(view.key(empty, 'S', true) == StudioAction::none && view.key(empty, 'E', true) == StudioAction::none);
    CHECK(press(view, empty, Act::files) == StudioAction::loadFiles);
    CHECK(press(view, empty, Act::open) == StudioAction::none);
    CHECK(press(view, empty, Act::choice, 1) == StudioAction::loadFolder);
    CHECK(view.key(empty, 'O', true, true) == StudioAction::loadFolder);
    press(view, empty, Act::source);
    StudioTestAccess::layout(view, empty);
    CHECK(std::none_of(emptyUI.targets.begin(), emptyUI.targets.end(),
                       [](const auto& t) { return t.act == Act::estimate; }));
    press(view, empty, Act::source);
    view.invalidate();

    auto& ui = StudioTestAccess::layout(view, w);
    CHECK(std::none_of(ui.targets.begin(), ui.targets.end(), [](const auto& t) {
        return t.act == Act::files;
    }));
    const size_t rowCount = w.results.size(), deviceCount = w.session.cohorts[0].substrates[0].devices.size();
    for (auto family : {"Output", "CV"}) {
        auto it = std::find_if(w.results.begin(), w.results.end(), [&](const auto& r) { return r.family == family; });
        CHECK(it != w.results.end());
        const auto index = size_t(it - w.results.begin());
        view.hover(-1, -1);
        auto tag = target(view, w, Act::member, index);
        const float x = tag.x + tag.w / 2, y = tag.y + tag.h / 2;
        CHECK(view.hover(x, y));
        auto hovered = target(view, w, Act::member, index);
        CHECK(hovered.x == tag.x && hovered.y == tag.y && hovered.w == tag.w);
        click(view, w, x, y);
        CHECK(w.results.size() == rowCount && w.session.cohorts[0].substrates[0].devices.size() == deviceCount);
        CHECK(view.selected == index && w.results[index].family == family);
        press(view, w, Act::workspace, 0);
        CHECK(view.selected == 0 && w.results[view.selected].family == "Transfer");
    }
    press(view, w, Act::member, 2);
    CHECK(w.results[view.selected].family == "CV");
    view.key(w, '1', false);
    CHECK(view.selected == 0 && view.mode == 0);
    press(view, w, Act::open);
    press(view, w, Act::exports);
    CHECK(ui.menu == Act::exports);
    for (unsigned key : {'2','3','J','K','B','F'}) {
        view.key(w, key, false);
        CHECK(view.mode == 0 && view.selected == 0 && ui.branchIndex == 0 && ui.menu == Act::exports);
    }
    view.wheel(w, 20, 130, -2);
    view.wheel(w, view.layout.drawer.x + 30, view.layout.drawer.y + 50, -2);
    CHECK(ui.railScroll == 0 && ui.tableScroll == 0);
    view.key(w, 27, false);
    CHECK(ui.menu == Act::none);

    CHECK(press(view, w, Act::bound, 1) == StudioAction::edit);
    auto before = view.editRect;
    view.resize(1600,900);
    auto after = target(view, w, Act::bound, 1);
    CHECK(after.x != before.x && view.editRect.x == after.x && view.editRect.y == after.y);
    view.cancel();
    view.resize(1024,680);
    view.key(w, '3', false);
    const size_t group = view.selected;
    CHECK(w.results[group].family == "TLM" && w.results[group].source.empty());
    auto raw = std::find_if(w.results.begin(), w.results.end(), [](const auto& r) {
        return r.family == "TLM" && !r.source.empty() && r.lengthUm == 10;
    });
    CHECK(raw != w.results.end());
    const size_t member = size_t(raw - w.results.begin());
    press(view, w, Act::member, member);
    press(view, w, Act::fold, group);
    CHECK(view.selected == member && ui.folded.size() == 1);
    press(view, w, Act::fold, group);
    view.message = "Previous diagnostic";
    press(view, w, Act::group, group);
    CHECK(view.selected == group && ui.folded.empty() && view.message != "Previous diagnostic");
    press(view, w, Act::member, member);
    CHECK(press(view, w, Act::edit, size_t(Field::length)) == StudioAction::edit && view.editValue == "10");
    before = view.editRect;
    view.resize(1600,900);
    after = target(view, w, Act::edit, size_t(Field::length));
    CHECK(after.y != before.y && view.editRect.y == after.y && view.editRect.w == after.w);
    Text error;
    CHECK(view.commit(w,"13",error));
    CHECK(w.results[member].lengthUm == 13 && w.device(member)->geometry.lengthUm == 10);
    const auto session = w.base + "/length-edit.paramex";
    CHECK(w.save(session,error));
    Workspace reopened;
    CHECK(reopened.load({&session,1},error));
    CHECK(reopened.results[member].lengthUm == 13 && reopened.results[member].source == w.results[member].source);
    CHECK(press(view, w, Act::edit, size_t(Field::fallback)) == StudioAction::edit);
    CHECK(view.commit(w,"−1.255e−1",error) && std::abs(w.fallbackVds + .1255) < 1e-12);

    view.message = "Previous diagnostic";
    press(view, w, Act::row, group);
    CHECK(view.selected == group && view.message != "Previous diagnostic");
    press(view, w, Act::guide);
    CHECK(view.guideOpen && view.guideTab == 2);
    for (size_t i = 0; i < 3; ++i) {
        press(view, w, Act::guideTab, i);
        CHECK(view.guideTab == i && view.mode == 2 && view.selected == group);
        const auto& items = StudioTestAccess::layout(view, w).items;
        const auto overlay = std::find_if(items.begin(), items.end(), [](const auto& item) {
            return item.mark == ui::Mark::fill && item.color == 0x73000f30;
        });
        auto card = StudioRect{};
        unsigned rows = 0;
        for (const auto& item : items) {
            if (item.mark == ui::Mark::fill && item.color == 0xf4f8fb) card = item.r;
            if (item.mark != ui::Mark::equation) continue;
            CHECK(card.contains(item.r.x, item.r.y) && card.contains(item.r.x + item.r.w, item.r.y + item.r.h));
            CHECK(std::none_of(overlay, items.end(), [&](const auto& other) {
                return other.mark == ui::Mark::text && card.contains(other.r.x, other.r.y) &&
                       !separate(item.r, other.r);
            }));
            ++rows;
        }
        CHECK(rows == (i == 0 ? 5u : i == 1 ? 2u : 3u));
        view.key(w, unsigned('1' + (i + 1) % 3), false);
        CHECK(view.guideTab == (i + 1) % 3 && view.mode == 2 && view.selected == group);
    }
    view.key(w, 39, false);
    CHECK(view.guideTab == 1);
    view.key(w, 37, false);
    CHECK(view.guideTab == 0 && view.mode == 2);
    view.resize(1024,540);
    StudioTestAccess::layout(view,w);
    CHECK(ui.guideScrollMax > 0);
    auto tab = target(view,w,Act::guideTab,0);
    view.wheel(w,ui.guideBox.x + 45,ui.guideBox.y + 110,-1);
    auto scrolledTab = target(view,w,Act::guideTab,0);
    CHECK(ui.guideScroll > 0 && scrolledTab.y == tab.y && view.selected == group);
    view.key(w, 27, false);
    CHECK(!view.guideOpen);
}
void checkWorkbench(Workspace& w) {
    const auto output =
        std::find_if(w.results.begin(), w.results.end(), [](const auto& r) { return r.family == "Output"; });
    const auto group = std::find_if(w.results.begin(), w.results.end(),
                                    [](const auto& r) { return r.family == "TLM" && r.source.empty(); });
    CHECK(output != w.results.end() && group != w.results.end());
    Workspace empty;
    Studio view;
    tabularFigures(view.measurer());
    struct Size {
        unsigned width, height, dpi;
    };
    for (auto [width, height, dpi] :
         {Size{1024, 680, 96}, Size{1280, 800, 96}, Size{1920, 1080, 96}, Size{2560, 1600, 192},
          Size{2048, 1360, 192}, Size{3840, 2160, 192}}) {
        view.mode = 0;
        view.resize(float(width) * 96 / dpi, float(height) * 96 / dpi);
        layoutChecks(view.layout);
        {
            for (size_t tab = 0; tab < 3; ++tab) {
                bool tlm = view.tlm = tab == 2;
                view.mode = tab;
                const auto header = [&](Workspace& state, size_t selected) {
                    view.selected = selected;
                    Studio::Impl workbench(view);
                    workbench.width = float(width) * 96 / dpi;
                    workbench.height = float(height) * 96 / dpi;
                    workbench.build(state);
                    CHECK(std::count_if(workbench.targets.begin(), workbench.targets.end(),
                          [](const auto& t) { return t.act == ui::Act::workspace; }) == 3);
                    Vector<StudioRect> boxes;
                    const auto& drawer = view.layout.drawer;
                    const auto& fit = view.layout.stage;
                    for (const auto& target : workbench.targets) {
                        const auto& r = target.r;
                        if ((drawer.contains(r.x, r.y) && r.y < drawer.y + 34) ||
                            (fit.contains(r.x, r.y) && r.y < fit.y + 34)) {
                            for (const auto& previous : boxes) CHECK(separate(previous, r));
                            boxes.push_back(r);
                        }
                    }
                    bool footer = false;
                    size_t traces = 0;
                    for (const auto& mark : workbench.items) {
                        if (mark.mark == ui::Mark::trace || mark.mark == ui::Mark::fit) {
                            // Leakage is the explicitly specified muted dashed trace.
                            CHECK(contrastOnWhite(mark.color) >= (mark.color == 0x737c8c ? 4.0 : 4.5));
                            if (mark.mark == ui::Mark::trace) ++traces;
                        }
                        if (mark.mark != ui::Mark::text) continue;
                        if (mark.text.starts_with("Overall (")) {
                            footer = true;
                            CHECK(mark.r.y >= drawer.y + drawer.h - 34);
                            if (&state == &w && tab == 0) CHECK(mark.text.starts_with("Overall (n = 6, 1 rej"));
                        }
                        for (auto key : {"Cohort", "mu_sat", "Ion/Ioff", "RcW", " VT ", "VGS="})
                            CHECK(mark.text.find(key) == Text::npos);
                        if (drawer.contains(mark.r.x, mark.r.y) && mark.text != "No results for this view.") {
                            const auto used = textWidth(view.measurer(), mark);
                            if (used > mark.r.w + .01f)
                                std::fprintf(stderr, "Clipped at %u DPI (%u x %u): %s (%.1f > %.1f DIP)\n", dpi,
                                             width, height, mark.text.c_str(), used, mark.r.w);
                            CHECK(used <= mark.r.w + .01f);
                        }
                    }
                    if (tab == 0 && &state == &w) {
                        const auto branch = [&](size_t i) {
                            auto button = std::find_if(workbench.targets.begin(), workbench.targets.end(),
                                                       [&](auto& t) { return t.act == ui::Act::branch && t.index == i; });
                            CHECK(button != workbench.targets.end());
                            workbench.activate(state, *button);
                            workbench.build(state);
                        };
                        const auto overlay = [&] {
                            return std::count_if(workbench.items.begin(), workbench.items.end(), [](auto& m) {
                                return m.mark == ui::Mark::trace && m.color == 0x50001163;
                            });
                        };
                        branch(1);
                        CHECK(workbench.bands.front().branch == "Reverse" && overlay() == 0);
                        branch(workbench.branches.size());
                        CHECK(workbench.bands.front().branch == "Reverse" && overlay() == 2);
                        branch(0);
                        CHECK(workbench.bands.front().branch == "Forward" && overlay() == 0);
                    }
                    CHECK(footer);
                    if (&state == &w && !tlm && tab == 1) CHECK(traces == 6);
                    return boxes;
                };
                const auto emptyHeader = header(empty, 0);
                const auto loadedHeader = header(w, tlm        ? size_t(group - w.results.begin())
                                                    : tab == 1 ? size_t(output - w.results.begin())
                                                               : 0);
                for (const auto& fixed : emptyHeader)
                    CHECK(std::any_of(loadedHeader.begin(), loadedHeader.end(), [&](const StudioRect& r) {
                        return r.x == fixed.x && r.y == fixed.y && r.w == fixed.w && r.h == fixed.h;
                    }));
            }
        }
    }
}
struct Frame {
    Studio view;
    Workspace& work;
};
void checkPlotCases() {
    using namespace ui;
    Studio view;
    Studio::Impl scene(view);
    constexpr StudioRect rect{0, 0, 366, 260};
    auto hasText = [&](Str text) {
        return std::any_of(scene.items.begin(), scene.items.end(), [&](const Item& item) {
            return item.mark == Mark::text && item.text == text;
        });
    };
    Geometry geometry;
    geometry.areaCm2 = .001;
    geometry.widthUm = 100;
    geometry.lengthUm = 10;
    geometry.ci = 20;
    Sweep linear;
    linear.meta["VDS"] = "0.1";
    linear.columns = {{Role::VG, "VG", {}}, {Role::ID, "ID", {}}};
    for (int i = 0; i <= 40; ++i) {
        double vg = .25 * i;
        linear.columns[0].values.push_back(vg);
        linear.columns[1].values.push_back(vg >= 2.25 ? 2e-6 * (vg - 2.05) : 1e-10);
    }
    Result r;
    r.analysis = transfer(linear, geometry);
    scene.chart(r, rect, Plot::threshold, "Forward");
    CHECK(hasText("|I_{D}|") && hasText("g_{m}") && hasText("Fit"));
    const auto& vt = scene.bands.front();
    CHECK(std::abs(vt.value - 2.) < 1e-8 && std::abs(-vt.intercept / vt.slope - vt.value) > .049);
    CHECK(vt.yLo <= 0 && vt.yHi > 0);
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Forward");
    CHECK(hasText("|I_{D}|") && !hasText("|I_{G}|"));

    Sweep cv;
    cv.columns = {{Role::VD, "VD", {.001234, 1., 2.}}, {Role::C, "C", {1e-10, 1e-10, 1e-10}}};
    for (bool frequency : {false, true}) {
        if (frequency) cv.columns[0] = {Role::F, "f", {1000., 1.234e8, 2e8}};
        r.analysis = dielectric(cv, geometry, frequency ? 1e6 : 1000);
        scene.items.clear();
        scene.chart(r, rect, Plot::cv, {}, &geometry);
        CHECK(hasText(frequency ? "f (Hz)" : "V_{DS} (V)"));
        int bounds = 0;
        for (const auto& item : scene.items) {
            CHECK(item.mark != Mark::fitText);
            if (item.mark != Mark::boundText) continue;
            const auto& band = scene.bands.back();
            auto text = boundValue((item.flags & 1) ? band.right : band.left) + item.text;
            CHECK(scene.measure.advance(text, item.size) <= item.r.w);
            ++bounds;
        }
        CHECK(bounds == 2);
    }
    cv.columns[0].values = {-2., 0., 1e-2};
    r.analysis = dielectric(cv, geometry, .01);
    scene.items.clear();
    scene.chart(r, rect, Plot::cv, {}, &geometry);
    CHECK(scene.bands.back().samples.size() == 1 && scene.bands.back().samples.front() == .01);
    CHECK(!r.analysis.diagnostics.empty() && hasText("f (Hz)"));
    CHECK(branchName("VGS=-12.5 V (-VD)") == "V_{GS} = −12.5 V (−V_{D})");
    r.analysis = {};
    for (int i = 0; i < 80; ++i)
        r.analysis.curves.push_back({"Output", "VGS=" + decimal(i) + " V (-VD)", {{-1, 1e-6}, {0, 0}}});
    for (auto& curve : r.analysis.curves) scene.branches.push_back(curve.branch);
    scene.gate = 72;
    scene.targets.clear();
    scene.chart(r, rect, Plot::output, scene.branches[scene.gate]);
    CHECK(std::any_of(scene.targets.begin(), scene.targets.end(), [](const Target& target) {
        return target.act == Act::gateStep && target.index == 72;
    }));
    CHECK(std::any_of(scene.items.begin(), scene.items.end(), [](const Item& i) {
        return i.mark == Mark::clip && i.r.h > 100;
    }));
}
void checkSweepIdentity(const fs::path& directory) {
    Text csv, error;
    for (auto name : {"First", "Second"}) {
        csv += Text("SetupTitle,") + name + "\nMeasurement.Bias,VDS,-20\nDataName,VG,ID\n";
        for (int b = 0; b < 4; ++b)
            for (int k = 0; k <= 48; ++k) {
                const double vg = 4. - .25 * (b % 2 ? 48 - k : k);
                const double overdrive = -vg - (b == 1 ? .25 : b == 3 ? 1.5 : 0);
                const double id = 1e-7 * (overdrive < 1 ? std::pow(10., overdrive - 1) : overdrive * overdrive);
                csv += "DataValue," + number(vg) + "," + number(-id) + "\n";
            }
    }
    auto path = pathText(directory / "paired.csv");
    Workspace w;
    CHECK(writeBytes(path,csv,error) && w.load({&path,1},error) && w.results.size() == 2);
    auto& g = w.device(0)->geometry;
    g.lengthUm = 10;
    g.widthUm = 100;
    g.ci = 20;
    w.recompute();
    Studio view;
    view.resize(1600,900);
    press(view,w,ui::Act::branch,2);
    auto& state = StudioTestAccess::layout(view,w);
    const auto& r = w.results[0];
    auto pair = ui::findMetric(r,"DeltaVT","Pair"), pair2 = ui::findMetric(r,"DeltaVT","Pair 2");
    CHECK(pair && pair2 && std::abs(pair->value - pair2->value) > .5);
    auto expected = ui::fmt(pair2->value,3,true);
    int pairedCells = 0;
    bool context = false;
    for (const auto& item : state.items) {
        if (item.mark != ui::Mark::text) continue;
        if (view.layout.drawer.contains(item.r.x,item.r.y) && item.text == expected) ++pairedCells;
        if (item.text.starts_with("ΔV_{TH}") && item.text.find(expected) != Text::npos) context = true;
    }
    CHECK(context && pairedCells == 3); // two records and one device-weighted footer
    for (size_t i = 0; i < 2; ++i) {
        auto* vt = ui::findMetric(w.results[i],"VT","Forward");
        CHECK(vt && w.review(i, {"vt","Forward",vt->xMin,vt->xMax,i ? "B" : "A"},error));
    }
    view.invalidate();
    press(view,w,ui::Act::branch,0); // Next pair cycles back to the first.
    for (size_t i = 0; i < 2; ++i) {
        auto row = target(view,w,ui::Act::row,i);
        const auto& items = StudioTestAccess::layout(view,w).items;
        CHECK(std::any_of(items.begin(),items.end(),[&](const auto& m) {
            return row.contains(m.r.x,m.r.y) && m.text == (i ? "Reviewed · B" : "Reviewed · A");
        }));
    }
    CHECK(w.hasReview(0,"mu_sat","Forward") && w.hasReview(1,"gm_max","Forward"));
    w.reset(0,"VT","Forward");
    CHECK(!w.hasReview(0,"vt","Forward") && w.hasReview(1,"VT","Forward"));
    w.reset(1,"K","Forward");
    CHECK(w.device(0)->overrides.empty());
}
void checkCapacitance(Workspace w) {
    using namespace ui;
    Studio view;
    view.resize(1024, 680);
    press(view, w, Act::member, 2);
    const auto& scene = StudioTestAccess::layout(view, w);
    auto has = [&](Str label, const StudioRect& area) {
        return std::any_of(scene.items.begin(), scene.items.end(), [&](const Item& i) {
            return i.text == label && area.contains(i.r.x, i.r.y);
        });
    };
    CHECK(has("C–f", view.layout.rail) && has("C–f", view.layout.inspector));
    CHECK(has("Capacitance–frequency", view.layout.stage) && has("Use C–f for lot", view.layout.stage));
    auto ci = [&]() -> const Metric& {
        auto* m = findMetric(w.results[view.selected], "Ci", "C-f");
        CHECK(m);
        return *m;
    };
    Text error;
    const double initial = ci().value;
    CHECK(ci().n == 1 && ci().xMin == 1000 && ci().xMax == 1000);
    // Read screen coordinates from three printed decade ticks independently of the handle transform.
    auto tickX = [&](Str name) {
        const auto it = std::find_if(scene.items.begin(), scene.items.end(), [&](const Item& i) { return i.text == name; });
        CHECK(it != scene.items.end());
        return it->r.x + it->r.w / 2;
    };
    float x2 = tickX("10^{2}"), x3 = tickX("10^{3}"), x4 = tickX("10^{4}");
    CHECK(x2 < x3 && std::abs((x3 - x2) - (x4 - x3)) < .1f);
    auto marker = view.handle("Ci", true);
    CHECK(std::abs(marker.x + marker.w / 2 - x3) < .1f);
    float y = marker.y + marker.h / 2;
    view.down(w, x3, y);
    view.move(w, x4, y);
    CHECK(view.up(w, x4, y) == StudioAction::edit && view.commit(w, "Verify dispersion", error));
    CHECK(ci().status == "Reviewed" && ci().xMin == 1000 && ci().xMax == 10000);
    CHECK(press(view, w, Act::bound, 0) == StudioAction::edit && view.editValue == "1000");
    CHECK(!view.commit(w, "-10", error) && view.commit(w, "2000", error));
    CHECK(view.editingReason() && view.commit(w, "Exclude lower frequencies", error));
    CHECK(ci().xMin == 2000 && ci().xMax == 10000 && ci().reason == "Exclude lower frequencies");
    press(view, w, Act::reset);
    CHECK(press(view, w, Act::edit, size_t(Field::referenceHz)) == StudioAction::edit && view.editValue == "1000");
    CHECK(!view.commit(w, "0", error) && view.commit(w, "2500", error));
    CHECK(w.referenceHz == 2500 && ci().n == 2 && ci().xMin == 2000 && ci().xMax == 3000 && ci().value < initial);
    CHECK(w.session.cohorts.front().geometry.ci == ci().value);
    const Text saved = w.base + "/reference.paramex";
    Workspace reopened, seeded;
    CHECK(w.save(saved, error) && reopened.load({&saved, 1}, error));
    const auto* restoredCi = findMetric(reopened.results[2], "Ci", "C-f");
    CHECK(reopened.referenceHz == 2500 && restoredCi && restoredCi->value == ci().value);
    CHECK(seeded.seedFrom(reopened, error) && seeded.referenceHz == 2500);
    CHECK(w.setReferenceHz(1000, error) && ci().value == initial && w.session.extra.find("referenceHz") == Text::npos);

    // The device average, a mixed lot average and an explicitly linked sweep have different provenance.
    const Text biasPath = w.base + "/bias.csv";
    CHECK(writeBytes(biasPath, "SetupTitle,C-V\nDataName,VG [V],C [pF]\nDataValue,-2,99\nDataValue,-1,98\nDataValue,0,97\nDataValue,1,60\n", error));
    CHECK(w.load({&biasPath, 1}, error));
    const auto it = std::find_if(w.results.begin(), w.results.end(), [](const auto& r) { return findMetric(r, "Ci", "C-V"); });
    CHECK(it != w.results.end());
    view.selected = size_t(it - w.results.begin());
    view.invalidate();
    StudioTestAccess::layout(view, w);
    CHECK(has("C–V", view.layout.rail) && has("C–V", view.layout.inspector) && has("Use C–V for lot", view.layout.stage));
    CHECK(has("Capacitance plateau", view.layout.stage) && has("V_{GS} (V)", view.layout.stage));
    CHECK(std::none_of(scene.targets.begin(), scene.targets.end(), [](const Target& t) {
        return t.act == Act::edit && t.index == size_t(Field::referenceHz);
    }));
    const size_t biasRow = view.selected;
    view.selected = 3; // Transfer-only TFT A02 inherits the lot value.
    view.invalidate();
    StudioTestAccess::layout(view, w);
    CHECK(has("C–f/V", view.layout.inspector));
    CHECK(w.applyCi(biasRow, error));
    view.invalidate();
    StudioTestAccess::layout(view, w);
    CHECK(has("C–V", view.layout.inspector));
    CHECK(w.applyCi(2, error));
    view.invalidate();
    StudioTestAccess::layout(view, w);
    CHECK(has("C–f", view.layout.inspector));
}
void checkTextLayout(const Workspace& fixture) {
    using namespace ui;
    Workspace w = fixture;
    auto& lot = w.session.cohorts.front();
    lot.substrates.front().devices.front().name = "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW";
    lot.geometry.ciSource = "Manual";
    lot.geometry.ci = .001234;
    w.fallbackVds = -12.55;
    w.recompute();
    Studio view;
    view.sessionName = "A long session name with wide WWW characters.paramex";
    auto& state = StudioTestAccess::layout(view,w);
    bool passed = true;
    auto audit = [&](bool guide) {
        state.build(w);
        struct Run { StudioRect r; Text text; };
        Vector<Run> runs;
        bool overlay = false;
        for (const auto& mark : state.items) {
            if (mark.mark == Mark::fill && mark.color == 0x73000f30) overlay = true;
            if (guide != overlay) continue;
            Text value = mark.text;
            int align = mark.flags >> 2;
            bool bold = (mark.flags & 1) != 0;
            if (mark.mark == Mark::boundText) {
                const auto& b = state.bands[static_cast<size_t>(mark.flags / 2)];
                value = boundValue((mark.flags & 1) ? b.right : b.left) + mark.text;
                align = (mark.flags & 1) ? 0 : 2;
                bold = false;
            } else if (mark.mark == Mark::fitText) {
                align = 2;
                bold = false;
            } else if (mark.mark != Mark::text) continue;
            std::string_view lines = value;
            float y = mark.r.y;
            while (!lines.empty()) {
                const auto end = lines.find('\n');
                auto line = lines.substr(0,end);
                float used = state.measure.advance(line,mark.size,bold);
                float x = mark.r.x + (mark.r.w - used) * (align == 2 ? 1.f : align == 1 ? .5f : 0.f);
                if (used > mark.r.w + .03f || x < -.03f || x + used > state.width + .03f) {
                    std::fprintf(stderr,"Clipped at %.0fx%.0f: %.*s (%.2f in %.2f)\n",state.width,state.height,
                                 int(line.size()),line.data(),used,mark.r.w);
                    passed = false;
                }
                // Compare horizontal neighbours on the same baseline, including
                // aligned labels/values, legend entries and the split footer statistics.
                for (const auto& prev : runs)
                    if (std::abs(y - prev.r.y) < 3 && x < prev.r.x + prev.r.w - .04f &&
                        prev.r.x < x + used - .04f) {
                        std::fprintf(stderr,"Overlap at %.0fx%.0f: %s / %.*s\n",state.width,state.height,
                                     prev.text.c_str(),int(line.size()),line.data());
                        passed = false;
                    }
                runs.push_back({{x,y,used,mark.size},Text(line)});
                if (end == lines.npos) break;
                lines.remove_prefix(end + 1);
                y += mark.size * 1.3f;
            }
        }
    };
    for (float width : {1024.f,1050.f,1089.f,1090.f,1280.f,1600.f})
        for (float height : {680.f,900.f}) {
            view.resize(width,height);
            for (unsigned key : {'1','2','3'}) {
                view.key(w,key,false);
                audit(false);
            }
            view.key(w,'1',false);
            press(view,w,Act::member,2);
            if (!state.stackOpen) press(view,w,Act::source);
            audit(false);
            CHECK(separate(target(view,w,Act::edit,size_t(Field::area)),
                           target(view,w,Act::edit,size_t(Field::epsilon))));
            press(view,w,Act::guide);
            for (unsigned key : {'1','2','3'}) {
                view.key(w,key,false);
                audit(true);
            }
            view.cancel();
        }
    view.resize(1024, 680);
    auto hasText = [&](Str text) {
        return std::any_of(state.items.begin(), state.items.end(), [&](const auto& mark) {
            return mark.mark == Mark::text && mark.text == text;
        });
    };
    press(view, w, Act::guide);
    audit(true);
    CHECK(hasText(Text("v") + appVersion) && hasText("Check for updates"));
    CHECK(press(view, w, Act::checkUpdate) == StudioAction::checkUpdate);
    view.updateState = UpdateView::checking;
    view.invalidate();
    audit(true);
    CHECK(hasText("Checking…") && std::none_of(state.targets.begin(), state.targets.end(),
          [](const auto& t) { return t.act == Act::checkUpdate; }));
    view.updateState = UpdateView::current;
    view.invalidate();
    audit(true);
    CHECK(hasText("Up to date") && press(view, w, Act::checkUpdate) == StudioAction::checkUpdate);
    view.cancel();
    view.updateVersion = "2.2.0";
    view.invalidate();
    audit(false);
    const auto restart = target(view, w, Act::restartUpdate), tab = target(view, w, Act::workspace, 2);
    CHECK(hasText("Restart · v2.2.0") && tab.x + tab.w < restart.x);
    CHECK(restart.x + restart.w < target(view, w, Act::open).x);
    CHECK(press(view, w, Act::restartUpdate) == StudioAction::restartUpdate);
    press(view, w, Act::guide);
    audit(true);
    CHECK(hasText("Restart to v2.2.0") && separate(target(view, w, Act::restartUpdate), state.guideClose()));
    CHECK(press(view, w, Act::restartUpdate) == StudioAction::restartUpdate);
    CHECK(passed);
}
void draw(Painter& p, float w, float h, void* ctx) {
    auto& f = *static_cast<Frame*>(ctx);
    f.view.resize(w, h);
    f.view.paint(p, f.work);
}
void checkApplicationIcon() {
    const auto path = fs::path(__FILE__).parent_path().parent_path() / "resources" / "ParamEx.ico";
    Text error;
    const auto ico = readBytes(pathText(path), error);
    constexpr unsigned sizes[] = {16, 24, 32, 48, 256};
    constexpr size_t directorySize = 6 + 16 * std::size(sizes);
    CHECK(error.empty() && ico.size() >= directorySize && ico.size() <= 17900);
    const auto* bytes = reinterpret_cast<const unsigned char*>(ico.data());
    const auto littleEndian = [&](size_t at) {
        return uint32_t(bytes[at]) | (uint32_t(bytes[at + 1]) << 8) |
               (uint32_t(bytes[at + 2]) << 16) | (uint32_t(bytes[at + 3]) << 24);
    };
    CHECK(littleEndian(0) == 0x00010000 && bytes[4] == std::size(sizes) && bytes[5] == 0);
    for (size_t i = 0; i < std::size(sizes); ++i) {
        const size_t entry = 6 + 16 * i;
        const unsigned width = bytes[entry] ? bytes[entry] : 256;
        const unsigned height = bytes[entry + 1] ? bytes[entry + 1] : 256;
        CHECK(width == sizes[i] && height == sizes[i]);
        const size_t length = littleEndian(entry + 8), offset = littleEndian(entry + 12);
        CHECK(offset >= directorySize && offset <= ico.size() && length <= ico.size() - offset && length >= 33);
        const auto* png = bytes + offset;
        CHECK(std::memcmp(png, "\x89PNG\r\n\x1a\n", 8) == 0 && std::memcmp(png + 12, "IHDR", 4) == 0);
        const auto bigEndian = [](const unsigned char* p) {
            return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
        };
        CHECK(bigEndian(png + 16) == width && bigEndian(png + 20) == height && png[24] == 8 && png[25] == 6);
    }

    constexpr int jumbo = 256;
    HICON icon = nullptr;
    UINT resourceId = 0;
    CHECK(PrivateExtractIconsW(path.c_str(), 0, jumbo, jumbo, &icon, &resourceId, 1, 0) == 1 && icon);
    ICONINFO info{};
    CHECK(GetIconInfo(icon, &info));
    DestroyIcon(icon);
    BITMAP bitmap{};
    CHECK(GetObjectW(info.hbmColor, sizeof bitmap, &bitmap) && bitmap.bmWidth == jumbo && bitmap.bmHeight == jumbo);
    BITMAPINFO dib{};
    dib.bmiHeader = {sizeof(BITMAPINFOHEADER), jumbo, -jumbo, 1, 32, BI_RGB};
    std::vector<uint32_t> pixels(jumbo * jumbo);
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc);
    const int lines = GetDIBits(dc, info.hbmColor, 0, jumbo, pixels.data(), &dib, DIB_RGB_COLORS);
    DeleteDC(dc);
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    CHECK(lines == jumbo);
    int left = jumbo, top = jumbo, right = -1, bottom = -1;
    for (int y = 0; y < jumbo; ++y) {
        for (int x = 0; x < jumbo; ++x) {
            if ((pixels[y * jumbo + x] >> 24) == 0) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x);
            bottom = std::max(bottom, y);
        }
    }
    CHECK(left == 2 && top == 2 && right == 253 && bottom == 253);
}
} // namespace
void test_studio() {
    using namespace px;
    checkApplicationIcon();
    Fixture data;
    auto& w = data.work;
    CHECK(w.results.size() >= 13 && w.results.front().family == "Transfer");
    for (const auto& r : w.results) {
        if (r.family != "Transfer") continue;
        if (r.device == "TFT A01" || r.device == "TFT A02") {
            CHECK(!r.analysis.metrics.empty() && r.analysis.diagnostics.empty());
            CHECK(std::all_of(r.analysis.metrics.begin(), r.analysis.metrics.end(),
                              [](const Metric& m) { return m.status == "Auto" && std::isfinite(m.value); }));
            CHECK(w.device(size_t(&r - w.results.begin()))->reviewed == (r.device == "TFT A02"));
        } else if (r.device == "TFT A03") {
            CHECK(std::any_of(r.analysis.metrics.begin(), r.analysis.metrics.end(), [](const Metric& m) {
                return m.key == "SS" && m.status == "Err" && !std::isfinite(m.value);
            }));
        } else if (r.device == "TFT A04") {
            CHECK(r.analysis.metrics.empty() && !r.analysis.diagnostics.empty());
        }
    }
    CHECK(ui::diagnosticText("Turn-on bound unavailable because VT was rejected. (review: VT outlier)") ==
          "Turn-on bound unavailable because the threshold fit was rejected. (review: VT outlier)");
    checkWorkbench(w);
    checkTextLayout(w);
    checkControls(w);
    checkCapacitance(w);
    checkSweepIdentity(data.dir);
    checkPlotCases();
    {
        Workspace plain;
        Text error, csv = "Vg,Id\n";
        for (int i = -10; i <= 30; ++i) {
            const double v = i / 4.;
            csv += number(v) + "," + number(1e-7 * (v < 1 ? std::pow(10.,v-1) : v*v)) + "\n";
        }
        const auto path = pathText(data.dir / "plain.csv");
        CHECK(writeBytes(path,csv,error) && plain.load({&path,1},error));
        auto& g = plain.device(0)->geometry;
        g.ci = 10; g.widthUm = 100; g.lengthUm = 10;
        plain.recompute();
        Studio inspector;
        inspector.resize(1280,800);
        const auto cell = inspector.layout.inspector;
        for (auto bias : {"0.1", ""}) {
            const bool set = bias[0] != 0;
            CHECK(plain.results.front().condition.empty() == set);
            CHECK(click(inspector,plain,cell.x + 50,cell.y + 116) == StudioAction::edit);
            CHECK(inspector.commit(plain,bias,error));
            CHECK(set ? plain.results.front().condition.starts_with("Fallback VDS=") : plain.results.front().condition.empty());
            const auto* m = ui::findMetric(plain.results.front(),set ? "mu_lin" : "mu_sat","Forward");
            CHECK(m && std::isfinite(m->value));
        }
    }
    {
        auto outputFirst = w;
        CHECK(outputFirst.results[1].family == "Output");
        std::swap(outputFirst.results[0], outputFirst.results[1]);
        Studio sourceOrder;
        sourceOrder.resize(1024, 680);
        Studio::Impl dataList(sourceOrder);
        dataList.lists(outputFirst);
        CHECK(dataList.tree[0].act == ui::Act::device && dataList.tree[0].row == 1);
        CHECK(dataList.tree.size() == 7);
        click(sourceOrder, outputFirst, 60, 102);
        CHECK(sourceOrder.selected == 1 && outputFirst.results[sourceOrder.selected].family == "Transfer");
        sourceOrder.key(outputFirst, '2', false);
        CHECK(sourceOrder.selected == 0 && sourceOrder.mode == 1 && outputFirst.results[0].family == "Output");
    }
    {
        Studio modeSwitch;
        modeSwitch.resize(1280, 800);
        click(modeSwitch, w, 60, 139);
        CHECK(w.results[modeSwitch.selected].device == "TFT A02");
        CHECK(click(modeSwitch, w, 640, 24) == StudioAction::none);
        CHECK(modeSwitch.mode == 1 && w.results[modeSwitch.selected].family == "Output");
        modeSwitch.key(w, '1', false);
        CHECK(w.results[modeSwitch.selected].family == "Transfer");
    }
    Studio view;
    view.resize(1280, 800);
    // Companion data can be inspected without moving it to a separate device.
    press(view, w, ui::Act::member, 2);
    CHECK(w.results[view.selected].family == "CV" && w.results[view.selected].device == "TFT A01");
    CHECK(click(view, w, view.layout.inspector.x + 90, view.layout.inspector.y + 116) == StudioAction::edit);
    view.cancel();
    click(view, w, 54, 105);
    CHECK(w.results[view.selected].family == "Transfer");
    CHECK(view.key(w, 'O', true) == StudioAction::loadFiles && view.key(w, 'S', true) == StudioAction::save);
    CHECK(view.key(w, 'E', true) == StudioAction::bundle);
    view.key(w, '2', false);
    CHECK(view.mode == 1);
    view.key(w, '3', false);
    CHECK(view.mode == 2 && view.tlm);
    view.key(w, '4', false);
    CHECK(view.mode == 2);
    view.key(w, '1', false);
    CHECK(view.mode == 0 && !view.tlm);
    // Header actions track the right edge; the six-DIP gutter is not clickable.
    for (float width : {1024.f, 1280.f}) {
        view.resize(width, 800);
        auto open = target(view, w, ui::Act::open), save = target(view, w, ui::Act::save);
        auto exp = target(view, w, ui::Act::exports), help = target(view, w, ui::Act::guide);
        CHECK(open.x > target(view, w, ui::Act::workspace, 2).x + 84);
        CHECK(save.x - open.x - open.w == 6 && exp.x - save.x - save.w == 6 && help.x - exp.x - exp.w == 6);
        CHECK(click(view, w, open.x + open.w + 3, 24) == StudioAction::none);
        press(view, w, ui::Act::open);
        CHECK(press(view, w, ui::Act::choice, 0) == StudioAction::loadFiles);
        CHECK(press(view, w, ui::Act::save) == StudioAction::save);
    }
    click(view, w, 1256, 27);
    CHECK(view.guideOpen && view.key(w, 'O', true) == StudioAction::none);
    click(view, w, 640, 400);
    CHECK(view.guideOpen);
    view.key(w, 27, false);
    CHECK(!view.guideOpen);
    click(view, w, 1256, 27);
    click(view, w, 1256, 100);
    CHECK(!view.guideOpen);
    click(view, w, 1256, 27);
    auto close = StudioTestAccess::layout(view,w).guideClose();
    view.hover(close.x - 5, close.y + 5);
    CHECK(view.hover(close.x + 5, close.y + 5));
    click(view, w, close.x + 5, close.y + 5);
    CHECK(!view.guideOpen);
    view.key(w, 'J', false);
    CHECK(view.selected > 0);
    view.key(w, 'K', false);
    CHECK(view.selected == 0);
    auto* d = w.device(view.selected);
    bool reviewed = d->reviewed;
    view.key(w, 'R', false);
    CHECK(d->reviewed == reviewed);
    view.key(w, 'B', false);
    view.key(w, 0, false);
    auto h = view.handle("VT", true);
    CHECK(h.w > 0 && h.h > 0);
    const float x = h.x + h.w * .5f, y = h.y + h.h * .5f;
    view.down(w, x, y);
    view.move(w, x - 12, y);
    CHECK(view.handle("VT", true).x < h.x && d->overrides.empty());
    CHECK(view.up(w, x - 12, y) == StudioAction::edit);
    px::Text error;
    CHECK(!view.commit(w, " ", error) && !error.empty());
    CHECK(view.commit(w, "Exclude the transition shoulder", error));
    CHECK(d->overrides.size() == 1 && d->overrides.front().branch == "Reverse");
    CHECK(d->overrides.front().reason == "Exclude the transition shoulder");
    const auto& metrics = w.results.front().analysis.metrics;
    CHECK(std::any_of(metrics.begin(), metrics.end(), [](auto& m) {
        return m.key == "VT" && m.branch == "Reverse" && m.status == "Reviewed" && std::isfinite(m.value);
    }));
    CHECK(ui::status(w.results.front()) == ui::State::reviewed);
    CHECK(press(view, w, ui::Act::reason) == StudioAction::edit);
    CHECK(view.editValue == "Exclude the transition shoulder");
    CHECK(view.commit(w, "Exclude the transition shoulder on reverse", error));
    const auto reviewedPath = pathText(data.dir / "reviewed.paramex");
    CHECK(w.save(reviewedPath, error));
    Workspace reopened;
    CHECK(reopened.load({&reviewedPath, 1}, error));
    CHECK(reopened.device(0)->overrides.front().reason == d->overrides.front().reason);
    CHECK(reopened.device(0)->overrides.front().xMax == d->overrides.front().xMax);
    auto reverseVt = [](const Workspace& state) -> const Metric& {
        const auto& values = state.results.front().analysis.metrics;
        auto match = std::find_if(values.begin(), values.end(),
                                  [](auto& m) { return m.key == "VT" && m.branch == "Reverse"; });
        CHECK(match != values.end());
        return *match;
    };
    CHECK(reverseVt(reopened).status == "Reviewed");
    Studio restoredView;
    restoredView.resize(1280, 800);
    restoredView.key(reopened, 'B', false);
    press(restoredView, reopened, ui::Act::reset);
    CHECK(reopened.device(0)->overrides.empty());
    CHECK(reverseVt(reopened).status == "Auto" && std::isfinite(reverseVt(reopened).value));
    view.key(w, 'F', false);
    view.key(w, 0, false);

    // Widen the SS window and keep the review visible.
    Studio::Impl rendered(view);
    rendered.build(w);
    auto upper = std::find_if(rendered.targets.begin(), rendered.targets.end(),
                              [](auto& t) { return t.act == ui::Act::bound && t.index == 1; });
    CHECK(upper != rendered.targets.end() && upper->r.y < view.handle("VT", true).y);
    CHECK(click(view, w, upper->r.x + 5, upper->r.y + 8) == StudioAction::edit);
    CHECK(!view.commit(w, "99", error));
    CHECK(view.commit(w, "−4.25", error) && view.editingReason());
    view.resize(1024,680);
    auto branchChip = target(view,w,ui::Act::branch,0);
    CHECK(view.editRect.w >= 320 && view.editRect.w <= 440 && separate(view.editRect,branchChip));
    view.resize(1280,800);
    StudioTestAccess::layout(view,w);
    CHECK(view.commit(w, "Exclude the shoulder", error));
    CHECK(ui::findMetric(w.results.front(), "VT", "Forward")->xMax == -4.25);
    const auto& ss = rendered.bands.back();
    CHECK(ss.metric == "SS");
    const float ssY = ss.frame.y + ss.frame.h / 2;
    const float ssX = ss.frame.x + float((ss.right - ss.lo) / (ss.hi - ss.lo)) * ss.frame.w;
    const float farther = ssX + float(.5 / (ss.hi - ss.lo)) * ss.frame.w;
    CHECK(view.down(w, ssX, ssY) == StudioAction::none);
    view.move(w, farther, ssY);
    CHECK(view.up(w, farther, ssY) == StudioAction::edit);
    CHECK(view.commit(w, "Check a wider subthreshold interval", error));
    const auto* ssFit = ui::findMetric(w.results.front(), "SS", "Forward");
    CHECK(ssFit && ssFit->status == "Reviewed" && std::abs(ssFit->xMax - ss.right - .5) < 1e-9);
    CHECK(ssFit->reason.find("Check a wider subthreshold interval") != Text::npos);
    press(view, w, ui::Act::reset);
    CHECK(ui::findMetric(w.results.front(), "SS", "Forward")->status == "Auto");

    // The first gate step stops at -9 V. Handles on the next gate step
    // must still reach its measured saturation interval out to -18 V.
    auto output = std::find_if(w.results.begin(), w.results.end(), [](auto& r) { return r.family == "Output"; });
    CHECK(output != w.results.end());
    view.key(w, '2', false);
    CHECK(view.mode == 1 && view.selected == size_t(output - w.results.begin()));
    {
        Studio::Impl firstGate(view);
        firstGate.build(w);
        const auto low = std::find_if(firstGate.targets.begin(), firstGate.targets.end(),
                                      [](auto& t) { return t.act == ui::Act::bound && t.index == 0; });
        CHECK(low != firstGate.targets.end());
        CHECK(click(view, w, low->r.x + 5, low->r.y + 8) == StudioAction::edit);
        CHECK(!view.commit(w, "-12", error) && !error.empty() && !view.editingReason());
        view.cancel();
    }
    press(view, w, ui::Act::gateStep, 1);
    view.key(w, 0, false);
    h = view.handle("gds", false);
    CHECK(h.w > 0 && h.h > 0);
    const float ox = h.x + h.w / 2, oy = h.y + h.h / 2;
    view.down(w, ox, oy);
    view.move(w, ox + 18, oy);
    CHECK(view.up(w, ox + 18, oy) == StudioAction::edit);
    CHECK(view.commit(w, "Inspect the second gate step", error));
    const auto& overrides = w.device(view.selected)->overrides;
    auto window = std::find_if(overrides.begin(), overrides.end(), [](auto& o) { return o.metric == "gds"; });
    CHECK(window != overrides.end() && window->branch == "VGS=-8 V" && window->xMin > -18 && window->xMin < -16);
    CHECK(window->reason == "Inspect the second gate step");
    view.key(w, '3', false);
    CHECK(view.tlm && view.mode == 2);
    CHECK(view.selected < w.results.size() && w.results[view.selected].source.empty() &&
          w.results[view.selected].family == "TLM");
    auto lengthPoint = [&](double length) {
        for (const auto& c : w.results[view.selected].analysis.curves)
            if (c.key == "RtotW")
                for (auto p : c.points)
                    if (p.x == length) return p.y;
        return missing;
    };
    const double fallbackPoint = lengthPoint(80), measuredPoint = lengthPoint(20);
    CHECK(fallbackPoint > 0 && measuredPoint > 0);
    const auto parameters = view.layout.inspector;
    CHECK(click(view, w, parameters.x + parameters.w - 40, parameters.y + 80) == StudioAction::edit);
    CHECK(!view.commit(w, "0", error));
    CHECK(view.commit(w, "0.2", error) && w.fallbackVds == .2);
    CHECK(std::abs(lengthPoint(80) / fallbackPoint - 2) < 1e-9 && lengthPoint(20) == measuredPoint);

    click(view, w, 564, 24);
    CHECK(!view.tlm && view.mode == 0);
    CHECK(ui::fmt(7.77e8, 3) == "7.77 × 10⁸" && ui::fmt(-2.49e-7, 3) == "−2.49 × 10⁻⁷");
    CHECK(ui::quality(1) == "R² 1.0000" && ui::quality(.99983) == "R² 0.9998" && ui::fmt(1000, 3) == "1000");
    CHECK(ui::fmt(.001, 3) == "0.001" && ui::fmt(100000, 3) == "1 × 10⁵");
    CHECK(ui::fmt(.6, 3, true) == "0.600" && ui::fmt(1.7e8, 3, true) == "1.70 × 10⁸" &&
          ui::fmt(100, 3, true) == "100" && ui::fmt(1000, 3, true) == "1000" && ui::fmt(4, 3, true) == "4.00");
    constexpr StudioAction actions[]{StudioAction::bundle, StudioAction::xlsx, StudioAction::csv};
    for (size_t i = 0; i < std::size(actions); ++i) {
        click(view, w, 1193, 24);
        CHECK(click(view, w, 1100, 55.f + i * 26) == actions[i]);
    }
    click(view, w, 1193, 24);
    CHECK(click(view, w, 1100, 55.f + 3 * 26) == StudioAction::none);
    auto inspector = view.layout.inspector;
    auto edit = [&](float x, float y, const char* value) {
        CHECK(click(view, w, inspector.x + x, inspector.y + y) == StudioAction::edit);
        CHECK(view.commit(w, value, error));
    };
    edit(90, 58, "320");
    edit(228, 58, "32");
    edit(100, 85, "40.25");
    const auto& manual = w.device(view.selected)->geometry;
    CHECK(manual.ciSource == "Manual" && resolvedCi(manual) == 40.25);
    CHECK(!w.globalWL(*w.device(view.selected)));
    CHECK(w.device(view.selected)->geometry.widthUm == 320 && w.device(view.selected)->geometry.lengthUm == 32);
    CHECK(!std::isfinite(w.device(3)->geometry.widthUm));
    click(view, w, inspector.x + 210, inspector.y + 18);
    for (size_t i = 0; i < w.results.size(); ++i) {
        if (w.results[i].family != "Transfer") continue;
        const auto* device = w.device(i);
        CHECK(w.globalWL(*device) && device->geometry.widthUm == 320 && device->geometry.lengthUm == 32);
    }
    click(view, w, inspector.x + 185, inspector.y + 116);
    view.key(w, 0, false);
    CHECK(view.layout.inspector.h > inspector.h);
    inspector = view.layout.inspector;
    edit(90, 147, "3.9");
    edit(229, 147, "100");
    click(view, w, inspector.x + 126, inspector.y + 178);
    const auto& stack = w.device(view.selected)->geometry;
    CHECK(stack.ciSource == "Stack" && std::abs(resolvedCi(stack) - 34.53133246992) < 1e-8);
    click(view, w, inspector.x + 185, inspector.y + 116);
    view.key(w, 0, false);
    CHECK(view.layout.inspector.h == 148);
    view.key(w, '3', false);
    view.key(w, 0, false);
    view.hover(230, 105);
    click(view, w, 231, 105);
    CHECK(std::none_of(w.results.begin(), w.results.end(), [](auto& a) { return a.family == "TLM"; }));
    CHECK(w.results.front().family == "Transfer");
}
void render_previews(const std::filesystem::path& dir) {
    using namespace px;
    fs::create_directories(dir);
    Fixture data(true);
    Frame f{{}, data.work};
    auto& view = f.view;
    auto& w = f.work;
    view.resize(1280, 800);
    auto save = [&](const char* name, unsigned width = 1280, unsigned height = 800) {
        view.hover(-1, -1);
        px::Text error;
        CHECK(writePreviewPng(pathText(dir / name), width, height, 192, draw, &f, error));
    };
    view.sessionName = "Lot 07.paramex";
    save("stellar-transfer.png");
    view.key(w, '2', false);
    CHECK(view.mode == 1 && w.results[view.selected].family == "Output");
    save("stellar-output.png");

    view.key(w, '3', false);
    CHECK(view.tlm && view.mode == 2);
    CHECK(w.results[view.selected].family == "TLM" && w.results[view.selected].source.empty());
    save("stellar-tlm.png");
    view.key(w, '1', false);
    click(view, w, 1256, 27);
    CHECK(!view.tlm && view.guideOpen);
    save("stellar-guide.png");
    view.key(w,'2',false);
    save("stellar-guide-output.png");
    view.key(w,'3',false);
    save("stellar-guide-tlm.png",1024,680);
    view.cancel();
    save("stellar-compact-transfer.png",1024,680);
    press(view,w,ui::Act::member,2);
    press(view,w,ui::Act::source);
    save("stellar-compact-cv.png",1024,680);
}
