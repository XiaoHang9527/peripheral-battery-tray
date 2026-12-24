#pragma once

#include <windows.h>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace pbt {

inline constexpr auto version = L"0.3.1";
inline constexpr auto nativeExe = L"peripheral-battery-tray-native.exe";

enum class UpdateSource { gitee, github };

struct UpdateResult {
    std::wstring status;
    std::string tag;
    std::string digest;
    std::size_t size = 0;
    UpdateSource source = UpdateSource::gitee;
};

UpdateResult checkForUpdate(const std::atomic_bool* stop = nullptr);
std::filesystem::path stageUpdate(const UpdateResult& release, std::wstring& error, const std::atomic_bool* stop = nullptr);
bool startUpdate(const std::filesystem::path& stage, const std::string& digest);
void discardUpdate(const std::filesystem::path& stage);
void cleanupUpdateStages();
int applyUpdate(HANDLE process, std::string_view digest);

} // namespace pbt
