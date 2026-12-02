#pragma once
#include "core/text.h"
#include <string_view>
namespace px { Text sha256(std::string_view bytes,Text& error); }
