#pragma once
#include <limits>
#include "flat_map.h"
#include "core/text.h"
#include "core/vector.h"

namespace px {
inline constexpr double missing = std::numeric_limits<double>::quiet_NaN();
enum class Role { VG, VD, ID, IG, IS, C, G, F, Unknown };
struct Column {
    Role role = Role::Unknown;
    Text label;
    Vector<double> values;
};
struct Sweep {
    Text name;
    Vector<Column> columns;
    FlatMap<Text, Text> meta;
    Vector<Text> diagnostics;
    const Vector<double>* get(Role role) const {
        for (auto& column : columns) if (column.role == role) return &column.values;
        return nullptr;
    }
};
struct Geometry {
    double widthUm = missing, lengthUm = missing, ci = missing, areaCm2 = missing;
    double epsilonR = missing, thicknessNm = missing;
    Text ciSource;
};
struct Override {
    Text metric, branch;
    double xMin = missing, xMax = missing;
    Text reason;
};
struct Point { double x, y; };
}
