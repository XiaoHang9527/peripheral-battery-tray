#include "update-transport.hpp"
#include <algorithm>
#include "devices.hpp"
#include "preferences.hpp"

#include <winhttp.h>
#include <bcrypt.h>
#include <objbase.h>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>

#include "third_party/picojson.h"

namespace pbt {
namespace fs = std::filesystem;
namespace {

constexpr std::size_t maxExecutable = 16 * 1024 * 1024;
constexpr std::size_t maxList = 2 * 1024 * 1024;
constexpr auto giteeList = L"/api/v5/repos/xiaohang_hw/peripheral-battery-tray/releases?per_page=30";
constexpr auto githubList = L"/repos/XiaoHang9527/peripheral-battery-tray/releases?per_page=30";
constexpr auto manifestName = L"peripheral-battery-tray-native.json";
constexpr std::string_view tagPrefix = "native-v";
constexpr auto stagingPrefix = L".pbt-native-update-";
constexpr auto helperName = L"update-helper.exe";
constexpr auto completedName = L"completed";
constexpr auto backupName = L".pbt-native-previous.exe.bak";

struct Internet {
    HINTERNET handle;
    ~Internet() { if (handle) WinHttpCloseHandle(handle); }
};

std::string get(const wchar_t* host, const std::wstring& path, std::size_t limit, bool json, const std::atomic_bool* stop) {
    if (stop && *stop) return {};
    const Internet session{WinHttpOpen(L"PeripheralBatteryTrayNative/0.3",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.handle) return {};
    if (!WinHttpSetTimeouts(session.handle, 3000, 4000, 5000, 5000)) return {};
    const Internet connection{WinHttpConnect(session.handle, host, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.handle) return {};
    const Internet request{WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.handle) return {};
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy))) return {};
    const auto headers = json ? L"Accept: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
    if (!WinHttpSendRequest(request.handle, headers, json ? static_cast<DWORD>(-1) : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(request.handle, nullptr)) return {};
    DWORD code{}, size = sizeof(code);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX) || code != 200) return {};
    std::string result;
    std::array<char, 32768> buffer{};
    const auto deadline = Clock::now() + std::chrono::seconds(json ? 12 : 180);
    for (;;) {
        DWORD count = 0;
        if ((stop && *stop) || Clock::now() >= deadline || !WinHttpReadData(request.handle, buffer.data(),
              static_cast<DWORD>(buffer.size()), &count) || result.size() + count > limit) return {};
        if (!count) return result;
        result.append(buffer.data(), count);
    }
}

std::optional<std::array<unsigned, 3>> semver(std::string_view input) {
    std::array<unsigned, 3> value{};
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto split = input.find('.');
        if ((i < 2) != (split != std::string_view::npos)) return std::nullopt;
        const auto number = input.substr(0, split);
        if (number.empty() || number.size() > 5 || (number.size() > 1 && number.front() == '0')) return std::nullopt;
        const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), value[i]);
        if (error != std::errc{} || end != number.data() + number.size()) return std::nullopt;
        if (i < 2) input.remove_prefix(split + 1);
    }
    return value;
}

std::string field(const picojson::value& value, const char* key) {
    if (!value.is<picojson::object>()) return {};
    const auto& object = value.get<picojson::object>();
    const auto it = object.find(key);
    return it != object.end() && it->second.is<std::string>() ? it->second.get<std::string>() : std::string{};
}

bool validDigest(std::string_view digest) {
    return digest.size() == 64 && std::all_of(digest.begin(), digest.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

std::string sha256(std::string_view data) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    std::array<UCHAR, 32> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()),
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) return {};
    std::string result;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto octet : digest) {
        result.push_back(hex[octet >> 4]);
        result.push_back(hex[octet & 15]);
    }
    return result;
}

bool nativeExecutable(std::string_view data) {
    if (data.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    IMAGE_DOS_HEADER dos{};
    memcpy(&dos, data.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(dos))
        || static_cast<std::size_t>(dos.e_lfanew) > data.size() - sizeof(dos)
        || data.size() - dos.e_lfanew < sizeof(IMAGE_NT_HEADERS64)) return false;
    IMAGE_NT_HEADERS64 image{};
    memcpy(&image, data.data() + dos.e_lfanew, sizeof(image));
    return image.Signature == IMAGE_NT_SIGNATURE && image.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
        && image.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && image.OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI
        && (image.FileHeader.Characteristics & IMAGE_FILE_DLL) == 0;
}

