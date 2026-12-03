#pragma once
#include "analysis.h"
#include <algorithm>
#include <cmath>

namespace px::detail {

inline bool positive(double value) { return std::isfinite(value) && value > 0; }
inline double drainTolerance(double bias) { return (std::max)(.002,.001*std::abs(bias)); }
inline double cell(const Vector<double>* column, size_t index) {
    return column && index < column->size() ? (*column)[index] : noMetric;
}
inline double parameter(const Sweep& s, const char* key) {
    auto found = s.meta.find(key);
    if (found == s.meta.end()) return noMetric;
    double v = noMetric;
    return parseNumber(found->second,v) ? v : noMetric;
}
inline Text gateLabel(double gate) {
    // Saved Output and TLM overrides use this label as their branch identifier.
    auto label = formatNumber(gate, 15);
    double parsed;
    if (!parseNumber(label, parsed) || parsed != gate) label = formatNumber(gate, 17);
    return "VGS=" + label + " V";
}
// Reuse one measured step across drain samples and across devices in a length series.
inline double gateStep(Vector<double>& steps, double gate) {
    auto next = std::lower_bound(steps.begin(),steps.end(),gate);
    if (next != steps.begin() && gate - next[-1] <= .002 &&
        (next == steps.end() || gate - next[-1] <= *next - gate)) return next[-1];
    if (next != steps.end() && *next - gate <= .002) return *next;
    steps.emplace(next,gate);
    return gate;
}

inline Metric metric(std::string_view key, std::string_view branch, double value, std::string_view reason = {}) {
    Metric m;
    m.key = key;
    m.branch = branch;
    m.value = value;
    m.reason = reason;
    if (!std::isfinite(value)) m.status = "Err";
    return m;
}
inline void addDerived(Analysis& a, const Metric& fit, const char* key, double value, const char* failure) {
    auto m = fit;
    m.key = key;
    m.value = value;
    if (!std::isfinite(value)) {
        m.status = "Err";
        if (std::isfinite(fit.value) || m.reason.empty()) m.reason = failure;
    }
    a.metrics.push_back(std::move(m));
}
inline const Override* window(std::span<const Override> windows, std::string_view group,
                              std::initializer_list<std::string_view> keys) {
    for (const auto& w : windows)
        if (w.branch == group && std::find(keys.begin(), keys.end(), w.metric) != keys.end()) return &w;
    return nullptr;
}
inline bool validWindow(const Override& w) {
    return w.reason.find_first_not_of(" \t\r\n") != Text::npos &&
           std::isfinite(w.xMin) && std::isfinite(w.xMax) && w.xMin < w.xMax;
}
inline void setFit(Metric& m, const Fit& f, std::span<const Point> points, const Override* w) {
    const auto [low, high] = std::minmax_element(points.begin(), points.end(),
        [](Point a, Point b) { return a.x < b.x; });
    m.xMin = low->x;
    m.xMax = high->x;
    m.slope = f.slope;
    m.intercept = f.intercept;
    m.r2 = f.r2;
    m.n = points.size();
    m.status = w ? "Reviewed" : "Auto";
    m.reason = w ? w->reason : "";
}
inline void failedReview(Metric& m, const Override* w) {
    if (!w) return;
    m.xMin = w->xMin;
    m.xMax = w->xMax;
    if (!w->reason.empty()) m.reason += " (review: " + w->reason + ")";
    if (!validWindow(*w)) m.reason = "Reviewed window requires finite ordered bounds and a reason.";
}
inline void invalidRows(Analysis& a, size_t count, const char* kind) {
    if (count) a.diagnostics.push_back(std::to_string(count) + " invalid " + kind + " row(s).");
}
} // namespace px::detail
