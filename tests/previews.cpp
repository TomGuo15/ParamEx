#include "studio_fixture.h"
#include "platform/files.h"
#include "platform/surface.h"

using namespace px;
using namespace px::test;

namespace {
struct Frame {
    Studio view;
    Workspace work;
};

void draw(Painter& p, float w, float h, void* ctx) {
    auto& f = *static_cast<Frame*>(ctx);
    f.view.resize(w, h);
    f.view.paint(p, f.work);
}
} // namespace

void render_previews(const std::filesystem::path& dir) {
    using enum ui::Act;
    fs::create_directories(dir);
    Fixture data(true);
    Frame f;
    auto& view = f.view;
    auto& w = f.work;
    auto render = [&](Text name, unsigned width, unsigned height, unsigned dpi) {
        view.hover(-1, -1);
        view.invalidate();
        Text error;
        CHECK(writePreviewPng(pathText(dir / ("stellar-" + name + ".png")), width, height, dpi, draw, &f, error));
    };
    auto pair = [&](Text name) {
        render("compact-" + name, 1024, 680, 96);
        render(name, 1280, 800, 192);
    };
    pair("welcome");
    press(view, w, open);
    pair("open");
    view.cancel();
    w = std::move(data.work);
    view.sessionName = "Lot 07.paramex";
    pair("transfer");
    render("compact-transfer-hidpi", 1024, 680, 192);
    render("transfer-96dpi", 1280, 800, 96);
    render("wide-transfer", 1920, 1080, 96);
    render("wide-transfer-hidpi", 1920, 1080, 192);
    press(view, w, exports);
    pair("export");
    view.cancel();
    press(view, w, branch, 1);
    pair("reverse");
    press(view, w, branch, 2);
    pair("both");
    view.key(w, 'J', false);
    press(view, w, reason);
    pair("review");
    view.cancel();
    view.key(w, 'J', false);
    pair("warning");
    view.key(w, 'J', false);
    pair("corrupt");
    view.key(w, '2', false);
    CHECK(view.mode == 1 && w.results[view.selected].family == "Output");
    pair("output");
    view.key(w, '3', false);
    CHECK(view.tlm && w.results[view.selected].source.empty());
    pair("tlm");
    press(view, w, sweep, 1);
    view.wheel(w, view.layout.drawer.x + 20, view.layout.drawer.y + 70, -10);
    pair("tlm-sweep");
    view.key(w, '1', false);
    press(view, w, guide);
    view.updateState = UpdateView::checking;
    pair("guide");
    view.key(w, '2', false);
    view.updateState = UpdateView::current;
    pair("guide-output");
    view.key(w, '3', false);
    view.updateState = UpdateView::notWritable;
    pair("guide-tlm");
    view.updateState = UpdateView::failed;
    pair("update-failed");
    view.updateVersion = "2.1.4";
    pair("update-ready");
    view.cancel();
    view.updateVersion.clear();
    press(view, w, member, 2);
    pair("cf");
    press(view, w, source);
    pair("cf-stack");
    // Inspect a bias sweep in the same device layout as the frequency sweep.
    Sweep bias;
    bias.columns = {{Role::VG,"VG",{-2,-1,0,1,2}}, {Role::C,"C",{9.9e-11,9.8e-11,9.7e-11,6e-11,4e-11}}};
    w.results[view.selected].analysis = dielectric(bias, w.cohort(view.selected)->geometry);
    pair("cv");
    press(view, w, source);
    pair("cv-collapsed");

    Session session;
    auto& lot = session.cohorts.emplace_back();
    lot.name = "測定ロット · 유전체";
    lot.geometry.widthUm = 100;
    lot.geometry.lengthUm = 10;
    lot.geometry.ci = 40;
    auto& substrate = lot.substrates.emplace_back();
    substrate.name = "基板 Δ";
    auto& sample = substrate.devices.emplace_back();
    sample.name = "試料α · longitudinal device 測定位置１２３４５６７８９";
    sample.files.push_back({"測定.csv", {}, "Transfer", {}});
    Text csv = "SetupTitle,Linear transfer\nMeasurement.Bias,VDS,0.1\nDataName,VG [V],ID [A]\n";
    for (int i = 0; i <= 40; ++i) {
        const double vg = .25 * i;
        csv += "DataValue," + number(vg) + ',' + number(vg >= 2.25 ? 2e-6 * (vg - 2.05) : 1e-10) + '\n';
    }
    Text error;
    CHECK(writeBytes(pathText(data.dir) + "/測定.csv", csv, error));
    view.sessionName = "測定 · 実験ロット１２３４５６７８９.paramex";
    const auto path = pathText(data.dir) + '/' + view.sessionName;
    const auto bytes = writeSession(session, error);
    CHECK(error.empty() && writeBytes(path, bytes, error) && w.load({&path, 1}, error));
    view.selected = 0;
    view.invalidate();
    CHECK(ui::findMetric(w.results.front(), "gm_max", "Forward"));
    pair("linear-unicode");
    CHECK(press(view, w, bound, 1) == StudioAction::edit);
    CHECK(view.commit(w, "8.75", error) && view.editingReason());
    CHECK(std::isfinite(StudioTestAccess::layout(view, w).preview.value));
    pair("linear-unicode-edit");
}
