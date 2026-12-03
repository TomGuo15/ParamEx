#include "studio_impl.h"

namespace px {
using namespace ui;
namespace {
Str reasonName(Str key) {
    if (key == "VT") return "VT reason";
    if (key == "SS") return "SS reason";
    if (key == "Ci") return "C_{ox} reason";
    return "g_{ds} reason";
}
}
R ui::itemRect(const R& r, BoxOffset b, bool right) {
    return {r.x + (right ? r.w - b.x - b.w : b.x), r.y + b.y, float(b.w), float(b.h)};
}
R ui::insetRect(const R& r, BoxOffset m) {
    return {r.x + m.x, r.y + m.y, r.w - m.x - m.w, r.h - m.y - m.h};
}
void Studio::Impl::stage(Workspace& w) {
    R r = s.layout.stage;
    line(r.x, r.y + 44, r.x + r.w, r.y + 44, edge);
    R body = insetRect(r, {18, 54, 18, 1});
    if (s.selected >= w.results.size()) {
        label(body, "Load files to inspect a measurement.", {13, muted});
        return;
    }
    auto& res = w.results[s.selected];
    if ((!s.tlm && s.mode == 1 && res.family != "Output") || (s.mode == 0 && res.family == "Output")) {
        label(body, "No sweep for this device in this mode.", {13, muted});
        return;
    }
    inspect(w, res, body);
    float x = body.x, y = r.y + 8;
    bool tr = res.family == "Transfer", out = res.family == "Output";
    Str br = branches.empty() ? Str{} : branches[tr ? branchIndex : gate];
    if (tr && branches.empty()) return;
    if (tr || s.tlm) {
        float step = tr ? 55.f : 84.f;
        size_t n = tr ? 3 : 2;
        box({x, y, step * n + 4, 28}, raised, 7);
        for (size_t i = 0; i < n; ++i) {
            Str title = tr ? (i == 0   ? "Forward"
                              : i == 1 ? "Reverse"
                                       : "Both")
                           : (i ? "V_{GS} Sweep" : "Selected V_{GS}");
            size_t index = i;
            if (tr) {
                index = i == 2 ? branches.size() : (branchIndex / 2) * 2 + i;
                if ((i != 2 && index >= branches.size()) || (i == 2 && branches.size() < 2)) continue;
            }
            segment({x + 2 + i * step, y + 2, step, 24}, title, tr ? Act::branch : Act::sweep, index,
                    tr ? (both ? i == 2 : index == branchIndex) : bool(i) == sweep);
        }
        x += step * n + 14;
        if (tr && branches.size() > 2) {
            link({x, y, 62, 28}, "Pair " + std::to_string(branchIndex / 2 + 1) + " ›", Act::branch,
                 ((branchIndex / 2 + 1) * 2) % branches.size());
            x += 66;
        }
        if (s.tlm && !branches.empty()) {
            label({x, y - 2, 108, 16}, branchName(br), {10.5f, muted});
            scrub = {x, y + 13, 76, 15};
            line(x, y + 19, x + 76, y + 19, edge, 3);
            add(Mark::dot, {x + 76.f * gate / std::max<size_t>(1, branches.size() - 1), y + 19, 0, 0},
                colors[accent], 4);
            x += 112;
        }
    } else if (out || res.family == "CV") {
        if (out) {
            Text name = branchName(br);
            R buttonRect{x, y, std::max(100.f, measure.advance(name, 12, true) + 30), 28};
            button(buttonRect, "", Act::gate);
            label(insetRect(buttonRect, {6, 5, 20, 1}), name, {12, shade, true, 1});
            add(Mark::rightChevron, itemRect(buttonRect, {4, 5, 14, 18}, true), colors[shade]);
            x += buttonRect.w + 12;
        } else {
            const bool frequency = isFrequencySweep(res);
            button({x, y, 115, 28}, frequency ? "Use C–f for lot" : "Use C–V for lot", Act::applyCi);
            x += 127;
            if (frequency) {
                label({x, y + 6, 27, 18}, "f_{ref}", {12, muted});
                Text value = fmt(w.referenceHz) + " Hz";
                float fieldW = measure.advance(value, 12, true) + 20;
                button({x + 29, y, fieldW, 28}, value, s.readOnly ? Act::none : Act::edit, size_t(Field::referenceHz));
                x += 41 + fieldW;
            }
        }
    }
    float right = body.x + body.w;
    R bar{x, y, std::min(610.f, right - x), 28};
    reason = {x + 76, y + 3, std::min(440.f, bar.w - 158), 22};
    if (field == Field::reason) {
        plate(bar, mat, edge, 6);
        label({x + 8, y + 6, 68, 18}, Text(reasonName(draft.metric)) + ":", {11.5f, shade, true});
        label({bar.x + bar.w - 76, y + 6, 68, 18}, "Enter · Esc", {11, muted, false, 2});
        return;
    }
    bool resettable = s.tlm && !branches.empty() && w.hasReview(s.selected, {}, br);
    for (const auto& b : bands) resettable |= w.hasReview(s.selected, b.metric, b.branch);
    if (resettable) {
        right -= 90;
        link({right, y, 88, 28}, "Reset windows", Act::reset);
    }
    for (size_t i = 0; i < bands.size(); ++i) {
        const auto& b = bands[i];
        if (w.hasReview(s.selected, b.metric, b.branch)) {
            auto name = reasonName(b.metric);
            float linkW = measure.advance(name, 11.5f, true) + 12;
            right -= linkW;
            link({right, y, linkW, 28}, name, Act::reason, i);
        }
    }
    const char* const transfer[]{"VT", findMetric(res, "gm_max", br) ? "mu_lin" : "mu_sat", "SS", "Ion/Ioff",
                                 "DeltaVT"};
    constexpr const char *output[]{"gds", "ro", "VA", "g_ohmic", "Ron"},
        *contacts[]{"RcW", "Rsh", "2Rc", "LT", "mu0"};
    constexpr const char* capacitance[]{"Ci"};
    const auto* keys = s.tlm ? contacts : out ? output : res.family == "CV" ? capacitance : transfer;
    const Text pair = pairName(branchIndex);
    for (int i = 0; i < (res.family == "CV" ? 1 : 5); ++i) {
        Str key = keys[i];
        auto* m = findMetric(res, key, key == "DeltaVT" ? Str(pair) : br);
        if (!m) continue;
        Text text = Text(metricName(key)) + "  " + fmt(m->value, 3, true);
        Str unit = std::isfinite(m->value) ? metricUnit(key) : Str{};
        if (!unit.empty()) text.append(" ").append(unit);
        float space = measure.advance(text, 11, true) + 18;
        if (x + space > right) break;
        label({x, y + 6, space, 18}, text, {11, primary, true});
        x += space;
    }
}
void Studio::Impl::dropdown() {
    if (menu == Act::none) return;
    constexpr Str openNames[]{"Files or session…", "Folder…"};
    constexpr Str shortcuts[]{"Ctrl+O", "Ctrl+Shift+O"};
    constexpr Str exportNames[]{"Export Bundle", "Export Workbook (.xlsx)", "Export Results (.csv)"};
    bool opening = menu == Act::open;
    const auto count = opening ? std::size(openNames) : std::size(exportNames);
    R r = menuBox;
    if (!opening) r.x += r.w - 202;
    r.w = 202;
    r.y += r.h + 3;
    r.h = float(count) * 26 + 6;
    plate(r, white, edge, 6);
    for (size_t i = 0; i < count; ++i) {
        R a{r.x + 3, r.y + 3 + i * 26, r.w - 6, 26};
        if (a.contains(pointerX, pointerY)) box(a, raised, 4);
        label(insetRect(a, {7, 4, 4, 0}), opening ? openNames[i] : exportNames[i], {12, primary});
        if (opening) label(insetRect(a, {0, 5, 7, 0}), shortcuts[i], {11, muted, false, 2});
        hit(a, Act::choice, i);
    }
}
} // namespace px
