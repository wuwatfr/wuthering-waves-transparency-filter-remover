// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <reshade.hpp>

#include "fade_primitive_runtime.hpp"
#include "uid_hide_runtime.hpp"
#include "underwater_distortion_runtime.hpp"

namespace wuwa_tfr::dev {

extern wuwa_tfr::FadePrimitiveRuntime g_dev_antifade_runtime;
extern wuwa_tfr::UidHideRuntime g_dev_uid_hide_runtime;
extern wuwa_tfr::UnderwaterDistortionRuntime g_dev_underwater_distortion_runtime;

void InitializeDevRuntime();

void OnInitDevRuntimeDevice(reshade::api::device* owner);
void OnDestroyDevRuntimeDevice(reshade::api::device* owner);
void OnInitDevRuntimePipeline(reshade::api::device* owner,
    reshade::api::pipeline_layout layout, std::uint32_t subobject_count,
    const reshade::api::pipeline_subobject* subobjects,
    reshade::api::pipeline application_pipeline);
void OnDestroyDevRuntimePipeline(
    reshade::api::device* owner, reshade::api::pipeline application_pipeline);
void OnBindDevRuntimePipeline(reshade::api::command_list* command_list,
    reshade::api::pipeline_stage stages,
    reshade::api::pipeline application_pipeline);
void OnInitDevUidCommandList(reshade::api::command_list* command_list);
void OnDestroyDevUidCommandList(reshade::api::command_list* command_list);
void OnResetDevUidCommandList(reshade::api::command_list* command_list);
void OnBindDevUidRenderTargets(reshade::api::command_list* command_list,
    std::uint32_t count, const reshade::api::resource_view* rtvs,
    reshade::api::resource_view dsv);
bool OnBeginDevUidRenderPass(reshade::api::command_list* command_list,
    std::uint32_t count,
    const reshade::api::render_pass_render_target_desc* rts,
    const reshade::api::render_pass_depth_stencil_desc* ds,
    reshade::api::render_pass_flags flags);
bool OnEndDevUidRenderPass(reshade::api::command_list* command_list);
void OnBindDevUidViewports(reshade::api::command_list* command_list,
    std::uint32_t first, std::uint32_t count,
    const reshade::api::viewport* viewports);
void OnBindDevUidVertexBuffers(reshade::api::command_list* command_list,
    std::uint32_t first, std::uint32_t count,
    const reshade::api::resource* buffers, const std::uint64_t* offsets,
    const std::uint32_t* strides);
void OnBindDevUidIndexBuffer(reshade::api::command_list* command_list,
    reshade::api::resource buffer, std::uint64_t offset,
    std::uint32_t index_size);
bool OnDevUidDrawIndexed(reshade::api::command_list* command_list,
    std::uint32_t index_count, std::uint32_t instance_count,
    std::uint32_t first_index, std::int32_t vertex_offset,
    std::uint32_t first_instance);
void OnExecuteDevRuntimeSecondaryCommandList(
    reshade::api::command_list* primary,
    reshade::api::command_list* secondary);
void OnExecuteDevRuntimeCommandList(
    reshade::api::command_queue* queue,
    reshade::api::command_list* command_list);
void OnDevRuntimePresent(reshade::api::command_queue* queue,
    reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect,
    const reshade::api::rect* dest_rect, std::uint32_t dirty_rect_count,
    const reshade::api::rect* dirty_rects);

}  // namespace wuwa_tfr::dev
