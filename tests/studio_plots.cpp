#include "studio_fixture.h"
#include "platform/files.h"

namespace px::test {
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
    CHECK(vt.yLo == 0 && vt.yHi > 0);
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Forward");
    CHECK(hasText("|I_{D}|") && !hasText("|I_{G}|"));
    const auto& ss = scene.bands.back();
    CHECK(ss.yLo >= -12 && ss.yHi <= -3);
    for (auto& curve : r.analysis.curves) curve.branch = "Reverse";
    for (auto& metric : r.analysis.metrics)
        if (metric.branch == "Forward") metric.branch = "Reverse";
    scene.items.clear();
    scene.chart(r, rect, Plot::log, "Reverse");
    const auto trace = std::find_if(scene.items.begin(), scene.items.end(), [](const auto& item) {
        return item.mark == Mark::trace;
    });
    CHECK(trace != scene.items.end() && trace->color == Studio::Impl::colors[deep]);
    const auto legend = std::find_if(scene.items.begin(), scene.items.end(), [](const auto& item) {
        return item.mark == Mark::text && item.text == "|I_{D}|";
    });
    CHECK(legend != scene.items.end() && std::any_of(scene.items.begin(), scene.items.end(), [&](const auto& item) {
        return item.mark == Mark::line && item.color == trace->color &&
               std::abs(item.r.w - (legend->r.x - 3)) < .01f && item.r.y == legend->r.y + 8;
    }));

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
        CHECK(bounds == (frequency && scene.bands.back().left == scene.bands.back().right ? 1 : 2));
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
        r.analysis.curves.push_back({"Output", "VGS=" + std::to_string(i) + " V (-VD)", {{-1, 1e-6}, {0, 0}}});
    for (auto& curve : r.analysis.curves) scene.branches.push_back(curve.branch);
    scene.gate = 72;
    auto& fit = r.analysis.metrics.emplace_back();
    fit.key = "gds";
    fit.branch = scene.branches[scene.gate];
    fit.value = fit.slope = 5e-6;
    fit.intercept = 2e-6;
    scene.targets.clear();
    scene.chart(r, rect, Plot::output, scene.branches[scene.gate]);
    CHECK(scene.bands.back().yHi >= 7 && scene.bands.back().yLo <= 0);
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
    view.key(w, 'B', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Reverse 2");
    view.key(w, 'F', false);
    CHECK(StudioTestAccess::layout(view, w).bands.front().branch == "Forward 2");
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
    CHECK(std::count_if(scene.items.begin(), scene.items.end(), [](const Item& item) {
        return item.mark == Mark::boundText;
    }) == 1);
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
    CHECK(press(view, w, Act::bound, 1) == StudioAction::edit);
    CHECK(view.commit(w, "500", error) && view.commit(w, "Include lower frequencies", error));
    CHECK(ci().xMin == 500 && ci().xMax == 1000);
    press(view, w, Act::reset);
    float y = marker.y + marker.h / 2;
    // Accepting an unchanged bound must simply close the edit, including a one-point C-f marker.
    for (double reference : {1000., 2500.}) {
        CHECK(w.setReferenceHz(reference, error));
        view.invalidate();
        const double lower = ci().xMin, upper = ci().xMax;
        for (bool high : {false, true}) {
            if (!high && lower == upper) continue;
            CHECK(press(view, w, Act::bound, high ? 1 : 0) == StudioAction::edit);
            const auto original = view.editValue;
            CHECK(view.commit(w, original, error) && !view.editingReason());
            CHECK(ci().xMin == lower && ci().xMax == upper && ci().status != "Reviewed");
        }
    }
    CHECK(w.setReferenceHz(1000, error));
    view.invalidate();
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
    Text invalidPath = w.base + "/invalid-reference.paramex";
    CHECK(writeBytes(invalidPath, R"({"version":2,"cohorts":[],"referenceHz":-1,"fallbackVds":0.1})", error));
    Workspace invalid;
    CHECK(invalid.load({&invalidPath, 1}, error) && invalid.results.size() == 1 &&
          invalid.results[0].analysis.diagnostics.front() == "Reference frequency must be finite and positive.");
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
    // Free-form reviewed bounds need not coincide with measured sample voltages.
    // Clicking anywhere inside the handle's hit slop must not snap or start a review.
    CHECK(w.review(view.selected, {"Ci", "C-V", -1.75, .25, "積算範囲 · plateau"}, error));
    view.invalidate();
    for (float width : {1024.f, 1280.f, 1920.f}) {
        view.resize(width, 680);
        StudioTestAccess::layout(view, w);
        for (bool high : {false, true}) {
            const auto handle = view.handle("Ci", high);
            CHECK(handle.w > 0);
            for (float offset : {-4.f, 0.f, 4.f}) {
                const float x = handle.x + handle.w / 2 + offset, py = handle.y + handle.h / 2;
                CHECK(view.down(w, x, py) == StudioAction::none);
                view.move(w, x, py + 5); // Vertical motion alone cannot change a horizontal fit bound.
                view.hover(-1, -1); // A leave event must not change the drag origin.
                CHECK(view.up(w, x, py + 5) == StudioAction::none && !view.editingReason());
            }
            const float x = handle.x + handle.w / 2, py = handle.y + handle.h / 2;
            view.down(w, x, py);
            view.move(w, x - 20, py);
            if (high) view.cancel();
            else view.resize(width, 800);
            CHECK(view.up(w, x - 20, py) == StudioAction::none && !view.editingReason());
            view.resize(width, 680);
            StudioTestAccess::layout(view, w);
        }
    }
    const auto* reviewedBias = findMetric(w.results[view.selected], "Ci", "C-V");
    CHECK(reviewedBias && reviewedBias->xMin == -1.75 && reviewedBias->xMax == .25 &&
          reviewedBias->reason.ends_with("(review: 積算範囲 · plateau)"));
    w.reset(view.selected, "Ci", "C-V");
    view.invalidate();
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
} // namespace px::test
