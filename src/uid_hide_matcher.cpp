// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "uid_hide_matcher.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace wuwa_tfr {
namespace {

std::uint32_t ReadU32(const std::uint8_t* base, std::size_t offset) noexcept {
  std::uint32_t value = 0;
  std::memcpy(&value, base + offset, sizeof(value));
  return value;
}

bool EqualsAsciiIgnoreCase(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    unsigned char ca = static_cast<unsigned char>(a[i]);
    unsigned char cb = static_cast<unsigned char>(b[i]);
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32);
    if (ca != cb) return false;
  }
  return true;
}

bool ReadCStringBounded(const std::uint8_t* chunk, std::size_t chunk_size,
    std::uint32_t offset, std::string_view& out) noexcept {
  if (offset >= chunk_size) return false;
  const std::size_t max_len = chunk_size - offset;
  const auto* start = reinterpret_cast<const char*>(chunk + offset);
  const void* nul = std::memchr(start, '\0', max_len);
  if (!nul) return false;
  const auto len =
      static_cast<std::size_t>(static_cast<const char*>(nul) - start);
  out = std::string_view(start, len);
  return true;
}

bool CheckUiTextInputSignature(
    const std::uint8_t* chunk, std::size_t chunk_size) noexcept {
  if (chunk_size < 8) return false;
  const std::uint32_t param_count = ReadU32(chunk, 0);
  const std::uint32_t param_offset = ReadU32(chunk, 4);
  if (param_count != 6) return false;
  if (param_offset < 8 || param_offset > chunk_size) return false;
  constexpr std::size_t kElementSize = 32;
  if (static_cast<std::size_t>(param_count) * kElementSize >
      chunk_size - param_offset)
    return false;

  bool has_tc10 = false;
  bool has_tc11 = false;
  bool has_color0 = false;
  bool has_tc0_xyzw = false;
  bool has_sv_pos = false;
  bool has_sv_front_face = false;

  for (std::uint32_t i = 0; i < param_count; ++i) {
    const std::size_t elem = param_offset + static_cast<std::size_t>(i) * kElementSize;
    const std::uint32_t name_offset = ReadU32(chunk, elem + 4);
    const std::uint32_t semantic_index = ReadU32(chunk, elem + 8);
    const std::uint8_t read_mask = chunk[elem + 25];

    std::string_view name;
    if (!ReadCStringBounded(chunk, chunk_size, name_offset, name))
      return false;

    if (EqualsAsciiIgnoreCase(name, "TEXCOORD10_centroid") &&
        semantic_index == 0) {
      has_tc10 = true;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD11_centroid") &&
        semantic_index == 0) {
      has_tc11 = true;
    } else if (EqualsAsciiIgnoreCase(name, "COLOR") && semantic_index == 0 &&
        (read_mask & 0x0Fu) == 0x0Fu) {
      has_color0 = true;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD") && semantic_index == 0 &&
        (read_mask & 0x0Fu) == 0x0Fu) {
      has_tc0_xyzw = true;
    } else if (EqualsAsciiIgnoreCase(name, "SV_Position") &&
        semantic_index == 0 && (read_mask & 0x07u) == 0x07u) {
      has_sv_pos = true;
    } else if (EqualsAsciiIgnoreCase(name, "SV_IsFrontFace") &&
        semantic_index == 0) {
      has_sv_front_face = true;
    } else {
      return false;
    }
  }

  return has_tc10 && has_tc11 && has_color0 && has_tc0_xyzw && has_sv_pos &&
         has_sv_front_face;
}

bool CheckSingleTargetOutputSignature(
    const std::uint8_t* chunk, std::size_t chunk_size) noexcept {
  if (chunk_size < 8) return false;
  const std::uint32_t param_count = ReadU32(chunk, 0);
  const std::uint32_t param_offset = ReadU32(chunk, 4);
  if (param_count != 1) return false;
  if (param_offset < 8 || param_offset > chunk_size) return false;
  constexpr std::size_t kElementSize = 32;
  if (kElementSize > chunk_size - param_offset) return false;

  const std::uint32_t name_offset = ReadU32(chunk, param_offset + 4);
  const std::uint32_t semantic_index = ReadU32(chunk, param_offset + 8);
  std::string_view name;
  if (!ReadCStringBounded(chunk, chunk_size, name_offset, name)) return false;
  return EqualsAsciiIgnoreCase(name, "SV_Target") && semantic_index == 0;
}

}  // namespace

