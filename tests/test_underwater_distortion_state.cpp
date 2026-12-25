// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "test_check.hpp"
#include "underwater_distortion_state.hpp"

namespace {

using wuwa_tfr::UnderwaterDistortionBindingState;
using wuwa_tfr::UnderwaterDistortionGroupKey;
using wuwa_tfr::UnderwaterDistortionMeshKind;
using wuwa_tfr::UnderwaterDistortionPairTracker;
using wuwa_tfr::UnderwaterDistortionPassRole;
using wuwa_tfr::UnderwaterDistortionToggleEpoch;

const UnderwaterDistortionGroupKey kDistortionGroup{
    0x1111, 0x2222, UnderwaterDistortionPassRole::Distortion};
const UnderwaterDistortionGroupKey kTranslucentGroup{
    0x3333, 0x4444, UnderwaterDistortionPassRole::Translucent};
const UnderwaterDistortionGroupKey kOtherDistortionGroup{
    0x5555, 0x6666, UnderwaterDistortionPassRole::Distortion};

void BindComplete(UnderwaterDistortionBindingState& state, std::uint64_t epoch,
    UnderwaterDistortionGroupKey group) noexcept {
  state.OnBindPipeline(epoch, group);
  state.OnBindRenderTargets(epoch, 1, 100);
  state.OnBindVertexBuffer0(epoch, 200, 12);
  state.OnBindIndexBuffer(epoch, 300, 2);
}

void ToggleEpochInvalidatesStaleBindings() {
  UnderwaterDistortionToggleEpoch toggle;
  UnderwaterDistortionBindingState state;

  CHECK(!toggle.enabled());
  CHECK(toggle.active_epoch() == 0);

  toggle.set_enabled(true);
  const std::uint64_t epoch1 = toggle.active_epoch();
  CHECK(epoch1 != 0);
  BindComplete(state, epoch1, kDistortionGroup);
  CHECK(state.CanEvaluateDraw(epoch1));
  state.OnExecuteBundle();
  CHECK(!state.CanEvaluateDraw(epoch1));
  CHECK(!state.pso_known && !state.vb0_known && !state.ib_known);
  CHECK(state.rt_known);
  BindComplete(state, epoch1, kDistortionGroup);

  toggle.set_enabled(false);
  CHECK(toggle.active_epoch() == 0);
  CHECK(!state.CanEvaluateDraw(toggle.active_epoch()));

  toggle.set_enabled(true);
  const std::uint64_t epoch2 = toggle.active_epoch();
  CHECK(epoch2 != 0 && epoch2 != epoch1);
  CHECK(!state.CanEvaluateDraw(epoch2));

  BindComplete(state, epoch2, kTranslucentGroup);
  CHECK(state.CanEvaluateDraw(epoch2));

  state.OnEndRenderPass(epoch2);
  CHECK(!state.CanEvaluateDraw(epoch2));
  state.OnBindRenderTargets(epoch2, 2, 101);
  CHECK(state.CanEvaluateDraw(epoch2));
  state.OnBindRenderTargets(epoch2, 3, 101);
  CHECK(!state.CanEvaluateDraw(epoch2));
  state.OnBindRenderTargets(epoch2, 1, 101);
  CHECK(state.CanEvaluateDraw(epoch2));

  state.OnBindPipeline(epoch2, kDistortionGroup);
  state.OnBindRenderTargets(epoch2, 2, 101);
  CHECK(!state.CanEvaluateDraw(epoch2));
  state.OnBindRenderTargets(epoch2, 1, 101);
  CHECK(state.CanEvaluateDraw(epoch2));
  state.OnBindPipeline(epoch2, kTranslucentGroup);

  state.OnBindVertexBuffer0(epoch2, 200, 24);
  CHECK(!state.CanEvaluateDraw(epoch2));
  state.OnBindVertexBuffer0(epoch2, 200, 12);
  CHECK(state.CanEvaluateDraw(epoch2));

  state.OnBindIndexBuffer(epoch2, 300, 4);
  CHECK(!state.CanEvaluateDraw(epoch2));
  state.OnBindIndexBuffer(epoch2, 300, 2);
  CHECK(state.CanEvaluateDraw(epoch2));

  state.OnBindPipeline(epoch2, {});
  CHECK(!state.CanEvaluateDraw(epoch2));
}

void IncompleteOrSinglePassObservationsNeverArm() {
  UnderwaterDistortionPairTracker tracker;

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);
  CHECK(!tracker.IsArmed(kDistortionGroup));
  CHECK(!tracker.IsArmed(kTranslucentGroup));

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);

  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(
      kOtherDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);
}

void PairedCrossPassObservationsArmOnlyMatchingGroupsAndDisarmAfterGrace() {
  UnderwaterDistortionPairTracker tracker;

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(
      kOtherDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.OnPresent();

  CHECK(tracker.armed_group_count() == 2);
  CHECK(tracker.IsArmed(kDistortionGroup));
  CHECK(tracker.IsArmed(kTranslucentGroup));
  CHECK(!tracker.IsArmed(kOtherDistortionGroup));

  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 2);
  CHECK(tracker.IsArmed(kDistortionGroup));
  CHECK(tracker.IsArmed(kTranslucentGroup));

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 2);

  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 2);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);
  CHECK(!tracker.IsArmed(kDistortionGroup));
  CHECK(!tracker.IsArmed(kTranslucentGroup));

  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kDistortionGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Quad);
  tracker.RecordObserved(kTranslucentGroup, UnderwaterDistortionMeshKind::Mesh);
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 2);

  tracker.Reset();
  CHECK(tracker.armed_group_count() == 0);
  CHECK(!tracker.IsArmed(kDistortionGroup));
}

void PendingGroupCapacityRemainsBounded() {
  UnderwaterDistortionPairTracker tracker;
  for (std::uint64_t i = 1; i <= 500; ++i) {
    tracker.RecordObserved(
        {i, i + 1000, UnderwaterDistortionPassRole::Distortion},
        UnderwaterDistortionMeshKind::Quad);
  }
  tracker.OnPresent();
  CHECK(tracker.armed_group_count() == 0);
}

}  // namespace

int main() {
  ToggleEpochInvalidatesStaleBindings();
  IncompleteOrSinglePassObservationsNeverArm();
  PairedCrossPassObservationsArmOnlyMatchingGroupsAndDisarmAfterGrace();
  PendingGroupCapacityRemainsBounded();
  return 0;
}
