// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "dev/ui_draw_probe.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <imgui.h>

#include "addon_shared.hpp"
#include "dev/dev_runtime.hpp"
#include "internal_pipeline_event.hpp"

using namespace reshade::api;

namespace wuwa_tfr::dev {
namespace {

constexpr std::size_t kMaxRecordedUiDrawsPerList = 2048;
constexpr std::size_t kMaxFrameUiDraws = 4096;

struct DeviceHandleKey {
  DeviceIdentity device = 0;
  std::uint64_t handle = 0;

  friend bool operator==(const DeviceHandleKey&, const DeviceHandleKey&) =
      default;
};

struct DeviceHandleKeyHash {
  std::size_t operator()(const DeviceHandleKey& key) const noexcept {
    const std::size_t a = std::hash<DeviceIdentity>{}(key.device);
    const std::size_t b = std::hash<std::uint64_t>{}(key.handle);
    return a ^ (b + static_cast<std::size_t>(0x9E3779B97F4A7C15ull) +
                (a << 6) + (a >> 2));
  }
};

struct ProbePipelineInfo {
  std::uint64_t ps_hash = 0;
  std::uint64_t vs_hash = 0;
  std::uint32_t ps_size = 0;
  std::uint32_t vs_size = 0;
  std::uint32_t rt_count = 0;
  std::uint32_t rt0_format = 0;
  std::uint32_t input_elements = 0;
  bool has_ps = false;
  bool rt0_blend = false;
  bool depth_test = false;
  bool depth_write = false;
};

struct ProbeDrawEntry {
  std::uint32_t frame_seq = 0;
  std::uint32_t ps_seq = 0;
  bool indexed = false;
  std::uint32_t count = 0;
  std::uint32_t instance_count = 0;
  std::uint32_t first = 0;
  std::int32_t vertex_offset = 0;
  std::uint32_t first_instance = 0;
  std::uint64_t pso_handle = 0;
  ProbePipelineInfo pso;
  std::uint64_t rt0_handle = 0;
  std::uint32_t rt_count = 0;
  std::uint32_t rt0_width = 0;
  std::uint32_t rt0_height = 0;
  std::uint32_t rt0_format = 0;
  bool is_backbuffer = false;
  bool has_viewport = false;
  viewport vp0{};
  bool has_scissor = false;
  rect scissor0{};
  std::uint64_t vb0_handle = 0;
  std::uint64_t vb0_offset = 0;
  std::uint64_t vb0_size = 0;
  std::uint32_t vb0_stride = 0;
  std::uint32_t vb0_heap = 0;
  std::uint64_t ib_handle = 0;
  std::uint64_t ib_offset = 0;
  std::uint64_t ib_size = 0;
  std::uint32_t ib_index_size = 0;
  std::uint32_t ib_heap = 0;
  bool has_bbox = false;
  float min_x = 0.0f;
  float max_x = 0.0f;
  float min_y = 0.0f;
  float max_y = 0.0f;
  float min_z = 0.0f;
  float max_z = 0.0f;
  std::uint64_t desc_table0 = 0;
  std::uint64_t desc_table1 = 0;
  std::uint32_t root_const_count = 0;
  std::uint32_t root_consts[4]{};
  bool skipped = false;
};

struct __declspec(uuid("7c4a0a1f-4d7d-4e55-9e87-73e09f4c2f91"))
UiProbeCommandListState {
  DeviceIdentity device = 0;
  reshade::api::device* owner = nullptr;
  bool has_pso = false;
  std::uint64_t pso_handle = 0;
  ProbePipelineInfo pso;
  std::uint64_t rt0_handle = 0;
  std::uint32_t rt_count = 0;
  std::uint32_t rt0_width = 0;
  std::uint32_t rt0_height = 0;
  std::uint32_t rt0_format = 0;
  bool is_backbuffer = false;
  bool has_viewport = false;
  viewport vp0{};
  bool has_scissor = false;
  rect scissor0{};
  std::uint64_t vb0_handle = 0;
  std::uint64_t vb0_offset = 0;
  std::uint64_t vb0_size = 0;
  std::uint32_t vb0_stride = 0;
  std::uint32_t vb0_heap = 0;
  std::uint64_t ib_handle = 0;
  std::uint64_t ib_offset = 0;
  std::uint64_t ib_size = 0;
  std::uint32_t ib_index_size = 0;
  std::uint32_t ib_heap = 0;
  std::uint64_t desc_table0 = 0;
  std::uint64_t desc_table1 = 0;
  std::uint32_t root_const_count = 0;
  std::uint32_t root_consts[4]{};
  std::vector<ProbeDrawEntry> recorded_draws;

  void ResetBindings() {
    has_pso = false;
    pso_handle = 0;
    pso = {};
    rt0_handle = 0;
    rt_count = 0;
    rt0_width = 0;
    rt0_height = 0;
    rt0_format = 0;
    is_backbuffer = false;
    has_viewport = false;
    vp0 = {};
    has_scissor = false;
    scissor0 = {};
    vb0_handle = 0;
    vb0_offset = 0;
    vb0_size = 0;
    vb0_stride = 0;
    vb0_heap = 0;
    ib_handle = 0;
    ib_offset = 0;
    ib_size = 0;
    ib_index_size = 0;
    ib_heap = 0;
    desc_table0 = 0;
    desc_table1 = 0;
    root_const_count = 0;
    std::memset(root_consts, 0, sizeof(root_consts));
    recorded_draws.clear();
  }
};

enum class ProbeFilterMode : int {
  BackbufferOnly = 0,
  UiCandidates = 1,
  AllDraws = 2,
};

enum class ProbeSkipMode : int {
  None = 0,
  AllForPs = 1,
  RangeForPs = 2,
  ExactCountForPs = 3,
};

std::mutex g_probe_mutex;
std::unordered_map<DeviceHandleKey, ProbePipelineInfo, DeviceHandleKeyHash>
    g_probe_pipelines;
std::unordered_set<DeviceHandleKey, DeviceHandleKeyHash> g_backbuffers;

std::vector<ProbeDrawEntry> g_accumulating_draws;
std::vector<ProbeDrawEntry> g_snapshot_draws;
std::uint64_t g_snapshot_frame = 0;
bool g_snapshot_truncated = false;
bool g_accumulating_truncated = false;

std::atomic<bool> g_probe_enabled{false};
std::atomic<bool> g_probe_freeze{false};
std::atomic<int> g_probe_filter{static_cast<int>(ProbeFilterMode::UiCandidates)};
std::atomic<int> g_skip_mode{static_cast<int>(ProbeSkipMode::None)};
std::atomic<std::uint64_t> g_target_ps_hash{0};
std::atomic<std::uint32_t> g_skip_range_start{0};
std::atomic<std::uint32_t> g_skip_range_end{0};
std::atomic<std::uint32_t> g_skip_exact_count{0};
std::atomic<std::uint32_t> g_frame_record_seq{0};
std::atomic<std::uint32_t> g_target_ps_draw_seq{0};
std::atomic<std::uint32_t> g_skipped_this_frame{0};
std::atomic<std::uint32_t> g_last_frame_skipped{0};
std::atomic<std::uint64_t> g_probe_frame_counter{0};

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

std::string Hex64(std::uint64_t value) {
  char buf[20]{};
  std::snprintf(buf, sizeof(buf), "%016llx",
      static_cast<unsigned long long>(value));
  return buf;
}

const char* HeapName(std::uint32_t heap) noexcept {
  switch (static_cast<memory_heap>(heap)) {
    case memory_heap::default_: return "default";
    case memory_heap::upload: return "upload";
    case memory_heap::readback: return "readback";
    case memory_heap::custom: return "custom";
    case memory_heap::scratch: return "scratch";
    default: return "unknown";
  }
}

bool MatchesFilter(const UiProbeCommandListState& state, int filter_mode) noexcept {
  switch (static_cast<ProbeFilterMode>(filter_mode)) {
    case ProbeFilterMode::BackbufferOnly:
      return state.is_backbuffer;
    case ProbeFilterMode::UiCandidates:
      return state.is_backbuffer ||
             (state.pso.rt0_blend && !state.pso.depth_write);
    case ProbeFilterMode::AllDraws:
    default:
      return true;
  }
}

void UpdateRenderTargetState(UiProbeCommandListState& state,
    std::uint32_t count, const resource_view* rtvs) {
  state.rt_count = count;
  state.rt0_handle = 0;
  state.rt0_width = 0;
  state.rt0_height = 0;
  state.rt0_format = 0;
  state.is_backbuffer = false;
  if (!state.owner || count == 0 || !rtvs || rtvs[0].handle == 0) return;

  const resource res = state.owner->get_resource_from_view(rtvs[0]);
  if (res.handle == 0) return;
  state.rt0_handle = res.handle;
  const resource_desc desc = state.owner->get_resource_desc(res);
  if (desc.type == resource_type::texture_2d ||
      desc.type == resource_type::texture_1d ||
      desc.type == resource_type::texture_3d ||
      desc.type == resource_type::surface) {
    state.rt0_width = desc.texture.width;
    state.rt0_height = desc.texture.height;
    state.rt0_format = static_cast<std::uint32_t>(desc.texture.format);
  }
  std::lock_guard lock(g_probe_mutex);
  state.is_backbuffer = g_backbuffers.contains({state.device, res.handle});
}

void OnProbeDestroyDevice(device* owner) {
  if (!g_target_process || !owner || owner->get_api() != device_api::d3d12)
    return;
  const DeviceIdentity device_key = DeviceKey(owner);
  std::lock_guard lock(g_probe_mutex);
  std::erase_if(g_probe_pipelines, [device_key](const auto& entry) {
    return entry.first.device == device_key;
  });
  std::erase_if(g_backbuffers, [device_key](const auto& key) {
    return key.device == device_key;
  });
}

void OnProbeInitSwapchain(swapchain* chain, bool) {
  if (!g_target_process || !chain) return;
  device* owner = chain->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  const DeviceIdentity device_key = DeviceKey(owner);
  const std::uint32_t count = chain->get_back_buffer_count();
  std::lock_guard lock(g_probe_mutex);
  std::erase_if(g_backbuffers, [device_key](const auto& key) {
    return key.device == device_key;
  });
  for (std::uint32_t i = 0; i < count; ++i) {
    const resource bb = chain->get_back_buffer(i);
    if (bb.handle != 0) g_backbuffers.insert({device_key, bb.handle});
  }
}

void OnProbeDestroySwapchain(swapchain* chain, bool) {
  if (!g_target_process || !chain) return;
  device* owner = chain->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  const DeviceIdentity device_key = DeviceKey(owner);
  std::lock_guard lock(g_probe_mutex);
  std::erase_if(g_backbuffers, [device_key](const auto& key) {
    return key.device == device_key;
  });
}

void OnProbeInitPipeline(device* owner, pipeline_layout,
    std::uint32_t subobject_count, const pipeline_subobject* subobjects,
    pipeline handle) {
  if (wuwa_tfr::IsInternalPipelineEvent()) return;
  if (!g_target_process || !owner || owner->get_api() != device_api::d3d12 ||
      handle.handle == 0 || !subobjects)
    return;

  ProbePipelineInfo info;
  for (std::uint32_t i = 0; i < subobject_count; ++i) {
    const auto& sub = subobjects[i];
    if (!sub.data) continue;
    switch (sub.type) {
      case pipeline_subobject_type::pixel_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        if (desc.code && desc.code_size != 0) {
          info.has_ps = true;
          info.ps_hash = Fnv1a64(desc.code, desc.code_size);
          info.ps_size = static_cast<std::uint32_t>(desc.code_size);
        }
        break;
      }
      case pipeline_subobject_type::vertex_shader: {
        const auto& desc = *static_cast<const shader_desc*>(sub.data);
        if (desc.code && desc.code_size != 0) {
          info.vs_hash = Fnv1a64(desc.code, desc.code_size);
          info.vs_size = static_cast<std::uint32_t>(desc.code_size);
        }
        break;
      }
      case pipeline_subobject_type::blend_state: {
        const auto& desc = *static_cast<const blend_desc*>(sub.data);
        info.rt0_blend = desc.blend_enable[0];
        break;
      }
      case pipeline_subobject_type::depth_stencil_state: {
        const auto& desc = *static_cast<const depth_stencil_desc*>(sub.data);
        info.depth_test = desc.depth_enable;
        info.depth_write = desc.depth_write_mask;
        break;
      }
      case pipeline_subobject_type::render_target_formats: {
        info.rt_count = sub.count;
        if (sub.count != 0) {
          const auto* fmts = static_cast<const format*>(sub.data);
          info.rt0_format = static_cast<std::uint32_t>(fmts[0]);
        }
        break;
      }
      case pipeline_subobject_type::input_layout:
        info.input_elements = sub.count;
        break;
      default:
        break;
    }
  }
  if (!info.has_ps) return;

