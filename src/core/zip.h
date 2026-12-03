#pragma once
#include <map>
#include "core/types.h"
#include <string_view>

namespace px {
using ZipFiles = std::map<Text, Text>;
ZipFiles readZip(std::string_view archive, Text& error);
Text writeZip(const ZipFiles& files, Text& error);
}
