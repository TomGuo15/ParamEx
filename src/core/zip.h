#pragma once
#include "flat_map.h"
#include "core/text.h"
#include <string_view>

namespace px {
using ZipFiles = FlatMap<Text, Text>;
ZipFiles readZip(std::string_view archive, Text& error);
Text writeZip(const ZipFiles& files, Text& error);
}
