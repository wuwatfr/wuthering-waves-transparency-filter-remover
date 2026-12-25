// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "addon_variant.hpp"

#include <Windows.h>
#include <Psapi.h>
#include <imgui.h>
#include <reshade.hpp>

#include <chrono>
#include <string>
#include <string_view>

#include "addon_shared.hpp"
#include "fade_primitive_runtime.hpp"
#include "internal_pipeline_event.hpp"
#include "memory_telemetry.hpp"
#include "uid_hide_runtime.hpp"
#include "underwater_distortion_runtime.hpp"

using namespace reshade::api;

extern "C" __declspec(dllexport) const char* NAME =
    "WuwaTFR";
extern "C" __declspec(dllexport) const char* DESCRIPTION =
    "Automatic verified camera-proximity transparency removal for Wuthering Waves DX12.";

namespace wuwa_tfr::variant {

namespace {

wuwa_tfr::FadePrimitiveRuntime g_public_antifade_runtime;
wuwa_tfr::UidHideRuntime g_public_uid_hide_runtime;
wuwa_tfr::UnderwaterDistortionRuntime g_public_underwater_distortion_runtime;
wuwa_tfr::MemoryTelemetryController g_memory_telemetry;

struct ProcessMemoryTelemetryMetrics {
  std::uint64_t working_set_bytes = 0;
  std::uint64_t private_commit_bytes = 0;
  std::uint64_t handle_count = 0;
  bool memory_query_succeeded = false;
  bool handle_query_succeeded = false;
};

ProcessMemoryTelemetryMetrics QueryCurrentProcessMemoryTelemetry() noexcept {
  ProcessMemoryTelemetryMetrics metrics;
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  if (GetProcessMemoryInfo(GetCurrentProcess(),
          reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
          sizeof(counters))) {
    metrics.working_set_bytes =
        static_cast<std::uint64_t>(counters.WorkingSetSize);
    metrics.private_commit_bytes =
        static_cast<std::uint64_t>(counters.PrivateUsage);
    metrics.memory_query_succeeded = true;
  }
  DWORD handle_count = 0;
  if (GetProcessHandleCount(GetCurrentProcess(), &handle_count)) {
    metrics.handle_count = handle_count;
    metrics.handle_query_succeeded = true;
  }
  return metrics;
}

void LogMemoryTelemetry(reshade::log::level level, std::string_view message) {
  std::string line = "[WuwaTFR][memory] ";
  line.append(message);
  reshade::log::message(level, line.c_str());
}

void OnInitPublicDevice(device* owner) {
  if (g_target_process) g_public_antifade_runtime.OnInitDevice(owner);
}

void OnDestroyPublicDevice(device* owner) {
  if (!g_target_process) return;
  g_public_antifade_runtime.OnDestroyDevice(owner);
  g_public_uid_hide_runtime.OnDestroyDevice(owner);
  g_public_underwater_distortion_runtime.OnDestroyDevice(owner);
}

void OnInitPublicPipeline(device* owner, pipeline_layout layout,
    std::uint32_t count, const pipeline_subobject* subobjects,
    pipeline application_pipeline) {
  if (!g_target_process || wuwa_tfr::IsInternalPipelineEvent()) return;
  g_public_antifade_runtime.OnInitPipeline(
      owner, layout, count, subobjects, application_pipeline);
  g_public_uid_hide_runtime.OnInitPipeline(
      owner, layout, count, subobjects, application_pipeline);
  g_public_underwater_distortion_runtime.OnInitPipeline(
      owner, layout, count, subobjects, application_pipeline);
}

void OnDestroyPublicPipeline(device* owner, pipeline application_pipeline) {
  if (!g_target_process || wuwa_tfr::IsInternalPipelineEvent()) return;
  g_public_antifade_runtime.OnDestroyPipeline(owner, application_pipeline);
  g_public_uid_hide_runtime.OnDestroyPipeline(owner, application_pipeline);
  g_public_underwater_distortion_runtime.OnDestroyPipeline(
      owner, application_pipeline);
}

void OnBindPublicPipeline(command_list* list, pipeline_stage stages,
    pipeline application_pipeline) {
  if (!g_target_process || wuwa_tfr::IsInternalPipelineEvent()) return;
  g_public_antifade_runtime.OnBindPipeline(list, stages, application_pipeline);
  g_public_uid_hide_runtime.OnBindPipeline(list, stages, application_pipeline);
  g_public_underwater_distortion_runtime.OnBindPipeline(
      list, stages, application_pipeline);
}

void OnInitPublicCommandList(command_list* list) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnInitCommandList(list);
  g_public_underwater_distortion_runtime.OnInitCommandList(list);
}

void OnDestroyPublicCommandList(command_list* list) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnDestroyCommandList(list);
  g_public_underwater_distortion_runtime.OnDestroyCommandList(list);
}