  std::lock_guard lock(g_probe_mutex);
  g_probe_pipelines[{DeviceKey(owner), handle.handle}] = info;
}

void OnProbeDestroyPipeline(device* owner, pipeline handle) {
  if (wuwa_tfr::IsInternalPipelineEvent()) return;
  if (!g_target_process || !owner || owner->get_api() != device_api::d3d12 ||
      handle.handle == 0)
    return;
  std::lock_guard lock(g_probe_mutex);
  g_probe_pipelines.erase({DeviceKey(owner), handle.handle});
}

void OnProbeInitCommandList(command_list* cmd_list) {
  if (!g_target_process || !cmd_list) return;
  device* owner = cmd_list->get_device();
  if (!owner || owner->get_api() != device_api::d3d12) return;
  auto* state = cmd_list->create_private_data<UiProbeCommandListState>();
  if (state) {
    state->device = DeviceKey(owner);
    state->owner = owner;
  }
}

void OnProbeDestroyCommandList(command_list* cmd_list) {
  if (!cmd_list || !cmd_list->get_private_data<UiProbeCommandListState>())
    return;
  cmd_list->destroy_private_data<UiProbeCommandListState>();
}

void OnProbeResetCommandList(command_list* cmd_list) {
  if (!cmd_list) return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (state) state->ResetBindings();
}

void OnProbeBindPipeline(command_list* cmd_list, pipeline_stage stages,
    pipeline handle) {
  if (wuwa_tfr::IsInternalPipelineEvent()) return;
  if (!g_probe_enabled.load(std::memory_order_relaxed)) return;
  if (!cmd_list ||
      (stages & pipeline_stage::pixel_shader) != pipeline_stage::pixel_shader)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;

  std::lock_guard lock(g_probe_mutex);
  const auto it = g_probe_pipelines.find({state->device, handle.handle});
  if (it == g_probe_pipelines.end()) {
    state->has_pso = false;
    state->pso_handle = 0;
    state->pso = {};
    return;
  }
  state->has_pso = true;
  state->pso_handle = handle.handle;
  state->pso = it->second;
}

void OnProbeBindRenderTargets(command_list* cmd_list, std::uint32_t count,
    const resource_view* rtvs, resource_view) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (state) UpdateRenderTargetState(*state, count, rtvs);
}

