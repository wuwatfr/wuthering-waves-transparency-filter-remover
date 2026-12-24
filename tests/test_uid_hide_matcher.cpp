// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "test_check.hpp"
#include "uid_hide_matcher.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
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
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& chunks) {
  std::vector<std::uint8_t> container(32 + chunks.size() * 4, 0);
  std::memcpy(container.data(), "DXBC", 4);
  const auto chunk_count = static_cast<std::uint32_t>(chunks.size());
  std::memcpy(container.data() + 28, &chunk_count, 4);

  for (std::size_t i = 0; i < chunks.size(); ++i) {
    const auto offset = static_cast<std::uint32_t>(container.size());
    std::memcpy(container.data() + 32 + i * 4, &offset, 4);
    container.insert(container.end(), chunks[i].first.begin(),
        chunks[i].first.begin() + 4);
    AppendU32(container, static_cast<std::uint32_t>(chunks[i].second.size()));
    container.insert(container.end(), chunks[i].second.begin(),
        chunks[i].second.end());
  }

  const auto total_size = static_cast<std::uint32_t>(container.size());
  std::memcpy(container.data() + 24, &total_size, 4);
  return container;
}

std::vector<SigElemSpec> ValidUiTextInputs() {
  return {
      {"TEXCOORD10_centroid", 0, 0x0F, 0x00},
      {"TEXCOORD11_centroid", 0, 0x0F, 0x00},
      {"COLOR", 0, 0x0F, 0x0F},
      {"TEXCOORD", 0, 0x0F, 0x0F},
      {"SV_Position", 0, 0x0F, 0x07},
      {"SV_IsFrontFace", 0, 0x01, 0x00},
  };
}

std::vector<SigElemSpec> SingleTargetOutput() {
  return {
      {"SV_Target", 0, 0x0F, 0x00},
  };
}

void MatchesValidUiTextContainer() {
  const auto container = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(wuwa_tfr::IsUiTextPixelShaderContainer(
      container.data(), container.size()));
}

void RejectsUiSpriteAndExtraInputs() {
  auto sprite_inputs = ValidUiTextInputs();
  sprite_inputs[3].read_mask = 0x03;
  const auto sprite = BuildDxbc({
      {"ISG1", BuildSigChunk(sprite_inputs)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(sprite.data(), sprite.size()));

  auto extra_inputs = ValidUiTextInputs();
  extra_inputs.push_back({"TEXCOORD", 9, 0x07, 0x07});
  const auto extra = BuildDxbc({
      {"ISG1", BuildSigChunk(extra_inputs)},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(extra.data(), extra.size()));

  auto two_outputs = SingleTargetOutput();
  two_outputs.push_back({"SV_Target", 1, 0x0F, 0x00});
  const auto mrt = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"OSG1", BuildSigChunk(two_outputs)},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(mrt.data(), mrt.size()));
}

void RejectsMalformedContainers() {
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(nullptr, 0));
  const std::uint8_t tiny[16]{};
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(tiny, sizeof(tiny)));

  const auto no_dxil = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(no_dxil.data(), no_dxil.size()));

  auto truncated = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(
      truncated.data(), truncated.size() - 1));

  auto dup_isg1 = BuildDxbc({
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"ISG1", BuildSigChunk(ValidUiTextInputs())},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(
      dup_isg1.data(), dup_isg1.size()));

  auto unterminated = BuildSigChunk(ValidUiTextInputs());
  unterminated.back() = 'X';
  const auto bad_str = BuildDxbc({
      {"ISG1", unterminated},
      {"OSG1", BuildSigChunk(SingleTargetOutput())},
      {"DXIL", {0, 1, 2, 3}},
  });
  CHECK(!wuwa_tfr::IsUiTextPixelShaderContainer(bad_str.data(), bad_str.size()));
}

