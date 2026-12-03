#include "platform/updater.h"
#include "core/json.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/fingerprint.h"
#include "platform/registration.h"
#include <algorithm>
#include <shlobj.h>
#include <winhttp.h>

namespace px {
namespace {
constexpr Str latest = "https://api.github.com/repos/TomGuo15/ParamEx/releases/latest";
constexpr Str downloads = "https://github.com/TomGuo15/ParamEx/releases/download/";
constexpr size_t metadataCap = 256 * 1024, binaryCap = 16 * 1024 * 1024;

struct InternetHandle {
    HINTERNET h;
    ~InternetHandle() { if (h) WinHttpCloseHandle(h); }
};

struct Response {
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    DWORD status{}, count{};
    char buffer[8192];
    ~Response() { if (ready) CloseHandle(ready); }
};

void CALLBACK notify(HINTERNET, DWORD_PTR context, DWORD status, void*, DWORD length) {
    auto r = reinterpret_cast<Response*>(context);
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        delete r; // WinHTTP has finished using the pending read buffer.
    } else if (r && status != WINHTTP_CALLBACK_STATUS_HANDLE_CREATED) {
        r->status = status;
        r->count = length;
        SetEvent(r->ready);
    }
}

bool httpsGet(Str url, size_t cap, HANDLE cancel, Text& bytes) {
    const bool metadata = url == latest;
    if (!metadata && !url.starts_with(downloads)) return false;
    const auto deadline = GetTickCount64() + 60000;
    Text error;
    auto userAgent = wideText(Text("ParamEx/").append(appVersion), error);
    auto path = wideText(url.substr(url.find('/', 8)), error);
    if (!error.empty()) return false;
    InternetHandle session{WinHttpOpen(userAgent.data(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr,
                                       nullptr, WINHTTP_FLAG_ASYNC)};
    if (!session.h || !WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 10000)) return false;
    InternetHandle connection{WinHttpConnect(session.h, metadata ? L"api.github.com" : L"github.com",
                                             INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.h) return false;
    InternetHandle request{WinHttpOpenRequest(connection.h, L"GET", path.data(), nullptr, nullptr,
                                              nullptr, WINHTTP_FLAG_SECURE)};
    auto h = request.h;
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!h || !WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) ||
        !WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off))) return false;
    auto r = new Response;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(r);
    constexpr DWORD signals = WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE |
        WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE | WINHTTP_CALLBACK_FLAG_READ_COMPLETE | WINHTTP_CALLBACK_FLAG_REQUEST_ERROR;
    if (!r->ready || !WinHttpSetOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) ||
        WinHttpSetStatusCallback(h, notify, signals, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
        delete r;
        return false;
    }
    auto completed = [&](BOOL started, DWORD status) {
        if (!started && GetLastError() != ERROR_IO_PENDING) return false;
        auto now = GetTickCount64();
        if (now >= deadline) return false;
        HANDLE events[]{cancel, r->ready};
        auto timeout = static_cast<DWORD>(deadline - now);
        return WaitForMultipleObjects(cancel ? 2 : 1, cancel ? events : events + 1, FALSE, timeout) ==
                   WAIT_OBJECT_0 + (cancel ? 1u : 0u) && r->status == status;
    };
    auto headers = metadata ? L"Accept: application/vnd.github+json" : L"";
    if (!completed(WinHttpSendRequest(h, headers, DWORD(-1), nullptr, 0, 0, context), WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE) ||
        !completed(WinHttpReceiveResponse(h, nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE)) return false;
    DWORD status{}, n = sizeof(status);
    if (!WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status,
                             &n, nullptr) || status != 200) return false;
    do {
        if (!completed(WinHttpReadData(h, r->buffer, sizeof(r->buffer), nullptr), WINHTTP_CALLBACK_STATUS_READ_COMPLETE) ||
            r->count > cap - bytes.size()) return false;
        bytes.append(Str(r->buffer, r->count));
    } while (r->count);
    return true;
}

Str field(const Json& object, Str key) {
    auto p = object.find(key);
    return p && p->kind == Json::String ? Str(p->text) : Str();
}

// Distinguish a missing preferred asset from an ambiguous or untrusted asset.
bool findAsset(const Json& assets, Str name, const Text& prefix, const Json*& found) {
    for (auto& asset : assets.children) {
        if (field(asset, "name") != name) continue;
        if (found || field(asset, "browser_download_url") != prefix + Text(name)) return false;
        found = &asset;
    }
    return true;
}

