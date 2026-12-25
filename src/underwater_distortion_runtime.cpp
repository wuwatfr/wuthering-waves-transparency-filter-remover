// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "underwater_distortion_runtime.hpp"

#ifdef _WIN32
#include <algorithm>
#include <vector>

#include "internal_pipeline_event.hpp"
#include "underwater_distortion_matcher.hpp"

using namespace reshade::api;

namespace wuwa_tfr {
namespace {

constexpr std::size_t kMaxPendingObservationsPerList = 64;

struct PendingObservation {
  UnderwaterDistortionGroupKey group;
  UnderwaterDistortionMeshKind mesh_kind = UnderwaterDistortionMeshKind::None;

  friend bool operator==(
      const PendingObservation&, const PendingObservation&) = default;
};

struct __declspec(uuid("91f4c7e2-3d6b-4b88-a41d-8c2f7e9045a1"))
UnderwaterDistortionCommandListState {
  DeviceIdentity device = 0;
  UnderwaterDistortionBindingState bindings;
  std::uint64_t observations_epoch = 0;
  std::vector<PendingObservation> pending_observations;

  void ResetBindings() noexcept {
    bindings.Reset();
    observations_epoch = 0;
    pending_observations.clear();
  }

  void RecordObservation(std::uint64_t epoch,
      const UnderwaterDistortionGroupKey& group,
      UnderwaterDistortionMeshKind kind) {
    if (epoch == 0 || !group.valid() ||
        kind == UnderwaterDistortionMeshKind::None)
      return;
    if (observations_epoch != epoch) {
      pending_observations.clear();
      observations_epoch = epoch;
    }
    const PendingObservation obs{group, kind};
    if (std::find(pending_observations.begin(), pending_observations.end(),
            obs) != pending_observations.end())
      return;
    if (pending_observations.size() >= kMaxPendingObservationsPerList) return;
    pending_observations.push_back(obs);
  }
};

std::uint64_t Fnv1a64(const void* data, std::size_t size) noexcept {
  if (!data || size == 0) return 0;
  const auto* bytes = static_cast<const std::uint8_t*>(data);
  std::uint64_t hash = 14695981039346656037ull;
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  return hash;
}

UnderwaterDistortionGroupKey ClassifyCandidatePipeline(
    std::uint32_t subobject_count,
    const pipeline_subobject* subobjects) noexcept {
  if (!subobjects || subobject_count == 0) return {};

  std::uint64_t vs_hash = 0;
  std::uint64_t ps_hash = 0;
  UnderwaterDistortionPassRole role = UnderwaterDistortionPassRole::None;
  bool has_blend = false;
  bool rt0_blend = false;
  bool has_depth = false;
  bool depth_test = false;
  bool depth_write = true;
  std::uint32_t rt_count = 0;

  for (std::uint32_t i = 0; i < subobject_count; ++i) {
    const auto& sub = subobjects[i];
    if (!sub.data) continue;
    switch (sub.type) {
      case pipeline_subobject_type::vertex_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        if (desc.code != nullptr && desc.code_size != 0)
          vs_hash = Fnv1a64(desc.code, desc.code_size);
        break;
      }
      case pipeline_subobject_type::pixel_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        role = ClassifyUnderwaterDistortionPixelShaderContainer(
            desc.code, desc.code_size);
        if (role != UnderwaterDistortionPassRole::None)
          ps_hash = Fnv1a64(desc.code, desc.code_size);
        break;
      }
      case pipeline_subobject_type::blend_state: {
        const auto& desc = *static_cast<const blend_desc*>(sub.data);
        has_blend = true;
        rt0_blend = desc.blend_enable[0];
        break;
      }
      case pipeline_subobject_type::depth_stencil_state: {
        const auto& desc = *static_cast<const depth_stencil_desc*>(sub.data);
        has_depth = true;
        depth_test = desc.depth_enable;
        depth_write = desc.depth_write_mask;
        break;
      }
      case pipeline_subobject_type::render_target_formats:
        rt_count = sub.count;
        break;
      default:
        break;
    }
  }

  const bool rt_count_ok =
      role == UnderwaterDistortionPassRole::Distortion
          ? (rt_count == 1)
          : (rt_count >= 1 && rt_count <= 2);

  if (vs_hash == 0 || ps_hash == 0 ||
      role == UnderwaterDistortionPassRole::None || !has_blend || !rt0_blend ||
      !has_depth || !depth_test || depth_write || !rt_count_ok)
    return {};

  return {ps_hash, vs_hash, role};
}

}  // namespace

void UnderwaterDistortionRuntime::set_enabled(bool value) noexcept {
  toggle_.set_enabled(value);
  if (!value) {
    std::lock_guard lock(tracker_mutex_);
    device_trackers_.clear();
    armed_group_count_.store(0, std::memory_order_relaxed);
  }
}

