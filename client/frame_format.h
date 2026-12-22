#pragma once
#include <cstdint>

namespace frameformat {
// DXGI_FORMAT and DXGI_COLOR_SPACE_TYPE values (dxgiformat.h, dxgicommon.h), so this needs no DXGI header.
enum : uint32_t {
    FMT_R16G16B16A16_FLOAT = 10, FMT_R10G10B10A2_UNORM = 24, FMT_R8G8B8A8_UNORM = 28, FMT_B8G8R8A8_UNORM = 87,
    CS_UNKNOWN = 0xFFFFFFFFu, CS_SRGB = 0, CS_SCRGB = 1, CS_HDR10 = 12,
};
// scRGB 1.0 is 80 nits; Windows shows SDR white at about 200 by default.
constexpr float kLinearWhite = 2.5f;
}  // namespace frameformat
