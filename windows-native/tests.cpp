#include "devices.hpp"
#include "reading-text.hpp"
#include "update-transport.hpp"
#include "device-management.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <iostream>

using namespace pbt;

namespace pbt {
// Test build: no Bluetooth backend or real HID handles.
static std::vector<unsigned> queries;
static int keyboardLevel = 80, systemReads = 0;
static bool respond = true;

std::vector<HidInterface> simulatedInterfaces() {
    return {
        {L"keys", L"keyboard", {1}, 0x3554, 0xfa09, 0xff02, 2, 20, 20, 0},
        {L"rawKeys#{HID}\\KBD", L"input", {1}, 0x3554, 0xfa09, 1, 6, 8, 0, 0},
        {L"long", L"receiver", {2}, 0x046d, 0xc52b, 0xff00, 2, 20, 20, 0},
        {L"short", L"receiver", {2}, 0x046d, 0xc52b, 0xff00, 1, 7, 7, 0}
    };
}

std::vector<BluetoothDevice> connectedBluetoothDevices(const std::atomic_bool&) {
    ++systemReads;
    return {{17, L"Remote", 75}};
}

std::vector<std::uint8_t> simulateExchange(const HidInterface& hid, Report packet) {
    std::vector<std::uint8_t> reply(20);
    if (hid.instance == L"keyboard") {
        queries.push_back(0);
        reply[0] = 0x13;
        reply[1] = packet[1] | 0x80;
        reply[5] = static_cast<std::uint8_t>(keyboardLevel);
        reply[6] = 1;
        reply[10] = 0xcd;
        reply[19] = checksum(Report(reply).first(19));
    } else if (packet[1] == 0xff) {
        assert(packet[2] == 0x83 && packet[3] == 0xb3);
        std::copy_n(packet.begin(), 4, reply.begin());
        reply[0] = 0x11;
    } else {
        queries.push_back(packet[1]);
        if (!respond || packet[1] > 2) return {};
        std::copy_n(packet.begin(), 4, reply.begin());
        if (packet[2] == 0 && (packet[3] >> 4) == 1) reply[4] = 2;
        else if (packet[2] == 0 && packet[4] == 0x10) reply[4] = 5;
        else if (packet[2] == 5) reply[4] = 90;
    }
    return reply;
}
} // namespace pbt

void testScanner() {
    Scanner scanner;
    Options settings;
    std::atomic_bool stop = false;
    const auto run = [&](const RefreshRequest& request, const InputActivities& activity = {}, bool passive = false) {
        queries.clear();
        return scanner.sample(stop, settings, request, false, activity,
            passive ? +[](const InputActivity&) { return false; } : +[](const InputActivity&) { return true; });
    };
    const auto only = [](unsigned slot) {
        return !queries.empty() && std::all_of(queries.begin(), queries.end(), [=](auto n) { return n == slot; });
    };
    const auto initial = run({});
    assert(queries.empty() && initial.size() == 2 && systemReads == 1);
    InputActivities input;
    input[L"otherKeyboard"].observe(Clock::now());
    run({}, input);
    assert(queries.empty());
    assert(inputKey(L"USB&MI_01&COL01#8&1#{HID}") == inputKey(L"USB&MI_01&COL01#8&1#{MOUSE}"));
    assert(inputKey(L"USB&MI_01&COL01#8&1#{HID}") != inputKey(L"USB&MI_01&COL02#8&1#{MOUSE}"));
    input[inputKey(L"rawKeys#{KEYBOARD}")].observe(Clock::now());
    run({}, input, true);
    assert(queries.empty());
    run({}, input);
    assert(only(0));
    run({}, input);
    assert(queries.empty());
    settings.profiles[profileKey(L"keyboard")].interval = 5;
    run({});
    assert(queries.empty());
    input[L"rawKeys"].observe(Clock::now() - 6s);
    run({}, input);
    assert(queries.empty());
    const RefreshRequest mouse{false, {L"receiver:1"}};
    run(mouse);
    assert(only(1));
    run({false, {L"receiver:2"}});
    assert(only(2));
    respond = false;
    const auto failed = run(mouse);
    assert(only(1) && systemReads == 1);
    for (const auto& d : failed) if (d.key == L"receiver:1") assert(d.lastAttempt != WallTime{} && !d.fresh);
    assert(refreshSummary(mouse, failed) == L"1 未响应");
    respond = true;
    const RefreshRequest remote{false, {L"bluetooth:17"}};
    const auto cached = run(remote);
    assert(queries.empty() && systemReads == 2 && refreshSummary(remote, cached) == L"1 系统读数");
    for (const auto& d : cached) if (d.bluetooth) assert(d.updated == WallTime{});
    const RefreshRequest keyboard{false, {L"keyboard"}};
    keyboardLevel = 4;
    const auto suspect = run(keyboard);
    assert(only(0) && refreshSummary(keyboard, suspect) == L"1 待确认");
    for (const auto& d : suspect) if (d.key == L"keyboard") assert(!d.fresh && d.displayLevel() == 80);
    run({});
    assert(queries.empty());
    keyboardLevel = 79;
    const auto recovered = run(keyboard);
    for (const auto& d : recovered) if (d.key == L"keyboard") assert(d.fresh && d.displayLevel() == 79);
    const RefreshRequest all{true, {}};
    const auto result = run(all);
    assert(refreshSummary(all, result) == L"3 已更新 · 1 系统读数");
    respond = false;
    assert(refreshSummary(all, run(all)) == L"1 已更新 · 1 系统读数 · 2 未响应");
    assert(refreshSummary(mouse, {}) == L"1 已断开");
    stop = true;
    run(all);
    assert(queries.empty());
}