void removeStage(const fs::path& stage) {
    std::error_code error;
    // The running helper cannot remove its own image until it exits.
    for (const auto* name : {L"download.exe", helperName}) fs::remove(stage / name, error);
    fs::remove(stage, error);
}

bool launch(const fs::path& path, std::wstring arguments, HANDLE parent, PROCESS_INFORMATION& info) {
    auto command = L"\"" + path.wstring() + L"\"" + arguments;
    if (!parent) {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        return CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                             path.parent_path().c_str(), &startup, &info);
    }
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size) return false;
    std::vector<std::byte> storage(size);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) return false;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    const bool started = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        &parent, sizeof(parent), nullptr, nullptr)
        && CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr,
                          path.parent_path().c_str(), &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(attributes);
    return started;
}

constexpr auto gitee = UpdateSource::gitee;
constexpr auto github = UpdateSource::github;

const wchar_t* downloadHost(UpdateSource source) {
    return source == gitee ? L"gitee.com" : L"github.com";
}

std::wstring assetPath(UpdateSource source, const std::string& tag, const wchar_t* name) {
    const auto prefix = source == gitee ? L"/xiaohang_hw/peripheral-battery-tray/releases/download/"
                                        : L"/XiaoHang9527/peripheral-battery-tray/releases/download/";
    return prefix + fromUtf8(tag) + L"/" + name;
}

const picojson::value* findAsset(const picojson::value& release, UpdateSource source,
                                 const std::string& tag, const wchar_t* name) {
    const auto& assets = release.get("assets");
    if (!assets.is<picojson::array>()) return nullptr;
    const auto url = toUtf8(std::wstring(L"https://") + downloadHost(source) + assetPath(source, tag, name));
    for (const auto& asset : assets.get<picojson::array>()) {
        if (field(asset, "name") == toUtf8(name) && field(asset, "browser_download_url") == url) return &asset;
    }
    return nullptr;
}

