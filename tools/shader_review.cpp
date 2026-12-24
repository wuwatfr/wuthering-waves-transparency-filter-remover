// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "dxc_bridge.hpp"
#include "pixel_shader_identity.hpp"
#include "target_dither_bypass.hpp"

#include <cstring>
#include <sstream>

using namespace wuwa_tfr;

extern "C" __declspec(dllexport) bool RuntimeIdentity(
    const void* bytes, unsigned size, std::uint64_t* hash) {
  reshade::api::shader_desc shader{bytes, size};
  reshade::api::pipeline_subobject object{
      reshade::api::pipeline_subobject_type::pixel_shader, 1, &shader};
  const reshade::api::shader_desc* found = nullptr;
  return FindDxilPixelShader(1, &object, found, *hash);
}

extern "C" __declspec(dllexport) bool ExpandBlock(
    const unsigned char* src, unsigned size, unsigned char* dst, unsigned expected) {
  if (!size || !expected || expected > (16u << 20)) return false;
  unsigned i = 0, j = 0;
  auto extend = [&](unsigned& length) {
    if (length != 15) return true;
    unsigned extra;
    do {
      if (i == size) return false;
      extra = src[i++];
      length += extra;
      if (length > expected) return false;
    } while (extra == 255);
    return true;
  };
  while (i < size) {
    const unsigned token = src[i++];
    unsigned literals = token >> 4;
    if (!extend(literals) || literals > size - i || literals > expected - j)
      return false;
    std::memcpy(dst + j, src + i, literals);
    j += literals;
    i += literals;
    if (i == size) return j == expected;
    if (size - i < 2) return false;
    const unsigned distance = src[i] | (src[i + 1] << 8);
    i += 2;
    unsigned match = token & 15;
    if (!distance || distance > j || !extend(match) || match + 4 > expected - j)
      return false;
    for (unsigned k = 0; k < match + 4; ++k, ++j) dst[j] = dst[j - distance];
  }
  return false;
}

static std::string Review(DxcBridge& dxc, const char* bytes, unsigned size, int kind) {
  std::ostringstream out;
  if (kind != 0 && kind != 2) return "unsupported\tDXIL only";
  const auto ir = kind == 2 ? DxilInspectionOutput{true, std::string(bytes, size), {}}
                            : dxc.InspectShader(bytes, size);
  if (!ir.success) return "invalid\t" + ir.error;
  const auto patch = PatchAllVerifiedFadePrimitiveInstancesPreFadeOperand(ir.original_ir);
  if (!patch.success) return "rejected\t" + patch.error;
  std::vector<std::uint8_t> assembled;
  std::string error;
  DxilAssemblyValidationOutput status;
  if (!dxc.AssembleAndValidate(patch.llvm_ir, assembled, error, status) ||
      !status.validation_succeeded || assembled.empty()) return "invalid\t" + error;
  out << "patched\t" << patch.patched_instance_count;
  for (const auto& evidence : patch.instance_evidence) {
    PreFadeFMinAnalysis resolved = evidence.analysis;
    ResolvePreFadeCbvRegisters(ir.original_ir, evidence.instance, resolved);
    for (const auto* op : {&resolved.operand_one, &resolved.operand_two}) {
      out << ':';
      if (op->register_resolved) out << op->cbuffer_space << 'b' << op->cbuffer_register;
      out << '@';
      if (op->legacy_form && op->row_resolved && op->component_resolved)
        out << std::uint64_t(op->row) * 16 + op->component * 4;
      else if (op->byte_offset_resolved) out << op->byte_offset;
      else out << '?';
    }
  }
  return out.str();
}

struct Session {
  DxcBridge dxc;
  std::string result;
};

extern "C" __declspec(dllexport) Session* OpenReview(const wchar_t* directory) {
  try {
    return new Session{DxcBridge{std::filesystem::path(directory)}, {}};
  } catch (...) {
    return nullptr;
  }
}

extern "C" __declspec(dllexport) void CloseReview(Session* session) {
  delete session;
}

extern "C" __declspec(dllexport) const char* AuditShader(
    Session* session, const char* bytes, unsigned size, int kind) {
  try {
    auto& [dxc, result] = *session;
    if (!dxc.available() || !dxc.assembly_available()) return "invalid\tDXC unavailable";
    result = Review(dxc, bytes, size, kind);
    return result.c_str();
  } catch (...) {
    return "invalid\taudit exception";
  }
}
