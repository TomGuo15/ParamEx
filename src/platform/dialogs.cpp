#include "dialogs.h"
#include "core/utf.h"
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace px {
using Microsoft::WRL::ComPtr;
Vector<wchar_t> wideText(std::string_view text, Text& error) {
    if (!error.empty()) return {};
    if (text.size()>INT_MAX) { error="Windows text exceeds the conversion limit"; return {}; }
    Vector<wchar_t> out(text.size()+1);
    if (text.empty()) return out;
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),out.data(),int(text.size()));
    if (!n) { error=invalidUnicode; return {}; }
    out.resize(size_t(n)+1);
    return out;
}
Vector<wchar_t> widePath(std::string_view text, Text& error) {
    if (error.empty() && text.find('\0')!=text.npos) error="Embedded NUL in Windows text";
    return wideText(text,error);
}
Text narrowPath(std::wstring_view text, Text& error) {
    if (!error.empty() || text.empty()) return {};
    if (text.size()>INT_MAX) { error="Windows text exceeds the conversion limit"; return {}; }
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    if (!n) { error=invalidUnicode; return {}; }
    Text out(size_t(n),'\0');
    if (!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),out.data(),n,nullptr,nullptr)) {
        error=invalidUnicode; return {};
    }
    return out;
}
namespace {
bool check(HRESULT hr, Text& error) {
    if (SUCCEEDED(hr)) return true;
    error = "Windows file picker failed";
    return false;
}
Text pathOf(IShellItem* item, Text& error) {
    struct Path {
        PWSTR value = nullptr;
        ~Path() { CoTaskMemFree(value); }
    } p;
    if (!check(item->GetDisplayName(SIGDN_FILESYSPATH, &p.value), error)) return {};
    return narrowPath(p.value, error);
}
} // namespace
Vector<Text> pickPaths(HWND owner, Picker kind, Text& error) {
    if (!error.empty()) return {};
    ComPtr<IFileOpenDialog> open;
    ComPtr<IFileDialog> dialog;
    const bool reading = kind == Picker::files || kind == Picker::folder;
    if (reading) {
        if (!check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&open)),
                   error))
            return {};
        dialog = open;
    } else if (!check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)),
                      error))
        return {};
    DWORD options = 0;
    if (!check(dialog->GetOptions(&options), error)) return {};
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
    if (kind == Picker::folder) options |= FOS_PICKFOLDERS;
    if (kind == Picker::files) options |= FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST;
    if (!reading) options |= FOS_OVERWRITEPROMPT;
    if (!check(dialog->SetOptions(options), error)) return {};
    static constexpr COMDLG_FILTERSPEC types[] = {
        {L"Measurements and sessions", L"*.csv;*.tsv;*.txt;*.dat;*.xlsx;*.paramex"},
        {L"All files", L"*.*"},
        {L"ParamEx session", L"*.paramex"},
        {L"Excel workbook", L"*.xlsx"},
        {L"CSV table", L"*.csv"}};
    if (kind != Picker::folder) {
        unsigned first = kind == Picker::files ? 0 : static_cast<unsigned>(kind);
        if (!check(dialog->SetFileTypes(kind == Picker::files ? 2 : 1, types + first),
                   error))
            return {};
        if (!reading && !check(dialog->SetDefaultExtension(types[first].pszSpec + 2), error)) return {};
    }
    HRESULT hr = dialog->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    if (!check(hr, error)) return {};
    Vector<Text> paths;
    if (kind == Picker::files) {
        ComPtr<IShellItemArray> items;
        if (!check(open->GetResults(&items), error)) return {};
        DWORD count = 0;
        if (!check(items->GetCount(&count), error)) return {};
        for (DWORD i = 0; i < count; ++i) {
            ComPtr<IShellItem> item;
            if (!check(items->GetItemAt(i, &item), error)) return {};
            paths.push_back(pathOf(item.Get(), error));
            if (!error.empty()) return {};
        }
    } else {
        ComPtr<IShellItem> item;
        if (!check(dialog->GetResult(&item), error)) return {};
        paths.push_back(pathOf(item.Get(), error));
        if (!error.empty()) return {};
    }
    return paths;
}
} // namespace px
