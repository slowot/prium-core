// Copyright 2026 The Prium-Core Authors. All rights reserved.
#include "base/prium_core/prium_net_guard.h"

#include <array>
#include <atomic>
#include <string>

#include "base/prium_core/prium_blackbox_logger.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"

namespace prium_core {

namespace {

std::atomic<uint64_t> g_sinkholed_count{0};

constexpr std::array<std::string_view, 4> kBlockedHostSuffixes = {
    ".googleapis.com",
    ".gvt1.com",
    ".gvt2.com",
    ".metric.gstatic.com",
};

constexpr std::array<std::string_view, 13> kBlockedExactHosts = {
    "googleapis.com",
    "gvt1.com",
    "gvt2.com",
    "android.clients.google.com",
    "clients.google.com",
    "clients1.google.com",
    "clients2.google.com",
    "clients3.google.com",
    "clients4.google.com",
    "clients5.google.com",
    "clients6.google.com",
    "sb-ssl.google.com",
    "tools.google.com",
};

std::pair<std::string_view, std::string_view> ExtractHostAndPath(
    std::string_view lower_url) {
  size_t scheme_len = 0;
  if (base::StartsWith(lower_url, "https://")) {
    scheme_len = 8;
  } else if (base::StartsWith(lower_url, "http://")) {
    scheme_len = 7;
  } else {
    return {std::string_view(), std::string_view()};
  }
  std::string_view rest = lower_url.substr(scheme_len);
  const size_t slash = rest.find('/');
  std::string_view authority = slash == std::string_view::npos ? rest : rest.substr(0, slash);
  std::string_view path = slash == std::string_view::npos ? "/" : rest.substr(slash);
  const size_t at_pos = authority.rfind('@');
  if (at_pos != std::string_view::npos) {
    authority = authority.substr(at_pos + 1);
  }
  const size_t colon = authority.rfind(':');
  if (colon != std::string_view::npos && authority.find(']') == std::string_view::npos) {
    authority = authority.substr(0, colon);
  }
  return {authority, path};
}

bool IsInternalTelemetryEndpoint(std::string_view host, std::string_view path) {
  if (host.empty()) {
    return false;
  }
  for (std::string_view exact : kBlockedExactHosts) {
    if (host == exact) {
      return true;
    }
  }
  for (std::string_view suffix : kBlockedHostSuffixes) {
    if (host.size() > suffix.size() && base::EndsWith(host, suffix)) {
      return true;
    }
  }
  if (host == "ssl.gstatic.com" && base::StartsWith(path, "/safebrowsing")) {
    return true;
  }
  if (host == "accounts.google.com" && base::StartsWith(path, "/listaccounts")) {
    return true;
  }
  if (host == "www.google.com" && base::StartsWith(path, "/async/")) {
    return true;
  }
  if ((host == "dl.google.com" || host == "dl-ssl.google.com") &&
      (base::StartsWith(path, "/update2") || base::StartsWith(path, "/crx") ||
       base::StartsWith(path, "/edgedl/chrome/dict"))) {
    return true;
  }
  return false;
}

}  // namespace

// static
bool PriumNetGuard::ShouldSinkholeInternalRequest(
    bool has_web_initiator,
    int32_t traffic_annotation_hash,
    std::string_view url) {
  if (has_web_initiator) {
    return false;
  }
  const std::string lower = base::ToLowerASCII(url);
  const auto [host, path] = ExtractHostAndPath(lower);
  if (!IsInternalTelemetryEndpoint(host, path)) {
    return false;
  }
  g_sinkholed_count.fetch_add(1u, std::memory_order_relaxed);
  PriumBlackboxLogger::Get().EmitEvent(
      "netguard_sinkhole",
      base::StrCat({host, "|ta=", base::NumberToString(traffic_annotation_hash)}));
  return true;
}

// static
uint64_t PriumNetGuard::GetSinkholedCount() {
  return g_sinkholed_count.load(std::memory_order_relaxed);
}

}  // namespace prium_core
