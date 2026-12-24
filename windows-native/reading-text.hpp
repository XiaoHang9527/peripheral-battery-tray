#pragma once

#include "devices.hpp"
#include <ctime>

namespace pbt {

using WallTime = std::chrono::system_clock::time_point;

inline std::wstring localText(const std::tm& local, const wchar_t* format) {
    wchar_t value[32]{};
    std::wcsftime(value, std::size(value), format, &local);
    return value;
}

inline std::wstring logTime(WallTime time) {
    const auto seconds = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
    if (localtime_s(&local, &seconds)) return {};
    return localText(local, L"%Y-%m-%d %H:%M:%S");
}

inline std::wstring readingTime(WallTime time, WallTime now = std::chrono::system_clock::now()) {
    if (time == WallTime{} || time > now) return L"时间未知";
    const auto seconds = std::chrono::system_clock::to_time_t(time);
    const auto current = std::chrono::system_clock::to_time_t(now);
    std::tm then{}, today{};
    if (localtime_s(&then, &seconds) || localtime_s(&today, &current)) return L"时间未知";
    // Local calendar dates keep yesterday correct over DST and year boundaries.
    const auto date = [](const std::tm& t) {
        return std::chrono::sys_days{std::chrono::year{t.tm_year + 1900} / (t.tm_mon + 1) / t.tm_mday};
    };
    const auto days = date(today) - date(then);
    if (days == std::chrono::days{1}) return L"昨天 " + localText(then, L"%H:%M");
    if (days != std::chrono::days{0}) {
        return localText(then, then.tm_year == today.tm_year ? L"%m-%d %H:%M" : L"%Y-%m-%d");
    }
    if (now - time < 1min) return L"刚刚";
    if (now - time < 1h) return std::to_wstring(std::chrono::duration_cast<std::chrono::minutes>(now - time).count()) + L" 分钟前";
    return localText(then, L"%H:%M");
}

inline std::wstring refreshSummary(const RefreshRequest& request, const std::vector<Device>& devices) {
    unsigned updated = 0, system = 0, pending = 0, missing = 0, offline = 0;
    auto remaining = request.keys;
    for (const auto& device : devices) {
        if (!request.matches(device.key)) continue;
        remaining.erase(device.key);
        if (!device.present) ++offline;
        else if (device.readingUnconfirmed) ++pending;
        else if (!device.fresh) ++missing;
        else if (device.bluetooth) ++system;
        else ++updated;
    }
    if (!request.all) offline += static_cast<unsigned>(remaining.size());
    std::wstring status;
    const auto add = [&](unsigned count, const wchar_t* label) {
        if (!count) return;
        if (!status.empty()) status += L" · ";
        status += std::to_wstring(count) + label;
    };
    add(updated, L" 已更新");
    add(system, L" 系统读数");
    add(pending, L" 待确认");
    add(missing, L" 未响应");
    add(offline, L" 已断开");
    return status.empty() ? L"未检测到受支持的设备" : status;
}

} // namespace pbt
