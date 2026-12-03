#include "detail.h"

namespace px {
using namespace detail;

double resolvedCi(const Geometry& g) {
    if (g.ciSource == "stack" || g.ciSource == "Stack" ||
        (!positive(g.ci) && g.ciSource.empty())) {
        // eps0 = 8.8541878128e-14 F/cm; nm to cm, F to nF.
        return positive(g.epsilonR) && positive(g.thicknessNm)
            ? 885.41878128 * g.epsilonR / g.thicknessNm : noMetric;
    }
    return positive(g.ci) ? g.ci : noMetric;
}

Analysis dielectric(const Sweep& s, const Geometry& g, double referenceHz, std::span<const Override> windows) {
    Analysis a;
    a.diagnostics = s.diagnostics;
    const auto *cap = s.get(Role::C), *freq = s.get(Role::F), *gate = s.get(Role::VG);
    if (!gate) gate = s.get(Role::VD);
    const bool varyingF = freq && !freq->empty() &&
        std::any_of(freq->begin(),freq->end(),[&](double f) { return f != freq->front(); });
    const bool cf = freq && (!gate || varyingF);
    const auto* axis = cf ? freq : gate;
    const auto label = cf ? "C-f" : "C-V";
    const auto* w=window(windows,label,{"Ci"});
    Metric ci = metric("Ci", label, noMetric, "Capacitance and a measured bias or frequency axis are required.");
    Curve trace{cf ? "Cf" : s.get(Role::VG) ? "CV" : "CVd", label, {}};
    if (!axis || !cap || axis->empty() || cap->empty()) {
        a.metrics.push_back(std::move(ci));
        return a;
    }
    size_t bad = 0;
    for (size_t i = 0; i < (std::max)(axis->size(),cap->size()); ++i) {
        const double x = cell(axis,i), c = cell(cap,i);
        if (!std::isfinite(x) || (cf && !positive(x)) || !positive(c)) ++bad;
        trace.points.push_back({x, c});
    }
    invalidRows(a,bad,"capacitance");
    double estimate = noMetric;
    if (w) {
        ci.reason="Reviewed plateau requires three distinct measured axis values with capacitance within 5%.";
        Vector<double> values,axes;
        bool valid=validWindow(*w);
        double peak=0;
        for (auto p:trace.points) {
            if (positive(p.y)) peak=(std::max)(peak,p.y);
            if (p.x>=w->xMin && p.x<=w->xMax) {
                valid=valid && positive(p.y) && (!cf || positive(p.x));
                values.push_back(p.y); axes.push_back(p.x);
            }
        }
        if (cf && gate && !gate->empty())
            for (double bias:*gate) if (bias!=gate->front()) valid=false;
        std::ranges::sort(axes);
        axes.erase(std::unique(axes.begin(),axes.end()),axes.end());
        if (valid && axes.size()>=3) {
            const auto [lo,hi]=std::minmax_element(values.begin(),values.end());
            if (*lo >= (cf ? *hi : peak)/1.05) {
                estimate=quantile(values,.5); ci.n=values.size();
                ci.xMin=axes.front(); ci.xMax=axes.back();
            }
        }
    } else if (cf) {
        ci.reason = "Reference frequency must lie inside a continuous single-bias C-f sweep.";
        bool fixedGate = true;
        if (gate) for (double v : *gate) if (v != gate->front()) fixedGate = false;
        if (fixedGate && positive(referenceHz)) {
            for (size_t i = 0; i < trace.points.size(); ++i) {
                auto b = trace.points[i];
                if (!positive(b.x) || !positive(b.y)) continue;
                if (b.x == referenceHz) { estimate = b.y; ci.xMin = ci.xMax = b.x; ci.n = 1; break; }
                if (i == 0) continue;
                auto p = trace.points[i-1];
                if (!positive(p.x) || !positive(p.y) || (p.x-referenceHz)*(b.x-referenceHz) >= 0) continue;
                estimate = p.y + (b.y-p.y) * std::log(referenceHz/p.x)/std::log(b.x/p.x);
                ci.xMin = (std::min)(p.x,b.x); ci.xMax = (std::max)(p.x,b.x); ci.n = 2;
                break;
            }
        }
    } else {
        ci.reason = "No accumulation plateau at either bias extreme (at least three points within 5%).";
        // Accumulation must be a contiguous high-C plateau at a measured bias extreme.
        // On a double sweep that extreme may occur in the middle of the acquisition.
        double peak = 0, minBias = noMetric, maxBias = noMetric;
        for (auto p : trace.points) if (positive(p.y) && std::isfinite(p.x)) {
            peak = (std::max)(peak,p.y);
            if (!std::isfinite(minBias) || p.x < minBias) minBias = p.x;
            if (!std::isfinite(maxBias) || p.x > maxBias) maxBias = p.x;
        }
        Vector<double> cs, biases;
        auto finish = [&] {
            if (cs.size() < 3 || cs.size() <= ci.n) return;
            std::ranges::sort(biases);
            biases.erase(std::unique(biases.begin(),biases.end()),biases.end());
            if (biases.size() < 3 || (biases.front() != minBias && biases.back() != maxBias)) return;
            estimate = quantile(cs,.5);
            ci.xMin = biases.front(); ci.xMax = biases.back(); ci.n = cs.size();
        };
        for (auto p : trace.points) {
            if (std::isfinite(p.x) && positive(p.y) && p.y >= peak/1.05) {
                cs.push_back(p.y); biases.push_back(p.x);
            } else { finish(); cs.clear(); biases.clear(); }
        }
        finish();
    }
    if (positive(estimate)) {
        if (positive(g.areaCm2)) {
            ci.value = estimate / g.areaCm2 * 1e9;
            ci.status = w ? "Reviewed" : "Auto"; ci.reason = w ? w->reason : "";
        } else ci.reason = "A positive capacitor area in cm2 is required.";
    }
    if (!positive(ci.value)) failedReview(ci,w);
    a.metrics.push_back(std::move(ci));
    a.curves.push_back(std::move(trace));
    return a;
}

Spread spreadFor(std::string_view key) {
    if (key == "Ioff" || key == "Ion/Ioff") return Spread::gsd;
    const std::string_view ratio[] = {"mu_sat","mu_lin","mu0","SS","K","Ion","Ci","RcW","Rsh"};
    return std::find(std::begin(ratio),std::end(ratio),key) != std::end(ratio) ? Spread::cov : Spread::none;
}
Summary summarize(std::string_view key, std::span<const double> values) {
    Summary s;
    const bool logSpread = spreadFor(key) == Spread::gsd;
    const bool ratioSpread = spreadFor(key) == Spread::cov;
    Vector<double> good;
    for (double v : values) {
        if (std::isfinite(v)) good.push_back(v);
        else ++s.rejected;
    }
    s.n = good.size();
    if (!s.n) return s;
    s.mean = mean(good);
    if (s.n >= 2) {
        s.sd = sd(good);
        if (logSpread) s.gsd = gsd(good);
        if (ratioSpread && s.mean > 0) s.cov = 100 * s.sd / s.mean;
    }
    return s;
}
} // namespace px
