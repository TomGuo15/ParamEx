#include "numeric.h"
#include <algorithm>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <locale.h>
#include <cmath>

namespace px {
namespace {
struct NumericLocale {
    _locale_t handle=_create_locale(LC_NUMERIC,"C");
    ~NumericLocale() { if (handle) _free_locale(handle); }
};
const NumericLocale cLocale;
}
bool parseNumber(std::string_view text, double& value) {
    auto first = text.find_first_not_of(" \r\n\t");
    if (first == text.npos) return false;
    text = text.substr(first, text.find_last_not_of(" \r\n\t") - first + 1);
    if (text.find_first_not_of("0123456789+-eE.")!=text.npos) return false;
    char local[96];
    Text longText;
    const char* begin;
    if (text.size()<sizeof local) {
        text.copy(local,text.size()); local[text.size()]='\0'; begin=local;
    } else { longText.assign(text); begin=longText.c_str(); }
    char* end=nullptr;
    errno=0;
    double parsed=_strtod_l(begin,&end,cLocale.handle);
    if (end!=begin+text.size() || !std::isfinite(parsed) || (parsed==0 && errno==ERANGE)) return false;
    value = parsed;
    return true;
}

Text formatNumber(double value,int significantDigits) {
    if (!std::isfinite(value)) return {};
    char buf[48];
    int n=_snprintf_s_l(buf,sizeof buf,_TRUNCATE,"%.*g",cLocale.handle,significantDigits,value);
    if (n<0) return {};
    return {buf, static_cast<size_t>(n)};
}
Text number(double value) {
    auto text=formatNumber(value,15);
    return _strtod_l(text.c_str(),nullptr,cLocale.handle)==value ? text : formatNumber(value,17);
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

void sortValues(std::span<double> values) {
    if (values.size() < 2) return;
    std::qsort(values.data(), values.size(), sizeof(double), [](const void* a, const void* b) {
        double x = *static_cast<const double*>(a), y = *static_cast<const double*>(b);
        return (x > y) - (x < y);
    });
}

double quantile(Vector<double> values, double fraction) {
    if (values.empty() || !(fraction >= 0 && fraction <= 1)) return missing;
    for (double value : values) if (!std::isfinite(value)) return missing;
    sortValues(values);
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
