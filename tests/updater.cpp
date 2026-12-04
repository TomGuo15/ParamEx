#include "test.h"
#include "core/version.h"
#include "platform/fingerprint.h"
#include "platform/dialogs.h"
#include "platform/registration.h"
#include "platform/updater.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace {
using namespace px;
namespace fs = std::filesystem;
const std::string latest = "https://api.github.com/repos/TomGuo15/ParamEx/releases/latest";
const std::string base = "https://github.com/TomGuo15/ParamEx/releases/download/v2.1.0/";
const std::string primary = "ParamEx-v2.1.0-windows-x64.exe", fallback = "ParamEx-windows-x64.exe";
const std::string manifest = "SHA256SUMS.txt";

struct MockRelease {
    std::map<std::string, std::string> responses;
    std::vector<std::string> requests;
    std::string cancelAfter;
} mock;

bool fetch(Str url, size_t cap, HANDLE cancel, Text& bytes) {
    mock.requests.emplace_back(url);
    CHECK(cap <= (url.ends_with(".exe") ? 16u * 1024 * 1024 : 256u * 1024));
    auto found = mock.responses.find(std::string(url));
    if (found == mock.responses.end() || found->second.size() > cap) return false;
    bytes = found->second;
    if (url == mock.cancelAfter) CHECK(SetEvent(cancel));
    return true;
}

std::string digest(Str payload) {
    Text error;
    auto hex = sha256(payload, error);
    CHECK(error.empty() && hex.size() == 64);
    return std::string(Str(hex));
}

std::string asset(const std::string& name, const std::string& url, const std::string& digestField = {}) {
    return "{\"name\":\"" + name + "\",\"browser_download_url\":\"" + url + "\"" + digestField + "}";
}

std::string metadata(const std::string& assets, const std::string& tag = "v2.1.0",
                     bool draft = false, bool prerelease = false) {
    return "{\"tag_name\":\"" + tag + "\",\"draft\":" + (draft ? "true" : "false") +
           ",\"prerelease\":" + (prerelease ? "true" : "false") + ",\"assets\":[" + assets + "]}";
}

void write(const fs::path& path, Str bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    CHECK(out.good());
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), {}};
}

Text utf8Path(const fs::path& path) {
    Text error;
    auto text = narrowPath(path.native(), error);
    CHECK(error.empty());
    return text;
}

void checkStudioArguments() {
    wchar_t exe[] = L"ParamEx.exe", flag[] = L"--portable", file[] = L"sample.paramex",
            other[] = L"sample--portable.csv";
    wchar_t* argv[] = {exe, flag, file, other, flag, nullptr};
    int argc = 5;
    CHECK(stripPortable(argc, argv));
    CHECK(argc == 3 && argv[0] == exe && argv[1] == file && argv[2] == other);
    CHECK(!stripPortable(argc, argv) && argc == 3);

    const Text path = "C:\\App Home\\ParamEx.exe";
    const Vector<Text> args = {"", "plain", "data \tfile.paramex", "曲線.csv",
                               "directory ending in\\", "a\\\\\"quoted\"file", "\""};
    Text error;
    const auto command = wideText(studioCommand(path, args), error);
    CHECK(error.empty());
    int count = 0;
    auto parsed = CommandLineToArgvW(command.data(), &count);
    CHECK(parsed && count == static_cast<int>(args.size()) + 1 && narrowPath(parsed[0], error) == path);
    for (size_t i = 0; i < args.size(); ++i)
        CHECK(narrowPath(parsed[i + 1], error) == args[i]);
    CHECK(error.empty());
    LocalFree(parsed);
}

void checkBuildTree(const fs::path& repo) {
    CHECK(fs::create_directories(repo / "build"));
    CHECK(fs::create_directories(repo / "dist"));
    CHECK(fs::create_directories(repo / "obj" / "cpp-release"));
    const auto dist = utf8Path(repo / "dist" / "ParamEx.exe");
    const auto obj = utf8Path(repo / "obj" / "cpp-release" / "ParamEx.exe");
    CHECK(!inBuildTree(dist) && !inBuildTree(obj));
    write(repo / "build" / "build-cpp.ps1", "");
    CHECK(inBuildTree(dist) && inBuildTree(obj));
}

