#pragma once
#include "core/types.h"
#include <span>
namespace px {
// Returns 2 when an input or fit failed. Diagnostics are still published.
int extract(std::span<const Text> inputs, const Text& output, Text& error);
} // namespace px