void OnResetPublicCommandList(command_list* list) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnResetCommandList(list);
  g_public_underwater_distortion_runtime.OnResetCommandList(list);
}

void OnBindPublicRenderTargets(command_list* list, std::uint32_t count,
    const resource_view* rtvs, resource_view dsv) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnBindRenderTargets(list, count, rtvs, dsv);
  g_public_underwater_distortion_runtime.OnBindRenderTargets(
      list, count, rtvs, dsv);
}

bool OnBeginPublicRenderPass(command_list* list, std::uint32_t count,
    const render_pass_render_target_desc* rts,
    const render_pass_depth_stencil_desc* ds, render_pass_flags flags) {
  if (!g_target_process) return false;
  const bool uid_skip =
      g_public_uid_hide_runtime.OnBeginRenderPass(list, count, rts, ds, flags);
  const bool underwater_skip =
      g_public_underwater_distortion_runtime.OnBeginRenderPass(
          list, count, rts, ds, flags);
  return uid_skip || underwater_skip;
}

bool OnEndPublicRenderPass(command_list* list) {
  if (!g_target_process) return false;
  const bool uid_skip = g_public_uid_hide_runtime.OnEndRenderPass(list);
  const bool underwater_skip =
      g_public_underwater_distortion_runtime.OnEndRenderPass(list);
  return uid_skip || underwater_skip;
}

void OnBindPublicViewports(command_list* list, std::uint32_t first,
    std::uint32_t count, const viewport* viewports) {
  if (g_target_process)
    g_public_uid_hide_runtime.OnBindViewports(list, first, count, viewports);
}

void OnBindPublicVertexBuffers(command_list* list, std::uint32_t first,
    std::uint32_t count, const resource* buffers, const std::uint64_t* offsets,
    const std::uint32_t* strides) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnBindVertexBuffers(
      list, first, count, buffers, offsets, strides);
  g_public_underwater_distortion_runtime.OnBindVertexBuffers(
      list, first, count, buffers, offsets, strides);
}

void OnBindPublicIndexBuffer(command_list* list, resource buffer,
    std::uint64_t offset, std::uint32_t index_size) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnBindIndexBuffer(list, buffer, offset, index_size);
  g_public_underwater_distortion_runtime.OnBindIndexBuffer(
      list, buffer, offset, index_size);
}

bool OnPublicDrawIndexed(command_list* list, std::uint32_t index_count,
    std::uint32_t instance_count, std::uint32_t first_index,
    std::int32_t vertex_offset, std::uint32_t first_instance) {
  if (!g_target_process) return false;
  if (g_public_uid_hide_runtime.OnDrawIndexed(
          list, index_count, instance_count, first_index, vertex_offset,
          first_instance))
    return true;
  return g_public_underwater_distortion_runtime.OnDrawIndexed(
      list, index_count, instance_count, first_index, vertex_offset,
      first_instance);
}

void OnExecutePublicSecondaryCommandList(
    command_list* primary, command_list* secondary) {
  if (!g_target_process) return;
  g_public_uid_hide_runtime.OnExecuteBundle(primary);
  g_public_underwater_distortion_runtime.OnExecuteSecondaryCommandList(
      primary, secondary);
}