bool OnProbeBeginRenderPass(command_list* cmd_list, std::uint32_t count,
    const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc*, render_pass_flags) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list)
    return false;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return false;
  resource_view view{};
  if (count != 0 && rts) view = rts[0].view;
  UpdateRenderTargetState(*state, count, count != 0 ? &view : nullptr);
  return false;
}

bool OnProbeEndRenderPass(command_list* cmd_list) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list)
    return false;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (state) {
    state->rt_count = 0;
    state->rt0_handle = 0;
    state->is_backbuffer = false;
  }
  return false;
}

void OnProbeBindViewports(command_list* cmd_list, std::uint32_t first,
    std::uint32_t count, const viewport* viewports) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list ||
      count == 0 || !viewports || first != 0)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  state->has_viewport = true;
  state->vp0 = viewports[0];
}

void OnProbeBindScissorRects(command_list* cmd_list, std::uint32_t first,
    std::uint32_t count, const rect* rects) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list ||
      count == 0 || !rects || first != 0)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  state->has_scissor = true;
  state->scissor0 = rects[0];
}

void OnProbeBindVertexBuffers(command_list* cmd_list, std::uint32_t first,
    std::uint32_t count, const resource* buffers,
    const std::uint64_t* offsets, const std::uint32_t* strides) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list ||
      count == 0 || !buffers || first != 0)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  state->vb0_handle = buffers[0].handle;
  state->vb0_offset = offsets ? offsets[0] : 0;
  state->vb0_stride = strides ? strides[0] : 0;
  state->vb0_size = 0;
  state->vb0_heap = 0;
  if (state->owner && buffers[0].handle != 0) {
    const resource_desc desc = state->owner->get_resource_desc(buffers[0]);
    if (desc.type == resource_type::buffer) {
      state->vb0_size = desc.buffer.size;
      state->vb0_heap = static_cast<std::uint32_t>(desc.heap);
    }
  }
}

void OnProbeBindIndexBuffer(command_list* cmd_list, resource buffer,
    std::uint64_t offset, std::uint32_t index_size) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  state->ib_handle = buffer.handle;
  state->ib_offset = offset;
  state->ib_index_size = index_size;
  state->ib_size = 0;
  state->ib_heap = 0;
  if (state->owner && buffer.handle != 0) {
    const resource_desc desc = state->owner->get_resource_desc(buffer);
    if (desc.type == resource_type::buffer) {
      state->ib_size = desc.buffer.size;
      state->ib_heap = static_cast<std::uint32_t>(desc.heap);
    }
  }
}

void OnProbeBindDescriptorTables(command_list* cmd_list, shader_stage stages,
    pipeline_layout, std::uint32_t first, std::uint32_t count,
    const descriptor_table* tables, std::uint32_t, const std::uint32_t*) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list ||
      count == 0 || !tables)
    return;
  if ((stages & shader_stage::pixel) != shader_stage::pixel &&
      (stages & shader_stage::all_graphics) != shader_stage::all_graphics)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::uint32_t slot = first + i;
    if (slot == 0) state->desc_table0 = tables[i].handle;
    else if (slot == 1) state->desc_table1 = tables[i].handle;
  }
}

void OnProbePushConstants(command_list* cmd_list, shader_stage stages,
    pipeline_layout, std::uint32_t, std::uint32_t first, std::uint32_t count,
    const void* values) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list ||
      count == 0 || !values)
    return;
  if ((stages & shader_stage::pixel) != shader_stage::pixel &&
      (stages & shader_stage::vertex) != shader_stage::vertex &&
      (stages & shader_stage::all_graphics) != shader_stage::all_graphics)
    return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state) return;
  const auto* words = static_cast<const std::uint32_t*>(values);
  state->root_const_count = count;
  for (std::uint32_t i = 0; i < count && (first + i) < 4; ++i)
    state->root_consts[first + i] = words[i];
}