void testDeviceManagement() {
    namespace fs = std::filesystem;
    const auto tmp = fs::temp_directory_path() / (L"pbt-prefs-" + std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(tmp));
    Preferences prefs(tmp);
    Device mouse, keyboard, remote;
    mouse.key = L"private-path";
    mouse.name = L"Private owner";
    mouse.protocol = L"Logitech HID++";
    mouse.vid = 0x046d;
    mouse.pid = 0xc52b;
    mouse.slot = 2;
    keyboard.key = L"keys";
    remote.key = L"bluetooth:12345678";
    remote.bluetooth = true;
    for (auto d : {&mouse, &keyboard, &remote}) {
        d->profile = profileKey(d->key);
        d->present = d->fresh = true;
    }
    mouse.reading.level = 18;
    keyboard.reading.level = 12;
    remote.reading.level = 40;
    assert(prefs.setAlias(mouse.key, L"旧版名称") && prefs.setRing(keyboard.key, false));
    auto settings = prefs.load();
    assert(settings.pinned.empty() && settings.profiles.empty());
    std::vector<Device> rows{mouse, keyboard, remote};
    assert(trayDevice(rows, settings) == &rows[1]);
    settings.pinned = mouse.profile;
    assert(trayDevice(rows, settings) == &rows[0]);
    rows[0].present = false;
    assert(trayDevice(rows, settings) == &rows[1]);
    rows[0].present = true;
    rows[0].reading.wired = true;
    assert(trayDevice(rows, settings) == &rows[1]);
    rows[0].reading.wired = false;
    assert(trayDevice(rows, settings) == &rows[0]);
    settings.profiles[mouse.profile] = {15, 90, 0, true};
    settings.profiles[keyboard.profile].notify = false;
    assert(settings.intervalFor(mouse.profile) == 90 && settings.intervalFor(keyboard.profile) == 60);
    bool alerted = false;
    assert(!needsAlert(mouse, settings, alerted) && !needsAlert(keyboard, settings, alerted));
    mouse.reading.level = 15;
    assert(needsAlert(mouse, settings, alerted));
    alerted = true;
    assert(!needsAlert(mouse, settings, alerted));
    mouse.reading.level = 21;
    assert(!needsAlert(mouse, settings, alerted) && !alerted);
    mouse.reading.level = 8;
    mouse.readingUnconfirmed = true;
    assert(!needsAlert(mouse, settings, alerted));
    const auto report = diagnosticText(mouse, settings);
    assert(report.find(mouse.name) == std::wstring::npos && report.find(mouse.key) == std::wstring::npos);
    assert(report.find(L"046D:C52B") != std::wstring::npos && report.find(L"90 秒") != std::wstring::npos);
    assert(diagnosticText(remote, settings).find(L"12345678") == std::wstring::npos);
    reorderDevices(settings, rows, 2, 0);
    sortDevices(rows, settings);
    assert(rows[0].key == remote.key && rows[1].key == mouse.key);
    reorderDevices(settings, {remote, keyboard}, 1, 0);
    sortDevices(rows, settings);
    assert(rows[0].key == keyboard.key && rows[1].key == mouse.key && rows[2].key == remote.key);
    assert(prefs.save(settings));
    const auto loaded = Preferences(tmp).load();
    assert(loaded.profiles == settings.profiles && loaded.pinned == mouse.profile);
    assert(loaded.intervalFor(mouse.profile) == 90 && loaded.thresholdFor(mouse.profile) == 15);
    assert(loaded.intervalFor(remote.profile) == 60 && loaded.thresholdFor(remote.profile) == 20);
    assert(!prefs.ring(keyboard.key) && prefs.alias(mouse.key) == L"旧版名称");
    assert(prefs.save(Options{}));
    assert(prefs.load().profiles.empty() && prefs.load().pinned.empty());
    assert(prefs.alias(mouse.key) == L"旧版名称");
    assert(fs::remove(tmp / L"settings.ini") && fs::remove(tmp));
    std::cout << "Device preferences, tray fallback, reminders, sorting and diagnostics passed.\n";
}

