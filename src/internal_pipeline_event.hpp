// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <cstdint>

namespace wuwa_tfr {

enum class InternalPipelineEventKind : std::uint8_t {
  Create,
  Bind,
  Destroy,
};

inline bool& InternalPipelineEventSlot(
    InternalPipelineEventKind kind) noexcept {
  thread_local bool create = false;
  thread_local bool bind = false;
  thread_local bool destroy = false;
  switch (kind) {
    case InternalPipelineEventKind::Create:
      return create;
    case InternalPipelineEventKind::Bind:
      return bind;
    case InternalPipelineEventKind::Destroy:
      return destroy;
  }
  return create;
}

inline bool IsInternalPipelineEvent(InternalPipelineEventKind kind) noexcept {
  return InternalPipelineEventSlot(kind);
}

inline bool IsInternalPipelineEvent() noexcept {
  return InternalPipelineEventSlot(InternalPipelineEventKind::Create) ||
         InternalPipelineEventSlot(InternalPipelineEventKind::Bind) ||
         InternalPipelineEventSlot(InternalPipelineEventKind::Destroy);
}

class ScopedInternalPipelineEvent {
 public:
  explicit ScopedInternalPipelineEvent(
      InternalPipelineEventKind kind) noexcept
      : slot_(InternalPipelineEventSlot(kind)), previous_(slot_) {
    slot_ = true;
  }
  ~ScopedInternalPipelineEvent() noexcept { slot_ = previous_; }
  ScopedInternalPipelineEvent(const ScopedInternalPipelineEvent&) = delete;
  ScopedInternalPipelineEvent& operator=(
      const ScopedInternalPipelineEvent&) = delete;

 private:
  bool& slot_;
  bool previous_;
};

}  // namespace wuwa_tfr
