// Copyright 2026 The Prium-Core Authors. All rights reserved.
#include "base/prium_core/prium_shm_config.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace prium_core {

namespace {

#if BUILDFLAG(IS_WIN)
std::atomic<HANDLE> g_inheritable_shm_handle{nullptr};

HANDLE ParseHandleEnvVar(const wchar_t* name) {
  wchar_t buf[64] = {};
  DWORD len = ::GetEnvironmentVariableW(name, buf, 64);
  if (len == 0 || len >= 64) {
    return nullptr;
  }
  errno = 0;
  wchar_t* end = nullptr;
  unsigned long long val = std::wcstoull(buf, &end, 10);
  if (errno != 0 || end == buf || *end != L'\0' || val == 0) {
    return nullptr;
  }
  HANDLE candidate = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(val));
  DWORD flags = 0;
  if (!::GetHandleInformation(candidate, &flags)) {
    return nullptr;
  }
  return candidate;
}
#endif

uint32_t ComputeCrc32Ieee(base::span<const uint8_t> data) {
  uint32_t crc = 0xFFFFFFFFu;
  for (uint8_t byte : data) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      uint32_t mask = (crc & 1u) ? 0xFFFFFFFFu : 0u;
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

template <size_t N>
std::string ReadFixedUtf8(const char (&buf)[N]) {
  std::string_view sv(buf, N);
  return std::string(sv.substr(0, sv.find('\0')));
}

}  // namespace

// static
const PriumShmConfig& PriumShmConfig::Get() {
  static const base::NoDestructor<PriumShmConfig> instance;
  return *instance;
}

// static
void PriumShmConfig::PublishInheritableHandleToEnv() {
#if BUILDFLAG(IS_WIN)
  static std::once_flag once;
  std::call_once(once, []() {
    wchar_t shm_name[512] = {};
    DWORD env_len =
        ::GetEnvironmentVariableW(L"PRIUM_CORE_SHM_KEY", shm_name, 512);
    if (env_len == 0 || env_len >= 512) {
      return;
    }
    HANDLE mapping = ::OpenFileMappingW(FILE_MAP_READ, FALSE, shm_name);
    ::SecureZeroMemory(shm_name, sizeof(shm_name));
    if (!mapping) {
      return;
    }
    HANDLE inheritable = nullptr;
    const BOOL dup_ok = ::DuplicateHandle(
        ::GetCurrentProcess(), mapping, ::GetCurrentProcess(), &inheritable,
        FILE_MAP_READ, /*bInheritHandle=*/TRUE, 0);
    ::CloseHandle(mapping);
    if (!dup_ok || !inheritable) {
      return;
    }
    g_inheritable_shm_handle.store(inheritable, std::memory_order_release);
    std::wstring handle_str =
        std::to_wstring(reinterpret_cast<uintptr_t>(inheritable));
    ::SetEnvironmentVariableW(L"PRIUM_CORE_SHM_HANDLE", handle_str.c_str());
  });
#endif
}

// static
void* PriumShmConfig::GetInheritableHandle() {
#if BUILDFLAG(IS_WIN)
  HANDLE h = g_inheritable_shm_handle.load(std::memory_order_acquire);
  if (!h) {
    return nullptr;
  }
  DWORD flags = 0;
  if (!::GetHandleInformation(h, &flags)) {
    return nullptr;
  }
  return static_cast<void*>(h);
#else
  return nullptr;
#endif
}

PriumShmConfig::PriumShmConfig() {
  LoadFromEnvironment();
}

PriumShmConfig::~PriumShmConfig() {
#if BUILDFLAG(IS_WIN)
  ::SecureZeroMemory(vault_master_key_.data(), vault_master_key_.size());
  ::SecureZeroMemory(vault_key_id_.data(), vault_key_id_.size());
#endif
}

