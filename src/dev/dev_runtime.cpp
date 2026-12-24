// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "dev/dev_runtime.hpp"

#include "addon_shared.hpp"
#include "dev/dev_inspection.hpp"

using namespace reshade::api;

namespace wuwa_tfr::dev {

namespace {
class ScopedInternalPipelineEvent {
 public:
  ScopedInternalPipelineEvent()
      : previous_(g_dev_runtime_internal_pipeline_event) {
    g_dev_runtime_internal_pipeline_event = true;
  }
  ~ScopedInternalPipelineEvent() {
    g_dev_runtime_internal_pipeline_event = previous_;
  }

 private:
  bool previous_;
};
}  // namespace

FadePrimitiveRuntime g_dev_antifade_runtime;
UidHideRuntime g_dev_uid_hide_runtime;
thread_local bool g_dev_runtime_internal_pipeline_event = false;

void InitializeDevRuntime() {
  g_dev_antifade_runtime.set_dxc_runtime_directory(g_addon_directory);
  g_dev_antifade_runtime.set_observer(InspectionObserver());
  g_dev_uid_hide_runtime.set_enabled(wuwa_tfr::ConfigFlag(L"HideUID", false));
}

void OnInitDevRuntimeDevice(device* owner) {
  if (g_target_process) g_dev_antifade_runtime.OnInitDevice(owner);
}

void OnDestroyDevRuntimeDevice(device* owner) {
  if (!g_target_process) return;
  g_dev_uid_hide_runtime.OnDestroyDevice(owner);
  ScopedInternalPipelineEvent guard;
  g_dev_antifade_runtime.OnDestroyDevice(owner);
}

void OnInitDevRuntimePipeline(device* owner, pipeline_layout layout,
    std::uint32_t subobject_count, const pipeline_subobject* subobjects,
    pipeline application_pipeline) {
  if (!g_target_process || g_dev_runtime_internal_pipeline_event) return;
  g_dev_uid_hide_runtime.OnInitPipeline(
      owner, layout, subobject_count, subobjects, application_pipeline);
  ScopedInternalPipelineEvent guard;
  g_dev_antifade_runtime.OnInitPipeline(
      owner, layout, subobject_count, subobjects, application_pipeline);
}

void OnDestroyDevRuntimePipeline(device* owner, pipeline application_pipeline) {
  if (!g_target_process || g_dev_runtime_internal_pipeline_event) return;
  g_dev_uid_hide_runtime.OnDestroyPipeline(owner, application_pipeline);
  ScopedInternalPipelineEvent guard;
  g_dev_antifade_runtime.OnDestroyPipeline(owner, application_pipeline);
}

void OnBindDevRuntimePipeline(command_list* command_list,
    pipeline_stage stages, pipeline application_pipeline) {
  if (!g_target_process || g_dev_runtime_internal_pipeline_event) return;
  g_dev_uid_hide_runtime.OnBindPipeline(
      command_list, stages, application_pipeline);
  ScopedInternalPipelineEvent guard;
  g_dev_antifade_runtime.OnBindPipeline(
      command_list, stages, application_pipeline);
}

void OnInitDevUidCommandList(command_list* command_list) {
  if (g_target_process) g_dev_uid_hide_runtime.OnInitCommandList(command_list);
}

void OnDestroyDevUidCommandList(command_list* command_list) {
  if (g_target_process)
    g_dev_uid_hide_runtime.OnDestroyCommandList(command_list);
}

void OnResetDevUidCommandList(command_list* command_list) {
  if (g_target_process) g_dev_uid_hide_runtime.OnResetCommandList(command_list);
}

void OnBindDevUidRenderTargets(command_list* command_list, std::uint32_t count,
    const resource_view* rtvs, resource_view dsv) {
  if (g_target_process)
    g_dev_uid_hide_runtime.OnBindRenderTargets(command_list, count, rtvs, dsv);
}

bool OnBeginDevUidRenderPass(command_list* command_list, std::uint32_t count,
    const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc* ds, render_pass_flags flags) {
  return g_target_process &&
         g_dev_uid_hide_runtime.OnBeginRenderPass(
             command_list, count, rts, ds, flags);
}

bool OnEndDevUidRenderPass(command_list* command_list) {
  return g_target_process &&
         g_dev_uid_hide_runtime.OnEndRenderPass(command_list);
}

void OnBindDevUidVertexBuffers(command_list* command_list, std::uint32_t first,
    std::uint32_t count, const resource* buffers, const std::uint64_t* offsets,
    const std::uint32_t* strides) {
  if (g_target_process)
    g_dev_uid_hide_runtime.OnBindVertexBuffers(
        command_list, first, count, buffers, offsets, strides);
}

void OnBindDevUidIndexBuffer(command_list* command_list, resource buffer,
    std::uint64_t offset, std::uint32_t index_size) {
  if (g_target_process)
    g_dev_uid_hide_runtime.OnBindIndexBuffer(
        command_list, buffer, offset, index_size);
}

bool OnDevUidDrawIndexed(command_list* command_list, std::uint32_t index_count,
    std::uint32_t instance_count, std::uint32_t first_index,
    std::int32_t vertex_offset, std::uint32_t first_instance) {
  return g_target_process &&
         g_dev_uid_hide_runtime.OnDrawIndexed(
             command_list, index_count, instance_count, first_index,
             vertex_offset, first_instance);
}

}  // namespace wuwa_tfr::dev
