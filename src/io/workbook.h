#pragma once
#include "core/types.h"
#include <string_view>
#include <variant>

namespace px {
using Cell = std::variant<std::monostate, Text, double>;
using Grid = Vector<Vector<Cell>>;
struct Sheet { Text name; Grid rows; };
Vector<Sheet> readWorkbook(std::string_view bytes, Text& error);
Text writeWorkbook(const Vector<Sheet>& sheets, Text& error);
}
