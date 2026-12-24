// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "uid_hide_runtime.hpp"

#ifdef _WIN32
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "uid_hide_matcher.hpp"

using namespace reshade::api;

namespace wuwa_tfr {
namespace {

struct __declspec(uuid("4a9d81c2-58b7-4e11-9c3a-2d7f5b8e1104"))
UidHideCommandListState {
  DeviceIdentity device = 0;
  reshade::api::device* owner = nullptr;
  bool candidate_pso_bound = false;
  std::uint32_t rt_count = 0;
  std::uint64_t rt0_view = 0;
  std::uint64_t vb0_handle = 0;
  std::uint64_t vb0_offset = 0;
  std::uint32_t vb0_stride = 0;
  std::uint64_t ib_handle = 0;
  std::uint64_t ib_offset = 0;
  std::uint32_t ib_index_size = 0;

  void ResetBindings() noexcept {
    candidate_pso_bound = false;
    rt_count = 0;
    rt0_view = 0;
    vb0_handle = 0;
    vb0_offset = 0;
    vb0_stride = 0;
    ib_handle = 0;
    ib_offset = 0;
    ib_index_size = 0;
  }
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
  if (!state.owner || state.rt_count != 1 || state.rt0_view == 0) return false;
  if (state.vb0_handle == 0 || state.vb0_stride < 12) return false;
  if (state.ib_handle == 0 ||
      (state.ib_index_size != 2 && state.ib_index_size != 4))
    return false;

  const resource rt_res =
      state.owner->get_resource_from_view(resource_view{state.rt0_view});
  if (rt_res.handle == 0) return false;
  const resource_desc rt_desc = state.owner->get_resource_desc(rt_res);
  if (rt_desc.type != resource_type::texture_2d &&
      rt_desc.type != resource_type::surface)
    return false;
  if (rt_desc.texture.width < 640 || rt_desc.texture.height < 360) return false;

  const resource_desc vb_desc =
      state.owner->get_resource_desc(resource{state.vb0_handle});
  if (vb_desc.type != resource_type::buffer ||
      vb_desc.heap != memory_heap::upload)
    return false;

  const resource_desc ib_desc =
      state.owner->get_resource_desc(resource{state.ib_handle});
  if (ib_desc.type != resource_type::buffer ||
      ib_desc.heap != memory_heap::upload)
    return false;

  const std::uint64_t ib_start =
      state.ib_offset +
      static_cast<std::uint64_t>(first_index) * state.ib_index_size;
  const std::uint64_t ib_bytes =
      static_cast<std::uint64_t>(index_count) * state.ib_index_size;
  if (ib_start > ib_desc.buffer.size ||
      ib_bytes > ib_desc.buffer.size - ib_start)
    return false;

  void* ib_ptr = nullptr;
  if (!state.owner->map_buffer_region(
          resource{state.ib_handle}, ib_start, ib_bytes,
          map_access::read_only, &ib_ptr) ||
      !ib_ptr)
    return false;

  std::vector<std::uint32_t> verts;
  verts.reserve(index_count);
  std::uint32_t min_v = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t max_v = 0;
  bool valid_indices = true;
  const auto* ib_bytes_ptr = static_cast<const std::uint8_t*>(ib_ptr);
  for (std::uint32_t i = 0; i < index_count; ++i) {
    std::uint32_t raw = 0;
    if (state.ib_index_size == 2) {
      std::uint16_t v16 = 0;
      std::memcpy(&v16, ib_bytes_ptr + static_cast<std::size_t>(i) * 2, 2);
      raw = v16;
    } else {
      std::memcpy(&raw, ib_bytes_ptr + static_cast<std::size_t>(i) * 4, 4);
    }
    const std::int64_t adjusted =
        static_cast<std::int64_t>(raw) +
        static_cast<std::int64_t>(vertex_offset);
    if (adjusted < 0 || adjusted > 0x7FFFFFFFll) {
      valid_indices = false;
      break;
    }
    const auto v = static_cast<std::uint32_t>(adjusted);
    verts.push_back(v);
    if (v < min_v) min_v = v;
    if (v > max_v) max_v = v;
  }
  state.owner->unmap_buffer_region(resource{state.ib_handle});
  if (!valid_indices || verts.empty() || min_v > max_v) return false;

  const std::uint64_t vb_start =
      state.vb0_offset +
      static_cast<std::uint64_t>(min_v) * state.vb0_stride;
  const std::uint64_t vb_span =
      static_cast<std::uint64_t>(max_v - min_v + 1) * state.vb0_stride;
  if (vb_start > vb_desc.buffer.size ||
      vb_span > vb_desc.buffer.size - vb_start)
    return false;

  void* vb_ptr = nullptr;
  if (!state.owner->map_buffer_region(
          resource{state.vb0_handle}, vb_start, vb_span,
          map_access::read_only, &vb_ptr) ||
      !vb_ptr)
    return false;

  float min_x = std::numeric_limits<float>::infinity();
  float max_x = -std::numeric_limits<float>::infinity();
  float min_y = std::numeric_limits<float>::infinity();
  float max_y = -std::numeric_limits<float>::infinity();
  float min_z = std::numeric_limits<float>::infinity();
  float max_z = -std::numeric_limits<float>::infinity();
  const auto* vb_bytes_ptr = static_cast<const std::uint8_t*>(vb_ptr);
  bool valid_verts = true;
  for (std::uint32_t v : verts) {
    const std::uint64_t rel =
        static_cast<std::uint64_t>(v - min_v) * state.vb0_stride;
    float pos[3]{};
    std::memcpy(pos, vb_bytes_ptr + rel, sizeof(pos));
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) ||
        !std::isfinite(pos[2])) {
      valid_verts = false;
      break;
    }
    min_x = std::min(min_x, pos[0]);
    max_x = std::max(max_x, pos[0]);
    min_y = std::min(min_y, pos[1]);
    max_y = std::max(max_y, pos[1]);
    min_z = std::min(min_z, pos[2]);
    max_z = std::max(max_z, pos[2]);
  }
  state.owner->unmap_buffer_region(resource{state.vb0_handle});
  if (!valid_verts) return false;

