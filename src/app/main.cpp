#include "desktop.h"
#include "extract.h"
#include "platform/dialogs.h"
#include "platform/updater.h"
#include <cstdio>
#include <windows.h>

int wmain(int argc, wchar_t** argv) {
    const bool portable = px::stripPortable(argc, argv);
    const bool cli = argc > 1 && std::wstring_view(argv[1]) == L"--extract";
    if (cli) {
        const auto unbound = [](DWORD stream) {
            HANDLE handle = GetStdHandle(stream);
            return !handle || handle == INVALID_HANDLE_VALUE;
        };
        const bool out = unbound(STD_OUTPUT_HANDLE), err = unbound(STD_ERROR_HANDLE);
        if ((out || err) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* console = nullptr;
            if (out) freopen_s(&console, "CONOUT$", "w", stdout);
            if (err) freopen_s(&console, "CONOUT$", "w", stderr);
        }
    }
    if (cli && (argc < 5 || std::wstring_view(argv[argc - 2]) != L"--out")) {
        std::fputs("Usage: ParamEx --extract <files, folder, or session.paramex> --out <directory>\n", stderr);
        return 1;
    }
    px::Text error;
    px::Vector<px::Text> paths;
    for (int i = cli ? 2 : 1; i < (cli ? argc - 2 : argc) && error.empty(); ++i)
        paths.push_back(px::narrowPath(argv[i], error));
    int status = 1;
    if (cli) {
        auto out = px::narrowPath(argv[argc - 1], error);
        if (error.empty()) status = px::extract(paths, out, error);
    } else if (error.empty())
        status = px::runStudio(std::move(paths), portable, error);
    if (error.empty()) return status;
    if (cli)
        std::fprintf(stderr, "ParamEx: %s\n", error.c_str());
    else {
        px::Text conversion;
        auto message = px::wideText(error, conversion);
        MessageBoxW(nullptr, conversion.empty() ? message.data() : L"Invalid diagnostic text", L"ParamEx",
                    MB_OK | MB_ICONERROR);
    }
    return 1;
}
