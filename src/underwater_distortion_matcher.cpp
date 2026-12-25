// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "underwater_distortion_matcher.hpp"

#include <cstring>
#include <string_view>

namespace wuwa_tfr {
namespace {

constexpr std::uint32_t kQuadIndexCount = 6;
constexpr std::uint32_t kMeshIndexCount = 5880;
constexpr std::uint32_t kPositionStreamStride = 12;
constexpr std::uint32_t kIndexSize16 = 2;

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

UnderwaterDistortionPassRole ClassifyNiagaraMeshInputSignature(
    const std::uint8_t* chunk, std::size_t chunk_size) noexcept {
  if (chunk_size < 8) return UnderwaterDistortionPassRole::None;
  const std::uint32_t param_count = ReadU32(chunk, 0);
  const std::uint32_t param_offset = ReadU32(chunk, 4);
  if (param_count != 12) return UnderwaterDistortionPassRole::None;
  if (param_offset < 8 || param_offset > chunk_size)
    return UnderwaterDistortionPassRole::None;
  constexpr std::size_t kElementSize = 32;
  if (static_cast<std::size_t>(param_count) * kElementSize >
      chunk_size - param_offset)
    return UnderwaterDistortionPassRole::None;

  std::uint32_t seen = 0;
  std::uint8_t tc10_read = 0;
  std::uint8_t tc11_read = 0;
  std::uint8_t tc0_read = 0;
  std::uint8_t color0_read = 0;
  std::uint8_t color1_read = 0;
  std::uint8_t color2_read = 0;
  std::uint8_t color3_read = 0;
  std::uint8_t nlt_used = 0;
  std::uint8_t net_used = 0;
  std::uint8_t tc7_read = 0;
  std::uint8_t sv_pos_read = 0;

  const auto mark = [&](std::uint32_t bit) noexcept -> bool {
    if ((seen & bit) != 0) return false;
    seen |= bit;
    return true;
  };

  for (std::uint32_t i = 0; i < param_count; ++i) {
    const std::size_t elem =
        param_offset + static_cast<std::size_t>(i) * kElementSize;
    const std::uint32_t name_offset = ReadU32(chunk, elem + 4);
    const std::uint32_t semantic_index = ReadU32(chunk, elem + 8);
    const std::uint8_t mask = static_cast<std::uint8_t>(chunk[elem + 24] & 0x0Fu);
    const std::uint8_t read_mask =
        static_cast<std::uint8_t>(chunk[elem + 25] & 0x0Fu);

    std::string_view name;
    if (!ReadCStringBounded(chunk, chunk_size, name_offset, name))
      return UnderwaterDistortionPassRole::None;

    if (EqualsAsciiIgnoreCase(name, "TEXCOORD10_centroid") &&
        semantic_index == 0) {
      if (!mark(1u << 0)) return UnderwaterDistortionPassRole::None;
      tc10_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD11_centroid") &&
               semantic_index == 0) {
      if (!mark(1u << 1)) return UnderwaterDistortionPassRole::None;
      tc11_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD") && semantic_index == 0) {
      if (!mark(1u << 2)) return UnderwaterDistortionPassRole::None;
      tc0_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "COLOR") && semantic_index == 0) {
      if (!mark(1u << 3)) return UnderwaterDistortionPassRole::None;
      color0_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "COLOR") && semantic_index == 1) {
      if (!mark(1u << 4)) return UnderwaterDistortionPassRole::None;
      color1_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "COLOR") && semantic_index == 2) {
      if (!mark(1u << 5)) return UnderwaterDistortionPassRole::None;
      color2_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "COLOR") && semantic_index == 3) {
      if (!mark(1u << 6)) return UnderwaterDistortionPassRole::None;
      color3_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "NIAGARA_LOCAL_TIME") &&
               semantic_index == 0) {
      if (!mark(1u << 7)) return UnderwaterDistortionPassRole::None;
      nlt_used = static_cast<std::uint8_t>(read_mask & mask);
    } else if (EqualsAsciiIgnoreCase(name, "NIAGARA_EFFECT_TYPE") &&
               semantic_index == 0) {
      if (!mark(1u << 8)) return UnderwaterDistortionPassRole::None;
      net_used = static_cast<std::uint8_t>(read_mask & mask);
    } else if (EqualsAsciiIgnoreCase(name, "SV_IsFrontFace") &&
               semantic_index == 0) {
      if (!mark(1u << 9)) return UnderwaterDistortionPassRole::None;
    } else if (EqualsAsciiIgnoreCase(name, "SV_Position") &&
               semantic_index == 0) {
      if (!mark(1u << 10)) return UnderwaterDistortionPassRole::None;
      sv_pos_read = read_mask;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD") && semantic_index == 6) {
      if (!mark(1u << 11)) return UnderwaterDistortionPassRole::None;
    } else if (EqualsAsciiIgnoreCase(name, "TEXCOORD") && semantic_index == 7) {
      if (!mark(1u << 12)) return UnderwaterDistortionPassRole::None;
      tc7_read = read_mask;
    } else {
      return UnderwaterDistortionPassRole::None;
    }
  }

  constexpr std::uint32_t kCommonBits = (1u << 11) - 1u;
  if ((seen & kCommonBits) != kCommonBits)
    return UnderwaterDistortionPassRole::None;

  const bool has_tc6 = (seen & (1u << 11)) != 0;
  const bool has_tc7 = (seen & (1u << 12)) != 0;

  if (has_tc6 && !has_tc7) {
    if ((tc10_read & 0x07u) == 0x07u && (tc11_read & 0x0Fu) == 0x0Fu &&
        (tc0_read & 0x0Fu) == 0x0Fu && (color2_read & 0x07u) == 0x07u &&
        (color3_read & 0x08u) == 0x08u && nlt_used != 0 &&
        (sv_pos_read & 0x0Bu) == 0x0Bu) {
      return UnderwaterDistortionPassRole::Distortion;
    }
    return UnderwaterDistortionPassRole::None;
  }

  if (has_tc7 && !has_tc6) {
    if ((tc11_read & 0x07u) == 0x07u && (tc0_read & 0x0Fu) == 0x0Fu &&
        (color0_read & 0x08u) == 0x08u && (color1_read & 0x0Fu) == 0x0Fu &&
        (color2_read & 0x07u) == 0x07u && nlt_used != 0 && net_used != 0 &&
        (tc7_read & 0x08u) == 0x08u && (sv_pos_read & 0x0Fu) == 0x0Fu) {
      return UnderwaterDistortionPassRole::Translucent;
    }
    return UnderwaterDistortionPassRole::None;
  }

  return UnderwaterDistortionPassRole::None;
}

}  // namespace