bool TryReadUploadVertexBounds(const UiProbeCommandListState& state,
    bool indexed, std::uint32_t count, std::uint32_t first,
    std::int32_t vertex_offset, ProbeDrawEntry& entry) {
  if (!state.owner || !indexed || count == 0 || count > 4096) return false;
  if (state.vb0_handle == 0 || state.vb0_stride < 12 ||
      state.vb0_heap != static_cast<std::uint32_t>(memory_heap::upload))
    return false;
  if (state.ib_handle == 0 ||
      (state.ib_index_size != 2 && state.ib_index_size != 4) ||
      state.ib_heap != static_cast<std::uint32_t>(memory_heap::upload))
    return false;

  const std::uint64_t ib_start =
      state.ib_offset + static_cast<std::uint64_t>(first) * state.ib_index_size;
  const std::uint64_t ib_bytes =
      static_cast<std::uint64_t>(count) * state.ib_index_size;
  if (ib_start > state.ib_size || ib_bytes > state.ib_size - ib_start)
    return false;

  void* ib_ptr = nullptr;
  if (!state.owner->map_buffer_region(
          resource{state.ib_handle}, ib_start, ib_bytes,
          map_access::read_only, &ib_ptr) ||
      !ib_ptr)
    return false;

  std::vector<std::uint32_t> verts;
  verts.reserve(count);
  std::uint32_t min_v = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t max_v = 0;
  bool valid_indices = true;
  for (std::uint32_t i = 0; i < count; ++i) {
    std::uint32_t raw = 0;
    if (state.ib_index_size == 2) {
      std::uint16_t v16 = 0;
      std::memcpy(&v16, static_cast<const std::uint8_t*>(ib_ptr) + i * 2, 2);
      raw = v16;
    } else {
      std::memcpy(&raw, static_cast<const std::uint8_t*>(ib_ptr) + i * 4, 4);
    }
    const std::int64_t adjusted =
        static_cast<std::int64_t>(raw) + static_cast<std::int64_t>(vertex_offset);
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
      state.vb0_offset + static_cast<std::uint64_t>(min_v) * state.vb0_stride;
  const std::uint64_t vb_span =
      static_cast<std::uint64_t>(max_v - min_v + 1) * state.vb0_stride;
  if (vb_start > state.vb0_size || vb_span > state.vb0_size - vb_start)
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
  const auto* vb_bytes = static_cast<const std::uint8_t*>(vb_ptr);
  bool any_finite = false;
  for (std::uint32_t v : verts) {
    const std::uint64_t rel =
        static_cast<std::uint64_t>(v - min_v) * state.vb0_stride;
    float pos[3]{};
    std::memcpy(pos, vb_bytes + rel, sizeof(pos));
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) ||
        !std::isfinite(pos[2]))
      continue;
    any_finite = true;
    min_x = std::min(min_x, pos[0]);
    max_x = std::max(max_x, pos[0]);
    min_y = std::min(min_y, pos[1]);
    max_y = std::max(max_y, pos[1]);
    min_z = std::min(min_z, pos[2]);
    max_z = std::max(max_z, pos[2]);
  }
  state.owner->unmap_buffer_region(resource{state.vb0_handle});
  if (!any_finite) return false;

  entry.has_bbox = true;
  entry.min_x = min_x;
  entry.max_x = max_x;
  entry.min_y = min_y;
  entry.max_y = max_y;
  entry.min_z = min_z;
  entry.max_z = max_z;
  return true;
}

bool HandleProbeDraw(command_list* cmd_list, bool indexed, std::uint32_t count,
    std::uint32_t instance_count, std::uint32_t first,
    std::int32_t vertex_offset, std::uint32_t first_instance) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list)
    return false;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state || !state->has_pso) return false;

  const std::uint64_t target_ps =
      g_target_ps_hash.load(std::memory_order_relaxed);
  const int skip_mode = g_skip_mode.load(std::memory_order_relaxed);

  bool skip = false;
  std::uint32_t ps_seq = 0;
  const bool matches_target_ps =
      target_ps != 0 && state->pso.ps_hash == target_ps;
  if (matches_target_ps) {
    ps_seq = g_target_ps_draw_seq.fetch_add(1, std::memory_order_relaxed);
    switch (static_cast<ProbeSkipMode>(skip_mode)) {
      case ProbeSkipMode::AllForPs:
        skip = true;
        break;
      case ProbeSkipMode::RangeForPs: {
        const std::uint32_t start =
            g_skip_range_start.load(std::memory_order_relaxed);
        const std::uint32_t end =
            g_skip_range_end.load(std::memory_order_relaxed);
        skip = ps_seq >= start && ps_seq <= end;
        break;
      }
      case ProbeSkipMode::ExactCountForPs:
        skip = count == g_skip_exact_count.load(std::memory_order_relaxed);
        break;
      case ProbeSkipMode::None:
      default:
        break;
    }
  }
  if (skip) g_skipped_this_frame.fetch_add(1, std::memory_order_relaxed);

  const int filter_mode = g_probe_filter.load(std::memory_order_relaxed);
  if (matches_target_ps || MatchesFilter(*state, filter_mode)) {
    if (state->recorded_draws.size() < kMaxRecordedUiDrawsPerList) {
      ProbeDrawEntry entry;
      entry.frame_seq =
          g_frame_record_seq.fetch_add(1, std::memory_order_relaxed);
      entry.ps_seq = ps_seq;
      entry.indexed = indexed;
      entry.count = count;
      entry.instance_count = instance_count;
      entry.first = first;
      entry.vertex_offset = vertex_offset;
      entry.first_instance = first_instance;
      entry.pso_handle = state->pso_handle;
      entry.pso = state->pso;
      entry.rt0_handle = state->rt0_handle;
      entry.rt_count = state->rt_count;
      entry.rt0_width = state->rt0_width;
      entry.rt0_height = state->rt0_height;
      entry.rt0_format = state->rt0_format;
      entry.is_backbuffer = state->is_backbuffer;
      entry.has_viewport = state->has_viewport;
      entry.vp0 = state->vp0;
      entry.has_scissor = state->has_scissor;
      entry.scissor0 = state->scissor0;
      entry.vb0_handle = state->vb0_handle;
      entry.vb0_offset = state->vb0_offset;
      entry.vb0_size = state->vb0_size;
      entry.vb0_stride = state->vb0_stride;
      entry.vb0_heap = state->vb0_heap;
      entry.ib_handle = state->ib_handle;
      entry.ib_offset = state->ib_offset;
      entry.ib_size = state->ib_size;
      entry.ib_index_size = state->ib_index_size;
      entry.ib_heap = state->ib_heap;
      if (matches_target_ps) {
        TryReadUploadVertexBounds(
            *state, indexed, count, first, vertex_offset, entry);
      }
      entry.desc_table0 = state->desc_table0;
      entry.desc_table1 = state->desc_table1;
      entry.root_const_count = state->root_const_count;
      std::memcpy(entry.root_consts, state->root_consts,
          sizeof(entry.root_consts));
      entry.skipped = skip;
      state->recorded_draws.push_back(entry);
    }
  }

  return skip;
}

