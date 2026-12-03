#include "numeric.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace px {
bool parseNumber(std::string_view text, double& value) {
    constexpr std::string_view whitespace = " \r\n\t";
    auto first = text.find_first_not_of(whitespace);
    if (first == text.npos) return false;
    text = text.substr(first, text.find_last_not_of(whitespace) - first + 1);
    if (text.front() == '+') {
        text.remove_prefix(1);
        if (text.empty() || (text.front() != '.' && (text.front() < '0' || text.front() > '9'))) return false;
    }
    double parsed;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

Text formatNumber(double value, int significantDigits) {
    if (!std::isfinite(value)) return {};
    char buf[48];
    auto result = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::general, significantDigits);
    return result.ec == std::errc{} ? Text(buf, result.ptr) : Text{};
}

Text number(double value) {
    if (!std::isfinite(value)) return {};
    char buf[32];
    auto result = std::to_chars(buf, buf + sizeof buf, value);
    return result.ec == std::errc{} ? Text(buf, result.ptr) : Text{};
}

Text number(double value,Text& error) {
    auto text = number(value);
    if (text.empty() && error.empty()) error = std::isfinite(value) ? "number conversion failed" : "non-finite number";
    return text;
}

Fit regress(std::span<const Point> points, bool origin) {
    Fit fit;
    if (points.size() < 2) return fit;
    double x0 = 0, y0 = 0;
    size_t count = 0;
    for (auto [x,y] : points) {
        if (!std::isfinite(x) || !std::isfinite(y)) return fit;
        ++count;
        x0 += (x-x0)/count;
        y0 += (y-y0)/count;
    }
    if (origin) x0 = y0 = 0;
    double xx = 0, xy = 0, yy = 0;
    for (auto [x,y] : points) {
        xx += (x-x0)*(x-x0);
        xy += (x-x0)*(y-y0);
        yy += (y-y0)*(y-y0);
    }
    if (!(xx > 0)) return fit;
    fit.slope = xy/xx;
    fit.intercept = y0 - fit.slope*x0;
    double rss = 0;
    for (auto [x,y] : points) {
        double residual = (y-y0) - fit.slope*(x-x0);
        rss += residual*residual;
    }
    if (yy > 0) fit.r2 = 1-rss/yy;
    auto parameters = origin ? 1u : 2u;
    if (count > parameters) fit.variance = rss/(count-parameters);
    return fit;
}

double quantile(Vector<double> values, double fraction) {
    if (values.empty() || !(fraction >= 0 && fraction <= 1)) return missing;
    for (double value : values) if (!std::isfinite(value)) return missing;
    std::ranges::sort(values);
    double idx = fraction*(values.size()-1);
    size_t i = static_cast<size_t>(idx);
    return std::lerp(values[i], values[static_cast<size_t>(std::ceil(idx))], idx-i);
}

double mean(std::span<const double> values) {
    double average = 0;
    size_t n = 0;
    for (double value : values) average += (value-average)/++n;
    return n ? average : missing;
}
double sd(std::span<const double> values) {
    if (values.size() < 2) return missing;
    double average = mean(values), sum = 0;
    for (double value : values) sum += (value-average)*(value-average);
    return std::sqrt(sum/(values.size()-1));
}
double gsd(std::span<const double> values) {
    Vector<double> logs;
    for (double value : values) {
        if (!(value > 0)) return missing;
        logs.push_back(std::log(value));
    }
    return std::exp(sd(logs));
}
}
