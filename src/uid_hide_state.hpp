// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <atomic>
#include <cstdint>

namespace wuwa_tfr {

class UidHideToggleEpoch {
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

struct UidHideBindingState {
  std::uint64_t observed_epoch = 0;
  bool pso_known = false;
  bool candidate_pso_bound = false;
  bool rt_known = false;
  std::uint32_t rt_count = 0;
  std::uint64_t rt0_view = 0;
  bool vp0_known = false;
  float vp0_width = 0.0f;
  float vp0_height = 0.0f;
  bool vb0_known = false;
  std::uint64_t vb0_handle = 0;
  std::uint64_t vb0_offset = 0;
  std::uint32_t vb0_stride = 0;
  bool ib_known = false;
  std::uint64_t ib_handle = 0;
  std::uint64_t ib_offset = 0;
  std::uint32_t ib_index_size = 0;

  void Reset() noexcept {
    observed_epoch = 0;
    pso_known = false;
    candidate_pso_bound = false;
    rt_known = false;
    rt_count = 0;
    rt0_view = 0;
    vp0_known = false;
    vp0_width = 0.0f;
    vp0_height = 0.0f;
    vb0_known = false;
    vb0_handle = 0;
    vb0_offset = 0;
    vb0_stride = 0;
    ib_known = false;
    ib_handle = 0;
    ib_offset = 0;
    ib_index_size = 0;
  }

  void SyncEpoch(std::uint64_t epoch) noexcept {
    if (observed_epoch != epoch) {
      Reset();
      observed_epoch = epoch;
    }
  }

  void OnBindPipeline(std::uint64_t epoch, bool candidate_pso) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    pso_known = true;
    candidate_pso_bound = candidate_pso;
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

  void OnBindViewport0(
      std::uint64_t epoch, float width, float height) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    vp0_known = width > 0 && height > 0;
    vp0_width = width;
    vp0_height = height;
  }

  void OnExecuteBundle() noexcept {
    pso_known = vb0_known = ib_known = false;
  }

  void OnBindVertexBuffer0(std::uint64_t epoch, std::uint64_t handle,
      std::uint64_t offset, std::uint32_t stride) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    vb0_known = true;
    vb0_handle = handle;
    vb0_offset = handle != 0 ? offset : 0;
    vb0_stride = handle != 0 ? stride : 0;
  }

  void OnBindIndexBuffer(std::uint64_t epoch, std::uint64_t handle,
      std::uint64_t offset, std::uint32_t index_size) noexcept {
    if (epoch == 0) return;
    SyncEpoch(epoch);
    ib_known = true;
    ib_handle = handle;
    ib_offset = handle != 0 ? offset : 0;
    ib_index_size = handle != 0 ? index_size : 0;
  }

  bool CanEvaluateDraw(std::uint64_t epoch) noexcept {
    if (epoch == 0) return false;
    SyncEpoch(epoch);
    return pso_known && candidate_pso_bound && rt_known && rt_count == 1 &&
           rt0_view != 0 && vp0_known && vp0_width > 0.0f &&
           vp0_height > 0.0f && vb0_known && vb0_handle != 0 &&
           vb0_stride >= 12 && ib_known && ib_handle != 0 &&
           (ib_index_size == 2 || ib_index_size == 4);
  }
};

}  // namespace wuwa_tfr