  out.rt_width = rt_desc.texture.width;
  out.rt_height = rt_desc.texture.height;
  out.index_count = index_count;
  out.min_x = min_x;
  out.max_x = max_x;
  out.min_y = min_y;
  out.max_y = max_y;
  out.min_z = min_z;
  out.max_z = max_z;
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
  if (!owner || owner->get_api() != device_api::d3d12 ||
      application_pipeline.handle == 0)
    return;
  if (!IsCandidateUiTextPipeline(subobject_count, subobjects)) return;
  std::lock_guard lock(mutex_);
  candidate_psos_.insert({DeviceKey(owner), application_pipeline.handle});
  candidate_pso_count_.store(candidate_psos_.size(), std::memory_order_relaxed);
}

void UidHideRuntime::OnDestroyPipeline(
    device* owner, pipeline application_pipeline) {
  if (!owner || owner->get_api() != device_api::d3d12 ||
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

void UidHideRuntime::OnBindPipeline(command_list* cmd_list,
    pipeline_stage stages, pipeline application_pipeline) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return;
  if ((stages & pipeline_stage::pixel_shader) != pipeline_stage::pixel_shader)
    return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  if (candidate_pso_count_.load(std::memory_order_relaxed) == 0 ||
      application_pipeline.handle == 0) {
    state->candidate_pso_bound = false;
    return;
  }
  std::lock_guard lock(mutex_);
  state->candidate_pso_bound = candidate_psos_.contains(
      {state->device, application_pipeline.handle});
}

void UidHideRuntime::OnBindRenderTargets(command_list* cmd_list,
    std::uint32_t count, const resource_view* rtvs, resource_view) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->rt_count = count;
  state->rt0_view = (count != 0 && rtvs) ? rtvs[0].handle : 0;
}

bool UidHideRuntime::OnBeginRenderPass(command_list* cmd_list,
    std::uint32_t count, const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc*, render_pass_flags) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return false;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return false;
  state->rt_count = count;
  state->rt0_view = (count != 0 && rts) ? rts[0].view.handle : 0;
  return false;
}

bool UidHideRuntime::OnEndRenderPass(command_list* cmd_list) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return false;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return false;
  state->rt_count = 0;
  state->rt0_view = 0;
  return false;
}

void UidHideRuntime::OnBindVertexBuffers(command_list* cmd_list,
    std::uint32_t first, std::uint32_t count, const resource* buffers,
    const std::uint64_t* offsets, const std::uint32_t* strides) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list || count == 0 ||
      !buffers || first != 0)
    return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->vb0_handle = buffers[0].handle;
  state->vb0_offset = offsets ? offsets[0] : 0;
  state->vb0_stride = strides ? strides[0] : 0;
}

void UidHideRuntime::OnBindIndexBuffer(command_list* cmd_list, resource buffer,
    std::uint64_t offset, std::uint32_t index_size) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state) return;
  state->ib_handle = buffer.handle;
  state->ib_offset = offset;
  state->ib_index_size = index_size;
}

bool UidHideRuntime::OnDrawIndexed(command_list* cmd_list,
    std::uint32_t index_count, std::uint32_t instance_count,
    std::uint32_t first_index, std::int32_t vertex_offset, std::uint32_t) {
  if (!enabled_.load(std::memory_order_relaxed) || !cmd_list) return false;
  const auto* state = cmd_list->get_private_data<UidHideCommandListState>();
  if (!state || !state->candidate_pso_bound) return false;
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
