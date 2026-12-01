// Copyright 2026 The Prium-Core Authors. All rights reserved.
#ifndef BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_
#define BASE_PRIUM_CORE_PRIUM_STEALTH_MATH_H_

#include <cmath>
#include <cstdint>
#include <utility>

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

// Deterministic draw-time curve control-point / large-radius delta in
// [-0.0015f, -0.0004f] U [0.0004f, 0.0015f] for Canvas2D curves & large arcs.
inline float ComputeCanvasCurveSubpixelDelta(uint64_t seed, uint32_t channel) {
  const uint64_t h = SplitMix64(
      seed ^ (static_cast<uint64_t>(channel) * 0xBF58476D1CE4E5B9ULL) ^
      0x94D049BB133111EBULL);
  const float sign = (h & 1ULL) ? 1.0f : -1.0f;
  const uint64_t bucket = (h >> 1u) % 1100ULL;
  const float mag =
      0.0004f + (static_cast<float>(bucket) / 1100.0f) * 0.0011f;
  return sign * mag;
}

// Deterministic CSS skew/perspective micro-scale delta in
// [-4.0e-6, -5.0e-7] U [5.0e-7, 4.0e-6] keeping rotate/translate/scale exact.
inline double ComputeTransformMicroScale(uint64_t seed, uint32_t channel) {
  const uint64_t h = SplitMix64(
      seed ^ (static_cast<uint64_t>(channel) * 0x9E3779B97F4A7C15ULL) ^
      0xD6E8FEB86659FD93ULL);
  const double sign = (h & 1ULL) ? 1.0 : -1.0;
  const uint64_t bucket = (h >> 1u) % 7000ULL;
  return sign * (5.0e-7 + (static_cast<double>(bucket) / 7000.0) * 3.5e-6);
}

// Deterministic proportional glyph advance scale delta in
// [-6.0e-5, -1.0e-5] U [1.0e-5, 6.0e-5] for non-monospace DOM text shaping.
inline double ComputeGlyphAdvanceScaleDelta(uint64_t seed) {
  const uint64_t h = SplitMix64(seed ^ 0xF1357AEA2E62A9C5ULL);
  const double sign = (h & 1ULL) ? 1.0 : -1.0;
  const uint64_t bucket = (h >> 1u) % 5000ULL;
  return sign * (1.0e-5 + (static_cast<double>(bucket) / 5000.0) * 5.0e-5);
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