void OnExecutePublicCommandList(command_queue* queue, command_list* list) {
  if (g_target_process)
    g_public_underwater_distortion_runtime.OnExecuteCommandList(queue, list);
}

void EmitPublicMemoryTelemetryPresent() {
  const auto now = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
  const auto ticket = g_memory_telemetry.TryAcquireSample(now);
  if (!ticket || !g_memory_telemetry.IsCurrent(*ticket)) return;

  const auto process = QueryCurrentProcessMemoryTelemetry();
  const auto runtime = g_public_antifade_runtime.memory_telemetry_snapshot();
  if (!g_memory_telemetry.IsCurrent(*ticket)) return;

  wuwa_tfr::MemoryTelemetrySnapshot snapshot;
  snapshot.working_set_bytes = process.working_set_bytes;
  snapshot.private_commit_bytes = process.private_commit_bytes;
  snapshot.handle_count = process.handle_count;
  snapshot.shader_cache_entries = runtime.shader_cache_entries;
  snapshot.shader_cache_bytecode_bytes = runtime.shader_cache_bytecode_bytes;
  snapshot.preparations_in_flight = runtime.preparations_in_flight;
  snapshot.live_replacement_pipelines = runtime.live_replacement_pipelines;
  snapshot.active_devices = runtime.active_devices;
  snapshot.matched_shaders_total = runtime.matched_shaders_total;
  snapshot.prepared_shaders_total = runtime.prepared_shaders_total;
  snapshot.replacements_created_total = runtime.replacements_created_total;
  snapshot.replacements_failed_total = runtime.replacements_failed_total;
  snapshot.replacement_binds_total = runtime.replacement_binds_total;

  const bool process_query_failed = !process.memory_query_succeeded ||
      !process.handle_query_succeeded;
  const std::string start_line = ticket->schema_start
      ? wuwa_tfr::FormatMemoryTelemetryStart(*ticket) : std::string{};
  const std::string sample_line =
      wuwa_tfr::FormatMemoryTelemetrySample(*ticket, snapshot);
  g_memory_telemetry.EmitIfCurrent(*ticket, [&] {
    if (!start_line.empty())
      LogMemoryTelemetry(reshade::log::level::info, start_line);
    if (process_query_failed &&
        (ticket->sample == 0 || ticket->sample %
            wuwa_tfr::kMemoryTelemetryWarningIntervalSamples == 0)) {
      LogMemoryTelemetry(reshade::log::level::warning,
          "process_query_failed=1 session=" + std::to_string(ticket->session) +
          " sample=" + std::to_string(ticket->sample) +
          " unavailable_process_fields_are_zero=1");
    }
    LogMemoryTelemetry(reshade::log::level::info, sample_line);
  });
}

void OnPublicMemoryTelemetryPresent(
    command_queue* queue, swapchain*, const rect*, const rect*, std::uint32_t,
    const rect*) noexcept {
  if (g_target_process) {
    try {
      g_public_underwater_distortion_runtime.OnPresent(queue);
    } catch (...) {
    }
  }
  if (!g_memory_telemetry.enabled()) return;
  (void)wuwa_tfr::InvokeMemoryTelemetryNoThrow(
      [] { EmitPublicMemoryTelemetryPresent(); });
}

}  // namespace

void InitializeVariant() {
  g_public_antifade_runtime.set_dxc_runtime_directory(g_addon_directory);
  g_public_antifade_runtime.set_enabled(wuwa_tfr::ConfigFlag(L"EnableTFR", true));
  g_public_uid_hide_runtime.set_enabled(wuwa_tfr::ConfigFlag(L"HideUID", false));
  g_public_underwater_distortion_runtime.set_enabled(
      wuwa_tfr::ConfigFlag(L"HideUnderwaterDistortion", false));
}

