#include "studio_fixture.h"
#include "platform/files.h"
#include <chrono>

namespace px::test {
px::Text pathText(const fs::path& p) {
    const auto text = p.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

Fixture::Fixture(bool preview) {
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

Fixture::~Fixture() {
    std::error_code ec;
    fs::remove_all(dir, ec);
}

bool separate(const StudioRect& a, const StudioRect& b) {
    return a.x + a.w <= b.x + .01f || b.x + b.w <= a.x + .01f || a.y + a.h <= b.y + .01f ||
           b.y + b.h <= a.y + .01f;
}

StudioAction click(Studio& view, Workspace& w, float x, float y) {
    const auto action = view.down(w, x, y);
    view.up(w, x, y);
    return action;
}
StudioRect target(Studio& view, Workspace& w, ui::Act act, size_t index) {
    const auto& hits = StudioTestAccess::layout(view,w).targets;
    for (const auto& t : hits)
        if (t.act == act && (index == Text::npos || index == t.index)) return t.r;
    std::fprintf(stderr, "Missing Studio target %d / %zu\n", int(act), index);
    CHECK(false);
    return {};
}
StudioAction press(Studio& view, Workspace& w, ui::Act act, size_t index) {
    auto r = target(view,w,act,index);
    return click(view,w,r.x + r.w / 2,r.y + r.h / 2);
}
} // namespace px::test
