// Separate test executable. Never starts the scanner or installs a notification icon.
#include "main.cpp"
#include <cassert>
#include <iostream>

namespace pbt {
namespace {
struct PanelChecks {
    static void run(const std::filesystem::path& path) {
        App a(GetModuleHandleW(nullptr), path);
        assert(a.registerClass(panelClass, App::panelProc));
        a.panel_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, panelClass, L"Panel test",
            WS_POPUP | WS_BORDER | WS_CLIPCHILDREN, 0, 0, 1, 1, nullptr, nullptr, a.instance_, &a);
        assert(a.panel_);
        a.createControls();
        for (const auto& [id, handle] : a.controls_) assert(handle);
        const auto click = [&](int id) { a.command(id, BN_CLICKED); };
        const auto visible = [&](int id) { return (GetWindowLongW(a.controls_.at(id), GWL_STYLE) & WS_VISIBLE) != 0; };
        const auto type = [&](int id, const wchar_t* value) {
            SetWindowTextW(a.controls_.at(id), value);
            assert(a.dirtyField_ == id);
        };
        const auto saved = [&] { return Preferences(path).load(); };
        for (int i = 0; i < 3; ++i) {
            Device d;
            d.key = std::to_wstring(i);
            d.profile = profileKey(d.key);
            d.name = i == 0 ? L"MX Vertical" : i == 1 ? L"AULA F75" : L"Chromecast Remote";
            d.protocol = i == 0 ? L"Logitech HID++" : i == 1 ? L"Compx HID" : L"Bluetooth LE";
            d.vid = 0x046d;
            d.pid = 0xc52b;
            d.slot = 1;
            d.bluetooth = i == 2;
            d.present = true;
            d.acceptReading(Reading{i == 0 ? 90 : i == 1 ? 18 : 60},
                std::chrono::system_clock::now() - (i == 0 ? 0s : i == 1 ? 80s : 24h));
            a.devices_.push_back(d);
            a.visible_[d.key] = true;
            a.names_[d.key] = L"";
        }
        assert(glyphFor(a.devices_[0]) == DeviceGlyph::mouse && glyphFor(a.devices_[1]) == DeviceGlyph::keyboard);
        assert(glyphFor(a.devices_[2]) == DeviceGlyph::remote && oldReading(a.devices_[2], a.options_));
        Device headphones;
        headphones.protocol = L"Bluetooth Audio";
        assert(glyphFor(headphones) == DeviceGlyph::headset);
        const auto mouse = a.devices_[0].profile;
        const auto box = a.controls_[list];
        a.anchor_ = {100,100,110,110};
        for (const UINT dpi : {96,144,192}) {
            a.dpi_ = dpi;
            a.positionPanel();
            a.placeControls();
            a.refreshList();
            a.redraw();
            RECT before{}, after{};
            GetWindowRect(a.controls_[more], &before);
            assert(!visible(refresh) && visible(quit));
            click(more);
            GetWindowRect(a.controls_[more], &after);
            assert(visible(refresh) && EqualRect(&before, &after));
            click(more);
            const auto point = MAKELPARAM(a.px(93), a.px(20));
            SendMessageW(box, WM_LBUTTONDOWN, MK_LBUTTON, point);
            SendMessageW(box, WM_LBUTTONUP, 0, point);
            assert(a.details_ && a.fromOverview_ && !visible(copyDiagnostic));
            click(diagnostics);
            assert(a.diagnosticOpen_);
            click(detailBack);
            assert(!a.settings_ && !a.details_);
        }
        a.dpi_ = 144;
        a.showSettings();
        click(lightTheme);
        assert(saved().theme == Theme::light);
        click(globalRing);
        assert(!saved().rings);
        click(globalRing);
        type(interval, L"85");
        SendMessageW(a.panel_, WM_TIMER, editTimer, 0);
        assert(saved().interval == 85 && a.workerOptions_.interval == 85);
        type(interval, L"301");
        a.flushNumber(true);
        assert(saved().interval == 85);
        type(interval, L"60");
        a.dismiss();
        assert(saved().interval == 60);
        a.showSettings();
        SendMessageW(box, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(12,12));
        SendMessageW(box, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(12,69));
        SendMessageW(box, WM_LBUTTONUP, 0, MAKELPARAM(12,69));
        assert(saved().policy(mouse).rank == 2 && a.devices_[1].key == L"0");
        a.moveSelected(0);
        assert(saved().policy(mouse).rank == 1);
        a.openDetails();
        click(detailPin);
        click(detailNotify);
        assert(saved().pinned == mouse && !saved().policy(mouse).notify);
        click(detailRing);
        assert(!a.preferences_.ring(L"0"));
        click(detailRing);
        a.setDetailValue(detailLow, 15);
        a.setDetailValue(detailInterval, 90);
        assert(saved().thresholdFor(mouse) == 15 && saved().intervalFor(mouse) == 90);
        a.customField_ = detailInterval;
        a.placeControls();
        type(detailInterval, L"76");
        click(detailBack);
        assert(saved().intervalFor(mouse) == 76 && a.settings_);
        a.openDetails();
        a.setDetailValue(detailInterval, 0);
        assert(saved().intervalFor(mouse) == 60);
        click(detailBack);
        a.openRename();
        SetWindowTextW(a.controls_[renameEdit], L"办公鼠标");
        click(rename);
        assert(a.preferences_.alias(L"0") == L"办公鼠标");
        click(darkTheme);
        a.currentKey_ = L"2";
        a.openDetails();
        assert(!visible(pickInterval) && !visible(detailInterval));
        click(done);
        assert(!a.settings_ && !a.pendingRefresh_.manual() && !a.rescanRequested_ && a.requestedRefresh_ == 0);
        assert(!a.worker_.joinable() && !a.host_);
        DestroyWindow(a.panel_);
    }
};
} // namespace
} // namespace pbt

int main() {
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&common);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    assert(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
    const auto path = std::filesystem::temp_directory_path() / (L"pbt-panel-" + std::to_wstring(GetCurrentProcessId()));
    assert(std::filesystem::create_directory(path));
    pbt::PanelChecks::run(path);
    Gdiplus::GdiplusShutdown(token);
    assert(std::filesystem::remove(path / L"settings.ini"));
    assert(std::filesystem::remove(path));
    std::cout << "Panel navigation, DPI, autosave, inherited settings, sorting and zero refresh requests passed.\n";
}
