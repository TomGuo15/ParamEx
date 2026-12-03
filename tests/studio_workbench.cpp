#include "studio_fixture.h"
#include "core/version.h"
#include <dwrite.h>
#include <wrl/client.h>

namespace px::test {
namespace {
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
} // namespace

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
                        // All seven summary columns retain their spread, even when it needs a second line.
                        CHECK(std::count_if(workbench.items.begin(), workbench.items.end(), [&](const auto& m) {
                            return m.mark == ui::Mark::text && m.r.y >= drawer.y + drawer.h - 34 &&
                                   (m.text.starts_with(" ± ") || m.text.starts_with(" ×"));
                        }) == 7);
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
    CHECK(hasText(Text("v").append(appVersion)) && hasText("Check for updates"));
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
} // namespace px::test
