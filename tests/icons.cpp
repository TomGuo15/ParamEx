#include "test.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <vector>

namespace {
constexpr int jumbo = 256;

void checkJumboBounds(HICON icon) {
    ICONINFO info{};
    CHECK(GetIconInfo(icon, &info));
    BITMAP bitmap{};
    CHECK(GetObjectW(info.hbmColor, sizeof bitmap, &bitmap) && bitmap.bmWidth == jumbo && bitmap.bmHeight == jumbo);
    BITMAPINFO dib{};
    dib.bmiHeader = {sizeof(BITMAPINFOHEADER), jumbo, -jumbo, 1, 32, BI_RGB};
    std::vector<uint32_t> pixels(jumbo * jumbo);
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc);
    const int lines = GetDIBits(dc, info.hbmColor, 0, jumbo, pixels.data(), &dib, DIB_RGB_COLORS);
    DeleteDC(dc);
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    CHECK(lines == jumbo);
    int left = jumbo, top = jumbo, right = -1, bottom = -1;
    for (int y = 0; y < jumbo; ++y) {
        for (int x = 0; x < jumbo; ++x) {
            if ((pixels[y * jumbo + x] >> 24) == 0) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x);
            bottom = std::max(bottom, y);
        }
    }
    if (left != 2 || top != 2 || right != 253 || bottom != 253)
        std::fprintf(stderr, "Unexpected icon bounds [%d,%d..%d,%d]\n", left, top, right, bottom);
    CHECK(left == 2 && top == 2 && right == 253 && bottom == 253);
}
} // namespace

void checkApplicationIcon() {
    namespace fs = std::filesystem;
    const auto path = fs::path(u8"" __FILE__).parent_path().parent_path() / "resources" / "ParamEx.ico";
    px::Text error;
    const auto ico = px::readBytes(px::narrowPath(path.native(), error), error);
    constexpr unsigned sizes[] = {16, 24, 32, 48, 256};
    constexpr size_t directorySize = 6 + 16 * std::size(sizes);
    CHECK(error.empty() && ico.size() >= directorySize);
    const auto* bytes = reinterpret_cast<const unsigned char*>(ico.data());
    const auto littleEndian = [&](size_t at) {
        return uint32_t(bytes[at]) | (uint32_t(bytes[at + 1]) << 8) |
               (uint32_t(bytes[at + 2]) << 16) | (uint32_t(bytes[at + 3]) << 24);
    };
    CHECK(littleEndian(0) == 0x00010000 && bytes[4] == std::size(sizes) && bytes[5] == 0);
    for (size_t i = 0; i < std::size(sizes); ++i) {
        const size_t entry = 6 + 16 * i;
        const unsigned width = bytes[entry] ? bytes[entry] : 256;
        const unsigned height = bytes[entry + 1] ? bytes[entry + 1] : 256;
        CHECK(width == sizes[i] && height == sizes[i]);
        const size_t length = littleEndian(entry + 8), offset = littleEndian(entry + 12);
        CHECK(offset >= directorySize && offset <= ico.size() && length <= ico.size() - offset && length >= 33);
        const auto* png = bytes + offset;
        CHECK(std::memcmp(png, "\x89PNG\r\n\x1a\n", 8) == 0 && std::memcmp(png + 12, "IHDR", 4) == 0);
        const auto bigEndian = [](const unsigned char* p) {
            return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
        };
        CHECK(bigEndian(png + 16) == width && bigEndian(png + 20) == height && png[24] == 8 && png[25] == 6);
    }

    HICON icon = nullptr;
    UINT resourceId = 0;
    CHECK(PrivateExtractIconsW(path.c_str(), 0, jumbo, jumbo, &icon, &resourceId, 1, 0) == 1 && icon);
    checkJumboBounds(icon);
    DestroyIcon(icon);
}

void checkExplorerIcon(const wchar_t* executable) {
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    {
        SHFILEINFOW file{};
        CHECK(SHGetFileInfoW(executable, 0, &file, sizeof file, SHGFI_SYSICONINDEX));
        Microsoft::WRL::ComPtr<IImageList> images;
        CHECK(SUCCEEDED(SHGetImageList(SHIL_JUMBO, IID_PPV_ARGS(&images))));
        HICON icon = nullptr;
        CHECK(SUCCEEDED(images->GetIcon(file.iIcon, ILD_TRANSPARENT, &icon)) && icon);
        checkJumboBounds(icon);
        DestroyIcon(icon);
    }
    CoUninitialize();
}
