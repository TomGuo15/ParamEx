#include "detail.h"

namespace px {
using namespace detail;
double fixedDrain(const Sweep& s) {
    const auto* bias = s.get(Role::VD);
    const double recorded = parameter(s, "VDS");
    if (s.meta.contains("VDS") && !positive(std::abs(recorded))) return noMetric;
    if (!bias) return recorded;
    const double median = quantile(*bias,.5);
    const double tolerance = drainTolerance(median);
    for (double v : *bias)
        if (!positive(std::abs(v)) || std::abs(v-median) > tolerance) return noMetric;
    return positive(std::abs(median)) ? median : noMetric;
}

namespace {
size_t nthDistinctVoltage(std::span<const Point> points, size_t n) {
    // Each finite run within a branch is monotone, with repeats in adjacent samples.
    if (points.size() >= n)
        for (size_t i = 0; i < points.size(); ++i)
            if ((i == 0 || points[i].x != points[i - 1].x) && --n == 0) return i;
    return points.size();
}

// Physically eligible points must form one contiguous measured interval.
// A failed row or a leakage crossing splits the candidate rather than bridging it.
template<class Accept>
void intervals(std::span<const Point> points, const Override* w, Accept accept) {
    if (w) {
        if (!validWindow(*w)) return;
        size_t first = points.size(), last = 0;
        for (size_t i = 0; i < points.size(); ++i)
            if (points[i].x >= w->xMin && points[i].x <= w->xMax) {
                first = (std::min)(first, i);
                last = i;
            }
        if (first > last) return;
        auto selected = points.subspan(first, last - first + 1);
        for (auto p : selected) if (!std::isfinite(p.y) || !std::isfinite(p.x)) return;
        accept(selected);
        return;
    }
    for (size_t i = 0; i < points.size();) {
        if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y)) { ++i; continue; }
        size_t end = i + 1;
        while (end < points.size() && std::isfinite(points[end].x) && std::isfinite(points[end].y)) ++end;
        accept(points.subspan(i, end - i));
        i = end;
    }
}

