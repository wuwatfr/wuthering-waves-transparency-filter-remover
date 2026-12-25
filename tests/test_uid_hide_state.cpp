// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "internal_pipeline_event.hpp"
#include "uid_hide_state.hpp"

#include "test_check.hpp"

#include <atomic>
#include <stdexcept>
#include <thread>

namespace {

void BindComplete(
    wuwa_tfr::UidHideBindingState& state, std::uint64_t epoch) noexcept {
  state.OnBindPipeline(epoch, true);
  state.OnBindRenderTargets(epoch, 1, 100);
  state.OnBindViewport0(epoch, 2560.0f, 1600.0f);
  state.OnBindVertexBuffer0(epoch, 200, 0, 24);
  state.OnBindIndexBuffer(epoch, 300, 0, 2);
}

void EpochTransitionsAreMonotonicAndIdempotent() {
  wuwa_tfr::UidHideToggleEpoch toggle;
  CHECK(!toggle.enabled());
  CHECK(toggle.active_epoch() == 0);

  toggle.set_enabled(false);
  CHECK(!toggle.enabled());
  CHECK(toggle.active_epoch() == 0);

  toggle.set_enabled(true);
  CHECK(toggle.enabled());
  const std::uint64_t first_epoch = toggle.active_epoch();
  CHECK(first_epoch != 0);

  toggle.set_enabled(true);
  CHECK(toggle.active_epoch() == first_epoch);

  toggle.set_enabled(false);
  CHECK(!toggle.enabled());
  CHECK(toggle.active_epoch() == 0);

  toggle.set_enabled(true);
  const std::uint64_t second_epoch = toggle.active_epoch();
  CHECK(second_epoch != 0 && second_epoch != first_epoch);
}

void DisableAndReenableInvalidatesStaleBindings() {
  wuwa_tfr::UidHideToggleEpoch toggle;
  wuwa_tfr::UidHideBindingState state;

  toggle.set_enabled(true);
  BindComplete(state, toggle.active_epoch());
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(true);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindPipeline(toggle.active_epoch(), true);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindRenderTargets(toggle.active_epoch(), 1, 101);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindViewport0(toggle.active_epoch(), 2560.0f, 1080.0f);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindVertexBuffer0(toggle.active_epoch(), 201, 16, 24);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindIndexBuffer(toggle.active_epoch(), 301, 8, 4);
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));
  CHECK(state.rt0_view == 101);
  CHECK(state.vp0_width == 2560.0f && state.vp0_height == 1080.0f);
  CHECK(state.vb0_handle == 201 && state.vb0_offset == 16);
  CHECK(state.ib_handle == 301 && state.ib_offset == 8 && state.ib_index_size == 4);
}

void PartialRebindAcrossRepeatedTogglesPreservesOriginalDraw() {
  wuwa_tfr::UidHideToggleEpoch toggle;
  wuwa_tfr::UidHideBindingState state;

  toggle.set_enabled(true);
  BindComplete(state, toggle.active_epoch());
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  toggle.set_enabled(true);
  state.OnBindPipeline(toggle.active_epoch(), true);
  state.OnBindVertexBuffer0(toggle.active_epoch(), 202, 0, 24);
  state.OnBindIndexBuffer(toggle.active_epoch(), 302, 0, 2);
  CHECK(!state.rt_known);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  toggle.set_enabled(true);
  state.OnBindRenderTargets(toggle.active_epoch(), 1, 102);
  state.OnBindVertexBuffer0(toggle.active_epoch(), 202, 0, 24);
  state.OnBindIndexBuffer(toggle.active_epoch(), 302, 0, 2);
  CHECK(!state.pso_known);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  toggle.set_enabled(true);
  state.OnBindPipeline(toggle.active_epoch(), true);
  state.OnBindRenderTargets(toggle.active_epoch(), 1, 102);
  state.OnBindIndexBuffer(toggle.active_epoch(), 302, 0, 2);
  CHECK(!state.vb0_known);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  toggle.set_enabled(true);
  state.OnBindPipeline(toggle.active_epoch(), true);
  state.OnBindRenderTargets(toggle.active_epoch(), 1, 102);
  state.OnBindVertexBuffer0(toggle.active_epoch(), 202, 0, 24);
  state.OnBindIndexBuffer(toggle.active_epoch(), 302, 0, 2);
  CHECK(!state.vp0_known);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindViewport0(toggle.active_epoch(), 2560.0f, 1600.0f);
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(false);
  toggle.set_enabled(true);
  state.OnBindPipeline(toggle.active_epoch(), true);
  state.OnBindRenderTargets(toggle.active_epoch(), 1, 102);
  state.OnBindViewport0(toggle.active_epoch(), 2560.0f, 1600.0f);
  state.OnBindVertexBuffer0(toggle.active_epoch(), 202, 0, 24);
  CHECK(!state.ib_known);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindIndexBuffer(toggle.active_epoch(), 302, 0, 2);
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));
}

