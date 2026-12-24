#pragma once

#include "reading-text.hpp"
#include "update.hpp"
#include <algorithm>
#include <tuple>

namespace pbt {

inline void sortDevices(std::vector<Device>& devices, const Options& settings) {
    const auto rank = [&](const Device& d) {
        const int n = settings.policy(d.profile).rank;
        return n ? n : INT_MAX;
    };
    std::sort(devices.begin(), devices.end(), [&](const Device& a, const Device& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.key < b.key;
    });
}

inline void reorderDevices(Options& settings, const std::vector<Device>& rows, int from, int to) {
    if (from < 0 || to < 0 || std::max(from, to) >= static_cast<int>(rows.size()) || from == to) return;
    int last = 0;
    for (const auto& [id, policy] : settings.profiles) last = std::max(last, policy.rank);
    std::vector<int> ranks;
    std::vector<std::wstring> ids;
    for (const auto& row : rows) {
        const int rank = settings.policy(row.profile).rank;
        ranks.push_back(rank ? rank : ++last);
        ids.push_back(row.profile);
    }
    const auto moved = ids[from];
    ids.erase(ids.begin() + from);
    ids.insert(ids.begin() + to, moved);
    // Keep the positions reserved for temporarily disconnected devices.
    for (std::size_t i = 0; i < ids.size(); ++i) settings.profiles[ids[i]].rank = ranks[i];
}

inline const Device* trayDevice(const std::vector<Device>& devices, const Options& options) {
    const Device* best = nullptr;
    const Device* charging = nullptr;
    const auto priority = [](const Device& d) {
        return std::tuple(!d.fresh, d.reading.charging, d.reading.fault, *d.reading.level);
    };
    for (const auto& device : devices) {
        if (!device.present || device.reading.wired) continue;
        if (device.reading.charging && device.fresh && !charging) charging = &device;
        if (!device.displayLevel()) continue;
        if (!options.pinned.empty() && device.profile == options.pinned) return &device;
        if (!best || priority(device) < priority(*best)) best = &device;
    }
    return best ? best : charging;
}

inline bool needsAlert(const Device& device, const Options& options, bool& alerted) {
    const auto& r = device.reading;
    if (!device.present || !device.fresh || device.readingUnconfirmed || !r.level || r.wired || r.fault) return false;
    const auto threshold = options.thresholdFor(device.profile);
    if (*r.level > threshold + 5) alerted = false;
    return options.policy(device.profile).notify && !alerted && !r.charging && *r.level <= threshold;
}

inline std::wstring connectionLabel(const Device& device) {
    if (device.bluetooth) return device.protocol + L" · Windows";
    wchar_t id[16]{};
    swprintf(id, std::size(id), L"%04X:%04X", device.vid, device.pid);
    return device.protocol + L" · " + id + (device.slot ? L" · 槽位 " + std::to_wstring(device.slot) : L"");
}

// Only technical fields from the cached sample. Device names, aliases, paths and Bluetooth addresses stay local.
inline std::wstring diagnosticText(const Device& device, const Options& options) {
    std::wstring result = L"外设电量 " + std::wstring(version) + L"\r\n" + connectionLabel(device);
    result += L"\r\n状态 ";
    if (!device.present) result += L"已断开";
    else if (device.readingUnconfirmed) result += L"电量待确认";
    else if (!device.fresh) result += device.lastAttempt == WallTime{} ? L"暂无读数" : L"未收到新读数";
    else if (device.bluetooth) result += L"Windows 系统读数";
    else if (device.reading.fault) result += L"电池异常";
    else if (device.reading.wired) result += L"已接线";
    else result += device.reading.charging ? L"充电中" : L"已响应";
    if (auto level = device.displayLevel()) result += L"\r\n上次电量 " + std::to_wstring(*level) + L"%";
    result += L"\r\n读数时间 " + (device.updated == WallTime{} ? std::wstring(L"未知") : logTime(device.updated));
    if (!device.bluetooth) {
        result += L"\r\n最近查询 " + (device.lastAttempt == WallTime{} ? std::wstring(L"尚未查询") : logTime(device.lastAttempt));
        result += L"\r\n活动时刷新间隔 " + std::to_wstring(options.intervalFor(device.profile)) + L" 秒";
    }
    return result;
}

} // namespace pbt
