// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace wuwa_tfr {

template <typename DeviceId>
class DeviceActivityState {
 private:
  struct Slot {
    std::size_t active_ops = 0;
    bool draining = false;
  };

 public:
  class ActiveGuard {
   public:
    ActiveGuard() = default;
    ActiveGuard(ActiveGuard&& other) noexcept
        : state_(std::exchange(other.state_, nullptr)),
          slot_(std::move(other.slot_)) {}
    ActiveGuard& operator=(ActiveGuard&& other) noexcept {
      if (this == &other) return *this;
      Release();
      state_ = std::exchange(other.state_, nullptr);
      slot_ = std::move(other.slot_);
      return *this;
    }
    ActiveGuard(const ActiveGuard&) = delete;
    ActiveGuard& operator=(const ActiveGuard&) = delete;
    ~ActiveGuard() { Release(); }

    explicit operator bool() const noexcept { return state_ != nullptr; }

   private:
    friend class DeviceActivityState;
    ActiveGuard(
        const DeviceActivityState* state, std::shared_ptr<Slot> slot) noexcept
        : state_(state), slot_(std::move(slot)) {}

    void Release() noexcept {
      if (!state_) return;
      state_->ReleaseActive(slot_);
      state_ = nullptr;
      slot_.reset();
    }

    const DeviceActivityState* state_ = nullptr;
    std::shared_ptr<Slot> slot_;
  };

  class DeactivationGuard {
   public:
    DeactivationGuard() = default;
    DeactivationGuard(DeactivationGuard&& other) noexcept
        : state_(std::exchange(other.state_, nullptr)),
          device_(std::move(other.device_)),
          slot_(std::move(other.slot_)) {}
    DeactivationGuard& operator=(DeactivationGuard&& other) noexcept {
      if (this == &other) return *this;
      Release();
      state_ = std::exchange(other.state_, nullptr);
      device_ = std::move(other.device_);
      slot_ = std::move(other.slot_);
      return *this;
    }
    DeactivationGuard(const DeactivationGuard&) = delete;
    DeactivationGuard& operator=(const DeactivationGuard&) = delete;
    ~DeactivationGuard() { Release(); }

    explicit operator bool() const noexcept { return state_ != nullptr; }

   private:
    friend class DeviceActivityState;
    DeactivationGuard(DeviceActivityState* state, DeviceId device,
        std::shared_ptr<Slot> slot) noexcept
        : state_(state),
          device_(std::move(device)),
          slot_(std::move(slot)) {}

    void Release() noexcept {
      if (!state_) return;
      state_->FinishDeactivate(device_, slot_);
      state_ = nullptr;
      slot_.reset();
    }

    DeviceActivityState* state_ = nullptr;
    DeviceId device_{};
    std::shared_ptr<Slot> slot_;
  };

  bool Activate(DeviceId device) {
    std::lock_guard lock(mutex_);
    if (slots_.contains(device)) return false;
    slots_.emplace(std::move(device), std::make_shared<Slot>());
    return true;
  }

  ActiveGuard Acquire(DeviceId device) const {
    std::lock_guard lock(mutex_);
    const auto it = slots_.find(device);
    if (it == slots_.end() || it->second->draining) return {};
    ++it->second->active_ops;
    return ActiveGuard(this, it->second);
  }

  DeactivationGuard Deactivate(DeviceId device) {
    std::shared_ptr<Slot> slot;
    {
      std::unique_lock lock(mutex_);
      const auto it = slots_.find(device);
      if (it == slots_.end() || it->second->draining) return {};
      slot = it->second;
      slot->draining = true;
      cv_.wait(lock, [&] { return slot->active_ops == 0; });
    }
    return DeactivationGuard(this, std::move(device), std::move(slot));
  }

 private:
  void ReleaseActive(const std::shared_ptr<Slot>& slot) const noexcept {
    bool notify = false;
    {
      std::lock_guard lock(mutex_);
      if (slot->active_ops != 0) --slot->active_ops;
      notify = slot->active_ops == 0 && slot->draining;
    }
    if (notify) cv_.notify_all();
  }

  void FinishDeactivate(
      const DeviceId& device, const std::shared_ptr<Slot>& slot) noexcept {
    std::lock_guard lock(mutex_);
    const auto it = slots_.find(device);
    if (it != slots_.end() && it->second == slot) slots_.erase(it);
  }

  mutable std::mutex mutex_;
  mutable std::condition_variable cv_;
  std::unordered_map<DeviceId, std::shared_ptr<Slot>> slots_;
};

}  // namespace wuwa_tfr
