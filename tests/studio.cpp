#include "studio_fixture.h"
#include "platform/files.h"

void checkApplicationIcon();

void test_studio() {
    using namespace px;
    using namespace px::test;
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
            CHECK(w.device(size_t(&r - w.results.data()))->reviewed == (r.device == "TFT A02"));
        } else if (r.device == "TFT A03") {
            CHECK(std::any_of(r.analysis.metrics.begin(), r.analysis.metrics.end(), [](const Metric& m) {
                return m.key == "SS" && m.status == "Err" && !std::isfinite(m.value) &&
                           m.reason.starts_with("Insufficient leakage-qualified");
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
