// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "target_dither_bypass.hpp"

#include "fade_primitive_detector.hpp"
#include "pre_fade_fmin_analysis.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wuwa_tfr {
namespace {

bool IsProductionConsumer(FadePrimitiveConsumer consumer) noexcept {
  return consumer == FadePrimitiveConsumer::Discard ||
      consumer == FadePrimitiveConsumer::SvTargetAlpha ||
      consumer == FadePrimitiveConsumer::SvTargetRgb ||
      consumer == FadePrimitiveConsumer::DiscardAndSvTargetAlpha;
}

std::string InstanceIdentityKey(const FadePrimitiveInstance& instance) {
  std::string key = instance.function_identity;
  key.push_back('\0');
  key += instance.merge_value;
  key.push_back('\0');
  key.push_back(static_cast<char>(instance.consumer));
  return key;
}

bool PairedPowerCurve(const std::string& ir, const std::vector<PreFadeFMinEvidence>& evidence) {
  if (evidence.size() != 2) return false;
  const auto& rgb = evidence[evidence[0].instance.rgb_power_curve ? 0 : 1];
  const auto& clip = evidence[evidence[0].instance.rgb_power_curve ? 1 : 0];
  auto gate = rgb.instance.gate_predicate;
  ResolveGatePredicateCbvRegister(ir, gate);
  if ((rgb.instance.consumer != FadePrimitiveConsumer::SvTargetRgb &&
       rgb.instance.consumer != FadePrimitiveConsumer::SvTargetRgba) ||
      clip.instance.consumer != FadePrimitiveConsumer::Discard ||
      clip.instance.rgb_power_curve ||
      rgb.instance.function_identity != clip.instance.function_identity ||
      !gate.resolved || !gate.register_resolved || gate.cbuffer_space != 0 ||
      gate.handle_value.empty() ||
      !gate.legacy_form || !gate.row_resolved || !gate.component_resolved ||
      gate.component > 3)
    return false;
  const auto at_gate_offset = [&](const PreFadeOperandSource& source, unsigned distance) {
    return source.resolved && source.legacy_form && source.row_resolved &&
        source.component_resolved && source.component < 4 &&
        source.handle_value == gate.handle_value &&
        std::uint64_t(source.row) * 16 + source.component * 4 + distance ==
            std::uint64_t(gate.row) * 16 + gate.component * 4;
  };
  for (const auto& site : evidence) {
    const auto& other = site.instance.gate_predicate;
    if (!other.resolved || !other.range_id_resolved || other.range_id != gate.range_id ||
        other.handle_value != gate.handle_value || !other.legacy_form ||
        !other.row_resolved || !other.component_resolved ||
        other.row != gate.row || other.component != gate.component)
      return false;
    if (!at_gate_offset(site.analysis.operand_one, 20) ||
        !at_gate_offset(site.analysis.operand_two, 16))
      return false;
  }
  return true;
}

struct PendingRewrite {
  std::string identity_key;
  std::size_t start = 0;
  std::size_t end = 0;
  std::string expected_text;
  PreFadeFMinAnalysis analysis;
};

}

