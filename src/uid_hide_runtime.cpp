// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "uid_hide_runtime.hpp"

#ifdef _WIN32
#include <array>

#include "indexed_buffer_bounds.hpp"
#include "internal_pipeline_event.hpp"
#include "uid_hide_matcher.hpp"

using namespace reshade::api;

namespace wuwa_tfr {
namespace {

struct __declspec(uuid("4a9d81c2-58b7-4e11-9c3a-2d7f5b8e1104"))
UidHideCommandListState {
  DeviceIdentity device = 0;
  reshade::api::device* owner = nullptr;
  UidHideBindingState bindings;

  void ResetBindings() noexcept { bindings.Reset(); }
};

bool IsCandidateUiTextPipeline(std::uint32_t subobject_count,
    const pipeline_subobject* subobjects) noexcept {
  if (!subobjects || subobject_count == 0) return false;

  bool has_vs = false;
  bool has_matching_ps = false;
  bool rt0_blend = false;
  bool has_blend = false;
  bool depth_test = true;
  bool depth_write = true;
  bool has_depth = false;
  std::uint32_t rt_count = 0;

  for (std::uint32_t i = 0; i < subobject_count; ++i) {
    const auto& sub = subobjects[i];
    if (!sub.data) continue;
    switch (sub.type) {
      case pipeline_subobject_type::vertex_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        has_vs = desc.code != nullptr && desc.code_size != 0;
        break;
      }
      case pipeline_subobject_type::pixel_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        has_matching_ps =
            IsUiTextPixelShaderContainer(desc.code, desc.code_size);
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

  return has_vs && has_matching_ps && has_blend && rt0_blend && has_depth &&
         !depth_test && !depth_write && rt_count == 1;
}

bool ReadCandidateBounds(const UidHideCommandListState& state,
    std::uint32_t index_count, std::uint32_t first_index,
    std::int32_t vertex_offset, UidDrawCandidateMetrics& out) {
  const auto& b = state.bindings;
  if (!state.owner || !b.rt_known || b.rt_count != 1 || b.rt0_view == 0)
    return false;
  if (!b.vb0_known || b.vb0_handle == 0 || b.vb0_stride < 12) return false;
  if (!b.ib_known || b.ib_handle == 0 ||
      (b.ib_index_size != 2 && b.ib_index_size != 4))
    return false;
  if (index_count == 0 || index_count > kUidMaxIndexCount) return false;

  const resource rt_res =
      state.owner->get_resource_from_view(resource_view{b.rt0_view});
  if (rt_res.handle == 0) return false;
  const resource_desc rt_desc = state.owner->get_resource_desc(rt_res);
  if (rt_desc.type != resource_type::texture_2d &&
      rt_desc.type != resource_type::surface)
    return false;
  if (rt_desc.texture.width < 640 || rt_desc.texture.height < 360) return false;

  const resource_desc vb_desc =
      state.owner->get_resource_desc(resource{b.vb0_handle});
  if (vb_desc.type != resource_type::buffer ||
      vb_desc.heap != memory_heap::upload)
    return false;

  const resource_desc ib_desc =
      state.owner->get_resource_desc(resource{b.ib_handle});
  if (ib_desc.type != resource_type::buffer ||
      ib_desc.heap != memory_heap::upload)
    return false;

  IndexedBufferBoundsRequest req;
  req.ib_size = ib_desc.buffer.size;
  req.ib_offset = b.ib_offset;
  req.ib_index_size = b.ib_index_size;
  req.first_index = first_index;
  req.index_count = index_count;
  req.vertex_offset = vertex_offset;
  req.vb_size = vb_desc.buffer.size;
  req.vb_offset = b.vb0_offset;
  req.vb_stride = b.vb0_stride;
  req.non_finite_policy = NonFiniteVertexPolicy::RejectDraw;

  std::array<std::uint32_t, kUidMaxIndexCount> scratch{};
  IndexedVertexBounds bounds;
  const auto map_region = [&](std::uint64_t handle, std::uint64_t start,
                              std::uint64_t size) -> const void* {
    void* ptr = nullptr;
    if (!state.owner->map_buffer_region(
            resource{handle}, start, size, map_access::read_only, &ptr))
      return nullptr;
    return ptr;
  };
  if (!ReadIndexedBufferBounds(
          req, scratch.data(), scratch.size(),
          [&](std::uint64_t start, std::uint64_t size) {
            return map_region(b.ib_handle, start, size);
          },
          [&]() noexcept {
            state.owner->unmap_buffer_region(resource{b.ib_handle});
          },
          [&](std::uint64_t start, std::uint64_t size) {
            return map_region(b.vb0_handle, start, size);
          },
          [&]() noexcept {
            state.owner->unmap_buffer_region(resource{b.vb0_handle});
          },
          bounds))
    return false;

  out.rt_width = rt_desc.texture.width;
  out.rt_height = rt_desc.texture.height;
  out.vp_width = b.vp0_width;
  out.vp_height = b.vp0_height;
  out.index_count = index_count;
  out.min_x = bounds.min_x;
  out.max_x = bounds.max_x;
  out.min_y = bounds.min_y;
  out.max_y = bounds.max_y;
  out.min_z = bounds.min_z;
  out.max_z = bounds.max_z;
  return true;
}

}  // namespace

UidHideTelemetrySnapshot UidHideRuntime::telemetry_snapshot() const noexcept {
  return {
      candidate_pso_count_.load(std::memory_order_relaxed),
      skipped_draws_total_.load(std::memory_order_relaxed),
  };
}

void UidHideRuntime::OnDestroyDevice(device* owner) {
  if (!owner || owner->get_api() != device_api::d3d12) return;
  const DeviceIdentity device_key = DeviceKey(owner);
  std::lock_guard lock(mutex_);
  std::erase_if(candidate_psos_, [device_key](const PipelineKey& key) {
    return key.device == device_key;
  });
  candidate_pso_count_.store(candidate_psos_.size(), std::memory_order_relaxed);
}

void UidHideRuntime::OnInitPipeline(device* owner, pipeline_layout,
    std::uint32_t subobject_count, const pipeline_subobject* subobjects,
    pipeline application_pipeline) {
  if (IsInternalPipelineEvent() || !owner ||
      owner->get_api() != device_api::d3d12 ||
      application_pipeline.handle == 0)
    return;
  if (!IsCandidateUiTextPipeline(subobject_count, subobjects)) return;
  std::lock_guard lock(mutex_);
  candidate_psos_.insert({DeviceKey(owner), application_pipeline.handle});
  candidate_pso_count_.store(candidate_psos_.size(), std::memory_order_relaxed);
}

void UidHideRuntime::OnDestroyPipeline(
    device* owner, pipeline application_pipeline) {
  if (IsInternalPipelineEvent() || !owner ||
      owner->get_api() != device_api::d3d12 ||
      application_pipeline.handle == 0)
    return;
  if (candidate_pso_count_.load(std::memory_order_relaxed) == 0) return;
  std::lock_guard lock(mutex_);
  if (candidate_psos_.erase({DeviceKey(owner), application_pipeline.handle}) !=
      0) {
    candidate_pso_count_.store(
        candidate_psos_.size(), std::memory_order_relaxed);
  }
}

void UidHideRuntime::OnInitCommandList(command_list* cmd_list) {
  if (!cmd_list) return;
  device* owner = cmd_list->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  auto* state = cmd_list->create_private_data<UidHideCommandListState>();
  if (state) {
    state->device = DeviceKey(owner);
    state->owner = owner;
  }
}

void UidHideRuntime::OnDestroyCommandList(command_list* cmd_list) {
  if (!cmd_list || !cmd_list->get_private_data<UidHideCommandListState>())
    return;
  cmd_list->destroy_private_data<UidHideCommandListState>();
}

void UidHideRuntime::OnResetCommandList(command_list* cmd_list) {
  if (!cmd_list) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (state) state->ResetBindings();
}

void UidHideRuntime::OnExecuteBundle(command_list* primary) {
  if (!primary || !toggle_.enabled()) return;
  auto* state = primary->get_private_data<UidHideCommandListState>();
  if (state) state->bindings.OnExecuteBundle();
}

void UidHideRuntime::OnBindPipeline(command_list* cmd_list,
    pipeline_stage stages, pipeline application_pipeline) {
  if (IsInternalPipelineEvent()) return;
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  if ((stages & pipeline_stage::pixel_shader) != pipeline_stage::pixel_shader)
    return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  bool is_candidate = false;
  if (candidate_pso_count_.load(std::memory_order_relaxed) != 0 &&
      application_pipeline.handle != 0) {
    std::lock_guard lock(mutex_);
    is_candidate = candidate_psos_.contains(
        {state->device, application_pipeline.handle});
  }
  state->bindings.OnBindPipeline(epoch, is_candidate);
}

void UidHideRuntime::OnBindRenderTargets(command_list* cmd_list,
    std::uint32_t count, const resource_view* rtvs, resource_view) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->bindings.OnBindRenderTargets(
      epoch, count, (count != 0 && rtvs) ? rtvs[0].handle : 0);
}

bool UidHideRuntime::OnBeginRenderPass(command_list* cmd_list,
    std::uint32_t count, const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc*, render_pass_flags) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return false;
  state->bindings.OnBindRenderTargets(
      epoch, count, (count != 0 && rts) ? rts[0].view.handle : 0);
  return false;
}