void ResourceRebindsAndResetEnforceCompleteness() {
  wuwa_tfr::UidHideToggleEpoch toggle;
  wuwa_tfr::UidHideBindingState state;
  toggle.set_enabled(true);
  const std::uint64_t epoch = toggle.active_epoch();

  BindComplete(state, epoch);
  CHECK(state.CanEvaluateDraw(epoch));

  state.OnBindPipeline(epoch, false);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindPipeline(epoch, true);
  CHECK(state.CanEvaluateDraw(epoch));

  state.OnEndRenderPass(epoch);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindRenderTargets(epoch, 2, 100);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindRenderTargets(epoch, 1, 100);
  CHECK(state.CanEvaluateDraw(epoch));

  state.OnExecuteBundle();
  CHECK(!state.CanEvaluateDraw(epoch));
  CHECK(!state.pso_known && !state.vb0_known && !state.ib_known);
  CHECK(state.rt_known && state.vp0_known);
  BindComplete(state, epoch);
  state.OnBindViewport0(epoch, 0.0f, 1080.0f);
  CHECK(!state.vp0_known);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindViewport0(epoch, 2560.0f, 1080.0f);
  CHECK(state.CanEvaluateDraw(epoch));

  state.OnBindVertexBuffer0(epoch, 0, 0, 0);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindVertexBuffer0(epoch, 200, 0, 8);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindVertexBuffer0(epoch, 200, 0, 12);
  CHECK(state.CanEvaluateDraw(epoch));

  state.OnBindIndexBuffer(epoch, 0, 0, 0);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindIndexBuffer(epoch, 300, 0, 1);
  CHECK(!state.CanEvaluateDraw(epoch));
  state.OnBindIndexBuffer(epoch, 300, 0, 4);
  CHECK(state.CanEvaluateDraw(epoch));

  state.Reset();
  CHECK(!state.CanEvaluateDraw(epoch));
  BindComplete(state, epoch);
  CHECK(state.CanEvaluateDraw(epoch));

  toggle.set_enabled(false);
  state.Reset();
  toggle.set_enabled(true);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));
  BindComplete(state, toggle.active_epoch());
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(true);
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));
}

void InternalPipelineEventScopesIsolateSyntheticEventsPerThread() {
  using wuwa_tfr::InternalPipelineEventKind;
  using wuwa_tfr::IsInternalPipelineEvent;
  using wuwa_tfr::ScopedInternalPipelineEvent;

  CHECK(!IsInternalPipelineEvent());
  CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Create));
  CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Bind));
  CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Destroy));

  {
    ScopedInternalPipelineEvent create_guard(InternalPipelineEventKind::Create);
    CHECK(IsInternalPipelineEvent());
    CHECK(IsInternalPipelineEvent(InternalPipelineEventKind::Create));
    CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Bind));
    CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Destroy));

    {
      ScopedInternalPipelineEvent nested_create(
          InternalPipelineEventKind::Create);
      ScopedInternalPipelineEvent nested_destroy(
          InternalPipelineEventKind::Destroy);
      CHECK(IsInternalPipelineEvent());
      CHECK(IsInternalPipelineEvent(InternalPipelineEventKind::Create));
      CHECK(IsInternalPipelineEvent(InternalPipelineEventKind::Destroy));
    }

    CHECK(IsInternalPipelineEvent());
    CHECK(IsInternalPipelineEvent(InternalPipelineEventKind::Create));
    CHECK(!IsInternalPipelineEvent(InternalPipelineEventKind::Destroy));

    std::atomic<bool> peer_saw_internal{true};
    std::thread peer([&] {
      peer_saw_internal.store(
          IsInternalPipelineEvent(), std::memory_order_release);
    });
    peer.join();
    CHECK(!peer_saw_internal.load(std::memory_order_acquire));
  }

  CHECK(!IsInternalPipelineEvent());

  bool caught = false;
  try {
    ScopedInternalPipelineEvent bind_guard(InternalPipelineEventKind::Bind);
    CHECK(IsInternalPipelineEvent(InternalPipelineEventKind::Bind));
    throw std::runtime_error("unwind");
  } catch (const std::runtime_error&) {
    caught = true;
  }
  CHECK(caught);
  CHECK(!IsInternalPipelineEvent());

  wuwa_tfr::UidHideToggleEpoch toggle;
  wuwa_tfr::UidHideBindingState state;
  toggle.set_enabled(true);
  const std::uint64_t epoch = toggle.active_epoch();
  BindComplete(state, epoch);
  CHECK(state.CanEvaluateDraw(epoch));

  auto dispatch_bind = [&](bool candidate_pso) {
    if (IsInternalPipelineEvent()) return;
    state.OnBindPipeline(epoch, candidate_pso);
  };

  {
    ScopedInternalPipelineEvent synthetic_bind(InternalPipelineEventKind::Bind);
    dispatch_bind(false);
  }
  CHECK(state.CanEvaluateDraw(epoch));

  dispatch_bind(false);
  CHECK(!state.CanEvaluateDraw(epoch));

  dispatch_bind(true);
  CHECK(state.CanEvaluateDraw(epoch));
}

}  // namespace

int main() {
  EpochTransitionsAreMonotonicAndIdempotent();
  DisableAndReenableInvalidatesStaleBindings();
  PartialRebindAcrossRepeatedTogglesPreservesOriginalDraw();
  ResourceRebindsAndResetEnforceCompleteness();
  InternalPipelineEventScopesIsolateSyntheticEventsPerThread();
  return 0;
}