void MatchesBottomRightUidAcrossLanguagesAndResolutions() {
  wuwa_tfr::UidDrawCandidateMetrics m1600_cn{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -800.0f, -770.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_cn));

  wuwa_tfr::UidDrawCandidateMetrics m1600_en{
      2560, 1600, 2560.0f, 1600.0f, 192, 1,
      918.0f, 1208.9f, -800.0f, -770.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_en));

  wuwa_tfr::UidDrawCandidateMetrics m1600_cutscene{
      2560, 1600, 2560.0f, 1080.0f, 156, 1,
      1399.5f, 1635.5f, -720.0f, -690.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_cutscene));

  wuwa_tfr::UidDrawCandidateMetrics m1080{
      1920, 1080, 1920.0f, 1080.0f, 156, 1,
      720.0f, 912.0f, -540.0f, -518.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1080));

  wuwa_tfr::UidDrawCandidateMetrics m1080_cutscene{
      1920, 1080, 1920.0f, 810.0f, 156, 1,
      1049.6f, 1226.6f, -540.0f, -517.5f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1080_cutscene));

  wuwa_tfr::UidDrawCandidateMetrics m4k{
      3840, 2160, 3840.0f, 2160.0f, 192, 1,
      1380.0f, 1824.0f, -1080.0f, -1036.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m4k));

  wuwa_tfr::UidDrawCandidateMetrics m21x9{
      3440, 1440, 3440.0f, 1440.0f, 192, 1,
      1320.0f, 1656.0f, -720.0f, -692.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m21x9));

  wuwa_tfr::UidDrawCandidateMetrics m21x9_pillarbox_cutscene{
      3440, 1440, 2560.0f, 1440.0f, 156, 1,
      972.9f, 1208.9f, -720.0f, -690.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m21x9_pillarbox_cutscene));

  wuwa_tfr::UidDrawCandidateMetrics m1600_fake_cinema_bar{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -540.0f, -510.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_fake_cinema_bar));

  wuwa_tfr::UidDrawCandidateMetrics m1080_fake_cinema_bar{
      1920, 1080, 1920.0f, 1080.0f, 192, 1,
      688.0f, 906.0f, -405.0f, -382.5f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1080_fake_cinema_bar));

  wuwa_tfr::UidDrawCandidateMetrics m1600_fake_16_9_bar{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -720.0f, -690.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_fake_16_9_bar));

  wuwa_tfr::UidDrawCandidateMetrics m1600_fullscreen_vp_cinema_canvas{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      1399.5f, 1635.5f, -720.0f, -690.0f, 0.0f, 0.0f};
  CHECK(wuwa_tfr::IsBottomRightUidDraw(m1600_fullscreen_vp_cinema_canvas));
}

void RejectsOtherHudTextsAndInvalidMetrics() {
  wuwa_tfr::UidDrawCandidateMetrics cutscene_subtitle{
      2560, 1600, 2560.0f, 1080.0f, 72, 1,
      -77.0f, 79.0f, -408.0f, -353.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(cutscene_subtitle));

  wuwa_tfr::UidDrawCandidateMetrics short_skip_button_on_cinema_bar{
      2560, 1600, 2560.0f, 1600.0f, 48, 1,
      1100.0f, 1208.9f, -540.0f, -510.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(short_skip_button_on_cinema_bar));

  wuwa_tfr::UidDrawCandidateMetrics mid_right_text_between_bands{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -630.0f, -600.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(mid_right_text_between_bands));

  wuwa_tfr::UidDrawCandidateMetrics tall_panel_on_cinema_bar{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -540.0f, -440.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(tall_panel_on_cinema_bar));

  wuwa_tfr::UidDrawCandidateMetrics missing_viewport{
      2560, 1600, 0.0f, 0.0f, 156, 1,
      972.9f, 1208.9f, -800.0f, -770.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(missing_viewport));

  wuwa_tfr::UidDrawCandidateMetrics bottom_left{
      2560, 1600, 2560.0f, 1600.0f, 456, 1,
      -1226.0f, -581.0f, -796.0f, -768.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(bottom_left));

  wuwa_tfr::UidDrawCandidateMetrics top_right_ping{
      2560, 1600, 2560.0f, 1600.0f, 120, 1,
      1136.5f, 1208.5f, 663.5f, 686.5f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(top_right_ping));

  wuwa_tfr::UidDrawCandidateMetrics center_hp{
      2560, 1600, 2560.0f, 1600.0f, 66, 1,
      -78.0f, 78.0f, -10.0f, 10.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(center_hp));

  wuwa_tfr::UidDrawCandidateMetrics quest_block{
      2560, 1600, 2560.0f, 1600.0f, 528, 1,
      94.0f, 475.0f, -174.0f, 1.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(quest_block));

  wuwa_tfr::UidDrawCandidateMetrics single_quad{
      2560, 1600, 2560.0f, 1600.0f, 6, 1,
      972.9f, 1208.9f, -800.0f, -770.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(single_quad));

  wuwa_tfr::UidDrawCandidateMetrics non_flat{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -800.0f, -770.0f, 5.0f, 5.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(non_flat));

  wuwa_tfr::UidDrawCandidateMetrics tall_box{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      972.9f, 1208.9f, -800.0f, -650.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(tall_box));

  wuwa_tfr::UidDrawCandidateMetrics nan_bounds{
      2560, 1600, 2560.0f, 1600.0f, 156, 1,
      std::numeric_limits<float>::quiet_NaN(), 1208.9f,
      -800.0f, -770.0f, 0.0f, 0.0f};
  CHECK(!wuwa_tfr::IsBottomRightUidDraw(nan_bounds));
}

}  // namespace

int main() {
  MatchesValidUiTextContainer();
  RejectsUiSpriteAndExtraInputs();
  RejectsMalformedContainers();
  MatchesBottomRightUidAcrossLanguagesAndResolutions();
  RejectsOtherHudTextsAndInvalidMetrics();
  return 0;
}
