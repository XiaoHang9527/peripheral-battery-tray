#pragma once

#include "protocols.hpp"
#include "preferences.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pbt {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct InputActivity {
    Clock::time_point last{}, resumed{}, burst{};

    void observe(Clock::time_point now) {
        if (last == Clock::time_point{} || now - last >= 15s) resumed = now;
        if (last == Clock::time_point{} || now - last > 1500ms) burst = now;
        last = now;
    }

    bool recent(Clock::time_point now) const {
        return last != Clock::time_point{} && now >= last && now - last < 5s;
    }

    bool canPoll(Clock::time_point now, std::chrono::milliseconds idle, bool passive) const {
        if (passive || !recent(now) || idle >= 5s) return false;
        // Allow sustained activity on this device, never a busy unrelated input source.
        return idle >= 400ms || (last - burst >= 2s && now - last < 1500ms);
    }
};

using InputActivities = std::map<std::wstring, InputActivity>;

// SetupAPI lists the HID class, Raw Input can use the keyboard/mouse class.
// Keep the complete instance (including MI and collection) but discard the class GUID and optional suffix.
inline std::wstring inputKey(const std::wstring& path) {
    return path.substr(0, path.rfind(L"#{"));
}

// Coalesce rapid clicks without ever widening a set of targets to a full scan.
struct RefreshRequest {
    bool all = false;
    std::set<std::wstring> keys;
    bool manual() const { return all || !keys.empty(); }
    bool matches(const std::wstring& key) const { return all || keys.contains(key); }
    bool wantsBluetooth() const {
        if (all) return true;
        for (const auto& key : keys) if (key.starts_with(L"bluetooth:")) return true;
        return false;
    }
};

struct PollSchedule {
    Clock::time_point due{}, attempted{};

    bool ready(const InputActivity& activity, Clock::time_point now) const {
        return activity.recent(now) && activity.last > attempted && (now >= due || activity.resumed > attempted);
    }
};

struct ReceiverActivity {
    using Counters = std::array<std::uint8_t, 6>;
    std::optional<Counters> previous;
    std::array<InputActivity, 6> slots;
    std::array<PollSchedule, 6> discovery;
    std::array<Clock::time_point, 6> ignoreRepliesUntil{};
    Clock::time_point due{}, sampled{};

    void observe(const std::optional<Counters>& counters, Clock::time_point now, const InputActivity& input) {
        // A receiver can count background traffic. Require actual input from this same USB receiver.
        if (counters && previous && now - sampled < 3s && input.recent(now) && input.last + 500ms >= sampled) {
            for (std::size_t index = 0; index < slots.size(); ++index) {
                if (sampled >= ignoreRepliesUntil[index] && (*counters)[index] != (*previous)[index]) {
                    slots[index].observe(now);
                }
            }
        }
        previous = counters;
        sampled = now;
        due = now + (counters ? 1s : 30s);
    }

    void queriedDevice(unsigned slot, Clock::time_point now) {
        // Ignore the receiver's count of any replies to our own battery and identity requests.
        ignoreRepliesUntil[slot - 1] = now + 500ms;
    }
};

struct Device {
    std::wstring key;
    std::wstring name;
    std::wstring profile, protocol;
    unsigned vid = 0, pid = 0, slot = 0;
    Reading reading;
    bool present = false;
    bool fresh = false;
    Clock::time_point disconnected{};
    std::chrono::system_clock::time_point updated{}, lastAttempt{};
    bool bluetooth = false;
    bool readingUnconfirmed = false;
    bool operator==(const Device&) const = default;

    std::optional<int> displayLevel() const {
        return present && reading.wired ? std::nullopt : reading.level;
    }

    void acceptReading(Reading value, std::chrono::system_clock::time_point now) {
        // A wired Compx reply carries no percentage. Retain its last wireless reading.
        if (value.wired) value.level = reading.level;
        else updated = now;
        reading = value;
        fresh = true;
        readingUnconfirmed = false;
    }
};

struct HidInterface {
    std::wstring path, instance;
    std::array<std::uint8_t, 16> container;
    unsigned vid, pid, page, usage, input, output, feature;
};

struct BluetoothDevice {
    std::uint64_t address;
    std::wstring name;
    std::optional<int> level;
    std::chrono::system_clock::time_point reportedAt{};
    bool lowEnergy = false;
};

std::vector<HidInterface> enumerateHid();
std::vector<std::wstring> takeHidDiagnostics();
std::vector<BluetoothDevice> connectedBluetoothDevices(const std::atomic_bool& stop);
std::wstring fromUtf8(std::string_view input);
std::string toUtf8(std::wstring_view input);

class Scanner {
public:
    std::vector<Device> sample(const std::atomic_bool& stop, const Options& options, const RefreshRequest& request,
                               bool rescan = false, const InputActivities& activity = {},
                               bool (*allowAutomatic)(const InputActivity&) = nullptr);
    Clock::time_point nextWake(int retention) const;

private:
    struct Entry {
        Device device;
        PollSchedule schedule;
        Clock::time_point completed{};
        unsigned failures = 0;
        std::optional<int> pendingLevel;
        std::map<unsigned, unsigned> features;
        std::optional<bool> percentage;
        bool named = false;
        bool kindKnown = false;
    };
    std::map<std::wstring, Entry> entries_;
    std::map<std::wstring, ReceiverActivity> receiverActivity_;
    std::vector<HidInterface> interfaces_;
    std::vector<BluetoothDevice> bluetoothDevices_;
    Clock::time_point inventoryDue_{}, bluetoothDue_{};
};

} // namespace pbt
