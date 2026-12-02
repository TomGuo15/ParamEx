#pragma once
#include "../core/model.h"
#include <string_view>

namespace px {
double channelLengthFromPath(std::string_view path, bool allowNumericParent = false);
Vector<Sweep> readMeasurement(std::string_view filename, std::string_view bytes, Text& error);
}