bool parseJson(const std::string& text, picojson::value& value) {
    auto pos = text.cbegin();
    if (!picojson::parse(value, pos, text.cend()).empty()) return false;
    return std::all_of(pos, text.cend(), [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
}

using Version = std::array<unsigned, 3>;
std::optional<Version> releaseVersion(std::string_view tag) {
    return tag.starts_with(tagPrefix) ? semver(tag.substr(tagPrefix.size())) : std::nullopt;
}

// Distinguish a valid "up to date" response from an unavailable or incomplete mirror.
std::optional<UpdateResult> query(UpdateSource source, const Version& current,
                                  const update_transport::Fetch& fetch, const std::atomic_bool* stop) {
    const auto list = source == gitee ? fetch(L"gitee.com", giteeList, maxList, true, stop)
                                      : fetch(L"api.github.com", githubList, maxList, true, stop);
    picojson::value root;
    if ((stop && *stop) || !parseJson(list, root) || !root.is<picojson::array>()) return std::nullopt;
    const picojson::value* latest = nullptr;
    Version newest{};
    for (const auto& release : root.get<picojson::array>()) {
        const auto number = releaseVersion(field(release, "tag_name"));
        if (!number || (latest && *number <= newest)) continue;
        const auto& draft = release.get("draft");
        const auto& prerelease = release.get("prerelease");
        // Gitee omits draft on public releases. GitHub must explicitly mark them as published.
        if ((source == github || release.contains("draft")) && (!draft.is<bool>() || draft.get<bool>())) continue;
        if (!prerelease.is<bool>() || prerelease.get<bool>()) continue;
        latest = &release;
        newest = *number;
    }
    if (!latest) return std::nullopt;
    UpdateResult result;
    result.source = source;
    const auto label = source == gitee ? L" · Gitee" : L" · GitHub";
    if (newest <= current) {
        result.status = std::wstring(L"当前没有可用的更新") + label;
        return result;
    }
    result.tag = field(*latest, "tag_name");
    const auto* info = findAsset(*latest, source, result.tag, nativeExe);
    if (!info) return std::nullopt;
    picojson::value manifest;
    if (source == gitee) {
        // Gitee's public release list has no asset digest or size. Never trust an EXE alone.
        if (!findAsset(*latest, source, result.tag, manifestName) || (stop && *stop)) return std::nullopt;
        const auto json = fetch(downloadHost(source), assetPath(source, result.tag, manifestName), 4096, true, stop);
        if (!parseJson(json, manifest) || field(manifest, "tag") != result.tag
            || field(manifest, "name") != toUtf8(nativeExe)) return std::nullopt;
        info = &manifest;
        result.digest = field(manifest, "sha256");
    } else {
        result.digest = field(*info, "digest");
        if (!result.digest.starts_with("sha256:")) return std::nullopt;
        result.digest.erase(0, 7);
    }
    const auto& bytes = info->get("size");
    if (!validDigest(result.digest) || !bytes.is<double>()) return std::nullopt;
    const double size = bytes.get<double>();
    if (size <= 0 || size > maxExecutable || std::floor(size) != size) return std::nullopt;
    result.size = static_cast<std::size_t>(size);
    result.status = L"发现新版本 " + fromUtf8(result.tag.substr(tagPrefix.size())) + label;
    return result;
}

} // namespace

UpdateResult update_transport::check(const Fetch& fetch, const std::atomic_bool* stop) {
    const auto current = semver(toUtf8(version));
    if (!current) return {L"本机版本号格式无效", {}, {}, 0};
    for (auto source : {gitee, github}) {
        if (stop && *stop) return {};
        auto result = query(source, *current, fetch, stop);
        if (stop && *stop) return {};
        if (result) return *result;
    }
    return {L"Gitee 和 GitHub 均无法检查更新，请稍后重试", {}, {}, 0};
}

UpdateResult checkForUpdate(const std::atomic_bool* stop) {
    return update_transport::check(get, stop);
}

std::string update_transport::download(const UpdateResult& release, std::wstring& error,
                                       const Fetch& fetch, const std::atomic_bool* stop) {
    error.clear();
    const auto number = releaseVersion(release.tag);
    const auto current = semver(toUtf8(version));
    if (!number || !current || *number <= *current || !release.size || release.size > maxExecutable
        || !validDigest(release.digest)) {
        error = L"缺少可校验的更新文件";
        return {};
    }
    // The fallback must match the exact version, size and digest the user agreed to install.
    bool invalid = false;
    for (auto source : {gitee, github}) {
        if (source == gitee && release.source == github) continue;
        if (stop && *stop) return {};
        auto bytes = fetch(downloadHost(source), assetPath(source, release.tag, nativeExe), release.size, false, stop);
        if (stop && *stop) return {};
        if (bytes.empty()) continue;
        if (bytes.size() == release.size && nativeExecutable(bytes) && sha256(bytes) == release.digest) return bytes;
        invalid = true;
    }
    if (invalid) error = L"更新文件校验失败，已停止安装";
    else error = L"更新下载失败，请稍后重试";
    return {};
}

void discardUpdate(const fs::path& stage) {
    if (!stage.empty()) removeStage(stage);
}

void cleanupUpdateStages() {
    std::error_code error;
    fs::directory_iterator it(executablePath().parent_path(), error), end;
    while (!error && it != end) {
        const auto stage = it->path();
        it.increment(error);
        if (!stage.filename().wstring().starts_with(stagingPrefix)) continue;
        const DWORD flags = GetFileAttributesW(stage.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES || !(flags & FILE_ATTRIBUTE_DIRECTORY)
            || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        std::error_code cleanup;
        if (!fs::is_regular_file(stage / completedName, cleanup)) continue;
        fs::remove(stage / helperName, cleanup);
        if (cleanup) continue;
        fs::remove(stage / completedName, cleanup);
        fs::remove(stage, cleanup);
    }
}

fs::path stageUpdate(const UpdateResult& release, std::wstring& error, const std::atomic_bool* stop) {
    error.clear();
    const auto executable = executablePath();
    if (_wcsicmp(executable.filename().c_str(), nativeExe) != 0) {
        error = L"请保留原始程序文件名后再更新";
        return {};
    }
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) {
        error = L"无法准备更新目录";
        return {};
    }
    wchar_t suffix[40]{};
    StringFromGUID2(id, suffix, std::size(suffix));
    const auto stage = executable.parent_path() / (std::wstring(stagingPrefix) + suffix);
    std::error_code fileError;
    if (!fs::create_directory(stage, fileError)) {
        error = L"当前程序目录不可写，无法安装更新";
        return {};
    }
    const auto bytes = update_transport::download(release, error, get, stop);
    if (bytes.empty() || (stop && *stop)) {
        removeStage(stage);
        return {};
    }
    std::ofstream output(stage / L"download.exe", std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output || !fs::copy_file(executable, stage / helperName, fileError)) {
        removeStage(stage);
        error = L"无法保存更新文件";
        return {};
    }
    return stage;
}

bool startUpdate(const fs::path& stage, const std::string& digest) {
    HANDLE parent{};
    const auto self = GetCurrentProcess();
    if (!DuplicateHandle(self, self, self, &parent, SYNCHRONIZE, TRUE, 0)) {
        removeStage(stage);
        return false;
    }
    const auto args = L" --apply-update " + std::to_wstring(reinterpret_cast<std::uintptr_t>(parent))
        + L" " + fromUtf8(digest);
    PROCESS_INFORMATION helper{};
    const bool started = launch(stage / helperName, args, parent, helper);
    CloseHandle(parent);
    if (started) {
        CloseHandle(helper.hThread);
        CloseHandle(helper.hProcess);
    } else {
        removeStage(stage);
    }
    return started;
}

int applyUpdate(HANDLE process, std::string_view digest) {
    const auto executable = executablePath();
    const auto stage = executable.parent_path();
    const auto destination = stage.parent_path() / nativeExe;
    if (executable.filename() != helperName || !stage.filename().wstring().starts_with(stagingPrefix) || !validDigest(digest)) {
        CloseHandle(process);
        return 5;
    }
    const auto wait = WaitForSingleObject(process, 30000);
    CloseHandle(process);
    if (wait != WAIT_OBJECT_0) return 5;

    const auto downloaded = stage / L"download.exe";
    const auto backup = stage / L"previous.exe";
    bool installed = false;
    std::error_code error;
    const auto size = fs::file_size(downloaded, error);
    if (!error && size > 0 && size <= maxExecutable) {
        std::string bytes(static_cast<std::size_t>(size), '\0');
        std::ifstream input(downloaded, std::ios::binary);
        if (input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))
            && input.peek() == std::char_traits<char>::eof() && nativeExecutable(bytes) && sha256(bytes) == digest) {
            input.close();
            installed = ReplaceFileW(destination.c_str(), downloaded.c_str(), backup.c_str(),
                                     REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr);
        }
    }

    const auto restart = [&](bool check) {
        PROCESS_INFORMATION next{};
        if (!launch(destination, L" --after-update", nullptr, next)) return false;
        CloseHandle(next.hThread);
        bool started = true;
        if (check) {
            const auto result = WaitForSingleObject(next.hProcess, 1500);
            DWORD code = 0;
            started = result == WAIT_TIMEOUT || (result == WAIT_OBJECT_0
                && GetExitCodeProcess(next.hProcess, &code) && code == 0);
        }
        CloseHandle(next.hProcess);
        return started;
    };
    if (installed && restart(true)) {
        fs::remove(downloaded, error);
        const auto previous = destination.parent_path() / backupName;
        if (MoveFileExW(backup.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::ofstream(stage / completedName).put('\n');
        }
        return 0;
    }
    if (fs::exists(backup, error)) {
        MoveFileExW(backup.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    restart(false);
    MessageBoxW(nullptr, L"无法完成更新。可在更新目录中检查上一个版本的备份。",
                L"外设电量", MB_OK | MB_ICONWARNING);
    return 5;
}

} // namespace pbt
