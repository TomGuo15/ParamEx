#pragma once
#include "physics/analysis.h"
#include "io/workbook.h"

namespace px {
struct Result {
    Text cohort, substrate, device, family, source, sweep, condition;
    Analysis analysis;
    double lengthUm = missing; // Effective channel length of this raw TLM input.
};
struct DeviceAverage {
    const Result* result;
    const Metric* metric;
    double value;
};
// Sorted by family, condition, branch, metric, cohort, substrate, device.
Vector<DeviceAverage> deviceAverages(std::span<const Result> results);
// The Results and Diagnostics sheets retain source identity. Summary counts physical devices.
Vector<Sheet> resultTables(std::span<const Result> results);
Text writeCsv(const Grid& rows, Text& error);
}