TargetDitherBypassResult PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(
    const std::string& original_llvm_ir, const FadePrimitiveDiagnostic& diagnostic) {
  TargetDitherBypassResult result;
  if (diagnostic.incomplete) {
    result.error = "fade primitive analysis was incomplete";
    return result;
  }
  if (diagnostic.instances.empty()) {
    result.error = "no verified transparency-filter primitive instance";
    return result;
  }
  result.verified_instance_count = diagnostic.instances.size();

  std::vector<PendingRewrite> rewrites;
  rewrites.reserve(diagnostic.instances.size());
  std::unordered_set<std::size_t> phi_starts_seen;
  std::unordered_set<std::string> identity_keys_seen;

  for (const FadePrimitiveInstance& instance : diagnostic.instances) {
    if (!IsProductionConsumer(instance.consumer) &&
        !(instance.consumer == FadePrimitiveConsumer::SvTargetRgba && instance.rgb_power_curve)) {
      result.error = "verified primitive has an unsupported production consumer";
      return result;
    }
    std::string identity_key = InstanceIdentityKey(instance);
    if (!phi_starts_seen.insert(instance.phi_start).second ||
        !identity_keys_seen.insert(identity_key).second) {
      result.error = "verified primitive instances do not have unique source identities";
      return result;
    }

    PreFadeFMinAnalysis analysis =
        AnalyzePreFadeFMinForInstance(original_llvm_ir, instance);
    if (analysis.status != PreFadeFMinStatus::Matched) {
      result.error = "verified primitive pre-Fade structure rejected: " + analysis.error;
      return result;
    }
    ++result.qualifying_instance_count;
    result.instance_evidence.push_back(PreFadeFMinEvidence{instance, analysis});

    PendingRewrite rewrite;
    rewrite.identity_key = std::move(identity_key);
    rewrite.start = analysis.operand_one.source_start;
    rewrite.end = analysis.operand_one.source_end;
    rewrite.expected_text = analysis.operand_one.source_text;
    rewrite.analysis = std::move(analysis);
    rewrites.push_back(std::move(rewrite));
  }

  if (std::any_of(diagnostic.instances.begin(), diagnostic.instances.end(),
          [](const auto& instance) { return instance.rgb_power_curve; }) &&
      !PairedPowerCurve(original_llvm_ir, result.instance_evidence)) {
    result.error = "verified primitive has an unsupported production consumer";
    return result;
  }

  std::sort(rewrites.begin(), rewrites.end(),
      [](const PendingRewrite& left, const PendingRewrite& right) {
        return left.start > right.start;
      });
  for (std::size_t i = 1; i < rewrites.size(); ++i) {
    if (rewrites[i].end > rewrites[i - 1].start) {
      result.error = "verified primitive instances share a pre-Fade rewrite range";
      return result;
    }
  }
  result.structural_verification_succeeded = true;

  std::string patched_llvm_ir = original_llvm_ir;
  for (const PendingRewrite& rewrite : rewrites) {
    const std::string_view current(
        patched_llvm_ir.data() + rewrite.start, rewrite.end - rewrite.start);
    if (current != rewrite.expected_text) {
      result.error = "verified pre-Fade FMin operand changed before rewrite";
      return result;
    }
    patched_llvm_ir.replace(
        rewrite.start, rewrite.end - rewrite.start, kPreFadeRewriteLiteral);
  }

  const FadePrimitiveDiagnostic post_patch_diagnostic =
      AnalyzeFadePrimitiveV1(patched_llvm_ir);
  if (post_patch_diagnostic.incomplete ||
      post_patch_diagnostic.instances.size() != diagnostic.instances.size()) {
    result.error = "post-patch verification: downstream Fade Primitive structure changed";
    return result;
  }
  std::unordered_map<std::string, const PendingRewrite*> rewrites_by_identity;
  rewrites_by_identity.reserve(rewrites.size());
  for (const PendingRewrite& rewrite : rewrites)
    rewrites_by_identity.emplace(rewrite.identity_key, &rewrite);

  std::unordered_set<std::string> matched_identities;
  for (const FadePrimitiveInstance& instance : post_patch_diagnostic.instances) {
    const std::string identity_key = InstanceIdentityKey(instance);
    const auto found = rewrites_by_identity.find(identity_key);
    if (found == rewrites_by_identity.end() ||
        !matched_identities.insert(identity_key).second) {
      result.error = "post-patch verification: downstream Fade Primitive structure changed";
      return result;
    }
    const PendingRewrite& rewrite = *found->second;

    const PreFadeFMinAnalysis post_patch_analysis =
        AnalyzePreFadeFMinForInstance(patched_llvm_ir, instance);
    if (!PreFadeFMinProvesNoQualifyingCandidate(post_patch_analysis)) {
      result.error =
          "post-patch verification: qualifying pre-Fade FMin absence not proven: " +
          (post_patch_analysis.error.empty()
                  ? std::string(PreFadeFMinStatusName(post_patch_analysis.status))
                  : post_patch_analysis.error);
      return result;
    }

    std::string rewrite_error;
    if (!VerifyPreFadeFMinOperandOneRewritten(
            patched_llvm_ir, instance, rewrite.analysis, rewrite_error)) {
      result.error = "post-patch verification: " + rewrite_error;
      return result;
    }
  }
  if (matched_identities.size() != rewrites.size()) {
    result.error = "post-patch verification: downstream Fade Primitive structure changed";
    return result;
  }

  result.llvm_ir = std::move(patched_llvm_ir);
  result.ir_patch_succeeded = true;
  result.patched_instance_count = rewrites.size();
  result.success = true;
  return result;
}

TargetDitherBypassResult PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(
    const std::string& original_llvm_ir) {
  return PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(
      original_llvm_ir, AnalyzeFadePrimitiveV1(original_llvm_ir));
}

}
