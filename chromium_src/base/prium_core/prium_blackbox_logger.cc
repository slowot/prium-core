// Copyright 2026 The Prium-Core Authors. All rights reserved.
#include "base/prium_core/prium_blackbox_logger.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <mutex>

#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace prium_core {

namespace {

#if BUILDFLAG(IS_WIN)
std::atomic<HANDLE> g_inheritable_blackbox_handle{nullptr};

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

std::string EscapeJsonString(std::string_view raw) {
  std::string out;
  out.reserve(raw.size() + 8);
  for (char ch : raw) {
    switch (ch) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(ch) >= 0x20) {
          out.push_back(ch);
        }
        break;
    }
  }
  return out;
}

}  // namespace

// static
PriumBlackboxLogger& PriumBlackboxLogger::Get() {
  static base::NoDestructor<PriumBlackboxLogger> instance;
  return *instance;
}

// static
void PriumBlackboxLogger::PublishInheritableHandleToEnv() {
#if BUILDFLAG(IS_WIN)
  static std::once_flag once;
  std::call_once(once, []() {
    wchar_t path_buf[1024] = {};
    DWORD len =
        ::GetEnvironmentVariableW(L"PRIUM_CORE_BLACKBOX_LOG", path_buf, 1024);
    if (len == 0 || len >= 1024) {
      return;
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;
    HANDLE file = ::CreateFileW(
        path_buf, FILE_APPEND_DATA | SYNCHRONIZE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE || !file) {
      return;
    }
    g_inheritable_blackbox_handle.store(file, std::memory_order_release);
    std::wstring handle_str =
        std::to_wstring(reinterpret_cast<uintptr_t>(file));
    ::SetEnvironmentVariableW(L"PRIUM_CORE_BLACKBOX_HANDLE", handle_str.c_str());
  });
#endif
}

// static
void* PriumBlackboxLogger::GetInheritableHandle() {
#if BUILDFLAG(IS_WIN)
  HANDLE h = g_inheritable_blackbox_handle.load(std::memory_order_acquire);
  if (!h || h == INVALID_HANDLE_VALUE) {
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

PriumBlackboxLogger::PriumBlackboxLogger() {
#if BUILDFLAG(IS_WIN)
  HANDLE h = ParseHandleEnvVar(L"PRIUM_CORE_BLACKBOX_HANDLE");
  if (h && h != INVALID_HANDLE_VALUE) {
    inherited_handle_ = static_cast<void*>(h);
    enabled_ = true;
  }
  wchar_t path_buf[1024] = {};
  DWORD len =
      ::GetEnvironmentVariableW(L"PRIUM_CORE_BLACKBOX_LOG", path_buf, 1024);
  if (len > 0 && len < 1024) {
    log_path_ = base::WideToUTF8(std::wstring_view(path_buf, len));
    if (!log_path_.empty()) {
      enabled_ = true;
    }
  }
#endif
}

// static
std::string PriumBlackboxLogger::RedactSensitive(std::string_view input) {
  std::string result(input);
  static constexpr std::array<std::string_view, 6> kKeys = {
      "token=", "password=", "passwd=", "secret=", "authorization:", "bearer "};
  for (std::string_view key : kKeys) {
    std::string lower = base::ToLowerASCII(result);
    size_t pos = 0;
    while ((pos = lower.find(key, pos)) != std::string::npos) {
      size_t val_start = pos + key.size();
      size_t val_end = result.find_first_of(" &\r\n\t\";", val_start);
      if (val_end == std::string::npos) {
        val_end = result.size();
      }
      result.replace(val_start, val_end - val_start, "[REDACTED]");
      lower = base::ToLowerASCII(result);
      pos = val_start + 10;
    }
  }
  return result;
}

void PriumBlackboxLogger::EmitEvent(std::string_view event_name,
                                    std::string_view detail) const {
  if (!enabled_) {
    // Safe zero-overhead no-op when PRIUM_CORE_BLACKBOX_LOG is unset.
    return;
  }
#if BUILDFLAG(IS_WIN)
  const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();
  const DWORD pid = ::GetCurrentProcessId();
  const std::string safe_detail = EscapeJsonString(RedactSensitive(detail));
  const std::string safe_event = EscapeJsonString(event_name);
  const std::string line =
      "{\"ts_ms\":" + std::to_string(now_ms) +
      ",\"pid\":" + std::to_string(pid) +
      ",\"event\":\"" + safe_event +
      "\",\"detail\":\"" + safe_detail + "\"}\n";
  if (inherited_handle_) {
    DWORD written = 0;
    ::WriteFile(reinterpret_cast<HANDLE>(inherited_handle_), line.data(),
                static_cast<DWORD>(line.size()), &written, nullptr);
    return;
  }
  if (!log_path_.empty()) {
    std::wstring wide_path = base::UTF8ToWide(log_path_);
    HANDLE file = ::CreateFileW(wide_path.c_str(), FILE_APPEND_DATA,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      ::WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written,
                  nullptr);
      ::CloseHandle(file);
    }
  }
#endif
}

}  // namespace prium_core