bool UidHideRuntime::OnEndRenderPass(command_list* cmd_list) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return false;
  state->bindings.OnEndRenderPass(epoch);
  return false;
}

void UidHideRuntime::OnBindViewports(command_list* cmd_list,
    std::uint32_t first, std::uint32_t count, const viewport* viewports) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list || first != 0) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  const bool bound = count != 0 && viewports;
  state->bindings.OnBindViewport0(epoch, bound ? viewports[0].width : 0.0f,
      bound ? viewports[0].height : 0.0f);
}

void UidHideRuntime::OnBindVertexBuffers(command_list* cmd_list,
    std::uint32_t first, std::uint32_t count, const resource* buffers,
    const std::uint64_t* offsets, const std::uint32_t* strides) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list || count == 0 || first != 0)
    return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->bindings.OnBindVertexBuffer0(
      epoch, buffers ? buffers[0].handle : 0, offsets ? offsets[0] : 0,
      strides ? strides[0] : 0);
}

void UidHideRuntime::OnBindIndexBuffer(command_list* cmd_list, resource buffer,
    std::uint64_t offset, std::uint32_t index_size) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->bindings.OnBindIndexBuffer(epoch, buffer.handle, offset, index_size);
}

bool UidHideRuntime::OnDrawIndexed(command_list* cmd_list,
    std::uint32_t index_count, std::uint32_t instance_count,
    std::uint32_t first_index, std::int32_t vertex_offset, std::uint32_t) {
  const std::uint64_t epoch = toggle_.active_epoch();
  if (epoch == 0 || !cmd_list) return false;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state || !state->bindings.CanEvaluateDraw(epoch)) return false;
  if (instance_count != 1 || index_count < 36 || index_count > 600 ||
      (index_count % 6) != 0)
    return false;

  UidDrawCandidateMetrics metrics;
  metrics.instance_count = instance_count;
  if (!ReadCandidateBounds(
          *state, index_count, first_index, vertex_offset, metrics))
    return false;

  if (!IsBottomRightUidDraw(metrics)) return false;

  skipped_draws_total_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

}  // namespace wuwa_tfr
#endif