bool OnProbeDraw(command_list* cmd_list, std::uint32_t vertex_count,
    std::uint32_t instance_count, std::uint32_t first_vertex,
    std::uint32_t first_instance) {
  return HandleProbeDraw(cmd_list, false, vertex_count, instance_count,
      first_vertex, 0, first_instance);
}

bool OnProbeDrawIndexed(command_list* cmd_list, std::uint32_t index_count,
    std::uint32_t instance_count, std::uint32_t first_index,
    std::int32_t vertex_offset, std::uint32_t first_instance) {
  return HandleProbeDraw(cmd_list, true, index_count, instance_count,
      first_index, vertex_offset, first_instance);
}

void OnProbeExecuteSecondary(command_list* primary, command_list* secondary) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !primary ||
      !secondary)
    return;
  auto* primary_state = primary->get_private_data<UiProbeCommandListState>();
  const auto* secondary_state =
      secondary->get_private_data<UiProbeCommandListState>();
  if (!primary_state || !secondary_state ||
      secondary_state->recorded_draws.empty())
    return;
  for (const auto& draw : secondary_state->recorded_draws) {
    if (primary_state->recorded_draws.size() >= kMaxRecordedUiDrawsPerList)
      break;
    primary_state->recorded_draws.push_back(draw);
  }
}

void OnProbeExecuteCommandList(command_queue*, command_list* cmd_list) {
  if (!g_probe_enabled.load(std::memory_order_relaxed) || !cmd_list) return;
  auto* state = cmd_list->get_private_data<UiProbeCommandListState>();
  if (!state || state->recorded_draws.empty()) return;

  std::lock_guard lock(g_probe_mutex);
  for (const auto& draw : state->recorded_draws) {
    if (g_accumulating_draws.size() >= kMaxFrameUiDraws) {
      g_accumulating_truncated = true;
      break;
    }
    g_accumulating_draws.push_back(draw);
  }
  state->recorded_draws.clear();
}

void OnProbePresent(command_queue*, swapchain*, const rect*, const rect*,
    std::uint32_t, const rect*) {
  if (!g_probe_enabled.load(std::memory_order_relaxed)) return;
  const std::uint64_t frame =
      g_probe_frame_counter.fetch_add(1, std::memory_order_relaxed) + 1;
  g_frame_record_seq.store(0, std::memory_order_relaxed);
  g_target_ps_draw_seq.store(0, std::memory_order_relaxed);
  g_last_frame_skipped.store(
      g_skipped_this_frame.exchange(0, std::memory_order_relaxed),
      std::memory_order_relaxed);

  std::lock_guard lock(g_probe_mutex);
  if (!g_probe_freeze.load(std::memory_order_relaxed)) {
    g_snapshot_draws.swap(g_accumulating_draws);
    g_snapshot_frame = frame;
    g_snapshot_truncated = g_accumulating_truncated;
  }
  g_accumulating_draws.clear();
  g_accumulating_truncated = false;
}

struct PsSummaryRow {
  std::uint64_t ps_hash = 0;
  std::uint64_t vs_hash = 0;
  std::uint32_t ps_size = 0;
  std::uint32_t vs_size = 0;
  std::uint32_t draw_count = 0;
  std::uint32_t last_seq = 0;
  std::uint32_t rt0_width = 0;
  std::uint32_t rt0_height = 0;
  std::uint32_t rt0_format = 0;
  bool any_backbuffer = false;
  bool rt0_blend = false;
  bool depth_test = false;
  bool depth_write = false;
};