bool IsUiTextPixelShaderContainer(const void* code, std::size_t size) noexcept {
  if (!code || size < 32) return false;
  const auto* bytes = static_cast<const std::uint8_t*>(code);
  if (std::memcmp(bytes, "DXBC", 4) != 0) return false;

  const std::uint32_t total_size = ReadU32(bytes, 24);
  const std::uint32_t chunk_count = ReadU32(bytes, 28);
  if (total_size != size || total_size < 32 ||
      chunk_count > (total_size - 32) / 4)
    return false;

  bool has_dxil = false;
  const std::uint8_t* isg1_data = nullptr;
  std::size_t isg1_size = 0;
  const std::uint8_t* osg1_data = nullptr;
  std::size_t osg1_size = 0;

  for (std::uint32_t i = 0; i < chunk_count; ++i) {
    const std::uint32_t offset = ReadU32(bytes, 32 + 4 * static_cast<std::size_t>(i));
    if (offset > total_size || total_size - offset < 8) return false;
    const std::uint32_t chunk_size = ReadU32(bytes, offset + 4);
    if (chunk_size > total_size - offset - 8) return false;
    const std::uint8_t* payload = bytes + offset + 8;

    if (std::memcmp(bytes + offset, "DXIL", 4) == 0) {
      has_dxil = true;
    } else if (std::memcmp(bytes + offset, "ISG1", 4) == 0) {
      if (isg1_data) return false;
      isg1_data = payload;
      isg1_size = chunk_size;
    } else if (std::memcmp(bytes + offset, "OSG1", 4) == 0) {
      if (osg1_data) return false;
      osg1_data = payload;
      osg1_size = chunk_size;
    }
  }

  if (!has_dxil || !isg1_data || !osg1_data) return false;
  return CheckUiTextInputSignature(isg1_data, isg1_size) &&
         CheckSingleTargetOutputSignature(osg1_data, osg1_size);
}

bool IsBottomRightUidDraw(const UidDrawCandidateMetrics& m) noexcept {
  if (m.rt_width < 640 || m.rt_height < 360) return false;
  if (!std::isfinite(m.vp_width) || !std::isfinite(m.vp_height) ||
      m.vp_width < 640.0f || m.vp_height < 240.0f)
    return false;
  if (m.instance_count != 1) return false;
  if (m.index_count < 36 || m.index_count > 600 || (m.index_count % 6) != 0)
    return false;

  if (!std::isfinite(m.min_x) || !std::isfinite(m.max_x) ||
      !std::isfinite(m.min_y) || !std::isfinite(m.max_y) ||
      !std::isfinite(m.min_z) || !std::isfinite(m.max_z))
    return false;
  if (m.min_x >= m.max_x || m.min_y >= m.max_y) return false;
  if (std::fabs(m.min_z) > 1.0f || std::fabs(m.max_z) > 1.0f) return false;

  constexpr float kRefAspect = 16.0f / 9.0f;
  const float scale = std::min(
      static_cast<float>(m.rt_width) / 16.0f,
      static_cast<float>(m.rt_height) / 9.0f);
  const float ref_half_w = scale * 8.0f;
  const float ref_half_h = scale * 4.5f;
  const float vp_aspect = m.vp_width / m.vp_height;

  float half_w = 0.0f;
  float half_h = 0.0f;
  if (vp_aspect >= kRefAspect) {
    half_h = ref_half_h;
    half_w = ref_half_h * vp_aspect;
  } else {
    half_w = ref_half_w;
    half_h = ref_half_w / vp_aspect;
  }

  const float min_nx = m.min_x / half_w;
  const float max_nx = m.max_x / half_w;
  const float min_ny = m.min_y / half_h;
  const float max_ny = m.max_y / half_h;

  const float width_nx = max_nx - min_nx;
  const float height_ny = max_ny - min_ny;

  if (min_ny >= -1.02f && min_ny <= -0.94f && max_ny <= -0.88f &&
      height_ny >= 0.012f && height_ny <= 0.10f && min_nx >= 0.35f &&
      max_nx >= 0.70f && max_nx <= 1.02f && width_nx >= 0.04f &&
      width_nx <= 0.55f) {
    return true;
  }

  if (m.index_count < 120 || m.index_count > 360) return false;

  const bool strict_right_single_line =
      height_ny >= 0.020f && height_ny <= 0.065f && min_nx >= 0.45f &&
      max_nx >= 0.85f && max_nx <= 1.02f && width_nx >= 0.08f &&
      width_nx <= 0.48f;

  if (vp_aspect < 2.25f && strict_right_single_line) {
    const float cinema_min_ny = -(vp_aspect / 2.25f) - 0.02f;
    const float cinema_max_ny = -(vp_aspect / 2.45f) + 0.02f;
    if (min_ny >= cinema_min_ny && min_ny <= cinema_max_ny) return true;

    if (vp_aspect < kRefAspect - 0.02f) {
      const float ny_16_9 = -(vp_aspect / kRefAspect);
      if (min_ny >= ny_16_9 - 0.03f && min_ny <= ny_16_9 + 0.03f) return true;
    }
  }

  if (vp_aspect < 2.25f && m.min_x > half_w) {
    constexpr float kCinemaAspect = 2560.0f / 1080.0f;
    const float cinema_half_h = ref_half_h;
    const float cinema_half_w = ref_half_h * kCinemaAspect;
    const float min_nx_c = m.min_x / cinema_half_w;
    const float max_nx_c = m.max_x / cinema_half_w;
    const float min_ny_c = m.min_y / cinema_half_h;
    const float max_ny_c = m.max_y / cinema_half_h;
    const float width_nx_c = max_nx_c - min_nx_c;
    const float height_ny_c = max_ny_c - min_ny_c;
    if (min_ny_c >= -1.02f && min_ny_c <= -0.94f && max_ny_c <= -0.88f &&
        height_ny_c >= 0.020f && height_ny_c <= 0.065f && min_nx_c >= 0.45f &&
        max_nx_c >= 0.85f && max_nx_c <= 1.05f && width_nx_c >= 0.08f &&
        width_nx_c <= 0.48f) {
      return true;
    }
  }

  return false;
}

}  // namespace wuwa_tfr