void checkShortcut(const fs::path& exe, const fs::path& menu) {
    using Microsoft::WRL::ComPtr;
    CHECK(fs::create_directory(menu));
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    {
        saveStudioShortcut(utf8Path(exe), utf8Path(menu));
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> persisted;
        CHECK(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))));
        CHECK(SUCCEEDED(link.As(&persisted)));
        CHECK(SUCCEEDED(persisted->Load((menu / "ParamEx.lnk").c_str(), STGM_READ)));
        wchar_t value[MAX_PATH]{};
        int icon = -1;
        // The shell can expand short paths or change casing when loading a shortcut.
        // Check the resolved filesystem objects, not the spelling of their paths.
        CHECK(link->GetPath(value, MAX_PATH, nullptr, 0) == S_OK);
        CHECK(fs::equivalent(exe, value));
        CHECK(link->GetWorkingDirectory(value, MAX_PATH) == S_OK);
        CHECK(fs::equivalent(exe.parent_path(), value));
        CHECK(link->GetIconLocation(value, MAX_PATH, &icon) == S_OK && icon == 0);
        CHECK(fs::equivalent(exe, value));
        CHECK(SUCCEEDED(link->GetDescription(value, MAX_PATH)) &&
              std::wstring_view(value) == L"Thin-film transistor, TLM and dielectric parameter extraction");
    }
    CoUninitialize();
}

bool regValueEquals(HKEY root, const wchar_t* subkey, const std::wstring& expected) {
    wchar_t value[1024];
    DWORD bytes = sizeof(value);
    return RegGetValueW(root, subkey, nullptr, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS &&
           expected == value;
}

void checkAssociation(const fs::path& exe, const std::wstring& uniqueName) {
    const std::wstring key = L"Software\\" + uniqueName;
    HKEY root{};
    DWORD disposition = 0;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root,
                          &disposition) == ERROR_SUCCESS && disposition == REG_CREATED_NEW_KEY);
    const auto path = utf8Path(exe);
    constexpr auto commandKey = L"ParamEx.Session\\shell\\open\\command";
    constexpr auto iconKey = L"ParamEx.Session\\DefaultIcon";
    const std::wstring quoted = L"\"" + exe.native() + L"\"";
    const bool created = registerSessionType(root, path);
    const bool values = regValueEquals(root, L".paramex", L"ParamEx.Session") &&
                        regValueEquals(root, L"ParamEx.Session", L"ParamEx Session") &&
                        regValueEquals(root, iconKey, quoted + L",0") &&
                        regValueEquals(root, commandKey, quoted + L" \"%1\"");
    const bool unchanged = !registerSessionType(root, path);
    const bool repairedIcon = RegDeleteKeyW(root, iconKey) == ERROR_SUCCESS &&
                              !registerSessionType(root, path) && regValueEquals(root, iconKey, quoted + L",0");
    constexpr wchar_t stale[] = L"previous.exe";
    const bool repairedCommand = RegSetKeyValueW(root, commandKey, nullptr, REG_SZ, stale, sizeof(stale)) ==
                                 ERROR_SUCCESS && registerSessionType(root, path) &&
                                 regValueEquals(root, commandKey, quoted + L" \"%1\"");
    CHECK(RegCloseKey(root) == ERROR_SUCCESS);
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()) == ERROR_SUCCESS);
    CHECK(created && values && unchanged && repairedIcon && repairedCommand);
}