void LogUiProbeReport(const std::vector<ProbeDrawEntry>& snapshot,
    std::uint64_t frame, std::uint64_t selected_ps) {
  Log(reshade::log::level::info,
      "[ui_probe] frame=" + std::to_string(frame) +
      " total_draws=" + std::to_string(snapshot.size()) +
      " selected_ps=" + Hex64(selected_ps) +
      " skip_mode=" + std::to_string(g_skip_mode.load(std::memory_order_relaxed)) +
      " range=" + std::to_string(g_skip_range_start.load(std::memory_order_relaxed)) +
      ".." + std::to_string(g_skip_range_end.load(std::memory_order_relaxed)) +
      " exact_count=" +
      std::to_string(g_skip_exact_count.load(std::memory_order_relaxed)));

  std::unordered_map<std::uint64_t, PsSummaryRow> by_ps;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    const auto& d = snapshot[i];
    auto& row = by_ps[d.pso.ps_hash];
    if (row.draw_count == 0) {
      row.ps_hash = d.pso.ps_hash;
      row.vs_hash = d.pso.vs_hash;
      row.ps_size = d.pso.ps_size;
      row.vs_size = d.pso.vs_size;
      row.rt0_width = d.rt0_width;
      row.rt0_height = d.rt0_height;
      row.rt0_format = d.rt0_format;
      row.rt0_blend = d.pso.rt0_blend;
      row.depth_test = d.pso.depth_test;
      row.depth_write = d.pso.depth_write;
    }
    ++row.draw_count;
    row.last_seq = static_cast<std::uint32_t>(i);
    row.any_backbuffer = row.any_backbuffer || d.is_backbuffer;
  }

  std::vector<PsSummaryRow> summaries;
  summaries.reserve(by_ps.size());
  for (const auto& [_, row] : by_ps) summaries.push_back(row);
  std::sort(summaries.begin(), summaries.end(),
      [](const PsSummaryRow& a, const PsSummaryRow& b) {
        return a.last_seq > b.last_seq;
      });

  const std::size_t max_ps_lines = std::min<std::size_t>(summaries.size(), 40);
  for (std::size_t i = 0; i < max_ps_lines; ++i) {
    const auto& r = summaries[i];
    char line[320]{};
    std::snprintf(line, sizeof(line),
        "[ui_probe][ps] #%zu ps=%016llx (%uB) vs=%016llx (%uB) draws=%u last=%u bb=%d rt=%ux%u fmt=%u blend=%d dt=%d dw=%d",
        i, static_cast<unsigned long long>(r.ps_hash), r.ps_size,
        static_cast<unsigned long long>(r.vs_hash), r.vs_size,
        r.draw_count, r.last_seq, r.any_backbuffer ? 1 : 0,
        r.rt0_width, r.rt0_height, r.rt0_format,
        r.rt0_blend ? 1 : 0, r.depth_test ? 1 : 0, r.depth_write ? 1 : 0);
    Log(reshade::log::level::info, line);
  }

  if (selected_ps == 0) return;

  std::uint32_t local_idx = 0;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    const auto& d = snapshot[i];
    if (d.pso.ps_hash != selected_ps) continue;
    char bbox_str[96] = "none";
    if (d.has_bbox) {
      std::snprintf(bbox_str, sizeof(bbox_str), "[%.1f..%.1f, %.1f..%.1f, %.1f..%.1f]",
          d.min_x, d.max_x, d.min_y, d.max_y, d.min_z, d.max_z);
    }
    char line[640]{};
    std::snprintf(line, sizeof(line),
        "[ui_probe][draw] idx=%u frame_pos=%zu %s cnt=%u inst=%u first=%u voff=%d ps=%016llx vs=%016llx bb=%d rt=%ux%u fmt=%u sc=[%d,%d,%d,%d] vp=[%.0f,%.0f,%.0f,%.0f] vb=(heap=%s size=%llu stride=%u off=%llu) ib=(heap=%s sz=%u off=%llu) bbox=%s dt0=%016llx dt1=%016llx rc=%u(%08x,%08x) skip=%d",
        local_idx, i, d.indexed ? "DI" : "D",
        d.count, d.instance_count, d.first, d.vertex_offset,
        static_cast<unsigned long long>(d.pso.ps_hash),
        static_cast<unsigned long long>(d.pso.vs_hash),
        d.is_backbuffer ? 1 : 0, d.rt0_width, d.rt0_height, d.rt0_format,
        d.scissor0.left, d.scissor0.top, d.scissor0.right, d.scissor0.bottom,
        d.vp0.x, d.vp0.y, d.vp0.width, d.vp0.height,
        HeapName(d.vb0_heap),
        static_cast<unsigned long long>(d.vb0_size), d.vb0_stride,
        static_cast<unsigned long long>(d.vb0_offset),
        HeapName(d.ib_heap), d.ib_index_size,
        static_cast<unsigned long long>(d.ib_offset),
        bbox_str,
        static_cast<unsigned long long>(d.desc_table0),
        static_cast<unsigned long long>(d.desc_table1),
        d.root_const_count, d.root_consts[0], d.root_consts[1],
        d.skipped ? 1 : 0);
    Log(reshade::log::level::info, line);
    ++local_idx;
  }
}

}  // namespace

void RegisterUiDrawProbeEvents() {
  reshade::register_event<reshade::addon_event::destroy_device>(
      OnProbeDestroyDevice);
  reshade::register_event<reshade::addon_event::init_swapchain>(
      OnProbeInitSwapchain);
  reshade::register_event<reshade::addon_event::destroy_swapchain>(
      OnProbeDestroySwapchain);
  reshade::register_event<reshade::addon_event::init_pipeline>(
      OnProbeInitPipeline);
  reshade::register_event<reshade::addon_event::destroy_pipeline>(
      OnProbeDestroyPipeline);
  reshade::register_event<reshade::addon_event::init_command_list>(
      OnProbeInitCommandList);
  reshade::register_event<reshade::addon_event::destroy_command_list>(
      OnProbeDestroyCommandList);
  reshade::register_event<reshade::addon_event::reset_command_list>(
      OnProbeResetCommandList);
  reshade::register_event<reshade::addon_event::bind_pipeline>(
      OnProbeBindPipeline);
  reshade::register_event<
      reshade::addon_event::bind_render_targets_and_depth_stencil>(
      OnProbeBindRenderTargets);
  reshade::register_event<reshade::addon_event::begin_render_pass>(
      OnProbeBeginRenderPass);
  reshade::register_event<reshade::addon_event::end_render_pass>(
      OnProbeEndRenderPass);
  reshade::register_event<reshade::addon_event::bind_viewports>(
      OnProbeBindViewports);
  reshade::register_event<reshade::addon_event::bind_scissor_rects>(
      OnProbeBindScissorRects);
  reshade::register_event<reshade::addon_event::bind_vertex_buffers>(
      OnProbeBindVertexBuffers);
  reshade::register_event<reshade::addon_event::bind_index_buffer>(
      OnProbeBindIndexBuffer);
  reshade::register_event<reshade::addon_event::bind_descriptor_tables>(
      OnProbeBindDescriptorTables);
  reshade::register_event<reshade::addon_event::push_constants>(
      OnProbePushConstants);
  reshade::register_event<reshade::addon_event::draw>(OnProbeDraw);
  reshade::register_event<reshade::addon_event::draw_indexed>(
      OnProbeDrawIndexed);
  reshade::register_event<reshade::addon_event::execute_secondary_command_list>(
      OnProbeExecuteSecondary);
  reshade::register_event<reshade::addon_event::execute_command_list>(
      OnProbeExecuteCommandList);
  reshade::register_event<reshade::addon_event::present>(OnProbePresent);
}

