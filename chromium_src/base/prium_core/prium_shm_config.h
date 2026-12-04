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
iff --git a/chrome/app/chrome_main_delegate.cc b/chrome/app/chrome_main_delegate.cc
ndex f63756b..10a10ca 100644
-- a/chrome/app/chrome_main_delegate.cc
++ b/chrome/app/chrome_main_delegate.cc
@ -9,6 +9,7 @@
#include <string>
#include <variant>

#include "base/prium_core/prium_shm_config.h"
#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
@ -437,8 +438,9 @@ bool HandleVersionSwitches(const base::CommandLine& command_line) {
  if (print_product_version) {
    printf("%s\n", CHROME_VERSION_STRING);
  } else {
    printf("%s %s %s\n", PRODUCT_FULLNAME_STRING, CHROME_VERSION_STRING,
           chrome::GetChannelName(chrome::WithExtendedStable(true)).c_str());
    printf("%s %s %s (%s)\n", PRODUCT_FULLNAME_STRING, CHROME_VERSION_STRING,
           chrome::GetChannelName(chrome::WithExtendedStable(true)).c_str(),
           prium_core::kPriumKernelVersionMarker);
  }
  fflush(stdout);
  return true;
@ -1411,6 +1413,15 @@ std::optional<int> ChromeMainDelegate::BasicStartupComplete() {
#endif  // BUILDFLAG(IS_WIN)
#endif  // !defined(BUILDING_CHROME_RENDERER)

#if BUILDFLAG(IS_WIN) && !defined(BUILDING_CHROME_RENDERER)
  if (is_browser) {
    prium_core::PriumShmConfig::PublishInheritableHandleToEnv();
  }
#endif

  // Eagerly hydrate PRMKRN01 shared memory configuration before renderer fork.
  (void)prium_core::PriumShmConfig::Get();

  if (!IsInitFeatureListEarly()) {
    chrome::RegisterPathProvider();
  }
iff --git a/components/version_info/version_info.h b/components/version_info/version_info.h
ndex 53ef508..880376e 100644
-- a/components/version_info/version_info.h
++ b/components/version_info/version_info.h
@ -8,4 +8,9 @@
#include "base/version_info/version_info.h"
#include "components/version_info/version_info_with_user_agent.h"

namespace version_info {
inline constexpr char kPriumCoreKernelMarker[] =
    "PriumCoreKernel/159.0.8154.58 prium-shm-v1";
}  // namespace version_info

#endif  // COMPONENTS_VERSION_INFO_VERSION_INFO_H_
iff --git a/content/browser/child_process_launcher_helper_win.cc b/content/browser/child_process_launcher_helper_win.cc
ndex 10e895c..7001aa7 100644
-- a/content/browser/child_process_launcher_helper_win.cc
++ b/content/browser/child_process_launcher_helper_win.cc
@ -4,6 +4,7 @@

#include "content/browser/child_process_launcher_helper.h"

#include "base/prium_core/prium_shm_config.h"
#include "base/base_switches.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
@ -135,6 +136,10 @@ bool ChildProcessLauncherHelper::BeforeLaunchOnLauncherThread(
  if (!options->elevated) {
    mojo_channel_->PrepareToPassRemoteEndpoint(&options->handles_to_inherit,
                                               command_line());
    if (void* shm_handle = prium_core::PriumShmConfig::GetInheritableHandle()) {
      options->handles_to_inherit.push_back(
          reinterpret_cast<HANDLE>(shm_handle));
    }
  }
  return true;
}
iff --git a/sandbox/win/src/broker_services.cc b/sandbox/win/src/broker_services.cc
ndex d13bb7c..3ad275e 100644
-- a/sandbox/win/src/broker_services.cc
++ b/sandbox/win/src/broker_services.cc
@ -329,7 +329,11 @@ std::wstring CreateFilteredEnvironment() {
                                                  L"TEMP",
                                                  L"TMP",
                                                  L"LOCALAPPDATA",
                                                  L"CHROME_CRASHPAD_PIPE_NAME"};
                                                  L"CHROME_CRASHPAD_PIPE_NAME",
                                                  L"PRIUM_CORE_SHM_KEY",
                                                  L"PRIUM_CORE_SHM_HANDLE",
                                                  L"PRIUM_CORE_BLACKBOX_LOG",
                                                  L"PRIUM_CORE_BLACKBOX_HANDLE"};

  std::wstring new_env = FilterEnvironment(old_environment, to_keep);
  ::FreeEnvironmentStringsW(old_environment);
