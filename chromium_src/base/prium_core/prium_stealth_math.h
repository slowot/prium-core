// Copyright 2026 The Prium-Core Authors. All rights reserved.
#ifndef BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_
#define BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_

#include <cmath>
#include <cstdint>
#include <utility>

#include "base/bit_cast.h"

namespace prium_core {

inline uint64_t SplitMix64(uint64_t x) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31u);
}

// Deterministic draw-time micro-subpixel offset (dx, dy) strictly non-zero in
// [-0.004f, +0.004f] for Canvas2D / OffscreenCanvas text rasterization.
inline std::pair<float, float> ComputeCanvasTextSubpixelOffset(uint64_t seed) {
  const uint64_t h1 = SplitMix64(seed ^ 0x517CC1B727220A95ULL);
  const uint64_t h2 = SplitMix64(seed ^ 0x94D049BB133111EBULL);
  const auto axis_offset = [](uint64_t h) -> float {
    const float sign = (h & 1ULL) ? 1.0f : -1.0f;
    const uint64_t bucket = ((h >> 1u) % 1000ULL) + 1ULL;
    const float mag =
        0.001f + (static_cast<float>(bucket) / 1000.0f) * 0.003f;
    return sign * mag;
  };
  return {axis_offset(h1), axis_offset(h2)};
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

// Deterministic signed DSP scale delta in [-8e-7, -1e-7] U [1e-7, 8e-7]
// applied in double precision during oscillator waveform synthesis before
// AudioBuffer population so getChannelData() === copyFromChannel().
inline double ComputeAudioSampleScaleDelta(uint64_t seed) {
  const uint64_t h = SplitMix64(seed ^ 0xA0761D6478BD642FULL);
  const double sign = (h & 1ULL) ? 1.0 : -1.0;
  const uint64_t bucket = (h >> 1u) % 7000ULL;
  return sign * (1.0e-7 + (static_cast<double>(bucket) / 7000.0) * 7.0e-7);
}

}  // namespace prium_core

#endif  // BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_