Str checksum(Str lines, Str name) {
    Str digest;
    while (!lines.empty()) {
        auto end = lines.find('\n');
        auto line = lines.substr(0, end);
        lines.remove_prefix(end == Str::npos ? lines.size() : end + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.size() < 66 || line[64] != ' ' || (line[65] != ' ' && line[65] != '*') ||
            line.substr(66) != name) continue;
        if (!digest.empty()) return {};
        digest = line.substr(0, 64);
    }
    return digest;
}

struct InstallLock {
    HANDLE h = INVALID_HANDLE_VALUE;
    Vector<wchar_t> target, old, staged;
    explicit InstallLock(const Text& exe) {
        if (exe.empty()) return;
        Text error;
        target = widePath(exe, error);
        old = widePath(exe + ".old", error);
        staged = widePath(exe + ".new", error);
        auto lock = widePath(exe + ".update-lock", error);
        if (error.empty()) h = CreateFileW(lock.data(), DELETE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    }
    ~InstallLock() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

bool cancelled(HANDLE cancel) { return cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0; }

bool moveAside(const wchar_t* from, const wchar_t* to, HANDLE cancel) {
    for (int i = 0; !cancelled(cancel); ++i) {
        if (MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING)) return true;
        if (GetLastError() != ERROR_ACCESS_DENIED || i == 4) break;
        if (cancel) WaitForSingleObject(cancel, 100);
        else Sleep(100);
    }
    return false;
}

struct Stage {
    const wchar_t* path;
    HANDLE h;
    explicit Stage(const wchar_t* staged) : path(staged) {
        DeleteFileW(path);
        h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) path = nullptr;
    }
    ~Stage() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (path) DeleteFileW(path);
    }
    bool replace(const InstallLock& install, Str bytes, HANDLE cancel, bool allowFirstInstall = false) {
        DWORD written{};
        if (!WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            written != bytes.size() || !FlushFileBuffers(h)) return false;
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
        const auto target = install.target.data(), old = install.old.data();
        const bool hadTarget = moveAside(target, old, cancel);
        if (!hadTarget && !(allowFirstInstall && GetLastError() == ERROR_FILE_NOT_FOUND)) return false;
        if (!MoveFileExW(path, target, 0)) {
            if (hadTarget) moveAside(old, target, nullptr); // Roll back even during shutdown.
            return false;
        }
        path = nullptr;
        return true;
    }
};

Text environmentPath(const wchar_t* name) {
    wchar_t path[32768];
    auto n = GetEnvironmentVariableW(name, path, static_cast<DWORD>(std::size(path)));
    Text error;
    return n && n < std::size(path) ? narrowPath({path, n}, error) : Text();
}
}

Text updateExePath() {
    wchar_t path[32768];
    DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    Text error;
    return n && n < std::size(path) ? narrowPath({path, n}, error) : Text();
}

bool stripPortable(int& argc, wchar_t** argv) {
    int kept = 1;
    for (int i = 1; i < argc; ++i)
        if (std::wstring_view(argv[i]) != L"--portable") argv[kept++] = argv[i];
    bool portable = kept < argc;
    argc = kept;
    argv[argc] = nullptr;
    return portable;
}

bool inBuildTree(const Text& exe) {
    Text error;
    auto parent = parentPath(parentPath(absolutePath(exe, error)));
    for (int i = 0; i < 2 && !parent.empty(); ++i) {
        if (exists(parent + "/build/build-cpp.ps1", error)) return true;
        parent = parentPath(parent);
    }
    return false;
}

Text studioCommand(const Text& exe, const Vector<Text>& arguments) {
    Text command = "\"" + exe + '"';
    for (auto& arg : arguments) {
        command += " \"";
        size_t slashes = 0;
        for (char c : arg) {
            if (c == '\\') {
                ++slashes;
            } else {
                // A quote preceded by n literal backslashes needs 2n+1 escapes.
                if (c == '"') command += Text(slashes + 1, '\\');
                slashes = 0;
            }
            command += c;
        }
        command += Text(slashes, '\\');
        command += '"';
    }
    return command;
}

bool launchStudio(const Text& exe, const Vector<Text>& arguments) {
    Text error;
    auto executable = widePath(exe, error);
    auto command = widePath(studioCommand(exe, arguments), error);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!error.empty() || !CreateProcessW(executable.data(), command.data(), nullptr, nullptr, FALSE, 0,
                                          nullptr, nullptr, &startup, &process)) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