void testUpdates() {
    const auto release = [](std::string tag, std::string flags) {
        return "{\"tag_name\":\"" + tag + "\"," + flags
            + R"(,"assets":[{"name":"peripheral-battery-tray-native.exe","browser_download_url":"https://github.com/XiaoHang9527/peripheral-battery-tray/releases/download/)"
            + tag + R"(/peripheral-battery-tray-native.exe","size":123,"digest":"sha256:)" + std::string(64, 'a') + "\"}]}";
    };
    const auto beta = release("native-v99.1.0", R"("draft":false,"prerelease":true)");
    const auto draft = release("native-v99.2.0", R"("draft":true,"prerelease":false)");
    const auto unknown = release("native-v99.3.0", R"("draft":false)");
    const auto stable = release("native-v99.0.0", R"("draft":false,"prerelease":false)");
    const auto excluded = "[" + beta + "," + draft + "," + unknown;
    const std::string giteeBase = "https://gitee.com/xiaohang_hw/peripheral-battery-tray/releases/download/native-v99.0.0/";
    const std::string name = "peripheral-battery-tray-native.exe";
    const std::string info = "peripheral-battery-tray-native.json";
    const auto asset = [&](const std::string& file) {
        return "{\"name\":\"" + file + "\",\"browser_download_url\":\"" + giteeBase + file + "\"}";
    };
    const auto catalog = R"([{"tag_name":"native-v99.0.0","prerelease":false,"assets":[)" + asset(name)
        + "," + asset(info) + "]}]";
    const std::string hash = "b65719fb998842297bed42d1fde32c86e9b633eb0e63232f25bf5fc220643a6d";
    const auto manifest = R"({"tag":"native-v99.0.0","name":"peripheral-battery-tray-native.exe","size":512,"sha256":")"
        + hash + "\"}";
    const auto fallback = excluded + "," + stable + "]";
    std::vector<std::wstring> hosts;
    std::string mirror = catalog, metadata = manifest, githubList = fallback;
    std::atomic_bool stop = false;
    bool cancel = false;
    const auto fetch = [&](std::wstring_view host, const std::wstring& path, std::size_t limit, bool json, auto*) {
        assert(json && limit > 0);
        hosts.emplace_back(host);
        if (cancel) stop = true;
        if (host == L"api.github.com") return githubList;
        assert(host == L"gitee.com");
        if (path.ends_with(L".json")) {
            assert(path == L"/xiaohang_hw/peripheral-battery-tray/releases/download/native-v99.0.0/peripheral-battery-tray-native.json");
            return metadata;
        }
        assert(path.starts_with(L"/api/v5/repos/xiaohang_hw/peripheral-battery-tray/releases?"));
        return mirror;
    };
    const auto check = [&] { hosts.clear(); return update_transport::check(fetch, &stop); };
    auto found = check();
    assert(found.source == UpdateSource::gitee && found.tag == "native-v99.0.0" && found.digest == hash);
    assert(hosts.size() == 2 && hosts.back() == L"gitee.com");
    mirror = R"([{"tag_name":"native-v0.0.1","prerelease":false},{"tag_name":"native-v99.5.1","prerelease":true},
        {"tag_name":"native-v99.4.0","draft":true,"prerelease":false},{"tag_name":"v99.0.0","prerelease":false}])";
    auto current = check();
    assert(current.tag.empty() && current.status.find(L"Gitee") != std::wstring::npos && hosts.size() == 1);
    for (const auto& bad : {"", "not json", "[]", "[null]", R"([{"tag_name":"native-v99.0.0","prerelease":false}])"}) {
        mirror = bad;
        auto backup = check();
        assert(backup.source == UpdateSource::github && backup.tag == "native-v99.0.0");
        assert(hosts.size() == 2 && hosts.front() == L"gitee.com" && hosts.back() == L"api.github.com");
    }
    mirror = catalog;
    mirror.replace(mirror.find("gitee.com"), 9, "other.com");
    assert(check().source == UpdateSource::github && hosts.size() == 2);
    mirror = catalog;
    for (const auto& bad : {std::string{}, manifest + "bad", std::string(manifest).replace(manifest.find(hash), 1, "z"),
             std::string(manifest).replace(manifest.find("99."), 2, "98"),
             std::string(manifest).replace(manifest.find("512"), 3, "0")}) {
        metadata = bad;
        assert(check().source == UpdateSource::github && hosts.size() == 3);
    }
    githubList = excluded + "]";
    assert(check().tag.empty());
    githubList.clear();
    auto failed = check();
    assert(failed.tag.empty() && failed.status.find(L"均无法") != std::wstring::npos);
    cancel = true;
    assert(check().status.empty() && hosts.size() == 1);
    assert(check().tag.empty() && hosts.empty());
    stop = cancel = false;

    // Minimal synthetic x64 GUI image for the existing header and SHA-256 checks.
    std::string image(512, '\0');
    image.replace(0, 2, "MZ");
    image[60] = 64;
    image.replace(64, 2, "PE");
    image.replace(68, 2, "\x64\x86");
    image.replace(88, 2, "\x0b\x02");
    image[156] = 2;
    std::wstring error;
    std::string primary = image, secondary = image;
    const auto download = [&] {
        hosts.clear();
        return update_transport::download(found, error, [&](std::wstring_view host, const std::wstring& path,
                                                            std::size_t limit, bool json, auto*) {
            assert(!json && limit == 512 && path.ends_with(L"/native-v99.0.0/peripheral-battery-tray-native.exe"));
            hosts.emplace_back(host);
            if (cancel) stop = true;
            return host == L"gitee.com" ? primary : secondary;
        }, &stop);
    };
    assert(download() == image && hosts.size() == 1 && hosts.front() == L"gitee.com");
    primary.clear();
    assert(download() == image && hosts.size() == 2 && hosts.back() == L"github.com");
    primary = image;
    primary.back() = 'x';
    assert(download() == image && hosts.size() == 2);
    secondary = primary;
    assert(download().empty() && !error.empty() && hosts.size() == 2);
    cancel = true;
    assert(download().empty() && hosts.size() == 1);
    stop = cancel = false;
    found.source = UpdateSource::github;
    secondary = image;
    assert(download() == image && hosts.size() == 1 && hosts.front() == L"github.com");
    found.tag = "native-v99.0.0/other";
    assert(download().empty() && hosts.empty());
    std::cout << "Gitee-first checks, GitHub fallback, manifest validation, downloads and cancellation passed.\n";
}

