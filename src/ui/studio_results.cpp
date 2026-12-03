#include "studio_impl.h"

namespace px {
using namespace ui;
void Studio::Impl::drawer(Workspace& w) {
    R r = s.layout.drawer;
    const bool tr = s.mode == 0, out = s.mode == 1;
    const Result* active = s.selected < w.results.size() ? &w.results[s.selected] : nullptr;
    Str branch = branches.empty() ? (tr ? Str("Forward") : Str{}) : branches[tr ? branchIndex : gate];
    const Text pair = pairName(branchIndex);
    Str family = tr ? "Transfer" : out ? "Output" : "TLM";
    // A corrupt file has no bias of its own. Keep the comparable devices' summary visible.
    const Result* reference = active;
    if (s.tlm && active && !active->source.empty()) {
        for (const auto& group : w.results)
            if (group.family == "TLM" && group.source.empty() && group.cohort == active->cohort &&
                group.substrate == active->substrate) {
                reference = &group;
                for (const auto& curve : group.analysis.curves)
                    if (curve.key == "RtotW") {
                        branch = curve.branch;
                        break;
                    }
                break;
            }
    } else if (active && (active->family != family || active->analysis.metrics.empty()))
        for (auto& a : w.results)
            if (a.family == family && a.cohort == active->cohort && !a.analysis.metrics.empty()) {
                reference = &a;
                break;
            }
    const char* transfer[]{
        "Device", "VT",  "Von",      active && findMetric(*active, "gm_max", branch) ? "mu_lin" : "mu_sat",
        "SS",     "Ion", "Ion/Ioff", "DeltaVT"};
    constexpr const char* drain[]{"Device", "V_{GS}", "g_ohmic", "Ron", "gds", "ro", "VA", "lambda"};
    constexpr const char* group[]{"Group", "V_{GS}", "2Rc", "Rc", "RcW", "Rsh", "LT", "mu0"};
    const auto* keys = tr ? transfer : out ? drain : group;
    float widths[9]{}, xs[9]{};
    widths[0] = std::min(156.f, r.w * .18f);
    widths[8] = std::min(136.f, r.w * .15f);
    constexpr float weights[]{.91f, .91f, 1.16f, 1.04f, .94f, 1.16f, .88f};
    for (int i = 1; i <= 7; ++i) widths[i] = (r.w - widths[0] - widths[8]) * weights[i - 1] / 7;
    xs[0] = r.x;
    for (int i = 1; i < 9; ++i) xs[i] = xs[i - 1] + widths[i - 1];
    auto cell = [&](int i, float y, Str value, float size, Ink ink, bool bold = false) {
        float pad = i == 0 ? 10.f : 3.f, gap = i == 7 ? 12.f : 3.f; // keep the last value clear of Status
        const float available = widths[i] - pad - gap;
        if (measure.advance(value, size, bold) > available) size = std::min(size, 9.f);
        float used = measure.advance(value, size, bold);
        if (used > available) size *= (available - 1) / used;
        label({xs[i] + pad, y, available, 21}, value, {size, ink, bold, i && i < 8 ? 2 : 0});
    };
    add(Mark::fill, {r.x, r.y, r.w, 31}, 0xf7fafb);
    line(r.x, r.y, r.x + r.w, r.y, edge);
    for (int i = 0; i < 8; ++i) {
        Str key = keys[i];
        Text title(metricName(key));
        Str unit = key == "Ion" ? "µA" : key.starts_with("mu") ? "cm²/V·s" : metricUnit(key);
        if (!unit.empty()) title.append(" (").append(unit).append(")");
        cell(i, r.y + 8, title, r.w < 850 ? 9.2f : 11, muted);
    }
    cell(8, r.y + 8, "Status", 11, muted);
    float top = r.y + 31, bottom = r.y + r.h - 34;
    tableCapacity = std::max(0, int((bottom - top) / 32));
    int count = 0, accepted = 0, rejected = 0;
    const Result* last = nullptr;
    bool usable = false;
    for (size_t i = 0; i < w.results.size(); ++i) {
        auto& a = w.results[i];
        if (a.family != family || (s.tlm && !a.source.empty())) continue;
        const auto* device = w.device(i);
        State st = status(a);
        bool inScope = !reference || ((a.condition == reference->condition || a.analysis.metrics.empty()) &&
                                      a.cohort == reference->cohort);
        if (inScope) {
            if (!last || !sameDevice(a, *last)) {
                last = &a;
                usable = false;
                ++rejected;
            }
            if (!usable && st != State::error) {
                usable = true;
                --rejected;
                ++accepted;
            }
        }
        auto row = [&](Str br, size_t series) {
            int pos = count++ - tableScroll;
            if (pos < 0 || pos >= tableCapacity) return;
            float y = top + 32 * pos;
            R rect{r.x, y, r.w, 32};
            if (&a == active && (tr || gate == series)) box(rect, selectedFill);
            line(r.x, y + 32, r.x + r.w, y + 32, grid);
            hit(rect, Act::row, i);
            targets.back().series = series;
            cell(0, y + 7, middle(measure, s.tlm ? a.substrate : a.device, widths[0] - 13, 12, &a == active),
                 12, st == State::error ? muted : primary, &a == active);
            Str pill = st == State::error ? "No valid data" : "";
            if (st == State::error && a.analysis.metrics.empty() && a.source.ends_with(".xlsx")) {
                Str problem = a.analysis.diagnostics.empty() ? Str{} : a.analysis.diagnostics.front();
                pill = problem.find("SHA-256") != Str::npos ? "Source mismatch"
                       : problem.starts_with("Cannot open missing file") ? "Missing file"
                       : problem.starts_with("Cannot open ") ? "Cannot open file"
                                                            : "Corrupt workbook";
            }
            Text detail;
            for (int k = 1; k <= 7; ++k) {
                Str key = keys[k];
                if (!tr && k == 1) {
                    Text name = branchName(br);
                    if (name.starts_with("V_{GS} = ")) name.erase(0, 9);
                    if (name.ends_with(" V")) name.resize(name.size() - 2);
                    cell(k, y + 7, name, 12, primary);
                    continue;
                }
                auto* m = findMetric(a, key, key == "DeltaVT" ? Str(pair) : br);
                cell(k, y + 7, fmt(m ? m->value * (key == "Ion" ? 1e6 : 1) : missing, 3, true), r.w < 850 ? 10.f : 12.f,
                     primary);
                if (m && m->key == "SS" && m->status == "Err")
                    pill = m->reason.starts_with("Insufficient leakage-qualified") ? "SS leakage-limited" : "SS rejected";
                if (m && m->status == "Reviewed" && device)
                    for (auto& review : device->overrides)
                        if (matchesReview(review, a, key, m->branch)) {
                            detail = "Reviewed · " + review.reason;
                            pill = detail;
                            break;
                        }
            }
            badge({xs[8] + 3, y + 7, widths[8] - 13, 18}, st, pill);
        };
        if (tr)
            row(branch, 0);
        else {
            size_t n = 0;
            for (auto& c : a.analysis.curves)
                if (c.key == (out ? "Output" : "RtotW")) {
                    if (out || sweep || c.branch == branch) row(c.branch, n);
                    ++n;
                }
            if (!n) row({}, 0);
        }
    }
    tableScroll = std::clamp(tableScroll, 0, std::max(0, count - tableCapacity));
    if (count > tableCapacity && tableCapacity) {
        float unit = 32.f * tableCapacity / count;
        box({r.x + r.w - 3, top + tableScroll * unit, 2.5f, tableCapacity * unit}, edge, 1);
    }
    add(Mark::fill, {r.x, bottom, r.w, 34}, 0xf6f9fb);
    line(r.x, bottom, r.x + r.w, bottom, edge);
    float footerSize = r.w < 850 ? 9.f : 10.5f;
    Text counts = "Overall (n = " + std::to_string(accepted) + ", " + std::to_string(rejected);
    Text total = counts + " rejected)";
    if (measure.advance(total, footerSize, true) > widths[0] - 13) total = counts + " rej.)";
    if (measure.advance(total, footerSize, true) > widths[0] - 13) footerSize = 9.f;
    cell(0, bottom + 9, total, footerSize, muted, true);
    if (!reference) return;
    auto averages = deviceAverages(w.results);
    for (int k = tr ? 1 : 2; k <= 7; ++k) {
        Str key = keys[k];
        Vector<double> values;
        for (auto& d : averages)
            if (d.result->cohort == reference->cohort && d.result->family == family &&
                d.result->condition == reference->condition && d.metric->key == key &&
                d.metric->branch == (key == "DeltaVT" ? Str(pair) : branch))
                values.push_back(d.value * (key == "Ion" ? 1e6 : 1));
        auto stat = summarize(key, values);
        Text value = fmt(stat.mean, 3, true), spread;
        bool zero = stat.sd < 1e-12 * std::abs(stat.mean);
        if (std::isfinite(stat.gsd))
            spread = " ×" + fmt(stat.gsd, 3, true);
        else if (std::isfinite(stat.cov))
            spread = " ± " + fmt(zero ? 0 : stat.cov, 3) + "%";
        else if ((key == "VT" || key == "Von" || key == "DeltaVT") && std::isfinite(stat.sd))
            spread = " ± " + fmt(zero ? 0 : stat.sd, 2, true);
        float sz = r.w < 850 ? 9 : 10.5f, gap = k == 7 ? 12.f : 3.f;
        const float available = widths[k] - 1 - gap;
        if (measure.advance(value, sz, true) > available) sz = 9;
        float valW = measure.advance(value, sz, true);
        if (valW > available) sz *= (available - 1) / valW;
        float sw = spread.empty() ? 0 : measure.advance(spread, sz) + 3;
        if (sw && measure.advance(value, sz, true) + sw + 3 > available) {
            cell(k, bottom + 2, value, sz, primary, true);
            cell(k, bottom + 16, spread, sz, muted);
            continue;
        }
        label({xs[k] + 1, bottom + 9, available - sw, 21}, value, {sz, primary, true, 2});
        if (sw > 0) label({xs[k] + widths[k] - gap - sw, bottom + 9, sw, 21}, spread, {sz, muted, false, 2});
    }
}
} // namespace px
