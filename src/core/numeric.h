#pragma once
#include "model.h"
#include <span>
#include <string_view>

namespace px {
bool parseNumber(std::string_view text, double& value);
Text number(double value);
Text number(double value,Text& error);
Text formatNumber(double value,int significantDigits);
struct Fit { double slope = missing, intercept = missing, r2 = missing, variance = missing; };
Fit regress(std::span<const Point> points, bool origin = false);
void sortValues(std::span<double> values);
double quantile(Vector<double> values, double fraction);
double mean(std::span<const double> values);
double sd(std::span<const double> values);
double gsd(std::span<const double> values);
}