Text installStudio(const Text& sourceExe, const Text& localAppData) {
    if (sourceExe.empty() || localAppData.empty()) return {};
    Text error;
    auto dir = joinPath(localAppData, "Programs/ParamEx", error);
    auto target = dir + "/ParamEx.exe";
    std::replace(target.begin(), target.end(), '/', '\\');
    if (samePath(sourceExe, target, error)) return target;
    if (!makeDirectories(dir, error)) return {};
    InstallLock lock(target);
    if (lock.h == INVALID_HANDLE_VALUE) return {};
    auto bytes = readBytes(sourceExe, error);
    if (!error.empty() || bytes.empty()) return {};
    Stage stage(lock.staged.data());
    if (stage.h == INVALID_HANDLE_VALUE || !stage.replace(lock, bytes, nullptr, true)) return {};
    return target;
}

bool handoffStudio(const Text& exe, const Vector<Text>& arguments) {
    if (exe.empty() || inBuildTree(exe)) return false;
    auto target = installStudio(exe, environmentPath(L"LOCALAPPDATA"));
    if (target.empty()) return false;
    auto roaming = environmentPath(L"APPDATA");
    if (!roaming.empty())
        saveStudioShortcut(target, roaming + "\\Microsoft\\Windows\\Start Menu\\Programs");
    HKEY classes;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, nullptr, 0,
                        KEY_READ | KEY_WRITE, nullptr, &classes, nullptr) == ERROR_SUCCESS) {
        bool changed = registerSessionType(classes, target);
        RegCloseKey(classes);
        if (changed) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    Text error;
    return !samePath(exe, target, error) && launchStudio(target, arguments);
}

void cleanupUpdate(const Text& target) {
    InstallLock lock(target);
    if (lock.h == INVALID_HANDLE_VALUE || GetFileAttributesW(lock.target.data()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW(lock.old.data());
    DeleteFileW(lock.staged.data());
}

UpdateResult checkUpdate(const Text& target, HANDLE cancel, Text& version, Str current, UpdateFetch fetch) {
    using enum UpdateResult;
    version.clear();
    if (!fetch) fetch = httpsGet;
    auto get = [&](Str url, size_t cap, Text& out) {
        return !cancelled(cancel) && fetch(url, cap, cancel, out) && out.size() <= cap && !cancelled(cancel);
    };
    Text bytes, error;
    if (!get(latest, metadataCap, bytes)) return Failed;
    auto release = parseJson(bytes, error);
    auto draft = release.find("draft"), pre = release.find("prerelease");
    if (!error.empty() || !draft || !pre) return Failed;
    if (draft->kind == Json::True || pre->kind == Json::True) return Current;
    if (draft->kind != Json::False || pre->kind != Json::False) return Failed;
    auto tag = field(release, "tag_name"), remote = tag;
    if (remote.starts_with('v') || remote.starts_with('V')) remote.remove_prefix(1);
    if (!validSemVer(remote)) return Failed;
    if (compareSemVer(remote, current) <= 0) return Current;
    auto assets = release.find("assets");
    if (!assets || assets->kind != Json::Array) return Failed;
    auto prefix = Text(downloads).append(tag) + "/";
    Text name = Text("ParamEx-").append(tag) + "-windows-x64.exe";
    const Json* asset = nullptr;
    if (!findAsset(*assets, name, prefix, asset)) return Failed;
    if (!asset) {
        name = "ParamEx-windows-x64.exe";
        if (!findAsset(*assets, name, prefix, asset) || !asset) return Failed;
    }
    InstallLock lock(target);
    if (lock.h == INVALID_HANDLE_VALUE) return NotWritable;
    Stage stage(lock.staged.data());
    if (stage.h == INVALID_HANDLE_VALUE) return NotWritable;
    Str expected;
    Text manifest;
    if (asset->find("digest")) {
        expected = field(*asset, "digest");
        if (!expected.starts_with("sha256:")) return Failed;
        expected.remove_prefix(7);
    } else {
        const Json* sums = nullptr;
        if (!findAsset(*assets, "SHA256SUMS.txt", prefix, sums) || !sums ||
            !get(field(*sums, "browser_download_url"), 65536, manifest)) return Failed;
        expected = checksum(manifest, name);
    }
    if (expected.size() != 64 || expected.find_first_not_of("0123456789abcdefABCDEF") != Str::npos) return Failed;
    bytes.clear();
    if (!get(field(*asset, "browser_download_url"), binaryCap, bytes) || bytes.size() < 65536 ||
        !bytes.starts_with("MZ")) return Failed;
    auto actual = sha256(bytes, error);
    if (!error.empty() || _strnicmp(actual.c_str(), expected.data(), 64) ||
        !stage.replace(lock, bytes, cancel)) return Failed;
    version = remote;
    return Installed;
}
}
