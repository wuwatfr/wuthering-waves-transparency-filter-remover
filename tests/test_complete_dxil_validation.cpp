// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "dxc_bridge.hpp"
#include "fade_primitive_detector.hpp"
#include "target_dither_bypass.hpp"
#include "test_check.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
  CHECK(argc == 3);
  std::ifstream input(argv[1], std::ios::binary);
  const std::string fixture(std::istreambuf_iterator<char>(input), {});
  CHECK(fixture.find("dxcoob 1.9.2602.24") != std::string::npos);
  CHECK(fixture.find(", !dx.controlflow.hints !") != std::string::npos);

  const auto analysis = wuwa_tfr::AnalyzeFadePrimitiveV1(fixture);
  CHECK(analysis.instances.size() == 1);
  const auto patch =
      wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(fixture);
  CHECK(patch.success);
  CHECK(patch.patched_instance_count == 1);
  // Unlike the retired identity-phi patch, the verified primitive itself is
  // untouched: only the pre-Fade FMin's operand 1 changes, so the same
  // instance must still be independently verifiable post-patch.
  CHECK(wuwa_tfr::AnalyzeFadePrimitiveV1(patch.llvm_ir).instances.size() == 1);

  wuwa_tfr::DxcBridge dxc(std::filesystem::path(argv[0]).parent_path());
  CHECK(dxc.available());
  CHECK(dxc.assembly_available());
  std::vector<std::uint8_t> bytecode;
  std::string error;
  wuwa_tfr::DxilAssemblyValidationOutput output;
  CHECK(dxc.AssembleAndValidate(patch.llvm_ir, bytecode, error, output));
  CHECK(output.assembly_succeeded);
  CHECK(output.validation_succeeded);
  CHECK(!bytecode.empty());

  {
    std::string escape_phi = fixture;
    const std::string output_line =
        "call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 0, float 1.000000e+00)";
    const std::size_t at = escape_phi.find(output_line);
    CHECK(at != std::string::npos);
    escape_phi.replace(at, output_line.size(),
        "%escape_phi = phi float [ %26, %10 ], [ 0.000000e+00, %0 ]\n"
        "call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 0, float %escape_phi)");
    const auto rejected =
        wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(escape_phi);
    CHECK(!rejected.success);
    CHECK(rejected.llvm_ir.empty());
  }

  {
    std::string escape_discard = fixture;
    const std::string branch_line = "br label %34";
    const std::size_t at = escape_discard.find(branch_line);
    CHECK(at != std::string::npos);
    escape_discard.insert(at,
        "%escape_cmp = fcmp fast olt float %28, 5.000000e-01\n"
        "call void @dx.op.discard(i32 82, i1 %escape_cmp)\n");
    const auto rejected =
        wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(escape_discard);
    CHECK(!rejected.success);
    CHECK(rejected.llvm_ir.empty());
  }

  std::ifstream paired_input(argv[2], std::ios::binary);
  CHECK(paired_input);
  const std::string paired(std::istreambuf_iterator<char>(paired_input), {});
  const auto dual =
      wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(paired);
  CHECK(dual.success);
  CHECK(dual.patched_instance_count == 2);
  CHECK(dual.instance_evidence.size() == 2);
  using Consumer = wuwa_tfr::FadePrimitiveConsumer;
  CHECK(dual.instance_evidence[0].instance.consumer == Consumer::Discard);
  CHECK(dual.instance_evidence[1].instance.consumer == Consumer::SvTargetRgb);
  CHECK(dual.instance_evidence[1].instance.rgb_power_curve);
  CHECK(dxc.AssembleAndValidate(dual.llvm_ir, bytecode, error, output));
  CHECK(output.validation_succeeded);
  CHECK(!bytecode.empty());

  {
    // Move only the RGB pair from c0.xy to c0.zw. Both pairs remain
    // adjacent and ordered, so rejection must occur at the pairing check.
    std::string mismatch = paired;
    const auto clip = mismatch.find("call void @dx.op.discard");
    const auto mask = mismatch.find("@dx.op.binary.f32(i32 36,", clip);
    CHECK(mask != std::string::npos);
    const auto x = mismatch.rfind(", 0", mask);
    const auto y = mismatch.rfind(", 1", mask);
    CHECK(x < mask && y < mask && x > clip && y > clip);
    mismatch[x + 2] = '2';
    mismatch[y + 2] = '3';
    const auto rejected =
        wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(mismatch);
    CHECK(!rejected.success);
    CHECK(rejected.llvm_ir.empty());
    CHECK(rejected.instance_evidence.size() == 2);
  }

  {
    // Replace one Log with Frc, breaking just one power channel.
    std::string broken = paired;
    const std::string log = "@dx.op.unary.f32(i32 23,";
    const auto at = broken.find(log);
    CHECK(at != std::string::npos);
    broken.replace(at, log.size(), "@dx.op.unary.f32(i32 22,");
    const auto rejected =
        wuwa_tfr::PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(broken);
    CHECK(!rejected.success);
    CHECK(rejected.llvm_ir.empty());
  }
  return 0;
}