void PriumShmConfig::LoadFromEnvironment() {
#if BUILDFLAG(IS_WIN)
  bool owns_handle = false;
  HANDLE mapping = ParseHandleEnvVar(L"PRIUM_CORE_SHM_HANDLE");
  if (mapping) {
    owns_handle =
        (mapping != g_inheritable_shm_handle.load(std::memory_order_acquire));
  } else {
    wchar_t shm_name[512] = {};
    DWORD env_len =
        ::GetEnvironmentVariableW(L"PRIUM_CORE_SHM_KEY", shm_name, 512);
    if (env_len == 0 || env_len >= 512) {
      return;
    }
    mapping = ::OpenFileMappingW(FILE_MAP_READ, FALSE, shm_name);
    ::SecureZeroMemory(shm_name, sizeof(shm_name));
    owns_handle = true;
  }
  if (!mapping) {
    return;
  }

  const void* view =
      ::MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, kPriumShmPayloadSize);
  if (!view) {
    if (owns_handle) {
      ::CloseHandle(mapping);
    }
    return;
  }

  std::array<uint8_t, kPriumShmPayloadSize> raw_bytes{};
  UNSAFE_TODO(std::memcpy(raw_bytes.data(), view, kPriumShmPayloadSize));
  ::UnmapViewOfFile(view);
  if (owns_handle) {
    ::CloseHandle(mapping);
  }

  PriumKernelShmPayload local_copy{};
  UNSAFE_TODO(std::memcpy(&local_copy, raw_bytes.data(),
                          sizeof(PriumKernelShmPayload)));

  const bool magic_ok = std::ranges::equal(local_copy.magic, kPriumShmMagic);
  const bool version_ok = local_copy.version == kPriumShmVersion;
  const bool size_ok = local_copy.payload_size == kPriumShmPayloadSize;

  const uint32_t expected_crc = ComputeCrc32Ieee(
      base::span<const uint8_t>(raw_bytes).subspan(size_t{20}));
  ::SecureZeroMemory(raw_bytes.data(), raw_bytes.size());

  if (!magic_ok || !version_ok || !size_ok ||
      local_copy.crc32 != expected_crc) {
    ::SecureZeroMemory(&local_copy, sizeof(local_copy));
    return;
  }

  seed_ = local_copy.seed;
  hardware_concurrency_ =
      std::max<uint32_t>(1u, local_copy.hardware_concurrency);
  device_memory_ = std::clamp<uint32_t>(local_copy.device_memory, 1u, 8u);
  feature_flags_ = local_copy.feature_flags;
  max_touch_points_ = local_copy.max_touch_points;
  screen_width_ =
      local_copy.screen_width > 0 ? local_copy.screen_width : 1920u;
  screen_height_ =
      local_copy.screen_height > 0 ? local_copy.screen_height : 1080u;
  device_pixel_ratio_ =
      local_copy.device_pixel_ratio > 0.0 ? local_copy.device_pixel_ratio : 1.0;
  if (std::isfinite(local_copy.geo_latitude) &&
      std::isfinite(local_copy.geo_longitude) &&
      std::isfinite(local_copy.geo_accuracy) &&
      local_copy.geo_accuracy > 0.0 &&
      std::abs(local_copy.geo_latitude) <= 90.0 &&
      std::abs(local_copy.geo_longitude) <= 180.0) {
    geo_latitude_ = local_copy.geo_latitude;
    geo_longitude_ = local_copy.geo_longitude;
    geo_accuracy_ = local_copy.geo_accuracy;
    has_geolocation_ = true;
  }

  profile_id_ = ReadFixedUtf8(local_copy.profile_id);
  user_agent_ = ReadFixedUtf8(local_copy.user_agent);
  platform_ = ReadFixedUtf8(local_copy.platform);
  webgl_vendor_ = ReadFixedUtf8(local_copy.webgl_vendor);
  webgl_renderer_ = ReadFixedUtf8(local_copy.webgl_renderer);
  timezone_ = ReadFixedUtf8(local_copy.timezone);
  locale_ = ReadFixedUtf8(local_copy.locale);
  webrtc_policy_ = ReadFixedUtf8(local_copy.webrtc_policy);
  vault_mode_ = local_copy.vault_mode;
  std::ranges::copy(local_copy.vault_master_key, vault_master_key_.begin());
  std::ranges::copy(local_copy.vault_key_id, vault_key_id_.begin());
  loaded_ = true;

  ::SecureZeroMemory(&local_copy, sizeof(local_copy));
#endif
}

}  // namespace prium_core
