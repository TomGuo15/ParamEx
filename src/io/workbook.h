#pragma once
#include "core/text.h"
#include <string_view>
#include <variant>
#include "core/vector.h"

namespace px {
using Cell = std::variant<std::monostate, Text, double>;
using Grid = Vector<Vector<Cell>>;
struct Sheet { Text name; Grid rows; };
Vector<Sheet> readWorkbook(std::string_view bytes, Text& error);
Text writeWorkbook(const Vector<Sheet>& sheets, Text& error);
}
