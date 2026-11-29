// Copyright 2026 The Prium-Core Authors. All rights reserved.
#ifndef BASE_PRIUM_CORE_PRIUM_BLACKBOX_LOGGER_H_
#define BASE_PRIUM_CORE_PRIUM_BLACKBOX_LOGGER_H_

#include <string>
#include <string_view>

#include "base/base_export.h"
#include "base/no_destructor.h"

namespace prium_core {

inline constexpr char kPriumBlackboxEnvKey[] = "PRIUM_CORE_BLACKBOX_LOG";

class BASE_EXPORT PriumBlackboxLogger {
 public:
  static PriumBlackboxLogger& Get();

  bool is_enabled() const { return enabled_; }
  void EmitEvent(std::string_view event_name, std::string_view detail) const;
  static std::string RedactSensitive(std::string_view input);

 private:
  friend class base::NoDestructor<PriumBlackboxLogger>;
  PriumBlackboxLogger();
  bool enabled_ = false;
  std::string log_path_;
};

}  // namespace prium_core

#endif  // BASE_PRIUM_CORE_PRIUM_BLACKBOX_LOGGER_H_
