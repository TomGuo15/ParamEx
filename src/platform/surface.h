#pragma once
#include "paint.h"

struct HWND__;
namespace px {
class Surface {
public:
    explicit Surface(DirectWriteMeasurer&);
    ~Surface();
    // A failed paint with no diagnostic means the device is still recovering.
    bool paint(HWND__* window, float dpi, PaintFn, void* context, Text& error, bool sync = false);

private:
    struct Buffers;
    std::unique_ptr<Buffers> buffers;
};
bool writePreviewPng(const Text& path, unsigned widthDip, unsigned heightDip, unsigned dpi, PaintFn,
                     void* context, Text& error);
} // namespace px
