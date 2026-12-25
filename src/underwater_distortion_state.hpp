// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

#include "underwater_distortion_matcher.hpp"

namespace wuwa_tfr {

class UnderwaterDistortionToggleEpoch {
 public:
  bool enabled() const noexcept {
    return (state_.load(std::memory_order_acquire) & 1u) != 0;
  }

  std::uint64_t active_epoch() const noexcept {
    const std::uint64_t current = state_.load(std::memory_order_acquire);
    return (current & 1u) != 0 ? current : 0;
  }

  void set_enabled(bool value) noexcept {
    std::uint64_t current = state_.load(std::memory_order_acquire);
    while (static_cast<bool>(current & 1u) != value) {
      if (state_.compare_exchange_weak(
              current, current + 1, std::memory_order_acq_rel,
              std::memory_order_acquire))
        return;
    }
  }

 private:
  std::atomic<std::uint64_t> state_{0};
};

struct UnderwaterDistortionGroupKey {
  std::uint64_t ps_hash = 0;
  std::uint64_t vs_hash = 0;
  UnderwaterDistortionPassRole role = UnderwaterDistortionPassRole::None;

  bool valid() const noexcept {
    return role != UnderwaterDistortionPassRole::None && ps_hash != 0 &&
           vs_hash != 0;
  }

  friend bool operator==(const UnderwaterDistortionGroupKey&,
      const UnderwaterDistortionGroupKey&) = default;
};

struct UnderwaterDistortionGroupKeyHash {
  std::size_t operator()(
      const UnderwaterDistortionGroupKey& key) const noexcept {
    std::size_t h = std::hash<std::uint64_t>{}(key.ps_hash);
    h ^= std::hash<std::uint64_t>{}(key.vs_hash) +
         static_cast<std::size_t>(0x9E3779B97F4A7C15ull) + (h << 6) + (h >> 2);
    h ^= std::hash<std::uint8_t>{}(static_cast<std::uint8_t>(key.role)) +
         static_cast<std::size_t>(0x9E3779B97F4A7C15ull) + (h << 6) + (h >> 2);
    return h;
  }
};

struct UnderwaterDistortionBindingState {
  std::uint64_t observed_epoch = 0;
  bool pso_known = false;
  UnderwaterDistortionGroupKey group;
  bool rt_known = false;
  std::uint32_t rt_count = 0;
  std::uint64_t rt0_view = 0;
  bool vb0_known = false;
  std::uint64_t vb0_handle = 0;
  std::uint32_t vb0_stride = 0;
  bool ib_known = false;
  std::uint64_t ib_handle = 0;
  std::uint32_t ib_index_size = 0;

  void Reset() noexcept {
    observed_epoch = 0;
    pso_known = false;
    group = {};
    rt_known = false;
    rt_count = 0;
    rt0_view = 0;
    vb0_known = false;
    vb0_handle = 0;
    vb0_stride = 0;
    ib_known = false;
    ib_handle = 0;
    ib_index_size = 0;
  }

  void SyncEpoch(std::uint64_t epoch) noexcept {
    if (observed_epoch != epoch) {
      Reset();
      observed_epoch = epoch;
    }
  }

  void OnBindPipeline(
      std::uint64_t epoch, UnderwaterDistortionGroupKey bound_group) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    pso_known = true;
    group = bound_group;
  }

  void OnBindRenderTargets(
      std::uint64_t epoch, std::uint32_t count, std::uint64_t rt0) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    rt_known = true;
    rt_count = count;
    rt0_view = count != 0 ? rt0 : 0;
  }

  void OnEndRenderPass(std::uint64_t epoch) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    rt_known = true;
    rt_count = 0;
    rt0_view = 0;
  }

  void OnExecuteBundle() noexcept {
    pso_known = vb0_known = ib_known = false;
  }

  void OnBindVertexBuffer0(std::uint64_t epoch, std::uint64_t handle,
      std::uint32_t stride) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    vb0_known = true;
    vb0_handle = handle;
    vb0_stride = handle != 0 ? stride : 0;
  }

  void OnBindIndexBuffer(std::uint64_t epoch, std::uint64_t handle,
      std::uint32_t index_size) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    ib_known = true;
    ib_handle = handle;
    ib_index_size = handle != 0 ? index_size : 0;
  }

  bool CanEvaluateDraw(std::uint64_t epoch) noexcept {
    if (epoch == 0) return false;
    SyncEpoch(epoch);
    if (!pso_known || !group.valid() || !rt_known || rt0_view == 0)
      return false;
    const bool rt_count_ok =
        group.role == UnderwaterDistortionPassRole::Distortion
            ? (rt_count == 1)
            : (rt_count >= 1 && rt_count <= 2);
    return rt_count_ok && vb0_known && vb0_handle != 0 && vb0_stride == 12 &&
           ib_known && ib_handle != 0 && ib_index_size == 2;
  }
};

class UnderwaterDistortionPairTracker {
 public:
  static constexpr std::size_t kMaxPendingGroups = 256;
  static constexpr std::uint32_t kGracePresents = 1;

  void Reset() noexcept {
    pending_observations_.clear();
    armed_groups_.clear();
    missed_presents_ = 0;
  }

  void RecordObserved(const UnderwaterDistortionGroupKey& group,
      UnderwaterDistortionMeshKind mesh_kind) {
    if (!group.valid() || mesh_kind == UnderwaterDistortionMeshKind::None)
      return;
    const std::uint8_t bit =
        mesh_kind == UnderwaterDistortionMeshKind::Quad ? 0x01u : 0x02u;
    auto it = pending_observations_.find(group);
    if (it != pending_observations_.end()) {
      it->second = static_cast<std::uint8_t>(it->second | bit);
      return;
    }
    if (pending_observations_.size() >= kMaxPendingGroups) return;
    pending_observations_.emplace(group, bit);
  }

  bool IsArmed(const UnderwaterDistortionGroupKey& group) const noexcept {
    return group.valid() && armed_groups_.contains(group);
  }

  std::size_t armed_group_count() const noexcept {
    return armed_groups_.size();
  }

  void OnPresent() {
    bool has_complete_distortion = false;
    bool has_complete_translucent = false;

    for (const auto& [group, mask] : pending_observations_) {
      if ((mask & 0x03u) != 0x03u) continue;
      if (group.role == UnderwaterDistortionPassRole::Distortion)
        has_complete_distortion = true;
      else if (group.role == UnderwaterDistortionPassRole::Translucent)
        has_complete_translucent = true;
    }

    if (has_complete_distortion && has_complete_translucent) {
      armed_groups_.clear();
      for (const auto& [group, mask] : pending_observations_) {
        if ((mask & 0x03u) == 0x03u) armed_groups_.insert(group);
      }
      missed_presents_ = 0;
    } else if (!armed_groups_.empty()) {
      ++missed_presents_;
      if (missed_presents_ > kGracePresents) {
        armed_groups_.clear();
        missed_presents_ = 0;
      }
    }

    pending_observations_.clear();
  }

 private:
  std::unordered_map<UnderwaterDistortionGroupKey, std::uint8_t,
      UnderwaterDistortionGroupKeyHash>
      pending_observations_;
  std::unordered_set<UnderwaterDistortionGroupKey,
      UnderwaterDistortionGroupKeyHash>
      armed_groups_;
  std::uint32_t missed_presents_ = 0;
};

}  // namespace wuwa_tfr
