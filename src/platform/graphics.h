#pragma once
#include <d2d1.h>
#include <wrl/client.h>
#include "core/text.h"

namespace px {
using Microsoft::WRL::ComPtr;
inline bool checkGraphics(HRESULT hr, const char* operation, Text& error) {
    if (SUCCEEDED(hr)) return true;
    error = Text(operation) + " failed (HRESULT " + decimal(hr) + ")";
    return false;
}
} // namespace px