UnderwaterDistortionTelemetrySnapshot
UnderwaterDistortionRuntime::telemetry_snapshot() const noexcept {
  return {
      candidate_pso_count_.load(std::memory_order_relaxed),
      distortion_pso_count_.load(std::memory_order_relaxed),
      translucent_pso_count_.load(std::memory_order_relaxed),
      armed_group_count_.load(std::memory_order_relaxed),
      skipped_draws_total_.load(std::memory_order_relaxed),
  };
}

void UnderwaterDistortionRuntime::UpdateCandidatePsoCountsLocked() noexcept {
  std::uint64_t dist = 0;
  std::uint64_t trans = 0;
  for (const auto& [_, group] : candidate_psos_) {
    if (group.role == UnderwaterDistortionPassRole::Distortion)
      ++dist;
    else if (group.role == UnderwaterDistortionPassRole::Translucent)
      ++trans;
  }
  candidate_pso_count_.store(candidate_psos_.size(), std::memory_order_relaxed);
  distortion_pso_count_.store(dist, std::memory_order_relaxed);
  translucent_pso_count_.store(trans, std::memory_order_relaxed);
}

void UnderwaterDistortionRuntime::UpdateArmedGroupCountLocked() noexcept {
  std::uint64_t total = 0;
  for (const auto& [_, state] : device_trackers_)
    total += state.tracker.armed_group_count();
  armed_group_count_.store(total, std::memory_order_relaxed);
}

void UnderwaterDistortionRuntime::OnDestroyDevice(device* owner) {
  if (!owner || owner->get_api() != device_api::d3d12) return;
  const DeviceIdentity device_key = DeviceKey(owner);
  {
    std::lock_guard lock(pso_mutex_);
    std::erase_if(candidate_psos_, [device_key](const auto& entry) {
      return entry.first.device == device_key;
    });
    UpdateCandidatePsoCountsLocked();
  }
  {
    std::lock_guard lock(tracker_mutex_);
    device_trackers_.erase(device_key);
    UpdateArmedGroupCountLocked();
  }
}

void UnderwaterDistortionRuntime::OnInitPipeline(device* owner, pipeline_layout,
    std::uint32_t subobject_count, const pipeline_subobject* subobjects,
    pipeline application_pipeline) {
  if (IsInternalPipelineEvent() || !owner ||
      owner->get_api() != device_api::d3d12 ||
      application_pipeline.handle == 0)
    return;
  const UnderwaterDistortionGroupKey group =
      ClassifyCandidatePipeline(subobject_count, subobjects);
  if (!group.valid()) return;
  std::lock_guard lock(pso_mutex_);
  candidate_psos_.insert_or_assign(
      {DeviceKey(owner), application_pipeline.handle}, group);
  UpdateCandidatePsoCountsLocked();
}

void UnderwaterDistortionRuntime::OnDestroyPipeline(
    device* owner, pipeline application_pipeline) {
  if (IsInternalPipelineEvent() || !owner ||
      owner->get_api() != device_api::d3d12 ||
      application_pipeline.handle == 0)
    return;
  if (candidate_pso_count_.load(std::memory_order_relaxed) == 0) return;
  std::lock_guard lock(pso_mutex_);
  if (candidate_psos_.erase({DeviceKey(owner), application_pipeline.handle}) !=
      0) {
    UpdateCandidatePsoCountsLocked();
  }
}

void UnderwaterDistortionRuntime::OnInitCommandList(command_list* cmd_list) {
  if (!cmd_list) return;
  device* owner = cmd_list->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  auto* state =
      cmd_list->create_private_data<UnderwaterDistortionCommandListState>();
  if (state) state->device = DeviceKey(owner);
}

void UnderwaterDistortionRuntime::OnDestroyCommandList(command_list* cmd_list) {
  if (!cmd_list ||
      !cmd_list->get_private_data<UnderwaterDistortionCommandListState>())
    return;
  cmd_list->destroy_private_data<UnderwaterDistortionCommandListState>();
}

void UnderwaterDistortionRuntime::OnResetCommandList(command_list* cmd_list) {
  if (!cmd_list) return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (state) state->ResetBindings();
}

void UnderwaterDistortionRuntime::OnBindPipeline(command_list* cmd_list,
    pipeline_stage stages, pipeline application_pipeline) {
  if (IsInternalPipelineEvent()) return;
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  if ((stages & pipeline_stage::pixel_shader) != pipeline_stage::pixel_shader)
    return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return;
  UnderwaterDistortionGroupKey group;
  if (candidate_pso_count_.load(std::memory_order_relaxed) != 0 &&
      application_pipeline.handle != 0) {
    std::lock_guard lock(pso_mutex_);
    const auto it =
        candidate_psos_.find({state->device, application_pipeline.handle});
    if (it != candidate_psos_.end()) group = it->second;
  }
  state->bindings.OnBindPipeline(epoch, group);
}

void UnderwaterDistortionRuntime::OnBindRenderTargets(command_list* cmd_list,
    std::uint32_t count, const resource_view* rtvs, resource_view) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return;
  state->bindings.OnBindRenderTargets(
      epoch, count, (count != 0 && rtvs) ? rtvs[0].handle : 0);
}

