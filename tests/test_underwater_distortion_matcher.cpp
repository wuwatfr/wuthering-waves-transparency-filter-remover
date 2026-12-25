// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "test_check.hpp"
#include "underwater_distortion_matcher.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

struct SigElemSpec {
  std::string name;
  std::uint32_t index = 0;
  std::uint8_t mask = 0x0F;
  std::uint8_t read_mask = 0x0F;
};

void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  const std::size_t pos = out.size();
  out.resize(pos + 4);
  std::memcpy(out.data() + pos, &v, 4);
}

std::vector<std::uint8_t> BuildSigChunk(const std::vector<SigElemSpec>& elems) {
  std::vector<std::uint8_t> chunk;
  AppendU32(chunk, static_cast<std::uint32_t>(elems.size()));
  AppendU32(chunk, 8);
  const std::size_t elem_table_start = 8;
  const std::size_t strings_start = elem_table_start + elems.size() * 32;
  chunk.resize(strings_start, 0);

  for (std::size_t i = 0; i < elems.size(); ++i) {
    const std::uint32_t name_off = static_cast<std::uint32_t>(chunk.size());
    chunk.insert(chunk.end(), elems[i].name.begin(), elems[i].name.end());
    chunk.push_back('\0');
    const std::size_t elem = elem_table_start + i * 32;
    std::uint32_t stream = 0;
    std::uint32_t reg = static_cast<std::uint32_t>(i);
    std::memcpy(chunk.data() + elem + 0, &stream, 4);
    std::memcpy(chunk.data() + elem + 4, &name_off, 4);
    std::memcpy(chunk.data() + elem + 8, &elems[i].index, 4);
    std::memcpy(chunk.data() + elem + 20, &reg, 4);
    chunk[elem + 24] = elems[i].mask;
    chunk[elem + 25] = elems[i].read_mask;
  }
  return chunk;
}

std::vector<std::uint8_t> BuildDxbc(
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>&
        chunks) {
  std::vector<std::uint8_t> container(32 + chunks.size() * 4, 0);
  std::memcpy(container.data(), "DXBC", 4);
  const auto chunk_count = static_cast<std::uint32_t>(chunks.size());
  std::memcpy(container.data() + 28, &chunk_count, 4);

  for (std::size_t i = 0; i < chunks.size(); ++i) {
    const auto offset = static_cast<std::uint32_t>(container.size());
    std::memcpy(container.data() + 32 + i * 4, &offset, 4);
    container.insert(
        container.end(), chunks[i].first.begin(), chunks[i].first.begin() + 4);
    AppendU32(container, static_cast<std::uint32_t>(chunks[i].second.size()));
    container.insert(
        container.end(), chunks[i].second.begin(), chunks[i].second.end());
  }

  const auto total_size = static_cast<std::uint32_t>(container.size());
  std::memcpy(container.data() + 24, &total_size, 4);
  return container;
}

std::vector<SigElemSpec> ValidDistortionInputs() {
  return {
      {"TEXCOORD10_centroid", 0, 0x0F, 0x07},
      {"TEXCOORD11_centroid", 0, 0x0F, 0x0F},
      {"TEXCOORD", 0, 0x0F, 0x0F},
      {"COLOR", 0, 0x0F, 0x00},
      {"COLOR", 1, 0x0F, 0x00},
      {"COLOR", 2, 0x0F, 0x07},
      {"COLOR", 3, 0x0F, 0x08},
      {"NIAGARA_LOCAL_TIME", 0, 0x01, 0x01},
      {"NIAGARA_EFFECT_TYPE", 0, 0x02, 0x00},
      {"SV_IsFrontFace", 0, 0x04, 0x00},
      {"TEXCOORD", 6, 0x0F, 0x00},
      {"SV_Position", 0, 0x0F, 0x0B},
  };
}

std::vector<SigElemSpec> ValidTranslucentInputs() {
  return {
      {"TEXCOORD10_centroid", 0, 0x0F, 0x00},
      {"TEXCOORD11_centroid", 0, 0x0F, 0x07},
      {"TEXCOORD", 0, 0x0F, 0x0F},
      {"COLOR", 0, 0x0F, 0x08},
      {"COLOR", 1, 0x0F, 0x0F},
      {"COLOR", 2, 0x0F, 0x07},
      {"COLOR", 3, 0x0F, 0x00},
      {"NIAGARA_LOCAL_TIME", 0, 0x01, 0x01},
      {"NIAGARA_EFFECT_TYPE", 0, 0x02, 0x02},
      {"SV_IsFrontFace", 0, 0x04, 0x00},
      {"TEXCOORD", 7, 0x0F, 0x08},
      {"SV_Position", 0, 0x0F, 0x0F},
  };
}

std::vector<SigElemSpec> SingleTargetOutput() {
  return {
      {"SV_Target", 0, 0x0F, 0x00},
  };
}

void ClassifiesValidDistortionAndTranslucentContainers() {
  const auto distortion = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            distortion.data(), distortion.size()) ==
        wuwa_tfr::UnderwaterDistortionPassRole::Distortion);

  auto distortion_full_pos = ValidDistortionInputs();
  distortion_full_pos[11].read_mask = 0x0F;
  const auto distortion_v2 = BuildDxbc({
      {"ISG1", BuildSigChunk(distortion_full_pos)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            distortion_v2.data(), distortion_v2.size()) ==
        wuwa_tfr::UnderwaterDistortionPassRole::Distortion);

  const auto translucent = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidTranslucentInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            translucent.data(), translucent.size()) ==
        wuwa_tfr::UnderwaterDistortionPassRole::Translucent);
}