Metric threshold(std::span<const Point> amps, const Text& branch, bool linear, double bias, int polarity,
                 double on, const Override* w, bool strictSat, bool drainRecorded) {
    Metric vt = metric("VT", branch, noMetric, "No consistent on-state window in the measured bias regime.");
    if ((linear || drainRecorded) && !positive(bias)) {
        vt.reason = "A finite, fixed, nonzero drain bias is required.";
        failedReview(vt, w);
        return vt;
    }
    Vector<Point> eligible(amps.begin(), amps.end());
    for (auto& p : eligible)
        p.y = positive(p.y) && (w || p.y >= .1 * on) ? (linear ? p.y : std::sqrt(p.y)) : noMetric;
    struct Candidate { std::span<const Point> points; double span, r2; };
    Vector<Candidate> candidates;
    // Keep candidates from the highest passing rung across all contiguous runs.
    double bestRung = .90, minSpan = 0, maxSpan = 0;
    bool sawKink = false, sawSmooth = false;
    const auto thresholdVoltage = [&](const Fit& f) { return -f.intercept / f.slope - (linear ? polarity * bias / 2 : 0); };
    auto consider = [&](std::span<const Point> pts) {
        if (nthDistinctVoltage(pts,3) == pts.size()) return;
        const auto f = regress(pts);
        if (!(f.slope * polarity > 0)) return;
        const double limit = thresholdVoltage(f);
        const double a = polarity * (pts.front().x - limit), b = polarity * (pts.back().x - limit);
        const bool outside = positive(bias) && (linear ? bias > .25 * std::min(a,b) : bias < std::max(a,b) * (1 - 1e-8));
        if (!w && (!positive(a) || !positive(b) || (outside && (linear || strictSat)))) return;
        bool kink = false;
        if (!linear && pts.size() >= 4) {
            const size_t half = pts.size()/2;
            const double difference = regress(pts.first(half)).slope - regress(pts.last(half)).slope;
            kink = !std::isfinite(difference) || std::abs(difference) > .10 * std::abs(f.slope);
        }
        if (w) {
            vt.value = limit;
            setFit(vt, f, pts, w);
            if (kink) vt.reason += " [kink: half-window slopes differ >10%]";
            if (f.r2 < .98) vt.reason += " [R2 < 0.98]";
            if (outside) vt.reason += linear ? " [outside linear regime]" : " [overdrive > |VDS|]";
            if (!positive(a) || !positive(b)) vt.reason += " [nonpositive overdrive]";
            return;
        }
        if (kink) { sawKink = true; return; }
        sawSmooth = true;
        if (!(f.r2 >= bestRung)) return;
        for (double rung : {.99, .98, .97, .95}) {
            if (rung <= bestRung) break;
            if (f.r2 >= rung) { bestRung = rung; candidates.clear(); break; }
        }
        const double span = std::abs(pts.back().x - pts.front().x);
        minSpan = candidates.empty() ? span : std::min(minSpan, span);
        maxSpan = candidates.empty() ? span : std::max(maxSpan, span);
        candidates.push_back({pts, span, f.r2});
    };
    intervals(eligible, w, [&](std::span<const Point> run) {
        if (w) { consider(run); return; }
        const size_t minPts = run.size() < 12 ? (linear ? 3 : 4) : std::clamp<size_t>(run.size()/5, linear ? 5 : 6, 15);
        for (size_t n = minPts; n <= std::min<size_t>(run.size(), 80); ++n)
            for (size_t i = 0; i + n <= run.size(); ++i) consider(run.subspan(i, n));
    });
    if (!candidates.empty()) {
        const auto* best = &candidates.front();
        double bestScore = 0;
        for (auto& c : candidates) {
            const double score = c.r2 + .003 * ((c.span - minSpan) / std::max(maxSpan - minSpan, 1e-12));
            if (score > bestScore || (score == bestScore && c.span > best->span)) { best = &c; bestScore = score; }
        }
        const auto f = regress(best->points);
        vt.value = thresholdVoltage(f);
        setFit(vt, f, best->points, nullptr);
        if (!strictSat || bestRung < .98) {
            vt.status = "Warn";
            vt.reason = strictSat ? "Moderate on-state linearity (R2 < 0.98)." : "Overdrive exceeds |VDS|; quasi-saturation fit.";
        }
    }
    if (sawKink && !sawSmooth) vt.reason = "Kink in sqrt(|Id|): half-window slopes differ by over 10%.";
    if (!std::isfinite(vt.value)) failedReview(vt, w);
    return vt;
}

