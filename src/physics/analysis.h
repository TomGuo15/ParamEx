#pragma once
#include "../core/numeric.h"
#include "../core/model.h"
#include <span>
#include <string_view>

#ifdef _WINDOWS_
#error Physics must be independent of the Windows SDK
#endif

namespace px {

inline constexpr double noMetric = missing;
inline constexpr double defaultLeakageFactor = 3;

struct Metric {
    std::string_view key; // Physics vocabulary has static storage; branches and reasons are measured or reviewed text.
    Text branch;
    double value = noMetric;
    std::string_view status = "Auto";
    Text reason;
    double xMin = noMetric, xMax = noMetric, r2 = noMetric, slope = noMetric, intercept = noMetric;
    size_t n = 0;
};

struct Curve {
    std::string_view key;
    Text branch;
    Vector<Point> points;
};

struct Analysis {
    Vector<Metric> metrics;
    Vector<Curve> curves;
    Vector<Text> diagnostics;
};

struct TlmInput {
    const Sweep* sweep;
    Geometry geometry;
    Text source;
};

struct Summary {
    size_t n = 0, rejected = 0;
    double mean = noMetric, sd = noMetric, cov = noMetric, gsd = noMetric;
};
enum class Spread { none, cov, gsd };
Spread spreadFor(std::string_view key);

// Ci is nF/cm² throughout the public interface. Voltages are V and currents are A.
double resolvedCi(const Geometry& geometry);
double fixedDrain(const Sweep& sweep);
Analysis dielectric(const Sweep& sweep, const Geometry& geometry, double referenceHz = 1000,
                    std::span<const Override> windows = {});
Analysis transfer(const Sweep& sweep, const Geometry& geometry, std::span<const Override> windows = {},
                  double leakageFactor = defaultLeakageFactor);
Analysis output(const Sweep& sweep, std::span<const Override> windows = {});
Analysis tlm(std::span<const TlmInput> inputs, std::span<const Override> windows = {},
             double leakageFactor = defaultLeakageFactor);
Summary summarize(std::string_view key, std::span<const double> values);

} // namespace px
