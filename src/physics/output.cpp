#include "detail.h"

namespace px {
using namespace detail;
namespace {
Metric outputFit(std::span<const Point> points, const Text& label, bool high, const Override* w) {
    Metric m = metric(high ? "gds" : "g_ohmic", label, noMetric,
                      high ? "High-bias fit requires three distinct voltages and a resolved slope." :
                             "Low-bias fit requires three distinct voltages near zero.");
    Vector<Point> fitPoints;
    double maxV = 0;
    double lowX = noMetric, highX = noMetric;
    for (auto p : points) if (std::isfinite(p.x)) maxV = (std::max)(maxV,std::abs(p.x));
    if (w && !validWindow(*w)) { failedReview(m,w); return m; }
    if (!positive(maxV)) return m;
    for (auto p : points) {
        const double vd = std::abs(p.x);
        const bool inside = w ? p.x >= w->xMin && p.x <= w->xMax :
            high ? vd >= .7 * maxV : vd <= (std::min)(.2,.3*maxV);
        if (!inside) continue;
        if (!std::isfinite(p.y)) {
            m.reason = "Non-finite current inside fit window."; failedReview(m,w); return m;
        }
        fitPoints.push_back({vd,p.y});
        if (!std::isfinite(lowX) || p.x < lowX) lowX = p.x;
        if (!std::isfinite(highX) || p.x > highX) highX = p.x;
    }
    if (fitPoints.size() < 3) { failedReview(m,w); return m; }
    std::qsort(fitPoints.data(), fitPoints.size(), sizeof(Point), [](const void* a, const void* b) {
        double x = static_cast<const Point*>(a)->x, y = static_cast<const Point*>(b)->x;
        return (x > y) - (x < y);
    });
    size_t distinct = 0;
    double last = noMetric;
    for (auto p : fitPoints) if (p.x != last) { ++distinct; last = p.x; }
    if (distinct < 3) { failedReview(m,w); return m; }
    const Fit f = regress(fitPoints);
    const bool constant = high && f.slope == 0 && positive(f.intercept) &&
        std::all_of(fitPoints.begin(),fitPoints.end(),[&](Point p) { return p.y == fitPoints.front().y; });
    if (!std::isfinite(f.slope) || (!std::isfinite(f.r2) && !constant) ||
        (high ? f.intercept < 0 : !positive(f.slope))) {
        m.reason = "Unphysical output slope or saturation intercept."; failedReview(m,w); return m;
    }
    m.value = f.slope;
    setFit(m,f,fitPoints,w);
    m.xMin = lowX;
    m.xMax = highX;
    if (constant) {
        if (w) m.reason += " ";
        m.reason += "Constant high-bias current; R2 is undefined.";
    } else if (f.r2 < .98 || (high && f.slope < 0)) {
        if (!w) m.status = "Warn";
        if (w) m.reason += " ";
        m.reason += high ? (f.slope < 0 ? "Negative high-bias differential conductance." : "Weak high-bias linear fit.") :
                           "Low-bias nonlinearity: possible contact crowding.";
    }
    return m;
}
} // namespace

Analysis output(const Sweep& s, std::span<const Override> windows) {
    Analysis a;
    a.diagnostics = s.diagnostics;
    const auto *vd = s.get(Role::VD), *vg = s.get(Role::VG), *id = s.get(Role::ID);
    if (!vd || !id || vd->empty() || id->empty()) {
        a.diagnostics.push_back("Output requires measured VD and ID.");
        a.metrics.push_back(metric("gds","Output",noMetric,a.diagnostics.back()));
        return a;
    }
    FlatMap<double,Vector<Point>> groups;
    Vector<double> steps;
    const double fixedGate = parameter(s,"VGS");
    const bool unlabelled = !vg && !std::isfinite(fixedGate);
    size_t bad = 0;
    const size_t rows = (std::max)(vd->size(),id->size());
    for (size_t i = 0; i < rows; ++i) {
        double gate = vg ? cell(vg,i) : unlabelled ? 0 : fixedGate;
        const Point p{cell(vd,i),std::abs(cell(id,i))};
        if (!std::isfinite(gate) || !std::isfinite(p.x) || !std::isfinite(p.y)) ++bad;
        if (!std::isfinite(gate)) continue;
        groups[gateStep(steps,gate)].push_back(p);
    }
    invalidRows(a,bad,"output");
    if (unlabelled) a.diagnostics.push_back("Gate bias unavailable for output trace.");
    for (auto& [gate,points] : groups) {
        Text label = unlabelled ? "Unspecified gate" : gateLabel(gate);
        const bool pos = std::any_of(points.begin(),points.end(),[](Point p){return p.x > 0;});
        const bool neg = std::any_of(points.begin(),points.end(),[](Point p){return p.x < 0;});
        for (int side = 0; side < (pos && neg ? 2 : 1); ++side) {
            Text branch = label;
            Vector<Point> trace;
            if (pos && neg) {
                branch += side ? " (+VD)" : " (-VD)";
                for (auto p : points) if ((side ? p.x >= 0 : p.x <= 0) || !std::isfinite(p.x)) trace.push_back(p);
            } else trace = points;
            auto low = outputFit(trace,branch,false,window(windows,branch,{"g_ohmic","Ron"}));
            auto high = outputFit(trace,branch,true,window(windows,branch,{"gds","ro","VA","lambda"}));
            a.metrics.push_back(low);
            addDerived(a,low,"Ron",positive(low.value) ? 1/low.value : noMetric,"Unresolved ohmic slope.");
            a.metrics.push_back(high);
            addDerived(a,high,"ro",high.value != 0 ? 1/std::abs(high.value) : noMetric,"Unresolved output conductance.");
            addDerived(a,high,"VA",high.value != 0 ? high.intercept/high.value : noMetric,
                       "Early voltage is unresolved at zero slope.");
            addDerived(a,high,"lambda",positive(high.intercept) ? high.value/high.intercept : noMetric,
                       "Early intercept must be positive.");
            a.curves.push_back({"Output",branch,std::move(trace)});
        }
    }
    return a;
}
} // namespace px