Metric subthreshold(std::span<const Point> amps, std::span<const Point> leakage, size_t off, double on, double vt,
                    int polarity, double factor, const Text& branch, const Override* w) {
    Metric ss = metric("SS", branch, noMetric, "No eligible subthreshold window clears the leakage, span and linearity gates.");
    Vector<Point> eligible(amps.begin(), amps.end());
    for (auto& p : eligible) p.y = std::isfinite(p.x) && positive(p.y) ? std::log10(p.y) : noMetric;
    auto clearsFloor = [&](size_t i) {
        return positive(factor) && amps[i].y >= factor * (leakage.empty() ? amps[off].y : leakage[i].y);
    };
    if (w) {
        intervals(eligible, w, [&](std::span<const Point> pts) {
            if (nthDistinctVoltage(pts,3) == pts.size() || std::abs(pts.back().x - pts.front().x) <= 1e-9) return;
            const auto fit = regress(pts);
            if (!(fit.slope * polarity > 0)) return;
            ss.value = 1000 / std::abs(fit.slope);
            setFit(ss, fit, pts, w);
            const size_t first = pts.data() - eligible.data();
            for (size_t i = first; !leakage.empty() && i < first + pts.size(); ++i)
                if (!clearsFloor(i)) { ss.reason += " [leakage-limited]"; break; }
            if (fit.r2 < .98) ss.reason += " [R2 < 0.98]";
        });
        if (!std::isfinite(ss.value)) failedReview(ss, w);
        return ss;
    }
    double floor = -std::numeric_limits<double>::infinity();
    if (leakage.empty() && amps.size() >= 16) {
        Vector<double> logs;
        for (auto p : eligible) if (std::isfinite(p.y)) logs.push_back(p.y);
        if (!logs.empty()) {
            std::ranges::sort(logs);
            const size_t n = std::max<size_t>(1, logs.size()/4);
            floor = .5 + std::min((logs[(n-1)/2] + logs[n/2])/2, std::log10(.05 * on));
        }
    }
    bool leakageLimited = false, enoughQualified = false;
    for (bool anchorVt : {std::isfinite(vt), false}) {
        Vector<Point> masked(eligible);
        size_t kept = 0, beforeLeakage = 0;
        for (size_t i = 0; i < masked.size(); ++i) {
            auto& p = masked[i];
            const bool candidate = std::isfinite(p.y) && polarity * (p.x - amps[off].x) >= 0 &&
                               p.y >= floor && (anchorVt ? polarity * (vt - p.x) >= 0 : amps[i].y <= .1 * on);
            if (candidate) ++beforeLeakage;
            if (candidate && clearsFloor(i)) ++kept; else p.y = noMetric;
        }
        if (kept < 4) {
            leakageLimited |= !leakage.empty() && beforeLeakage >= 4;
            if (!anchorVt) break;
            continue;
        }
        enoughQualified = true;
        double bestSpan = 0;
        for (auto [decades, r2] : {std::pair{1., .99}, {.5, .98}, {.3, .90}}) {
            auto consider = [&](std::span<const Point> pts) {
                if (std::abs(pts.back().x - pts.front().x) <= 1e-9) return;
                auto [lo, hi] = std::minmax_element(pts.begin(), pts.end(), [](Point a, Point b) { return a.y < b.y; });
                const double span = hi->y - lo->y;
                if (span < decades) return;
                const auto fit = regress(pts);
                if (!(fit.slope * polarity > 0 && fit.r2 >= r2)) return;
                const double slope = std::abs(fit.slope), best = std::abs(ss.slope);
                if (std::abs(slope - best) <= 1e-6 * std::max(slope, best)) {
                    if (fit.r2 < ss.r2 || (fit.r2 == ss.r2 && span <= bestSpan)) return;
                } else if (slope < best) return;
                bestSpan = span;
                ss.value = 1000 / slope;
                setFit(ss, fit, pts, nullptr);
            };
            intervals(masked, nullptr, [&](std::span<const Point> run) {
                for (size_t i = 0; i + 3 < run.size(); ++i) {
                    const size_t firstEnd = i + nthDistinctVoltage(run.subspan(i),4);
                    if (firstEnd == run.size()) break;
                    size_t end = firstEnd;
                    while (end + 1 < run.size() && std::abs(run[end].y - run[i].y) < decades) ++end;
                    const size_t limit = std::min(run.size(), std::max(i + 8, end + 3));
                    for (size_t k = firstEnd + 1; k <= limit; ++k) consider(run.subspan(i, k - i));
                }
            });
            if (std::isfinite(ss.value)) {
                if (r2 < .98) { ss.status = "Warn"; ss.reason = "Moderate subthreshold fit (R2 < 0.98)."; }
                return ss;
            }
        }
        if (!anchorVt) break;
    }
    if (leakageLimited && !enoughQualified) ss.reason = "Insufficient leakage-qualified subthreshold points.";
    return ss;
}

struct TurnOn {
    Vector<Point> logId; // Off to on, acquisition samples in their original adjacency.
    double gateAt(double level) const {
        for (size_t i = 1; i < logId.size(); ++i) {
            const auto a = logId[i - 1], b = logId[i];
            if (a.y <= level && level <= b.y && b.y > a.y)
                return a.x + (b.x - a.x) * ((level - a.y) / (b.y - a.y));
        }
        return noMetric;
    }
};

