#pragma once

#include <windows.h>
#include <filesystem>
#include <map>
#include <string>

namespace pbt {

enum class Theme { system, light, dark };

struct DevicePolicy {
    // Zero inherits the global setting. Rank zero places new devices after explicitly ordered ones.
    int low = 0, interval = 0, rank = 0;
    bool notify = true;
    bool operator==(const DevicePolicy&) const = default;
};

struct Options {
    Theme theme = Theme::system;
    int interval = 60;
    int low = 20;
    int retention = 2;
    bool rings = true;
    int logSize = 512;
    int logCopies = 1;
    int logDays = 0;
    std::wstring pinned;
    std::map<std::wstring, DevicePolicy> profiles;

    bool operator==(const Options&) const = default;

    DevicePolicy policy(const std::wstring& id) const {
        const auto it = profiles.find(id);
        return it == profiles.end() ? DevicePolicy{} : it->second;
    }
    int thresholdFor(const std::wstring& id) const {
        const int value = policy(id).low;
        return value ? value : low;
    }
    int intervalFor(const std::wstring& id) const {
        const int value = policy(id).interval;
        return value ? value : interval;
    }
};

std::filesystem::path executablePath();
std::filesystem::path dataPath();
std::wstring profileKey(std::wstring_view device);
bool setAutostart(bool enabled);
bool hasAutostart();
bool systemDark(bool taskbar);

class Preferences {
public:
    explicit Preferences(const std::filesystem::path& directory);
    Options load() const;
    bool save(const Options& options, const std::map<std::wstring, bool>& rings = {},
              const std::map<std::wstring, std::wstring>& aliases = {}) const;
    bool setRings(bool visible) const;
    std::wstring alias(const std::wstring& key) const;
    bool setAlias(const std::wstring& key, const std::wstring& name) const;
    bool ring(const std::wstring& key) const;
    bool setRing(const std::wstring& key, bool visible) const;

private:
    std::wstring read(const wchar_t* section, const wchar_t* key, const wchar_t* fallback) const;
    bool write(const wchar_t* section, const wchar_t* key, const wchar_t* value) const;
    int number(const wchar_t* key, int fallback, int low, int high, const wchar_t* section = L"tray") const;
    std::filesystem::path path_;
};

} // namespace pbt
