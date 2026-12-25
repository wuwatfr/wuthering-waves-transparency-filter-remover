// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#ifdef _WIN32
#include <reshade.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_set>

#include "addon_shared.hpp"
#include "uid_hide_state.hpp"

namespace wuwa_tfr {

struct UidHideTelemetrySnapshot {
  std::uint64_t candidate_psos = 0;
  std::uint64_t skipped_draws_total = 0;
};

class UidHideRuntime {
 public:
  bool enabled() const noexcept {
    return toggle_.enabled();
  }

  void set_enabled(bool value) noexcept {
    toggle_.set_enabled(value);
  }

  UidHideTelemetrySnapshot telemetry_snapshot() const noexcept;

  void OnDestroyDevice(reshade::api::device* owner);
  void OnInitPipeline(reshade::api::device* owner,
      reshade::api::pipeline_layout layout, std::uint32_t subobject_count,
      const reshade::api::pipeline_subobject* subobjects,
      reshade::api::pipeline application_pipeline);
  void OnDestroyPipeline(
      reshade::api::device* owner, reshade::api::pipeline application_pipeline);
  void OnInitCommandList(reshade::api::command_list* cmd_list);
  void OnDestroyCommandList(reshade::api::command_list* cmd_list);
  void OnResetCommandList(reshade::api::command_list* cmd_list);
  void OnExecuteBundle(reshade::api::command_list* primary);
  void OnBindPipeline(reshade::api::command_list* cmd_list,
      reshade::api::pipeline_stage stages,
      reshade::api::pipeline application_pipeline);
  void OnBindRenderTargets(reshade::api::command_list* cmd_list,
      std::uint32_t count, const reshade::api::resource_view* rtvs,
      reshade::api::resource_view dsv);
  bool OnBeginRenderPass(reshade::api::command_list* cmd_list,
      std::uint32_t count,
      const reshade::api::render_pass_render_target_desc* rts,
      const reshade::api::render_pass_depth_stencil_desc* ds,
      reshade::api::render_pass_flags flags);
  bool OnEndRenderPass(reshade::api::command_list* cmd_list);
  void OnBindViewports(reshade::api::command_list* cmd_list,
      std::uint32_t first, std::uint32_t count,
      const reshade::api::viewport* viewports);
  void OnBindVertexBuffers(reshade::api::command_list* cmd_list,
      std::uint32_t first, std::uint32_t count,
      const reshade::api::resource* buffers, const std::uint64_t* offsets,
      const std::uint32_t* strides);
  void OnBindIndexBuffer(reshade::api::command_list* cmd_list,
      reshade::api::resource buffer, std::uint64_t offset,
      std::uint32_t index_size);
  bool OnDrawIndexed(reshade::api::command_list* cmd_list,
      std::uint32_t index_count, std::uint32_t instance_count,
      std::uint32_t first_index, std::int32_t vertex_offset,
      std::uint32_t first_instance);

 private:
  struct PipelineKey {
    DeviceIdentity device = 0;
    std::uint64_t handle = 0;

    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
  };

  struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& key) const noexcept {
      const std::size_t a = std::hash<DeviceIdentity>{}(key.device);
      const std::size_t b = std::hash<std::uint64_t>{}(key.handle);
      return a ^ (b + static_cast<std::size_t>(0x9E3779B97F4A7C15ull) +
                  (a << 6) + (a >> 2));
    }
  };

  UidHideToggleEpoch toggle_;
  std::atomic<std::uint64_t> candidate_pso_count_{0};
  std::atomic<std::uint64_t> skipped_draws_total_{0};
  mutable std::mutex mutex_;
  std::unordered_set<PipelineKey, PipelineKeyHash> candidate_psos_;
};

}  // namespace wuwa_tfr
#endif
