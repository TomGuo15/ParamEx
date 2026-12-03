#include "studio_impl.h"

namespace px {
using namespace ui;
namespace {
struct PlotSpec {
    const char *key, *other, *metric, *title, *unit;
    double scale;
};
constexpr PlotSpec specs[]{{"sqrtId", "", "VT", "Threshold & Mobility", "√|I_{D}| (µA^{1/2})", 1e3},
                           {"Id", "Ig", "SS", "Subthreshold & Leakage", "|I_{D}| (A)", 1},
                           {"RtotW", "", "Rsh", "Length fit", "R_{tot}·W (Ω·cm)", 1},
                           {"RcW", "mu0", "", "Gate-bias sweep", "R_{c}·W (Ω·cm)", 1},
                           {"Output", "", "gds", "Output characteristics", "|I_{D}| (µA)", 1e6},
                           {"TlmGateId", "TlmDrainId", "", "Input sweep", "|I_{D}| (µA)", 1e6},
                           {"CV", "Cf", "Ci", "Capacitance plateau", "C (pF)", 1e12},
                           {"Id", "gm", "VT", "Threshold & Mobility", "|I_{D}| (µA)", 1e6}};
constexpr Ink spectrum[]{accent, shade, green, red, violet, warnInk};
double step(Range r, int divisions) {
    double raw = (r.hi - r.lo) / divisions, decade = std::pow(10., std::floor(std::log10(raw))), f = raw / decade;
    return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10) * decade;
}
} // namespace
void Studio::Impl::inspect(Workspace& w, const Result& res, R r) {
    bool tr = res.family == "Transfer", length = res.family == "TLM" && res.source.empty();
    Str branch = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    if (res.analysis.curves.empty()) {
        label(r,
              res.analysis.diagnostics.empty() ? Text("No measured curve available.")
                                               : diagnosticText(res.analysis.diagnostics.front()),
              {12, muted});
        return;
    }
    if (tr || length) {
        r.w = (r.w - 18) / 2;
        chart(res, r, tr ? Plot::threshold : Plot::length, branch);
        r.x += r.w + 18;
        chart(res, r, tr ? Plot::log : Plot::contact, branch);
    } else {
        const Geometry* geom = nullptr;
        if (res.family == "CV") {
            if (auto* c = w.cohort(s.selected)) geom = &c->geometry;
            if (auto* d = w.device(s.selected); d && std::isfinite(d->geometry.areaCm2)) geom = &d->geometry;
        }
        chart(res, r,
              res.family == "Output" ? Plot::output
              : res.family == "CV"   ? Plot::cv
                                     : Plot::input,
              branch, geom);
    }
}
void Studio::Impl::chart(const Result& res, R r, Plot kind, Str branch, const Geometry* geom) {
    if (kind == Plot::threshold && findMetric(res, "gm_max", branch)) kind = Plot::linear;
    const auto& spec = specs[int(kind)];
    bool log = kind == Plot::log, out = kind == Plot::output, length = kind == Plot::length;
    bool secondary = kind == Plot::contact || kind == Plot::linear, cv = kind == Plot::cv;
    bool normalized = cv && geom && geom->areaCm2 > 0;
    double mult = normalized ? 1e9 / geom->areaCm2 : spec.scale;
    auto ordinate = [&](double y) { return log ? (y > 0 ? std::log10(y) : missing) : y * mult; };
    const auto* m = findMetric(res, spec.metric, branch);
    const Curve* measured = nullptr;
    auto visible = [&](const Curve& c) {
        if (c.key != spec.key && c.key != spec.other && !(cv && c.key == "CVd")) return false;
        return out || cv || kind == Plot::contact || kind == Plot::input || c.branch == branch ||
               (both && !length && c.key == spec.key && branches.size() > 1 &&
                c.branch == branches[std::min(branchIndex ^ 1, branches.size() - 1)]);
    };
    Range xr, yr[2];
    bool hasOther = false;
    for (auto& c : res.analysis.curves)
        if (visible(c)) {
            const bool frequency = c.key == "Cf";
            if (!measured || (c.key == spec.key && c.branch == branch)) measured = &c;
            hasOther |= c.key == spec.other;
            auto& range = yr[secondary && c.key == spec.other];
            for (auto p : c.points) {
                if (frequency && !(p.x > 0 && std::isfinite(p.x))) continue;
                xr.add(p.x);
                range.add(ordinate(p.y));
            }
        }
    const bool frequency = measured && measured->key == "Cf";
    const char* title = frequency ? "Capacitance–frequency" : spec.title;
    const float titleW = measure.layout(title, 13, true).advance + 1;
    label({r.x, r.y + 3, titleW, 20}, title, {13, primary, true});
    if (!measured) {
        label({r.x, r.y + 32, r.w, 22}, "No curve for this selection.", {12, muted});
        return;
    }
    if (length) {
        xr.add(0);
        if (m) yr[0].add(m->intercept);
    }
    if (m && m->key == "VT" && std::isfinite(m->value)) {
        xr.add(m->value);
        yr[0].add(0);
    }
    if (frequency && !std::isfinite(xr.lo)) {
        label({r.x, r.y + 32, r.w, 22}, "No positive measured frequencies.", {12, muted});
        return;
    }
    if (!frequency) xr.finish();
    double left = m && std::isfinite(m->xMin) ? m->xMin : xr.lo;
    double right = m && std::isfinite(m->xMax) ? m->xMax : xr.hi;
    if (frequency) {
        xr.lo = std::floor(std::log10(xr.lo));
        xr.hi = std::ceil(std::log10(xr.hi));
        if (xr.lo == xr.hi) {
            --xr.lo;
            ++xr.hi;
        }
    }
    bool editing = m && draft.metric == m->key && draft.branch == m->branch &&
                   (field == Field::reason || (dragMoved && dragging == static_cast<int>(bands.size())));
    if (editing) {
        left = draft.xMin;
        right = draft.xMax;
    }
    // Include extrapolated Output fit endpoints without letting steep Transfer fits distort log or zero-based scales.
    const Metric* fit = editing ? &preview : m;
    if (out && fit && std::isfinite(fit->value)) {
        auto include = [&](double v) { yr[0].add((fit->slope * std::abs(v) + fit->intercept) * mult); };
        include(xr.lo);
        include(xr.hi);
        if (xr.lo < 0 && xr.hi > 0) include(0);
    }
    const bool marker = frequency && left == right;
    const char* unit = frequency ? " Hz" : " V";
    const auto boundWidth = [&](double v, bool upperBound) {
        return measure.layout(boundValue(v) + (upperBound ? unit : ""), 11, false).advance + 4;
    };
    R chip{};
    float lowerW = 0, upperW = 0, arrowW = 0, qualityW = 0;
    float headerRight = r.x + r.w, legendY = r.y, legendX = r.x + titleW + 11;
    if (m && !length) {
        lowerW = marker ? 0 : boundWidth(left, false);
        upperW = boundWidth(right, true);
        arrowW = marker ? 0 : measure.layout(" → ", 11, false).advance;
        if (!cv)
            qualityW = std::max(measure.advance("R² 0.9999", 10),
                                measure.advance(quality(editing ? preview.r2 : m->r2), 10)) + 9;
        chip.w = lowerW + arrowW + upperW + qualityW + 8;
        chip.x = headerRight - chip.w;
        chip.y = r.y;
        chip.h = 24;
        if (chip.x < legendX) {
            chip.y += 24;
            legendY = chip.y + 24;
            legendX = r.x;
        } else
            headerRight = chip.x - 5;
    }
    auto legend = [&](Str name, Ink ink, bool dashed, size_t series = Str::npos) {
        const bool active = series != Str::npos && series == gate;
        float labelW = measure.advance(name, 10.5f, active) + 1;
        if (legendX + 13 + labelW > headerRight) {
            legendY += 24;
            legendX = r.x;
            headerRight = r.x + r.w;
        }
        float center = legendY + 12;
        if (series != Str::npos) {
            R target{legendX - 2, legendY + 1, labelW + 17, 21};
            if (target.contains(pointerX, pointerY)) box(target, selectedFill, 4);
            hit(target, Act::gateStep, series);
        }
        line(legendX, center, legendX + (dashed ? 4 : 10), center, ink, 1.8f);
        if (dashed) line(legendX + 6, center, legendX + 10, center, ink, 1.8f);
        label({legendX + 13, center - 8, labelW, 18}, name, {10.5f, muted, active});
        legendX += 13 + labelW + 10;
    };
    if (out) {
        // Keep at most two legend rows. Stepping the gate moves to the page containing that series.
        float widest = 1;
        for (auto name : branches) widest = std::max(widest, measure.advance(branchName(name), 10.5f, true) + 24);
        const auto pageSize = std::max<size_t>(1, static_cast<size_t>(std::max(0.f, headerRight - legendX) / widest) +
                                                      static_cast<size_t>(r.w / widest));
        const size_t first = gate / pageSize * pageSize;
        for (size_t j = first; j < std::min(first + pageSize, branches.size()); ++j)
            legend(branchName(branches[j]), spectrum[j % std::size(spectrum)], false, j);
    } else if (log || kind == Plot::threshold || kind == Plot::linear) {
        legend(kind == Plot::threshold ? "√|I_{D}|" : "|I_{D}|", branch.starts_with("Reverse") ? deep : accent, false);
        if (kind == Plot::linear && hasOther) legend("g_{m}", green, false);
        if (log && hasOther) legend("|I_{G}|", gray, true);
        if (!log) legend("Fit", red, true);
    }
    const float unitY = legendY + 25;
    R frame{r.x + 48, unitY + 19, r.w - 48 - (secondary ? 55 : 10), r.y + r.h - 46 - (unitY + 19)};
    auto x = [&](double v) { return frame.x + float(xr.f(v)) * frame.w; };
    auto y = [&](double v, int axis) { return frame.y + frame.h - float(yr[axis].f(v)) * frame.h; };
    for (int axis = 0; axis <= (secondary ? 1 : 0); ++axis) {
        Range& a = yr[axis];
        a.finish();
        double dy = log ? std::max(1., std::ceil((a.hi - a.lo) / 4)) : step(a, 4);
        a.lo = std::floor(a.lo / dy) * dy;
        a.hi = std::ceil(a.hi / dy) * dy;
        for (int i = 0; i < 10; ++i) {
            double v = a.lo + i * dy;
            if (v > a.hi + dy * .001) break;
            float py = y(v, axis);
            if (!axis) line(frame.x, py, frame.x + frame.w, py, grid);
            auto t = fmt(std::abs(v) < dy * 1e-10 ? 0 : v);
            if (log) t = "10^{" + t + "}";
            float tickW = std::max(52.f, measure.advance(t, 10.5f) + 2);
            label({axis ? frame.x + frame.w + 3 : frame.x - 4 - tickW, py - 7, tickW, 17}, t,
                  {10.5f, secondary ? (axis ? green : accent) : muted, false, axis ? 0 : 2});
        }
    }
    double dx = frequency ? std::max(1., std::ceil((xr.hi - xr.lo) / 8)) : step(xr, 5);
    float lastLabelEnd = r.x - 1;
    for (int i = 0; i < 10; ++i) {
        double v = (std::ceil(xr.lo / dx) + i) * dx;
        if (v > xr.hi) break;
        line(x(v), frame.y, x(v), frame.y + frame.h, grid);
        auto t = frequency ? "10^{" + std::to_string(static_cast<int>(v)) + "}" : fmt(v);
        float tw = measure.advance(t, 10.5f) + 2;
        float tx = std::clamp(x(v) - tw / 2, r.x, r.x + r.w - tw);
        if (tx >= lastLabelEnd) {
            label({tx, frame.y + frame.h + 11, tw, 17}, t, {10.5f, muted, false, 1});
            lastLabelEnd = tx + tw + 3;
        }
    }
    label({r.x, unitY, r.w, 18}, normalized ? "C_{ox} (nF/cm²)" : spec.unit, {10.5f, secondary ? accent : muted});
    if (secondary)
        label({r.x, unitY, r.w, 18}, kind == Plot::linear ? "g_{m} (µS)" : "µ_{0} (cm²/V·s)",
              {10.5f, green, false, 2});
    label({frame.x, frame.y + frame.h + 28, frame.w, 18},
          length                                 ? "L (µm)"
          : out || measured->key == "TlmDrainId" || measured->key == "CVd" ? "V_{DS} (V)"
          : frequency                            ? "f (Hz)"
                                                 : "V_{GS} (V)",
          {11, muted, false, 1});
    border(frame, edge);
    int idx = -1;
    if (m && !length) {
        auto& b = bands.emplace_back();
        idx = int(bands.size() - 1);
        b.frame = frame;
        b.lo = xr.lo;
        b.hi = xr.hi;
        b.left = left;
        b.right = right;
        b.metric = m->key;
        b.branch = m->branch;
        b.slope = cv || !std::isfinite(m->value) ? missing : m->slope;
        b.intercept = m->intercept;
        b.value = m->value;
        b.yLo = yr[0].lo;
        b.yHi = yr[0].hi;
        b.scale = mult;
        b.absX = out;
        b.logFrequency = frequency;
        for (auto p : measured->points)
            if (std::isfinite(p.x) && (!frequency || p.x > 0)) b.samples.push_back(p.x);
        std::ranges::sort(b.samples);
        add(Mark::window, frame, std::isfinite(m->xMin) || field == Field::reason ? colors[accentBg] : 0, 0, idx);
        plate(chip, mat, edge, 6);
        for (int side = marker ? 1 : 0; side < 2; ++side) {
            R bound{chip.x + 4 + (side ? lowerW + arrowW : 0), chip.y + 3, side ? upperW : lowerW, 19};
            add(Mark::boundText, bound, colors[shade], 11, idx * 2 + side, side ? unit : "");
            hit(bound, Act::bound, idx * 2 + side);
        }
        if (!marker) label({chip.x + 4 + lowerW, chip.y + 3, arrowW, 18}, "→", {11, shade, false, 1});
        if (!cv) {
            float separator = chip.x + chip.w - qualityW - 3;
            line(separator, chip.y + 4, separator, chip.y + 20, edge);
            add(Mark::fitText, {separator + 3, chip.y + 4, qualityW - 5, 18}, colors[muted], 10, idx, quality(m->r2));
        }
    } else if (m)
        label({r.x + r.w - 82, r.y + 3, 80, 20}, quality(m->r2), {11, shade, false, 2});
    add(Mark::clip, frame);
    size_t j = 0;
    for (auto& c : res.analysis.curves)
        if (visible(c)) {
            bool other = c.key == spec.other;
            auto& tr = traces.emplace_back();
            tr.dashed = log && other;
            tr.dots = length || c.points.size() == 1;
            for (auto p : c.points) {
                double axisX = frequency ? (p.x > 0 ? std::log10(p.x) : missing) : p.x;
                tr.points.push_back({x(axisX), y(ordinate(p.y), secondary && other)});
            }
            Color ink = colors[out                             ? spectrum[j++ % std::size(spectrum)]
                               : tr.dashed                     ? gray
                               : secondary && other            ? green
                               : branch.starts_with("Reverse") ? deep
                                                               : accent];
            if (both && !s.tlm && !out && !cv && c.branch != branch) ink = 0x50001163;
            add(Mark::trace, {}, ink, tr.dots ? 3.f : 2.f, int(traces.size() - 1));
        }
    if (idx >= 0)
        add(Mark::fit, frame, colors[red], 0, idx);
    else if (length && m && std::isfinite(m->value)) {
        auto& tr = traces.emplace_back();
        tr.dashed = true;
        for (double v : {xr.lo, xr.hi}) tr.points.push_back({x(v), y(m->slope * v + m->intercept, 0)});
        add(Mark::trace, {}, colors[red], 1.6f, int(traces.size() - 1));
    }
    add(Mark::endClip, {});
}
} // namespace px