void checkStudioInstall(const fs::path& dir) {
    const auto downloaded = dir / "Downloads" / "ParamEx-v2.1.2-windows-x64.exe";
    const auto local = dir / "Local AppData", exe = local / "Programs" / "ParamEx" / "ParamEx.exe";
    CHECK(fs::create_directories(downloaded.parent_path()) && fs::create_directory(local));
    write(downloaded, "first");
    const auto source = utf8Path(downloaded), home = utf8Path(local), expected = utf8Path(exe);
    CHECK(installStudio(source, home) == expected && read(exe) == "first");
    CHECK(installStudio(utf8Path(exe.parent_path() / "PARAMEX.EXE"), home) == expected);
    CHECK(!fs::exists(exe.parent_path() / "ParamEx.exe.old"));
    const HANDLE running = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(running != INVALID_HANDLE_VALUE);
    write(downloaded, "replacement");
    CHECK(installStudio(source, home) == expected && read(exe) == "replacement");
    char oldBytes[5];
    DWORD readBytes = 0;
    CHECK(ReadFile(running, oldBytes, sizeof(oldBytes), &readBytes, nullptr) && readBytes == sizeof(oldBytes));
    CHECK(std::string_view(oldBytes, readBytes) == "first");
    CHECK(CloseHandle(running));
    CHECK(read(downloaded) == "replacement");

    const auto blocked = dir / "unwritable";
    write(blocked, "regular file");
    CHECK(installStudio(source, utf8Path(blocked)).empty() && read(downloaded) == "replacement");
    checkShortcut(exe, dir / "Menu");
    checkAssociation(exe, dir.parent_path().filename().native());
}

void checkVersions() {
    CHECK(validSemVer(appVersion) && validSemVer("0.0.0"));
    for (auto bad : {"", "2", "2.1", "2.1.", ".1.0", "2..0", "2.1.0.", "2.1.0.4",
                     "02.1.0", "2.01.0", "2.1.00", " 2.1.0", "2.1.0\n", "+2.1.0",
                     "v2.1.0", "2.1.0-beta", "2.1.0+build", "2.1.x"})
        CHECK(!validSemVer(bad));
    CHECK(compareSemVer("2.0.0", "2.1.0") < 0 && compareSemVer("2.10.0", "2.2.0") > 0);
    CHECK(compareSemVer("2.1.0", "2.1.0") == 0 && compareSemVer("2.0.10", "2.0.2") > 0);
    CHECK(compareSemVer("100000000000000000000.0.0", "99999999999999999999.9.9") > 0);
}
}

