// shot_test: the parts of a screenshot with no Direct3D in them (shot.h), no game.
#include "shot.h"
#include "game_view.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, what)                                   \
    do {                                                    \
        if (!(cond)) {                                      \
            std::printf("FAIL: %s (line %d)\n", what, __LINE__); \
            ++g_fail;                                       \
        }                                                   \
    } while (0)

int main() {
    using namespace shot;

    // Size: the frame's shape, never wider than asked or than the frame.
    Size s = sizeFor(3840, 2160, 1280);
    CHECK(s.w == 1280 && s.h == 720, "4K at 1280 wide is 1280x720");
    s = sizeFor(1280, 720, 1920);
    CHECK(s.w == 1280 && s.h == 720, "never wider than the frame");
    s = sizeFor(2560, 1080, 0);
    CHECK(s.w == kDefaultWidth && s.h == 540, "no width asked: the default");
    s = sizeFor(1920, 1080, 5);
    CHECK(s.w == kMinWidth, "a tiny width is the smallest one");
    CHECK(sizeFor(0, 1080, 1280).w == 0, "no frame, no picture");

    CHECK(qualityOf(0.5) == 0.5f && qualityOf(0) == 0.92f && qualityOf(3) == 0.92f, "quality 0..1, else 0.92");

    // Formats.
    CHECK(kindOf(frameformat::FMT_B8G8R8A8_UNORM, frameformat::CS_UNKNOWN) == Kind::Bgra8, "BGRA8");
    CHECK(kindOf(frameformat::FMT_R10G10B10A2_UNORM, frameformat::CS_SRGB) == Kind::Rgb10, "10-bit SDR");
    CHECK(kindOf(frameformat::FMT_R10G10B10A2_UNORM, frameformat::CS_HDR10) == Kind::None, "HDR10 is refused");
    CHECK(kindOf(frameformat::FMT_R16G16B16A16_FLOAT, frameformat::CS_SCRGB) == Kind::Half, "FP16");
    CHECK(kindOf(2, frameformat::CS_UNKNOWN) == Kind::None, "another format is refused");

    // Pixels.
    uint8_t b, g, r;
    const uint8_t bgra[4] = {10, 20, 30, 255};
    pixel(Kind::Bgra8, bgra, b, g, r);
    CHECK(b == 10 && g == 20 && r == 30, "BGRA8 as it is");
    pixel(Kind::Rgba8, bgra, b, g, r);
    CHECK(r == 10 && g == 20 && b == 30, "RGBA8 swapped");
    const uint32_t ten = 1023u | (512u << 10) | (0u << 20);
    pixel(Kind::Rgb10, reinterpret_cast<const uint8_t*>(&ten), b, g, r);
    CHECK(r == 255 && g == 128 && b == 0, "10 bits to 8");
    CHECK(half(0x3C00) == 1.0f && half(0x4000) == 2.0f && half(0x0000) == 0.0f && half(0xBC00) == -1.0f, "halves");
    // scRGB: SDR white (kLinearWhite) is white, 0 black, past it clipped.
    const uint16_t white[4] = {0x4100, 0x4100, 0x4100, 0x3C00};  // 2.5
    pixel(Kind::Half, reinterpret_cast<const uint8_t*>(white), b, g, r);
    CHECK(r == 255 && g == 255 && b == 255, "scRGB SDR white is white");
    const uint16_t black[4] = {0, 0, 0x7C00, 0x3C00};  // the last one is infinity: the brightest
    pixel(Kind::Half, reinterpret_cast<const uint8_t*>(black), b, g, r);
    CHECK(r == 0 && g == 0 && b == 255, "scRGB black, and infinity clipped");
    CHECK(srgb(0.5f) == 188 && srgb(-1) == 0 && srgb(2) == 255, "linear to sRGB");

    // Shrinking: a 4x2 frame (rows padded to 32 bytes) to 2x1, each output pixel the average of its 2x2 box.
    uint8_t frame[2 * 32] = {};
    auto put = [&](int x, int y, uint8_t v) { uint8_t* p = frame + y * 32 + x * 4; p[0] = v, p[1] = v, p[2] = v, p[3] = 255; };
    put(0, 0, 0), put(1, 0, 100), put(0, 1, 100), put(1, 1, 200);  // average 100
    put(2, 0, 255), put(3, 0, 255), put(2, 1, 255), put(3, 1, 255);
    std::vector<uint8_t> out = shrink(Kind::Bgra8, frame, 32, 4, 2, Size{2, 1});
    CHECK(out.size() == 6, "2x1 BGR");
    CHECK(out[0] == 100 && out[1] == 100 && out[2] == 100, "the first box averaged");
    CHECK(out[3] == 255 && out[5] == 255, "the second box");
    out = shrink(Kind::Bgra8, frame, 32, 4, 2, Size{4, 2});
    CHECK(out[3] == 100 && out[3 * 4] == 100 && out[3 * 4 + 3] == 200, "the same size copies each pixel");

    // The live view fits the entire frame, preserves row order and supplies opaque RGBA.
    const auto wide = gameview::fit(3840, 2160), tall = gameview::fit(1080, 1920), small = gameview::fit(3, 5);
    CHECK(wide.w == 1280 && wide.h == 720 && tall.w == 405 && tall.h == 720, "live picture limits");
    CHECK(small.w == 3 && small.h == 5, "no live upscaling");
    const uint8_t rows[24] = {0,0,0,0, 1,2,3,4, 0,0,0,0, 0,0,0,0, 5,6,7,8, 0,0,0,0};
    uint8_t live[8]{};
    gameview::rgba(live, {1, 2}, rows, 12, 2, 2, Kind::Bgra8);
    const uint8_t expected[] = {2,1,1,255, 4,3,3,255};
    CHECK(std::memcmp(live, expected, sizeof live) == 0, "live BGRA box filter, padding and alpha");
    gameview::rgba(live, {1, 2}, rows + 4, 12, 1, 2, Kind::Rgba8);
    CHECK(live[0] == 1 && live[4] == 5 && live[7] == 255, "force opaque alpha on unfiltered RGBA");
    const uint8_t gpu[] = {7,8,9,255, 0,0,0,0, 4,5,6,255};
    const uint8_t packed[] = {7,8,9,255, 4,5,6,255};
    gameview::copyFiltered(live, gpu, 8, {1, 2});
    CHECK(std::memcmp(live, packed, sizeof live) == 0, "strip GPU row padding");
    gameview::copyFiltered(live, packed, 4, {1, 2});
    CHECK(std::memcmp(live, packed, sizeof live) == 0, "copy contiguous GPU output");
    gameview::Pacer pacer;
    const auto start = gameview::Pacer::Clock::now();
    auto due = [&](int ms, LONG hz) { return pacer.due(start + std::chrono::milliseconds(ms), hz ? hz + 1 : 0); };
    CHECK(!due(0, 0) && due(1, 5) && !due(50, 5) && !due(190, 5) && due(201, 5), "pace slow captures");
    CHECK(!due(210, 30) && due(235, 0) && !due(450, 0), "allow a faster consumer and expire demand");
    gameview::Pacer uneven;
    int captured = 0;
    for (int tick = 0; tick < 750; ++tick) {
        if (uneven.due(start + std::chrono::microseconds(tick * 1000000LL / 75), 31)) ++captured;
    }
    CHECK(captured == 300, "30 Hz capture on a 75 Hz display without drift");
    CHECK(!uneven.due(start + std::chrono::seconds(11), 0), "expired demand cannot capture");
    CHECK(uneven.due(start + std::chrono::seconds(11), 2), "resume at 1 Hz");
    CHECK(!uneven.due(start + std::chrono::milliseconds(11100), 2), "do not oversample slow requests");

    // Base64 (RFC 4648's examples).
    auto b64 = [](const char* t) { return base64(reinterpret_cast<const uint8_t*>(t), std::strlen(t)); };
    CHECK(b64("") == "" && b64("f") == "Zg==" && b64("fo") == "Zm8=" && b64("foo") == "Zm9v", "base64 short");
    CHECK(b64("foobar") == "Zm9vYmFy", "base64 foobar");

    if (g_fail) {
        std::printf("shot_test: %d failed\n", g_fail);
        return 1;
    }
    std::printf("shot_test: all passed\n");
    return 0;
}
