// Copyright 2026 The Prium-Core Authors. All rights reserved.
#ifndef BASE_PRIUM_CORE_PRIUM_SHM_CONFIG_H_
#define BASE_PRIUM_CORE_PRIUM_SHM_CONFIG_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "base/base_export.h"
#include "base/no_destructor.h"

namespace prium_core {

inline constexpr char kPriumKernelVersionMarker[] =
    "PriumCoreKernel/159.0.8154.58 prium-shm-v1";
inline constexpr char kPriumShmEnvKey[] = "PRIUM_CORE_SHM_KEY";
inline constexpr char kPriumShmHandleEnvKey[] = "PRIUM_CORE_SHM_HANDLE";
// 8-byte ASCII magic "PRMKRN01" (C-string literal "PRMKRN01\0" prefix).
inline constexpr char kPriumShmMagic[8] = {'P', 'R', 'M', 'K', 'R', 'N', '0', '1'};
inline constexpr uint32_t kPriumShmVersion = 1;
inline constexpr size_t kPriumShmPayloadSize = 4096;

enum PriumFeatureFlags : uint32_t {
  PRIUM_FEAT_CANVAS_NOISE = 1u << 0,
  PRIUM_FEAT_WEBGL_SPOOF = 1u << 1,
  PRIUM_FEAT_AUDIO_NOISE = 1u << 2,
  PRIUM_FEAT_FONT_SPOOF = 1u << 3,
  PRIUM_FEAT_WEBRTC_STEALTH = 1u << 4,
  PRIUM_FEAT_CLIENT_HINTS = 1u << 5,
  PRIUM_FEAT_DOMRECT_NOISE = 1u << 6,
  PRIUM_FEAT_CDP_STEALTH = 1u << 7,
  PRIUM_FEAT_VAULT_KEY = 1u << 8,
  PRIUM_FEAT_PROXY_DNS_FUSE = 1u << 9,
};

#pragma pack(push, 8)
struct PriumKernelShmPayload {
  char magic[8];
  uint32_t version;
  uint32_t payload_size;
  uint32_t crc32;
  uint32_t reserved0;
  uint64_t seed;
  uint32_t hardware_concurrency;
  uint32_t device_memory;
  uint32_t feature_flags;
  uint32_t max_touch_points;
  uint32_t screen_width;
  uint32_t screen_height;
  double device_pixel_ratio;
  double geo_latitude;
  double geo_longitude;
  double geo_accuracy;
  uint64_t reserved1;
  char profile_id[128];
  char user_agent[512];
  char platform[64];
  char webgl_vendor[256];
  char webgl_renderer[512];
  char timezone[128];
  char locale[128];
  char webrtc_policy[64];
  uint32_t vault_mode;
  uint8_t vault_master_key[32];
  uint8_t vault_key_id[16];
  uint8_t reserved_tail[2156];
};
#pragma pack(pop)

static_assert(sizeof(PriumKernelShmPayload) == kPriumShmPayloadSize,
              "PriumKernelShmPayload must be strictly 4096 bytes");
static_assert(offsetof(PriumKernelShmPayload, seed) == 24,
              "seed offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, geo_latitude) == 64,
              "geo_latitude offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, geo_longitude) == 72,
              "geo_longitude offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, geo_accuracy) == 80,
              "geo_accuracy offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, profile_id) == 96,
              "profile_id offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, user_agent) == 224,
              "user_agent offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, platform) == 736,
              "platform offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, webgl_vendor) == 800,
              "webgl_vendor offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, webgl_renderer) == 1056,
              "webgl_renderer offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, vault_mode) == 1888,
              "vault_mode offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, vault_master_key) == 1892,
              "vault_master_key offset mismatch");
static_assert(offsetof(PriumKernelShmPayload, vault_key_id) == 1924,
              "vault_key_id offset mismatch");

class BASE_EXPORT PriumShmConfig {
 public:
  static const PriumShmConfig& Get();
  static void PublishInheritableHandleToEnv();
  static void* GetInheritableHandle();

  bool is_loaded() const { return loaded_; }
  uint64_t seed() const { return seed_; }
  uint32_t hardware_concurrency() const { return hardware_concurrency_; }
  uint32_t device_memory() const { return device_memory_; }
  uint32_t feature_flags() const { return feature_flags_; }
  bool HasFeature(PriumFeatureFlags flag) const {
    return loaded_ && ((feature_flags_ & static_cast<uint32_t>(flag)) != 0);
  }
  uint32_t max_touch_points() const { return max_touch_points_; }
  uint32_t screen_width() const { return screen_width_; }
  uint32_t screen_height() const { return screen_height_; }
  double device_pixel_ratio() const { return device_pixel_ratio_; }
  bool has_geolocation() const { return has_geolocation_; }
  double geo_latitude() const { return geo_latitude_; }
  double geo_longitude() const { return geo_longitude_; }
  double geo_accuracy() const { return geo_accuracy_; }
  const std::string& profile_id() const { return profile_id_; }
  const std::string& user_agent() const { return user_agent_; }
  const std::string& platform() const { return platform_; }
  const std::string& webgl_vendor() const { return webgl_vendor_; }
  const std::string& webgl_renderer() const { return webgl_renderer_; }
  const std::string& timezone() const { return timezone_; }
  const std::string& locale() const { return locale_; }
  const std::string& webrtc_policy() const { return webrtc_policy_; }
  uint32_t vault_mode() const { return vault_mode_; }
  const std::array<uint8_t, 32>& vault_master_key() const {
    return vault_master_key_;
  }
  const std::array<uint8_t, 16>& vault_key_id() const { return vault_key_id_; }

 private:
  friend class base::NoDestructor<PriumShmConfig>;
  PriumShmConfig();
  ~PriumShmConfig();
  void LoadFromEnvironment();

  bool loaded_ = false;
  uint64_t seed_ = 0;
  uint32_t hardware_concurrency_ = 8;
  uint32_t device_memory_ = 8;
  uint32_t feature_flags_ = 0;
  uint32_t max_touch_points_ = 0;
  uint32_t screen_width_ = 1920;
  uint32_t screen_height_ = 1080;
  double device_pixel_ratio_ = 1.0;
  bool has_geolocation_ = false;
  double geo_latitude_ = 0.0;
  double geo_longitude_ = 0.0;
  double geo_accuracy_ = 0.0;
  std::string profile_id_;
  std::string user_agent_;
  std::string platform_;
  std::string webgl_vendor_;
  std::string webgl_renderer_;
  std::string timezone_;
  std::string locale_;
  std::string webrtc_policy_;
  uint32_t vault_mode_ = 0;
  std::array<uint8_t, 32> vault_master_key_{};
  std::array<uint8_t, 16> vault_key_id_{};
};

}  // namespace prium_core

#endif  // BASE_PRIUM_CORE_PRIUM_SHM_CONFIG_H_