void test_updater() {
    checkVersions();
    const auto dir = fs::temp_directory_path() / ("ParamEx-update-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto studio = dir / "Studio";
    CHECK(fs::create_directory(studio));
    checkStudioArguments();
    checkBuildTree(studio / "checkout");
    checkStudioInstall(studio);
    CHECK(fs::remove_all(studio) > 0);
    const auto target = dir / "ParamEx.exe", old = dir / "ParamEx.exe.old", staged = dir / "ParamEx.exe.new";
    Text error;
    const auto targetPath = narrowPath(target.native(), error);
    CHECK(error.empty());
    const std::string original = "original executable contents";
    write(target, original);
    std::string image(65536, '\0');
    image.replace(0, 2, "MZ");
    const auto hex = digest(image);
    auto native = [](const std::string& hash) { return ",\"digest\":\"sha256:" + hash + "\""; };
    const auto exeAsset = asset(primary, base + primary, native(hex));
    const auto sumsAsset = asset(manifest, base + manifest);
    Text version;
    auto check = [&](UpdateResult expected, HANDLE cancel = nullptr) {
        mock.requests.clear();
        CHECK(checkUpdate(targetPath, cancel, version, "2.0.0", fetch) == expected);
        if (expected == UpdateResult::Installed) {
            CHECK(version == "2.1.0" && read(target) == image && read(old) == original);
            CHECK(!fs::exists(staged));
            cleanupUpdate(targetPath);
            CHECK(!fs::exists(old) && read(target) == image);
            write(target, original);
        } else {
            CHECK(read(target) == original && !fs::exists(old));
        }
    };

    for (const auto& release : {metadata("", "V2.0.0"), metadata("", "1.99.9"),
                                metadata("", "v2.1.0", true), metadata("", "v2.1.0", false, true)}) {
        mock.responses = {{latest, release}};
        check(UpdateResult::Current);
        CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));
    }
    for (const auto& release : {std::string("{"), metadata("", "v2.1"), metadata("", "vv2.1.0"), metadata("")}) {
        mock.responses = {{latest, release}};
        check(UpdateResult::Failed);
        CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));
    }

    // A stale stage is reusable. Prefer the tagged executable even when the generic one appears first.
    write(staged, "interrupted download");
    mock.responses = {{latest, metadata(asset(fallback, base + fallback, native(hex)) + "," + exeAsset)},
                      {base + primary, image}};
    check(UpdateResult::Installed);
    CHECK((mock.requests == std::vector<std::string>{latest, base + primary}));

    mock.responses = {{latest, metadata(asset(fallback, base + fallback) + "," + sumsAsset)},
                      {base + manifest, std::string(64, '0') + "  other.exe\r\n" + hex + " *" + fallback + "\r\n"},
                      {base + fallback, image}};
    check(UpdateResult::Installed);
    CHECK((mock.requests == std::vector<std::string>{latest, base + manifest, base + fallback}));

    for (const auto& sums : {hex + "  other.exe", hex.substr(1) + "  " + fallback,
                             hex + "  " + fallback + "\n" + hex + "  " + fallback}) {
        mock.responses[base + manifest] = sums;
        check(UpdateResult::Failed);
        CHECK((mock.requests == std::vector<std::string>{latest, base + manifest}) && !fs::exists(staged));
    }
    // A present but invalid native digest cannot be replaced with a valid manifest checksum.
    for (const auto& field : {native(hex.substr(1)), native(std::string(64, 'g')), std::string(",\"digest\":null")}) {
        mock.responses = {{latest, metadata(asset(primary, base + primary, field) + "," + sumsAsset)},
                          {base + manifest, hex + "  " + primary}, {base + primary, image}};
        check(UpdateResult::Failed);
        CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));
    }
    mock.responses = {{latest, metadata(asset(primary, base + primary))}, {base + primary, image}};
    check(UpdateResult::Failed);
    CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));

    for (const auto& url : {"https://example.com/" + primary,
                            "http://github.com/TomGuo15/ParamEx/releases/download/v2.1.0/" + primary,
                            "https://github.com/TomGuo15/ParamEx/releases/download/v2.0.9/" + primary,
                            base + fallback, base + primary + "?other"}) {
        mock.responses = {{latest, metadata(asset(primary, url, native(hex)))}, {url, image}};
        check(UpdateResult::Failed);
        CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));
    }
    mock.responses = {{latest, metadata(asset(primary, base + primary) + "," +
                                        asset(manifest, "https://example.com/SHA256SUMS.txt"))}};
    check(UpdateResult::Failed);
    CHECK(mock.requests == std::vector<std::string>{latest} && !fs::exists(staged));

    mock.responses = {{latest, metadata(exeAsset)}, {base + primary, image + "tamper"}};
    check(UpdateResult::Failed);
    CHECK((mock.requests == std::vector<std::string>{latest, base + primary}) && !fs::exists(staged));
    for (const auto& bytes : {std::string(65536, 'x'), image.substr(0, 65535)}) {
        mock.responses = {{latest, metadata(asset(primary, base + primary, native(digest(bytes))))},
                          {base + primary, bytes}};
        check(UpdateResult::Failed);
        CHECK(!fs::exists(staged));
    }

    mock.responses = {{latest, metadata(exeAsset)}, {base + primary, image}};
    const HANDLE lock = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    check(UpdateResult::NotWritable);
    CHECK(mock.requests == std::vector<std::string>{latest});
    CloseHandle(lock);
    cleanupUpdate(targetPath);
    CHECK(!fs::exists(staged));

    // A sharing violation during the first move must leave a later check free to retry.
    const HANDLE busy = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(busy != INVALID_HANDLE_VALUE);
    check(UpdateResult::Failed);
    CHECK(!fs::exists(staged));
    CloseHandle(busy);
    check(UpdateResult::Installed);

    const HANDLE cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(cancel);
    mock.cancelAfter = base + primary;
    check(UpdateResult::Failed, cancel);
    CHECK(!fs::exists(staged));
    CloseHandle(cancel);
    mock = {};
    CHECK(fs::remove(target) && fs::remove(dir));
}