TurnOn branchMetrics(Analysis& a, Vector<Point> amps, Vector<Point> leakage, Text label,
                     const Geometry& g, double bias, bool drainRecorded, std::span<const Override> windows, double factor) {
    TurnOn turn;
    a.curves.push_back({"Id", label, amps});
    if (!leakage.empty()) a.curves.push_back({"Ig", label, leakage});
    Vector<Point> root(amps);
    for (auto& p : root) p.y = std::sqrt(p.y);
    a.curves.push_back({"sqrtId", label, std::move(root)});
    double minI = noMetric, maxI = noMetric;
    size_t off = 0, on = 0;
    for (size_t i = 0; i < amps.size(); ++i) {
        if (!std::isfinite(amps[i].x) || !std::isfinite(amps[i].y)) continue;
        if (!std::isfinite(maxI) || amps[i].y > maxI) { maxI = amps[i].y; on = i; }
        if (positive(amps[i].y) && (!std::isfinite(minI) || amps[i].y < minI)) { minI = amps[i].y; off = i; }
    }
    a.metrics.push_back(metric("Ion", label, positive(maxI) ? maxI : noMetric, positive(maxI) ? "" : "No positive drain current."));
    a.metrics.push_back(metric("Ioff", label, minI, positive(minI) ? "" : "No positive drain current."));
    a.metrics.push_back(metric("Ion/Ioff", label, maxI / minI, positive(minI) ? "" : "No positive off current."));
    const int polarity = amps[on].x > amps[off].x ? 1 : -1;
    bool linear = bias <= 1;
    auto regimeWindow = [&](bool lin) {
        return window(windows, label, lin ?
            std::initializer_list<std::string_view>{"VT", "vt", "lin", "mu_lin", "gm_max"} :
            std::initializer_list<std::string_view>{"VT", "vt", "mu_sat", "K"});
    };
    auto fitRegime = [&](bool lin, const Override* w, bool strictSat = true) {
        return threshold(amps,label,lin,bias,polarity,maxI,w,strictSat,drainRecorded);
    };
    const auto* primary = regimeWindow(linear);
    const auto* alternate = regimeWindow(!linear);
    if (!primary && alternate) linear = !linear;
    const auto* review = primary ? primary : alternate;
    Metric vt;
    if (review && primary != alternate) {
        vt = fitRegime(linear,review);
    } else {
        vt = fitRegime(linear,nullptr);
        if (!std::isfinite(vt.value) && positive(bias)) {
            auto other = fitRegime(!linear,nullptr);
            if (std::isfinite(other.value)) { linear = !linear; vt = std::move(other); }
        }
        if (!std::isfinite(vt.value) && bias > 1.) vt = fitRegime(false,nullptr,false);
        // The shared VT handle reviews the same physical model as the automatic fit.
        if (review) vt = fitRegime(linear,review);
    }
    a.metrics.push_back(vt);
    double gain = resolvedCi(g) * 1e-9 * g.widthUm / g.lengthUm;
    if (!positive(g.widthUm) || !positive(g.lengthUm) || !positive(gain)) gain = noMetric;
    if (linear) {
        addDerived(a, vt, "gm_max", std::abs(vt.slope), "Invalid transconductance.");
        addDerived(a, vt, "mu_lin", std::abs(vt.slope) / (gain * bias), "Positive W, L and Ci required.");
    } else {
        addDerived(a, vt, "K", vt.slope * vt.slope, "Invalid saturation fit.");
        addDerived(a, vt, "mu_sat", 2 * vt.slope * vt.slope / gain, "Positive W, L and Ci required.");
    }
    a.metrics.push_back(subthreshold(amps, leakage, off, maxI, vt.value, polarity, factor, label,
                                     window(windows, label, {"SS","ss"})));
    double von = noMetric;
    for (size_t i = off;; on > off ? ++i : --i) {
        auto p = amps[i];
        const bool valid = std::isfinite(p.x) && positive(p.y);
        if (valid && !std::isfinite(von) && positive(minI) && positive(factor) && p.y >= factor * minI &&
            (leakage.empty() || p.y >= factor * leakage[i].y)) von = p.x;
        turn.logId.push_back({p.x, valid ? std::log10(p.y) : noMetric});
        if (i == on) break;
    }
    a.metrics.push_back(metric("Von", label, von, std::isfinite(von) ? "" : "No resolved turn-on crossing."));
    Curve gm{"gm",label,{}}, mobility{"mu",label,{}}, localSS{"S",label,{}};
    for (size_t i = 0; i < amps.size(); ++i) {
        const auto left = amps[i ? i-1 : i], right = amps[(std::min)(amps.size()-1, i+1)];
        const double dx = right.x - left.x;
        const bool valid = std::isfinite(amps[i].x) && std::isfinite(amps[i].y) &&
            std::isfinite(left.y) && std::isfinite(right.y) && std::isfinite(dx) && dx != 0;
        const double slope = valid ? std::abs((right.y-left.y)/dx) : noMetric;
        gm.points.push_back({amps[i].x, slope});
        const double ds = valid ? (std::sqrt(right.y)-std::sqrt(left.y))/dx : noMetric;
        const double overdrive = polarity * (amps[i].x - vt.value);
        bool inRegime = positive(overdrive) && (linear ? bias <= .25 * overdrive : (!drainRecorded || bias >= overdrive));
        mobility.points.push_back({amps[i].x, valid && inRegime ? (linear ? slope/(gain*bias) : 2*ds*ds/gain) : noMetric});
        const double logSpan = valid && positive(amps[i].y) && positive(left.y) && positive(right.y) ?
            std::log10(right.y) - std::log10(left.y) : noMetric;
        localSS.points.push_back({amps[i].x, std::isfinite(logSpan) && logSpan != 0 ? std::abs(1000*dx/logSpan) : noMetric});
    }
    a.curves.push_back(std::move(gm));
    a.curves.push_back(std::move(mobility));
    a.curves.push_back(std::move(localSS));
    return turn;
}
} // namespace