void RegisterVariantEvents() {
  reshade::register_event<reshade::addon_event::init_device>(
      OnInitPublicDevice);
  reshade::register_event<reshade::addon_event::destroy_device>(
      OnDestroyPublicDevice);
  reshade::register_event<reshade::addon_event::init_pipeline>(
      OnInitPublicPipeline);
  reshade::register_event<reshade::addon_event::destroy_pipeline>(
      OnDestroyPublicPipeline);
  reshade::register_event<reshade::addon_event::bind_pipeline>(
      OnBindPublicPipeline);
  reshade::register_event<reshade::addon_event::init_command_list>(
      OnInitPublicCommandList);
  reshade::register_event<reshade::addon_event::destroy_command_list>(
      OnDestroyPublicCommandList);
  reshade::register_event<reshade::addon_event::reset_command_list>(
      OnResetPublicCommandList);
  reshade::register_event<
      reshade::addon_event::bind_render_targets_and_depth_stencil>(
      OnBindPublicRenderTargets);
  reshade::register_event<reshade::addon_event::begin_render_pass>(
      OnBeginPublicRenderPass);
  reshade::register_event<reshade::addon_event::end_render_pass>(
      OnEndPublicRenderPass);
  reshade::register_event<reshade::addon_event::bind_viewports>(
      OnBindPublicViewports);
  reshade::register_event<reshade::addon_event::bind_vertex_buffers>(
      OnBindPublicVertexBuffers);
  reshade::register_event<reshade::addon_event::bind_index_buffer>(
      OnBindPublicIndexBuffer);
  reshade::register_event<reshade::addon_event::draw_indexed>(
      OnPublicDrawIndexed);
  reshade::register_event<
      reshade::addon_event::execute_secondary_command_list>(
      OnExecutePublicSecondaryCommandList);
  reshade::register_event<reshade::addon_event::execute_command_list>(
      OnExecutePublicCommandList);
  reshade::register_event<reshade::addon_event::present>(
      OnPublicMemoryTelemetryPresent);
}

void DrawVariantOverlay() {
  ImGui::TextUnformatted("Automatic verified transparency-filter matching");
  bool antifade_enabled = g_public_antifade_runtime.enabled();
  if (ImGui::Checkbox("Remove Transparency Filter", &antifade_enabled)) {
    g_public_antifade_runtime.set_enabled(antifade_enabled);
    wuwa_tfr::SaveConfigFlag(L"EnableTFR", antifade_enabled);
  }
  bool hide_uid_enabled = g_public_uid_hide_runtime.enabled();
  if (ImGui::Checkbox("Hide on-screen UID", &hide_uid_enabled)) {
    g_public_uid_hide_runtime.set_enabled(hide_uid_enabled);
    wuwa_tfr::SaveConfigFlag(L"HideUID", hide_uid_enabled);
  }
  bool hide_underwater_enabled =
      g_public_underwater_distortion_runtime.enabled();
  if (ImGui::Checkbox(
          "Remove underwater distortion", &hide_underwater_enabled)) {
    g_public_underwater_distortion_runtime.set_enabled(hide_underwater_enabled);
    wuwa_tfr::SaveConfigFlag(
        L"HideUnderwaterDistortion", hide_underwater_enabled);
  }
  bool memory_telemetry_enabled = g_memory_telemetry.enabled();
  if (ImGui::Checkbox("Log memory telemetry (10 s)", &memory_telemetry_enabled))
    g_memory_telemetry.SetEnabled(memory_telemetry_enabled);
  ImGui::TextDisabled(
      "Session-only; writes one sample every 10 seconds to ReShade.log.");
}

void LogVariantStartup() {
  Log(reshade::log::level::info,
      std::string("loaded automatic transparency-removal runtime") +
      "; version=" WUWA_TFR_VERSION +
      "; build=" WUWA_TFR_BUILD_COMMIT +
      "; devtools=not-compiled" +
      "; config=" + ConfigPath().string());
}

void OnLastDeviceDestroyed() {}

}  // namespace wuwa_tfr::variant
