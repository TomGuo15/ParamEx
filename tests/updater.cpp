#include "test.h"
#include "core/version.h"
#include "platform/fingerprint.h"
#include "platform/dialogs.h"
#include "platform/updater.h"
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