UnderwaterDistortionPassRole ClassifyUnderwaterDistortionPixelShaderContainer(
    const void* code, std::size_t size) noexcept {
  if (!code || size < 32) return UnderwaterDistortionPassRole::None;
  const auto* bytes = static_cast<const std::uint8_t*>(code);
  if (std::memcmp(bytes, "DXBC", 4) != 0)
    return UnderwaterDistortionPassRole::None;

  const std::uint32_t total_size = ReadU32(bytes, 24);
  const std::uint32_t chunk_count = ReadU32(bytes, 28);
  if (total_size != size || total_size < 32 ||
      chunk_count > (total_size - 32) / 4)
    return UnderwaterDistortionPassRole::None;

  bool has_dxil = false;
  const std::uint8_t* isg1_data = nullptr;
  std::size_t isg1_size = 0;
  const std::uint8_t* osg1_data = nullptr;
  std::size_t osg1_size = 0;

  for (std::uint32_t i = 0; i < chunk_count; ++i) {
    const std::uint32_t offset =
        ReadU32(bytes, 32 + 4 * static_cast<std::size_t>(i));
    if (offset > total_size || total_size - offset < 8)
      return UnderwaterDistortionPassRole::None;
    const std::uint32_t chunk_size = ReadU32(bytes, offset + 4);
    if (chunk_size > total_size - offset - 8)
      return UnderwaterDistortionPassRole::None;
    const std::uint8_t* payload = bytes + offset + 8;

    if (std::memcmp(bytes + offset, "DXIL", 4) == 0) {
      has_dxil = true;
    } else if (std::memcmp(bytes + offset, "ISG1", 4) == 0) {
      if (isg1_data) return UnderwaterDistortionPassRole::None;
      isg1_data = payload;
      isg1_size = chunk_size;
    } else if (std::memcmp(bytes + offset, "OSG1", 4) == 0) {
      if (osg1_data) return UnderwaterDistortionPassRole::None;
      osg1_data = payload;
      osg1_size = chunk_size;
    }
  }

  if (!has_dxil || !isg1_data || !osg1_data)
    return UnderwaterDistortionPassRole::None;
  if (!CheckSingleTargetOutputSignature(osg1_data, osg1_size))
    return UnderwaterDistortionPassRole::None;
  return ClassifyNiagaraMeshInputSignature(isg1_data, isg1_size);
}

UnderwaterDistortionMeshKind ClassifyUnderwaterDistortionDraw(
    const UnderwaterDistortionDrawMetrics& m) noexcept {
  if (m.role == UnderwaterDistortionPassRole::None)
    return UnderwaterDistortionMeshKind::None;
  if (m.rt0_view == 0)
    return UnderwaterDistortionMeshKind::None;
  if (m.role == UnderwaterDistortionPassRole::Distortion && m.rt_count != 1)
    return UnderwaterDistortionMeshKind::None;
  if (m.role == UnderwaterDistortionPassRole::Translucent &&
      (m.rt_count < 1 || m.rt_count > 2))
    return UnderwaterDistortionMeshKind::None;
  if (m.vb0_stride != kPositionStreamStride || m.ib_index_size != kIndexSize16)
    return UnderwaterDistortionMeshKind::None;
  if (m.instance_count != 1 || m.first_index != 0 || m.vertex_offset != 0 ||
      m.first_instance != 0)
    return UnderwaterDistortionMeshKind::None;

  if (m.index_count == kQuadIndexCount)
    return UnderwaterDistortionMeshKind::Quad;
  if (m.index_count == kMeshIndexCount)
    return UnderwaterDistortionMeshKind::Mesh;
  return UnderwaterDistortionMeshKind::None;
}

}  // namespace wuwa_tfr
