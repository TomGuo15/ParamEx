#include "registration.h"
#include "dialogs.h"
#include <shobjidl.h>
#include <wrl/client.h>

namespace px {
void saveStudioShortcut(const Text& exe, const Text& menuDirectory) {
    const auto separator = exe.find_last_of("/\\");
    if (separator == Text::npos || menuDirectory.empty()) return;
    Text error;
    auto target = widePath(exe, error);
    auto directory = widePath(exe.substr(0, separator), error);
    auto shortcut = widePath(menuDirectory + "\\ParamEx.lnk", error);
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    if (error.empty() && SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                                    IID_PPV_ARGS(&link))) &&
        SUCCEEDED(link->SetPath(target.data())) && SUCCEEDED(link->SetWorkingDirectory(directory.data())) &&
        SUCCEEDED(link->SetIconLocation(target.data(), 0)) &&
        SUCCEEDED(link->SetDescription(L"Thin-film transistor, TLM and dielectric parameter extraction")) &&
        SUCCEEDED(link.As(&file))) file->Save(shortcut.data(), TRUE);
}

namespace {
bool setDefault(HKEY classes, const wchar_t* subkey, const wchar_t* value) {
    const size_t length = wcslen(value) + 1;
    const DWORD bytes = static_cast<DWORD>(length * sizeof(wchar_t));
    Vector<wchar_t> previous(length);
    DWORD used = bytes;
    if (RegGetValueW(classes, subkey, nullptr, RRF_RT_REG_SZ | RRF_NOEXPAND, nullptr, previous.data(), &used)
            == ERROR_SUCCESS && used == bytes && std::memcmp(previous.data(), value, bytes) == 0) return false;
    return RegSetKeyValueW(classes, subkey, nullptr, REG_SZ, value, bytes) == ERROR_SUCCESS;
}
}

bool registerSessionType(HKEY classes, const Text& exe) {
    Text error;
    const Text quoted = "\"" + exe + '"';
    auto icon = widePath(quoted + ",0", error);
    auto command = widePath(quoted + " \"%1\"", error);
    if (!error.empty() || exe.empty()) return false;
    setDefault(classes, L".paramex", L"ParamEx.Session");
    setDefault(classes, L"ParamEx.Session", L"ParamEx Session");
    setDefault(classes, L"ParamEx.Session\\DefaultIcon", icon.data());
    return setDefault(classes, L"ParamEx.Session\\shell\\open\\command", command.data());
}
}