bool UnderwaterDistortionRuntime::OnBeginRenderPass(command_list* cmd_list,
    std::uint32_t count, const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc*, render_pass_flags) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return false;
  state->bindings.OnBindRenderTargets(
      epoch, count, (count != 0 && rts) ? rts[0].view.handle : 0);
  return false;
}

bool UnderwaterDistortionRuntime::OnEndRenderPass(command_list* cmd_list) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return false;
  state->bindings.OnEndRenderPass(epoch);
  return false;
}

void UnderwaterDistortionRuntime::OnBindVertexBuffers(command_list* cmd_list,
    std::uint32_t first, std::uint32_t count, const resource* buffers,
    const std::uint64_t*, const std::uint32_t* strides) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list || count == 0 || first != 0) return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return;
  state->bindings.OnBindVertexBuffer0(
      epoch, buffers ? buffers[0].handle : 0, strides ? strides[0] : 0);
}

void UnderwaterDistortionRuntime::OnBindIndexBuffer(command_list* cmd_list,
    resource buffer, std::uint64_t, std::uint32_t index_size) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state) return;
  state->bindings.OnBindIndexBuffer(epoch, buffer.handle, index_size);
}

bool UnderwaterDistortionRuntime::OnDrawIndexed(command_list* cmd_list,
    std::uint32_t index_count, std::uint32_t instance_count,
    std::uint32_t first_index, std::int32_t vertex_offset,
    std::uint32_t first_instance) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state || !state->bindings.CanEvaluateDraw(epoch)) return false;

  UnderwaterDistortionDrawMetrics metrics;
  metrics.role = state->bindings.group.role;
  metrics.rt_count = state->bindings.rt_count;
  metrics.rt0_view = state->bindings.rt0_view;
  metrics.vb0_stride = state->bindings.vb0_stride;
  metrics.ib_index_size = state->bindings.ib_index_size;
  metrics.index_count = index_count;
  metrics.instance_count = instance_count;
  metrics.first_index = first_index;
  metrics.vertex_offset = vertex_offset;
  metrics.first_instance = first_instance;

  const UnderwaterDistortionMeshKind mesh_kind =
      ClassifyUnderwaterDistortionDraw(metrics);
  if (mesh_kind == UnderwaterDistortionMeshKind::None) return false;

  const UnderwaterDistortionGroupKey group = state->bindings.group;
  state->RecordObservation(epoch, group, mesh_kind);

  if (armed_group_count_.load(std::memory_order_relaxed) == 0) return false;

  std::lock_guard lock(tracker_mutex_);
  const auto it = device_trackers_.find(state->device);
  if (it == device_trackers_.end() || it->second.observed_epoch != epoch ||
      !it->second.tracker.IsArmed(group))
    return false;

  skipped_draws_total_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

void UnderwaterDistortionRuntime::OnExecuteSecondaryCommandList(
    command_list* primary, command_list* secondary) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !primary || !secondary) return;
  auto* primary_state =
      primary->get_private_data<UnderwaterDistortionCommandListState>();
  auto* secondary_state =
      secondary->get_private_data<UnderwaterDistortionCommandListState>();
  if (!primary_state || !secondary_state ||
      secondary_state->observations_epoch != epoch ||
      secondary_state->pending_observations.empty())
    return;
  for (const auto& obs : secondary_state->pending_observations)
    primary_state->RecordObservation(epoch, obs.group, obs.mesh_kind);
}

void UnderwaterDistortionRuntime::OnExecuteCommandList(
    command_queue*, command_list* cmd_list) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  auto* state =
      cmd_list->get_private_data<UnderwaterDistortionCommandListState>();
  if (!state || state->pending_observations.empty()) return;
  if (state->observations_epoch != epoch) {
    state->pending_observations.clear();
    return;
  }
  {
    std::lock_guard lock(tracker_mutex_);
    auto& device_state = device_trackers_[state->device];
    if (device_state.observed_epoch != epoch) {
      device_state.tracker.Reset();
      device_state.observed_epoch = epoch;
    }
    for (const auto& obs : state->pending_observations)
      device_state.tracker.RecordObserved(obs.group, obs.mesh_kind);
  }
  state->pending_observations.clear();
}

void UnderwaterDistortionRuntime::OnPresent(command_queue* queue) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !queue) return;
  device* owner = queue->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  const DeviceIdentity device_key = DeviceKey(owner);
  std::lock_guard lock(tracker_mutex_);
  auto it = device_trackers_.find(device_key);
  if (it == device_trackers_.end()) return;
  if (it->second.observed_epoch != epoch) {
    it->second.tracker.Reset();
    it->second.observed_epoch = epoch;
  } else {
    it->second.tracker.OnPresent();
  }
  UpdateArmedGroupCountLocked();
}

}  // namespace wuwa_tfr
#endif