void RejectsNearMatchAndOtherPassContainers() {
  using Role = wuwa_tfr::UnderwaterDistortionPassRole;

  auto unread_nlt = ValidDistortionInputs();
  unread_nlt[7].read_mask = 0x00;
  const auto c_unread_nlt = BuildDxbc({
      {"ISG1", BuildSigChunk(unread_nlt)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_unread_nlt.data(), c_unread_nlt.size()) == Role::None);

  auto unread_c3 = ValidDistortionInputs();
  unread_c3[6].read_mask = 0x00;
  const auto c_unread_c3 = BuildDxbc({
      {"ISG1", BuildSigChunk(unread_c3)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_unread_c3.data(), c_unread_c3.size()) == Role::None);

  auto unread_net = ValidTranslucentInputs();
  unread_net[8].read_mask = 0x00;
  const auto c_unread_net = BuildDxbc({
      {"ISG1", BuildSigChunk(unread_net)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_unread_net.data(), c_unread_net.size()) == Role::None);

  auto wrong_tc = ValidDistortionInputs();
  wrong_tc[10].index = 5;
  const auto c_wrong_tc = BuildDxbc({
      {"ISG1", BuildSigChunk(wrong_tc)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_wrong_tc.data(), c_wrong_tc.size()) == Role::None);

  auto dup_elem = ValidDistortionInputs();
  dup_elem[3] = dup_elem[4];
  const auto c_dup_elem = BuildDxbc({
      {"ISG1", BuildSigChunk(dup_elem)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_dup_elem.data(), c_dup_elem.size()) == Role::None);

  auto extra_elem = ValidDistortionInputs();
  extra_elem.push_back({"TEXCOORD", 7, 0x0F, 0x08});
  const auto c_extra_elem = BuildDxbc({
      {"ISG1", BuildSigChunk(extra_elem)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_extra_elem.data(), c_extra_elem.size()) == Role::None);

  auto mrt = SingleTargetOutput();
  mrt.push_back({"SV_Target", 1, 0x0F, 0x00});
  const auto c_mrt = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"OSG1", BuildSigChunk(mrt)},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_mrt.data(), c_mrt.size()) == Role::None);
}

void RejectsMalformedContainers() {
  using Role = wuwa_tfr::UnderwaterDistortionPassRole;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            nullptr, 0) == Role::None);
  const std::uint8_t tiny[16]{};
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            tiny, sizeof(tiny)) == Role::None);

  const auto no_dxil = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            no_dxil.data(), no_dxil.size()) == Role::None);

  const auto truncated = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            truncated.data(), truncated.size() - 1) == Role::None);

  const auto dup_isg1 = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"ISG1", BuildSigChunk(ValidDistortionInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            dup_isg1.data(), dup_isg1.size()) == Role::None);

  auto unterminated = BuildSigChunk(ValidDistortionInputs());
  for (std::size_t i = 8 + 12 * 32; i < unterminated.size(); ++i) {
    if (unterminated[i] == '\0') unterminated[i] = 'X';
  }
  const auto c_unterm = BuildDxbc({
      {"ISG1", unterminated},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {1, 2, 3, 4}},
  });
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionPixelShaderContainer(
            c_unterm.data(), c_unterm.size()) == Role::None);
}

void ClassifiesDrawGeometryStrictly() {
  using Role = wuwa_tfr::UnderwaterDistortionPassRole;
  using Kind = wuwa_tfr::UnderwaterDistortionMeshKind;

  wuwa_tfr::UnderwaterDistortionDrawMetrics quad{};
  quad.role = Role::Distortion;
  quad.rt_count = 1;
  quad.rt0_view = 100;
  quad.vb0_stride = 12;
  quad.ib_index_size = 2;
  quad.index_count = 6;
  quad.instance_count = 1;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(quad) == Kind::Quad);

  auto mesh = quad;
  mesh.role = Role::Translucent;
  mesh.rt_count = 2;
  mesh.index_count = 5880;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(mesh) == Kind::Mesh);

  auto mesh_single_rt = mesh;
  mesh_single_rt.rt_count = 1;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(mesh_single_rt) == Kind::Mesh);

  auto mesh_too_many_rts = mesh;
  mesh_too_many_rts.rt_count = 3;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(mesh_too_many_rts) ==
        Kind::None);

  auto bad = quad;
  bad.role = Role::None;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.instance_count = 2;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.vb0_stride = 24;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.ib_index_size = 4;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.first_index = 6;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.vertex_offset = 1;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.first_instance = 1;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.rt_count = 2;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);

  bad = quad;
  bad.index_count = 12;
  CHECK(wuwa_tfr::ClassifyUnderwaterDistortionDraw(bad) == Kind::None);
}

}  // namespace

int main() {
  ClassifiesValidDistortionAndTranslucentContainers();
  RejectsNearMatchAndOtherPassContainers();
  RejectsMalformedContainers();
  ClassifiesDrawGeometryStrictly();
  return 0;
}