void DrawUiDrawProbeOverlay() {
  if (!ImGui::CollapsingHeader("UI Draw Probe (Dev UID locator)")) return;

  bool enabled = g_probe_enabled.load(std::memory_order_relaxed);
  if (ImGui::Checkbox("Enable UI draw probe", &enabled)) {
    g_probe_enabled.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
      g_skip_mode.store(static_cast<int>(ProbeSkipMode::None),
          std::memory_order_relaxed);
      g_target_ps_hash.store(0, std::memory_order_relaxed);
    }
  }
  ImGui::SameLine();
  bool freeze = g_probe_freeze.load(std::memory_order_relaxed);
  if (ImGui::Checkbox("Freeze snapshot", &freeze))
    g_probe_freeze.store(freeze, std::memory_order_relaxed);

  int filter = g_probe_filter.load(std::memory_order_relaxed);
  static constexpr const char* kFilterLabels[] = {
      "Backbuffer only",
      "UI candidates (bb or blend+no-dw)",
      "All draws",
  };
  ImGui::SetNextItemWidth(280.0f);
  if (ImGui::Combo("Capture filter", &filter, kFilterLabels, 3))
    g_probe_filter.store(filter, std::memory_order_relaxed);

  if (!enabled) {
    ImGui::TextDisabled("Enable the probe to inspect UI draws and test skips.");
    return;
  }

  std::vector<ProbeDrawEntry> snapshot;
  std::uint64_t frame = 0;
  bool truncated = false;
  std::size_t tracked_psos = 0;
  std::size_t tracked_bbs = 0;
  {
    std::lock_guard lock(g_probe_mutex);
    snapshot = g_snapshot_draws;
    frame = g_snapshot_frame;
    truncated = g_snapshot_truncated;
    tracked_psos = g_probe_pipelines.size();
    tracked_bbs = g_backbuffers.size();
  }

  const std::uint64_t selected_ps =
      g_target_ps_hash.load(std::memory_order_relaxed);
  const int skip_mode = g_skip_mode.load(std::memory_order_relaxed);

  ImGui::Text(
      "Frame=%llu | Captured draws=%zu%s | Skipped/frame=%u | PSOs=%zu | Backbuffers=%zu",
      static_cast<unsigned long long>(frame), snapshot.size(),
      truncated ? " (truncated)" : "",
      g_last_frame_skipped.load(std::memory_order_relaxed),
      tracked_psos, tracked_bbs);

  if (ImGui::Button("Clear skip")) {
    g_skip_mode.store(static_cast<int>(ProbeSkipMode::None),
        std::memory_order_relaxed);
  }
  ImGui::SameLine();
  if (ImGui::Button("Log report to ReShade.log")) {
    LogUiProbeReport(snapshot, frame, selected_ps);
  }

  std::unordered_map<std::uint64_t, PsSummaryRow> by_ps;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    const auto& d = snapshot[i];
    auto& row = by_ps[d.pso.ps_hash];
    if (row.draw_count == 0) {
      row.ps_hash = d.pso.ps_hash;
      row.vs_hash = d.pso.vs_hash;
      row.ps_size = d.pso.ps_size;
      row.vs_size = d.pso.vs_size;
      row.rt0_width = d.rt0_width;
      row.rt0_height = d.rt0_height;
      row.rt0_format = d.rt0_format;
      row.rt0_blend = d.pso.rt0_blend;
      row.depth_test = d.pso.depth_test;
      row.depth_write = d.pso.depth_write;
    }
    ++row.draw_count;
    row.last_seq = static_cast<std::uint32_t>(i);
    row.any_backbuffer = row.any_backbuffer || d.is_backbuffer;
  }

  std::vector<PsSummaryRow> summaries;
  summaries.reserve(by_ps.size());
  for (const auto& [_, row] : by_ps) summaries.push_back(row);
  std::sort(summaries.begin(), summaries.end(),
      [](const PsSummaryRow& a, const PsSummaryRow& b) {
        return a.last_seq > b.last_seq;
      });

  ImGui::Text("Step 1: Unique PS hashes (sorted by latest draw in frame): %zu",
      summaries.size());
  if (ImGui::BeginTable("ui_probe_ps_table", 8,
          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
          ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
          ImVec2(0.0f, 220.0f))) {
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("PS hash");
    ImGui::TableSetupColumn("VS hash");
    ImGui::TableSetupColumn("Draws");
    ImGui::TableSetupColumn("Last");
    ImGui::TableSetupColumn("BB");
    ImGui::TableSetupColumn("RT0");
    ImGui::TableSetupColumn("Blend/DT/DW");
    ImGui::TableHeadersRow();

    for (const auto& r : summaries) {
      ImGui::PushID(static_cast<int>(r.ps_hash ^ (r.ps_hash >> 32)));
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      const bool is_selected = selected_ps == r.ps_hash;
      const bool skipping_all = is_selected &&
          skip_mode == static_cast<int>(ProbeSkipMode::AllForPs);
      if (ImGui::Button(skipping_all ? "Unskip" : "Skip PS")) {
        if (skipping_all) {
          g_skip_mode.store(static_cast<int>(ProbeSkipMode::None),
              std::memory_order_relaxed);
        } else {
          g_target_ps_hash.store(r.ps_hash, std::memory_order_relaxed);
          g_skip_mode.store(static_cast<int>(ProbeSkipMode::AllForPs),
              std::memory_order_relaxed);
        }
      }
      ImGui::SameLine();
      if (ImGui::Button(is_selected ? "Selected" : "Inspect")) {
        g_target_ps_hash.store(r.ps_hash, std::memory_order_relaxed);
        g_skip_range_start.store(0, std::memory_order_relaxed);
        g_skip_range_end.store(
            r.draw_count > 0 ? r.draw_count - 1 : 0,
            std::memory_order_relaxed);
      }

      ImGui::TableSetColumnIndex(1);
      ImGui::Text("%016llx", static_cast<unsigned long long>(r.ps_hash));
      ImGui::TableSetColumnIndex(2);
      ImGui::Text("%016llx", static_cast<unsigned long long>(r.vs_hash));
      ImGui::TableSetColumnIndex(3);
      ImGui::Text("%u", r.draw_count);
      ImGui::TableSetColumnIndex(4);
      ImGui::Text("%u", r.last_seq);
      ImGui::TableSetColumnIndex(5);
      ImGui::TextUnformatted(r.any_backbuffer ? "yes" : "no");
      ImGui::TableSetColumnIndex(6);
      ImGui::Text("%ux%u (f%u)", r.rt0_width, r.rt0_height, r.rt0_format);
      ImGui::TableSetColumnIndex(7);
      ImGui::Text("%d/%d/%d", r.rt0_blend ? 1 : 0, r.depth_test ? 1 : 0,
          r.depth_write ? 1 : 0);
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  if (selected_ps == 0) return;

  std::vector<const ProbeDrawEntry*> ps_draws;
  for (const auto& d : snapshot) {
    if (d.pso.ps_hash == selected_ps) ps_draws.push_back(&d);
  }

  ImGui::Separator();
  ImGui::Text("Step 2: Draws for PS %016llx (%zu draws in snapshot)",
      static_cast<unsigned long long>(selected_ps), ps_draws.size());

  const std::uint32_t max_idx =
      ps_draws.empty() ? 0 : static_cast<std::uint32_t>(ps_draws.size() - 1);
  int start = static_cast<int>(
      g_skip_range_start.load(std::memory_order_relaxed));
  int end = static_cast<int>(
      g_skip_range_end.load(std::memory_order_relaxed));
  if (start > static_cast<int>(max_idx)) start = static_cast<int>(max_idx);
  if (end > static_cast<int>(max_idx)) end = static_cast<int>(max_idx);
  if (start > end) start = end;

  bool range_active =
      skip_mode == static_cast<int>(ProbeSkipMode::RangeForPs);
  if (ImGui::Checkbox("Skip draw index range", &range_active)) {
    g_skip_mode.store(
        static_cast<int>(range_active ? ProbeSkipMode::RangeForPs
                                      : ProbeSkipMode::None),
        std::memory_order_relaxed);
  }
  ImGui::SameLine();
  if (ImGui::Button("First half")) {
    const int mid = start + (end - start) / 2;
    end = mid;
    g_skip_range_start.store(static_cast<std::uint32_t>(start),
        std::memory_order_relaxed);
    g_skip_range_end.store(static_cast<std::uint32_t>(end),
        std::memory_order_relaxed);
    g_skip_mode.store(static_cast<int>(ProbeSkipMode::RangeForPs),
        std::memory_order_relaxed);
  }
  ImGui::SameLine();
  if (ImGui::Button("Second half")) {
    const int mid = start + (end - start) / 2;
    if (mid < end) start = mid + 1;
    g_skip_range_start.store(static_cast<std::uint32_t>(start),
        std::memory_order_relaxed);
    g_skip_range_end.store(static_cast<std::uint32_t>(end),
        std::memory_order_relaxed);
    g_skip_mode.store(static_cast<int>(ProbeSkipMode::RangeForPs),
        std::memory_order_relaxed);
  }
  ImGui::SameLine();
  if (ImGui::Button("Reset range")) {
    start = 0;
    end = static_cast<int>(max_idx);
    g_skip_range_start.store(0, std::memory_order_relaxed);
    g_skip_range_end.store(max_idx, std::memory_order_relaxed);
  }

  ImGui::SetNextItemWidth(160.0f);
  if (ImGui::SliderInt("Start", &start, 0, static_cast<int>(max_idx))) {
    start = std::clamp(start, 0, static_cast<int>(max_idx));
    if (end < start) end = start;
    g_skip_range_start.store(static_cast<std::uint32_t>(start),
        std::memory_order_relaxed);
    g_skip_range_end.store(static_cast<std::uint32_t>(end),
        std::memory_order_relaxed);
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(160.0f);
  if (ImGui::SliderInt("End", &end, 0, static_cast<int>(max_idx))) {
    end = std::clamp(end, 0, static_cast<int>(max_idx));
    if (start > end) start = end;
    g_skip_range_start.store(static_cast<std::uint32_t>(start),
        std::memory_order_relaxed);
    g_skip_range_end.store(static_cast<std::uint32_t>(end),
        std::memory_order_relaxed);
  }

  if (ImGui::BeginTable("ui_probe_draws_table", 9,
          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
          ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
          ImVec2(0.0f, 240.0f))) {
    ImGui::TableSetupColumn("#");
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("Count");
    ImGui::TableSetupColumn("First/VOff");
    ImGui::TableSetupColumn("VS hash");
    ImGui::TableSetupColumn("BB/RT0");
    ImGui::TableSetupColumn("Vertex BBox");
    ImGui::TableSetupColumn("VB/IB");
    ImGui::TableSetupColumn("Skipped");
    ImGui::TableHeadersRow();

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(ps_draws.size());
         ++i) {
      const auto& d = *ps_draws[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::Text("%u", i);
      ImGui::TableSetColumnIndex(1);
      if (ImGui::Button("Only")) {
        g_skip_range_start.store(i, std::memory_order_relaxed);
        g_skip_range_end.store(i, std::memory_order_relaxed);
        g_skip_mode.store(static_cast<int>(ProbeSkipMode::RangeForPs),
            std::memory_order_relaxed);
      }
      ImGui::SameLine();
      if (ImGui::Button("ByCnt")) {
        g_skip_exact_count.store(d.count, std::memory_order_relaxed);
        g_skip_mode.store(static_cast<int>(ProbeSkipMode::ExactCountForPs),
            std::memory_order_relaxed);
      }
      ImGui::TableSetColumnIndex(2);
      ImGui::Text("%s %u (x%u)", d.indexed ? "DI" : "D", d.count,
          d.instance_count);
      ImGui::TableSetColumnIndex(3);
      ImGui::Text("%u / %d", d.first, d.vertex_offset);
      ImGui::TableSetColumnIndex(4);
      ImGui::Text("%016llx", static_cast<unsigned long long>(d.pso.vs_hash));
      ImGui::TableSetColumnIndex(5);
      ImGui::Text("%s %ux%u", d.is_backbuffer ? "BB" : "RT",
          d.rt0_width, d.rt0_height);
      ImGui::TableSetColumnIndex(6);
      if (d.has_bbox) {
        ImGui::Text("[%.0f..%.0f, %.0f..%.0f, %.0f..%.0f]",
            d.min_x, d.max_x, d.min_y, d.max_y, d.min_z, d.max_z);
      } else {
        ImGui::TextUnformatted("none");
      }
      ImGui::TableSetColumnIndex(7);
      ImGui::Text("%s/%s s=%u", HeapName(d.vb0_heap), HeapName(d.ib_heap),
          d.vb0_stride);
      ImGui::TableSetColumnIndex(8);
      ImGui::TextUnformatted(d.skipped ? "YES" : "");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
}

}  // namespace wuwa_tfr::dev