Analysis transfer(const Sweep& s, const Geometry& g, std::span<const Override> windows, double leakageFactor) {
    Analysis a;
    a.diagnostics = s.diagnostics;
    const auto *vg = s.get(Role::VG), *id = s.get(Role::ID), *ig = s.get(Role::IG);
    if (!vg || !id || vg->empty() || id->empty()) {
        a.diagnostics.push_back("Transfer requires measured VG and ID.");
        a.metrics.push_back(metric("VT", "Forward", noMetric, a.diagnostics.back()));
        return a;
    }
    const size_t rows = (std::max)(vg->size(), id->size());
    const double bias = std::abs(fixedDrain(s));
    Vector<TurnOn> branches;
    size_t start = 0, invalid = 0;
    int direction = 0;
    auto finish = [&](size_t end) {
        Vector<Point> amps, leakage;
        for (size_t i = start; i < end; ++i) {
            const double x = cell(vg,i);
            amps.push_back({x,std::abs(cell(id,i))});
            if (ig) leakage.push_back({x,std::abs(cell(ig,i))});
        }
        Text label = branches.size() % 2 == 0 ? "Forward" : "Reverse";
        if (branches.size() >= 2) label += " " + std::to_string(1 + branches.size()/2);
        a.metrics.push_back(metric("direction", label, static_cast<double>(direction)));
        branches.push_back(branchMetrics(a, std::move(amps), std::move(leakage), std::move(label), g,
                                         bias, s.get(Role::VD) || s.meta.contains("VDS"), windows, leakageFactor));
    };
    size_t previous = 0, plateauStart = 0;
    for (size_t i = 0; i < rows; ++i) {
        const double x = cell(vg,i);
        if (!std::isfinite(x) || !std::isfinite(cell(id,i)) || (ig && !std::isfinite(cell(ig,i)))) ++invalid;
        if (!std::isfinite(x)) continue;
        const double dx = x - cell(vg, previous);
        const int sign = (dx > 0) - (dx < 0);
        if (sign && direction && sign != direction) {
            finish(plateauStart + 1);
            // An instrument may explicitly repeat the endpoint to start its return ramp.
            start = plateauStart == previous ? previous : plateauStart + 1;
        }
        if (sign) { direction = sign; plateauStart = i; }
        previous = i;
    }
    finish(rows);
    invalidRows(a, invalid, "transfer");
    for (size_t i = 1; i < branches.size(); i += 2) {
        auto& f = branches[i-1];
        auto& r = branches[i];
        const double low = (std::max)(f.logId.front().y, r.logId.front().y);
        const double high = (std::min)(f.logId.back().y, r.logId.back().y);
        Vector<double> delta;
        if (high > low) for (int j = 1; j <= 31; ++j) {
            const double level = low + (high - low) * j / 32;
            const double d = r.gateAt(level) - f.gateAt(level);
            if (std::isfinite(d)) delta.push_back(d);
        }
        const bool complete = delta.size() == 31;
        a.metrics.push_back(metric("DeltaVT", i == 1 ? "Pair" : "Pair " + std::to_string(1 + i/2),
            complete ? quantile(delta,.5) : noMetric, complete ? "" : "Branches lack continuous common log-current coverage."));
    }
    return a;
}
} // namespace px
