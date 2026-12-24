// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "uid_hide_state.hpp"

#include "test_check.hpp"

namespace {

void BindComplete(
    wuwa_tfr::UidHideBindingState& state, std::uint64_t epoch) noexcept {
  state.OnBindPipeline(epoch, true);
  state.OnBindRenderTargets(epoch, 1, 100);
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

  state.OnBindVertexBuffer0(toggle.active_epoch(), 201, 16, 24);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  state.OnBindIndexBuffer(toggle.active_epoch(), 301, 8, 4);
  CHECK(state.CanEvaluateDraw(toggle.active_epoch()));
  CHECK(state.rt0_view == 101);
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

}  // namespace

int main() {
  EpochTransitionsAreMonotonicAndIdempotent();
  DisableAndReenableInvalidatesStaleBindings();
  PartialRebindAcrossRepeatedTogglesPreservesOriginalDraw();
  ResourceRebindsAndResetEnforceCompleteness();
  return 0;
}
