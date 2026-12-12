#include "graphics.hpp"

#include <wtypes.h>
#include <gdiplus.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <set>
#include <vector>

using namespace pbt;

namespace {

std::vector<std::uint32_t> iconPixels(Badge badge, int size, bool settings = false) {
    const auto icon = settings ? settingsRingIcon(badge, size) : trayNumberIcon(badge, size);
    assert(icon);
    ICONINFO info{};
    assert(GetIconInfo(icon, &info));
    BITMAPINFO bitmap{};
    bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth = size;
    bitmap.bmiHeader.biHeight = -size;
    bitmap.bmiHeader.biPlanes = 1;
    bitmap.bmiHeader.biBitCount = 32;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(size * size));
    const auto dc = GetDC(nullptr);
    assert(dc);
    assert(GetDIBits(dc, info.hbmColor, 0, size, pixels.data(), &bitmap, DIB_RGB_COLORS) == size);
    ReleaseDC(nullptr, dc);
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    DestroyIcon(icon);
    return pixels;
}

std::size_t countColor(const std::vector<std::uint32_t>& pixels, std::uint32_t rgb) {
    return static_cast<std::size_t>(std::count_if(pixels.begin(), pixels.end(), [rgb](auto pixel) {
        return pixel == (0xff000000 | rgb);
    }));
}

// Optional contact sheets made from the actual HICON bitmaps, at native
// pixel sizes on light and dark backgrounds.
void writePreview(const char* path, bool settings = false) {
    const Badge states[] = {{80}, {50}, {15, false, false, false, false, true},
                            {8, false, false, false, false, true}, {100}, {0},
                            {50, true}, {}, {-1, true}};
    const int step = settings ? 72 : 48, width = step * 9, height = step * 8;
    const int traySizes[] = {16, 20, 24, 32};
    const int settingsSizes[] = {29, 36, 44, 58};
    std::vector<unsigned char> image(width * height * 3);
    for (int row = 0; row < 8; ++row) {
        const int size = settings ? settingsSizes[row % 4] : traySizes[row % 4];
        const unsigned char background = row < 4 ? (settings ? 255 : 230) : (settings ? 31 : 37);
        std::fill(image.begin() + row * step * width * 3,
                  image.begin() + (row + 1) * step * width * 3, background);
        for (int col = 0; col < 9; ++col) {
            auto state = states[col];
            state.dark = row >= 4;
            const auto pixels = iconPixels(state, size, settings);
            for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
                const auto pixel = pixels[y * size + x];
                const auto alpha = pixel >> 24;
                const int offset = ((row * step + (step - size) / 2 + y) * width
                                    + col * step + (step - size) / 2 + x) * 3;
                for (int channel = 0; channel < 3; ++channel) {
                    const auto value = ((pixel >> (16 - 8 * channel)) & 255)
                        + background * (255 - alpha) / 255;
                    image[offset + channel] = static_cast<unsigned char>(std::min(value, 255u));
                }
            }
        }
    }
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width << ' ' << height << "\n255\n";
    out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    assert(out);
}

std::vector<std::uint32_t> labelPixels(const std::vector<std::uint32_t>& pixels, int size) {
    std::vector<std::uint32_t> label;
    for (int y = size * 36 / 100; y < size * 64 / 100; ++y)
        for (int x = size * 26 / 100; x < size * 74 / 100; ++x)
            label.push_back(pixels[y * size + x]);
    return label;
}

} // namespace

int main(int argc, char* argv[]) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    assert(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
    for (const int size : {16, 20, 24, 32}) {
        const auto high = iconPixels(Badge{80}, size);
        const auto medium = iconPixels(Badge{50}, size);
        const auto low = iconPixels(Badge{15, false, false, false, false, true}, size);
        const auto empty = iconPixels(Badge{0}, size);
        const auto charge = iconPixels(Badge{50, true}, size);
        const auto unknown = iconPixels(Badge{}, size);
        const auto cached = iconPixels(Badge{50, false, true}, size);
        const auto dark = iconPixels(Badge{50, false, false, false, true}, size);
        assert(countColor(high, 0x10824d) > 0);
        assert(countColor(medium, 0xb55b09) > 0);
        assert(countColor(low, 0xc12e3e) > 0);
        assert(countColor(empty, 0xc12e3e) > 0);
        assert(countColor(charge, 0x1865c9) > 0);
        assert(countColor(unknown, 0x375b8b) > 0);
        assert(countColor(cached, 0xb55b09) > 0);
        assert(countColor(medium, 0xffffff) > countColor(empty, 0xffffff));
        assert(cached == medium); // Cache status stays in the tooltip, no clutter.
        assert(dark == medium);
        assert((medium.front() >> 24) < 128); // Rounded transparent corner.
        // Confirm all 0–100 labels are distinguishable, even at 16px, and
        // every pixel in the digit region has fully opaque, unblurred ink.
        std::set<std::vector<std::uint32_t>> labels;
        for (int level = 0; level <= 100; ++level) {
            const auto pixels = iconPixels(Badge{level}, size);
            assert(countColor(pixels, 0xffffff) >= 18);
            assert(labels.insert(pixels).second);
        }
        const auto edge = [size](int logical) { return (logical * size + 8) / 16; };
        for (int y = edge(3); y < edge(13); ++y)
            for (int x = edge(1); x < edge(14); ++x)
                assert(medium[y * size + x] == 0xffb55b09 || medium[y * size + x] == 0xffffffff);
    }
    // Settings uses a complete circular preview, rather than the square
    // notification-area badge with another number overlaid on top.
    for (const int size : {29, 36, 44, 58}) {
        for (const bool dark : {false, true}) {
            const auto medium = iconPixels(Badge{50, false, false, false, dark}, size, true);
            const auto tray = iconPixels(Badge{50, false, false, false, dark}, size);
            assert(medium != tray);
            assert((medium.front() >> 24) == 0);
            const auto label = labelPixels(medium, size);
            // The center is transparent except for the single label:
            // a solid tray tile accidentally reused here would fail.
            assert(std::count_if(label.begin(), label.end(), [](auto pixel) { return (pixel >> 24) == 0; })
                   > static_cast<int>(label.size() / 4));
            assert(std::any_of(label.begin(), label.end(), [](auto pixel) { return (pixel >> 24) >= 128; }));
            std::set<std::vector<std::uint32_t>> labels;
            for (int level = 0; level <= 100; ++level) {
                const auto pixels = iconPixels(Badge{level, false, false, false, dark}, size, true);
                assert(labels.insert(labelPixels(pixels, size)).second);
            }
            const auto unknown = iconPixels(Badge{-1, false, false, false, dark}, size, true);
            assert(labels.insert(labelPixels(unknown, size)).second);
            const auto charging = iconPixels(Badge{50, true, false, false, dark}, size, true);
            const auto cached = iconPixels(Badge{50, false, true, false, dark}, size, true);
            assert(charging != medium && cached != medium);
        }
    }
    if (argc >= 2) writePreview(argv[1]);
    if (argc >= 3) writePreview(argv[2], true);
    Gdiplus::GdiplusShutdown(token);
    std::cout << "Tray icon and settings ring: colors, distinct labels, transparency and DPI checks passed.\n";
}