int main() {
    testDeviceManagement();
    testScanner();
    testUpdates();
    std::tm jan{};
    jan.tm_year = 126;
    jan.tm_mday = 1;
    jan.tm_min = 10;
    jan.tm_isdst = -1;
    const auto now = std::chrono::system_clock::from_time_t(std::mktime(&jan));
    assert(readingTime(now - 30s, now) == L"刚刚");
    assert(readingTime(now - 8min, now) == L"8 分钟前");
    assert(readingTime(now - 11min, now) == L"昨天 23:59");
    assert(readingTime(now - 48h, now) == L"2025-12-30");
    assert(logTime(now) == L"2026-01-01 00:10:00");
    assert(readingTime({}, now) == L"时间未知");
    const auto start = Clock::time_point{20s};
    InputActivity continuous;
    PollSchedule active{start + 60s, start};
    int polls = 0;
    for (int i = 0; i <= 1200; ++i) {
        const auto t = start + i * 100ms;
        continuous.observe(t);
        assert(!continuous.canPoll(t, 0ms, true));
        if (i % 5 == 0 && active.ready(continuous, t) && continuous.canPoll(t, 0ms, false)) {
            active = {t + 60s, t};
            ++polls;
        }
    }
    assert(polls == 2);
    assert(!continuous.canPoll(start + 125s, 500ms, false));
    continuous.observe(start + 180s);
    assert(!continuous.canPoll(start + 180s, 0ms, false));
    assert(continuous.canPoll(start + 180s + 400ms, 400ms, false));
    assert(!continuous.canPoll(start + 180s + 400ms, 400ms, true));
    assert(!continuous.canPoll(start + 180s + 400ms, 5s, false));
    std::optional<int> pending;
    assert(!acceptHidLevel(Reading{4}, Reading{90}, pending));
    assert(acceptHidLevel(Reading{4}, Reading{90}, pending));
    assert(acceptHidLevel(Reading{85, true}, Reading{20}, pending));
    assert(!pending);
    std::cout << "Offline scanner, sleep guards, refresh status, reading times and stable update checks passed.\n";
    ReceiverActivity receiver;
    ReceiverActivity::Counters counts{};
    counts[0] = 255;
    InputActivity input;
    input.observe(start);
    receiver.observe(counts, start, input);
    assert(!receiver.slots[0].recent(start));
    counts[0] = 0; // The receiver's byte counter can wrap.
    input.observe(start + 1s);
    receiver.observe(counts, start + 1s, input);
    assert(receiver.slots[0].recent(start + 1s));
    assert(!receiver.slots[1].recent(start + 1s));
    PollSchedule schedule{start + 60s, start + 1s};
    assert(!schedule.ready(receiver.slots[0], start + 1s));
    receiver.queriedDevice(1, start + 1s);
    ++counts[0]; // A reply to our own request must not restart the schedule.
    ++counts[1]; // Real activity on a different slot must still be seen.
    input.observe(start + 2s);
    receiver.observe(counts, start + 2s, input);
    assert(receiver.slots[0].last == start + 1s);
    assert(receiver.slots[1].last == start + 2s);
    ++counts[2];
    receiver.observe(counts, start + 3s, {});
    assert(!receiver.slots[2].recent(start + 3s));
    receiver.observe(counts, start + 20s, {});
    ++counts[0];
    input.observe(start + 21s);
    receiver.observe(counts, start + 21s, input);
    assert(schedule.ready(receiver.slots[0], start + 21s));
    assert(!schedule.ready(receiver.slots[0], start + 26s));
    assert(!schedule.ready(receiver.slots[1], start + 60s));

    std::array<std::uint8_t, 20> compx{0x13, 0xca, 0, 0, 0, 68, 1};
    compx[19] = checksum(Report(compx).first(19));
    assert(compxReading(compx)->level == 68);
    ++compx[19];
    assert(!compxReading(compx));
    compx[6] = 0x10;
    compx[19] = checksum(Report(compx).first(19));
    assert(compxReading(compx)->wired && !compxReading(compx)->level);
    assert(std::wstring_view(compxModelName(0xcd)) == L"AULA F75");
    assert(std::wstring_view(compxModelName(0xa4)) == L"AULA F99");
    assert(!compxModelName(0xff));

    std::array<std::uint8_t, 20> hidpp{0x11, 2, 5, 1, 42, 0, 5};
    assert(hidppReply(hidpp, 2, 5, 1));
    assert(!hidppReply(hidpp, 2, 5, 2)); // Late answer from a previous query.
    assert(!hidppReply(hidpp, 2, 5, 0x11)); // Reply to a different function.
    assert(!hidppReply(Report(hidpp).first(7), 2, 5, 1));
    assert(hidppReading(hidpp, false)->fault);
    assert(!hidppReading(Report(hidpp).first(7), true)); // Unified Battery needs its external power byte.
    hidpp[4] = 0;
    hidpp[6] = 2;
    assert(!hidppReading(hidpp, false));
    assert(hidppReading(hidpp, true)->level == 0 && hidppReading(hidpp, true)->charging);
    hidpp[4] = 45;
    hidpp[6] = 0xff;
    assert(hidppReading(hidpp, true)->level == 45 && hidppReading(hidpp, true)->fault);
    assert(std::wstring_view(hidppDeviceKind(3)) == L"鼠标");
    assert(std::wstring_view(hidppDeviceKind(5)) == L"轨迹球");
    assert(std::wstring_view(hidppDeviceKind(0xff)) == L"外设");

    assert(needsHidppConfirmation(4, 90));
    assert(needsHidppConfirmation(18, 34));
    assert(needsHidppConfirmation(4, 20));
    assert(!needsHidppConfirmation(89, 90));
    assert(!needsHidppConfirmation(4, 5));
    assert(!confirmHidppReading(4, std::nullopt, 90));
    assert(!confirmHidppReading(4, Reading{90}, std::nullopt));
    assert(!confirmHidppReading(4, Reading{50}, 90));
    const auto corrected = confirmHidppReading(4, Reading{90}, 90);
    assert(corrected && corrected->level == 90);
    const auto confirmedLow = confirmHidppReading(4, Reading{4}, 90);
    assert(confirmedLow && confirmedLow->level == 4);

    std::array<std::uint8_t, 7> vt{0xbb, 0xb0, 0, 0, 0, 2, 0x7f};
    const auto unknownWhileCharging = rapooReading(vt, 7);
    assert(unknownWhileCharging && unknownWhileCharging->charging && !unknownWhileCharging->level);
    assert(!rapooReading(vt, 16));
    vt[6] = 101;
    assert(!rapooReading(vt, 7));
    std::array<std::uint8_t, 13> vt0{7, 0x30, 0, 0, 0, 0, 0, 2, 0};
    assert(rapooReading(vt0, 13)->level == 0 && rapooReading(vt0, 13)->charging);
    std::array<std::uint8_t, 16> vt2{7, 0x30, 0, 0, 0, 0, 0, 1, 34};
    assert(rapooReading(vt2, 16)->level == 34 && !rapooReading(vt2, 16)->charging);
    assert(!rapooReading(vt2, 19));
    ++vt2[1];
    assert(!rapooReading(vt2, 16));
    std::array<std::uint8_t, 19> vt19{7, 0, 0, 0, 0, 0, 0, 1, 100};
    assert(rapooReading(vt19, 19)->level == 100 && !rapooReading(vt19, 19)->charging);

    const auto before = std::chrono::system_clock::time_point{std::chrono::seconds{123}};
    const auto after = before + std::chrono::seconds{60};
    Device keyboard;
    keyboard.present = true;
    keyboard.acceptReading(Reading{68}, before);
    keyboard.acceptReading(*compxReading(compx), after);
    assert(keyboard.fresh && !keyboard.displayLevel() && keyboard.updated == before);
    keyboard.present = false;
    assert(keyboard.displayLevel() == 68);
    Device mouse;
    mouse.present = true;
    mouse.acceptReading(Reading{34}, before);
    mouse.acceptReading(*unknownWhileCharging, after);
    assert(mouse.fresh && mouse.reading.charging && !mouse.displayLevel() && mouse.updated == after);

    std::array<std::uint8_t, 91> request{}, reply{};
    request[2] = 0x1f;
    request[6] = 2;
    request[7] = 7;
    request[8] = 0x80;
    reply = request;
    reply[1] = 2;
    reply[10] = 128;
    reply[89] = razerChecksum(reply);
    assert(razerValue(reply, request) == 128);
    reply[2] = 0x3f;
    assert(!razerValue(reply, request));
    std::array<std::uint8_t, 65> other{0, 0xa1, 0, 0, 2, 0, 0x83, 1, 64};
    assert(sinowealthReading(other)->level == 64 && sinowealthReading(other)->charging);
    other[6] = 0x84;
    assert(!sinowealthReading(other));
    std::cout << "Compx, Logitech HID++, Rapoo, Razer and Sinowealth protocol checks passed.\n";
}
