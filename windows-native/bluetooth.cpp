#include "devices.hpp"

#include <windows.h>
#include <bluetoothapis.h>
#include <cfg.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>

#include <array>
#include <bit>
#include <cstddef>
#include <utility>

namespace pbt {
namespace {

constexpr std::wstring_view classicPrefix = L"BTHENUM\\DEV_";
constexpr std::wstring_view lowEnergyPrefix = L"BTHLE\\DEV_";
constexpr std::wstring_view handsFreePrefix = L"BTHENUM\\{0000111E-0000-1000-8000-00805F9B34FB}";
constexpr std::wstring_view headsetPrefix = L"BTHENUM\\{00001108-0000-1000-8000-00805F9B34FB}";
// Windows caches Battery Service values on the LE device and HFP values on profile nodes.
constexpr DEVPROPKEY batteryLevelKey{{0x104ea319, 0x6ee2, 0x4701, {0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5}}, 2};
constexpr DEVPROPKEY batteryReportTimeKey{batteryLevelKey.fmtid, 7};
using ContainerId = std::array<std::byte, sizeof(GUID)>;

struct InfoSet {
    HDEVINFO handle;
    ~InfoSet() { SetupDiDestroyDeviceInfoList(handle); }
};

template<class T>
std::optional<T> property(HDEVINFO devices, SP_DEVINFO_DATA& node, const DEVPROPKEY& key, DEVPROPTYPE expected) {
    T value{};
    DEVPROPTYPE type{};
    DWORD written{};
    if (!SetupDiGetDevicePropertyW(devices, &node, &key, &type, reinterpret_cast<BYTE*>(&value), sizeof(value), &written, 0)
        || type != expected || written != sizeof(value)) return std::nullopt;
    return value;
}

std::optional<std::uint64_t> physicalAddress(std::wstring_view instance, std::wstring_view prefix) {
    constexpr std::size_t digits = 12;
    if (!instance.starts_with(prefix) || instance.size() <= prefix.size() + digits
        || instance[prefix.size() + digits] != L'\\') return std::nullopt;
    std::uint64_t address = 0;
    for (const wchar_t digit : instance.substr(prefix.size(), digits)) {
        if (digit >= L'0' && digit <= L'9') address = (address << 4) | (digit - L'0');
        else if (digit >= L'A' && digit <= L'F') address = (address << 4) | (digit - L'A' + 10);
        else return std::nullopt;
    }
    return address ? std::optional{address} : std::nullopt;
}

struct HeadsetNodes {
    std::optional<std::uint64_t> address;
    std::optional<int> profileLevel, physicalLevel;
    bool hasAudioProfile = false;
};

std::vector<BluetoothDevice> connectedHeadsets(const std::atomic_bool& stop) {
    if (stop) return {};
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
    search.dwSize = sizeof(search);
    search.fReturnConnected = TRUE;
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    const auto found = BluetoothFindFirstDevice(&search, &info);
    if (!found) return {};
    struct Find {
        HBLUETOOTH_DEVICE_FIND handle;
        ~Find() { BluetoothFindDeviceClose(handle); }
    } radioSearch{found};
    std::map<std::uint64_t, std::wstring> connected;
    do {
        if (stop) return {};
        if (info.fConnected) connected.try_emplace(info.Address.ullLong, info.szName);
    } while (BluetoothFindNextDevice(found, &info));
    if (connected.empty()) return {};

    const auto devices = SetupDiGetClassDevsW(nullptr, L"BTHENUM", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (devices == INVALID_HANDLE_VALUE) return {};
    const InfoSet guard{devices};

    std::map<ContainerId, HeadsetNodes> groups;
    for (DWORD index = 0; !stop; ++index) {
        SP_DEVINFO_DATA node{};
        node.cbSize = sizeof(node);
        if (!SetupDiEnumDeviceInfo(devices, index, &node)) break;
        wchar_t id[512]{};
        if (!SetupDiGetDeviceInstanceIdW(devices, &node, id, std::size(id), nullptr)) continue;
        CharUpperBuffW(id, static_cast<DWORD>(wcslen(id)));
        const std::wstring_view instance(id);
        const auto address = physicalAddress(instance, classicPrefix);
        const bool audioProfile = instance.starts_with(handsFreePrefix) || instance.starts_with(headsetPrefix);
        if (!audioProfile && (!address || !connected.contains(*address))) continue;
        const auto container = property<GUID>(devices, node, DEVPKEY_Device_ContainerId, DEVPROP_TYPE_GUID);
        if (!container) continue;
        const auto key = std::bit_cast<ContainerId>(*container);
        if (key == ContainerId{}) continue;
        auto& group = groups[key];
        const auto level = property<BYTE>(devices, node, batteryLevelKey, DEVPROP_TYPE_BYTE);
        if (address) {
            group.address = address;
            if (level && *level <= 100) group.physicalLevel = *level;
        } else {
            group.hasAudioProfile = true;
            if (level && *level <= 100) {
                // Prefer Hands-Free when a device exposes both Hands-Free and Headset profiles.
                if (!group.profileLevel || instance.starts_with(handsFreePrefix)) group.profileLevel = *level;
            }
        }
    }

    std::vector<BluetoothDevice> result;
    for (const auto& [key, group] : groups) {
        if (!group.address || !group.hasAudioProfile) continue;
        const auto device = connected.find(*group.address);
        if (device == connected.end()) continue;
        result.push_back({*group.address, device->second.empty() ? L"蓝牙耳机" : device->second,
                          group.profileLevel ? group.profileLevel : group.physicalLevel});
    }
    return result;
}

std::chrono::system_clock::time_point batteryReportTime(HDEVINFO devices, SP_DEVINFO_DATA& node) {
    const auto value = property<FILETIME>(devices, node, batteryReportTimeKey, DEVPROP_TYPE_FILETIME);
    if (!value) return {};
    constexpr std::uint64_t unixEpoch = 116444736000000000ULL;
    const auto ticks = (std::uint64_t{value->dwHighDateTime} << 32) | value->dwLowDateTime;
    if (ticks <= unixEpoch) return {};
    const auto seconds = std::chrono::seconds((ticks - unixEpoch) / 10000000);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch());
    if (seconds > now) return {};
    return std::chrono::system_clock::time_point{seconds};
}

void appendConnectedLowEnergyDevices(std::vector<BluetoothDevice>& result, const std::atomic_bool& stop) {
    if (stop) return;
    const auto devices = SetupDiGetClassDevsW(nullptr, L"BTHLE", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (devices == INVALID_HANDLE_VALUE) return;
    const InfoSet guard{devices};
    for (DWORD index = 0; !stop; ++index) {
        SP_DEVINFO_DATA node{};
        node.cbSize = sizeof(node);
        if (!SetupDiEnumDeviceInfo(devices, index, &node)) break;
        const auto status = property<ULONG>(devices, node, DEVPKEY_Device_DevNodeStatus, DEVPROP_TYPE_UINT32);
        if (!status || (*status & DN_DEVICE_DISCONNECTED) || !(*status & DN_STARTED)) continue;
        const auto level = property<BYTE>(devices, node, batteryLevelKey, DEVPROP_TYPE_BYTE);
        if (!level || *level > 100) continue;
        wchar_t id[512]{};
        if (!SetupDiGetDeviceInstanceIdW(devices, &node, id, std::size(id), nullptr)) continue;
        CharUpperBuffW(id, static_cast<DWORD>(wcslen(id)));
        const auto address = physicalAddress(id, lowEnergyPrefix);
        if (!address) continue;
        wchar_t name[256]{};
        DEVPROPTYPE nameType{};
        const bool named = SetupDiGetDevicePropertyW(devices, &node, &DEVPKEY_Device_FriendlyName, &nameType,
            reinterpret_cast<BYTE*>(name), sizeof(name), nullptr, 0) && nameType == DEVPROP_TYPE_STRING;
        name[std::size(name) - 1] = L'\0';
        result.push_back({*address, named && name[0] ? name : L"蓝牙设备", *level, batteryReportTime(devices, node), true});
    }
}

} // namespace

std::vector<BluetoothDevice> connectedBluetoothDevices(const std::atomic_bool& stop) {
    std::vector<BluetoothDevice> result;
    appendConnectedLowEnergyDevices(result, stop);
    // The scanner keeps one row per address. Prefer a valid Battery Service reading for dual-mode devices.
    auto headsets = connectedHeadsets(stop);
    for (auto& headset : headsets) result.push_back(std::move(headset));
    return result;
}

} // namespace pbt
