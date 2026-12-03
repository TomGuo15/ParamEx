#include "studio_fixture.h"
#include "platform/surface.h"

using namespace px;
using namespace px::test;

namespace {
struct Frame {
    Studio view;
    Workspace& work;
};

void draw(Painter& p, float w, float h, void* ctx) {
    auto& f = *static_cast<Frame*>(ctx);
    f.view.resize(w, h);
    f.view.paint(p, f.work);
}
} // namespace

void render_previews(const std::filesystem::path& dir) {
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
