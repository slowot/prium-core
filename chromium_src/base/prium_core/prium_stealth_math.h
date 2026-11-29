// Copyright 2026 The Prium-Core Authors. All rights reserved.
#ifndef BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_
#define BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "base/bit_cast.h"
#include "base/containers/span.h"
#include "base/numerics/checked_math.h"

namespace prium_core {

inline uint64_t SplitMix64(uint64_t x) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31u);
}

// Single source of truth for Canvas2D / HTMLCanvasElement / OffscreenCanvas
// deterministic LSB noise:
// - Opaque pixels only (alpha == 255) so Premul/Unpremul roundtrips match.
// - Skips pure black/white pixels so alpha/text saturation masks hold.
// - Anchors coordinate mixing on (origin_x + x, origin_y + y) so sub-rect
//   getImageData(sx, sy, w, h) agrees 100% with full toDataURL() / toBlob().
inline void PerturbRgbaPixelsDeterministic(base::span<uint8_t> pixel_span,
                                           size_t width,
                                           size_t height,
                                           size_t stride,
                                           size_t origin_x,
                                           size_t origin_y,
                                           uint64_t seed) {
  if (width == 0u || height == 0u || pixel_span.empty()) {
    return;
  }
  base::CheckedNumeric<size_t> row_min = width;
  row_min *= 4u;
  if (!row_min.IsValid() || stride < row_min.ValueOrDie()) {
    return;
  }
  base::CheckedNumeric<size_t> last_row_offset = height - 1u;
  last_row_offset *= stride;
  last_row_offset += row_min.ValueOrDie();
  if (!last_row_offset.IsValid() ||
      last_row_offset.ValueOrDie() > pixel_span.size()) {
    return;
  }

  for (size_t py = 0; py < height; ++py) {
    const uint64_t cy = static_cast<uint64_t>(origin_y) + static_cast<uint64_t>(py);
    const size_t row_base = py * stride;
    for (size_t px = 0; px < width; ++px) {
      const size_t idx = row_base + px * 4u;
      if (pixel_span[idx + 3u] != 255u) {
        continue;
      }
      const uint8_t r = pixel_span[idx];
      const uint8_t g = pixel_span[idx + 1u];
      const uint8_t b = pixel_span[idx + 2u];
      // Preserve pure black (0,0,0) and pure white (255,255,255) under b^1.
      if ((r | g | (b & 0xFEu)) == 0u ||
          (r & g & (b | 0x01u)) == 255u) {
        continue;
      }
      const uint64_t cx = static_cast<uint64_t>(origin_x) + static_cast<uint64_t>(px);
      const uint64_t h = SplitMix64(
          seed ^ (cx * 0x9E3779B97F4A7C15ULL) ^ (cy * 0xBF58476D1CE4E5B9ULL));
      if ((h % 29ULL) == 0ULL) {
        pixel_span[idx + 2u] = b ^ 0x01u;
      }
    }
  }
}

// Sub-pixel dimension delta in [-1e-4, +1e-4] keeping (x, y) origins exact.
inline std::pair<float, float> ComputeDomRectDimensionDelta(float width,
                                                            float height,
                                                            uint64_t seed) {
  if (!std::isfinite(width) || !std::isfinite(height) ||
      width <= 1.0f || height <= 1.0f) {
    return {0.0f, 0.0f};
  }
  const uint64_t wbits = static_cast<uint64_t>(base::bit_cast<uint32_t>(width));
  const uint64_t hbits = static_cast<uint64_t>(base::bit_cast<uint32_t>(height));
  const uint64_t h = SplitMix64(seed ^ (wbits << 32u) ^ hbits);
  const float sx = (h & 1ULL) ? 1.0f : -1.0f;
  const float sy = (h & 2ULL) ? 1.0f : -1.0f;
  const float mag_w =
      (1.0f + static_cast<float>((h >> 8u) & 0x3FULL)) / 64.0f * 1e-4f;
  const float mag_h =
      (1.0f + static_cast<float>((h >> 16u) & 0x3FULL)) / 64.0f * 1e-4f;
  const float dw = sx * mag_w;
  const float dh = sy * mag_h;
  if (!std::isfinite(width + dw) || !std::isfinite(height + dh)) {
    return {0.0f, 0.0f};
  }
  return {dw, dh};
}

}  // namespace prium_core

#endif  // BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_
