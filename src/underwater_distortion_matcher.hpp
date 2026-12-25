// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <cstddef>
#include <cstdint>

namespace wuwa_tfr {

enum class UnderwaterDistortionPassRole : std::uint8_t {
  None = 0,
  Distortion = 1,
  Translucent = 2,
};

enum class UnderwaterDistortionMeshKind : std::uint8_t {
  None = 0,
  Quad = 1,
  Mesh = 2,
};

struct UnderwaterDistortionDrawMetrics {
  UnderwaterDistortionPassRole role = UnderwaterDistortionPassRole::None;
  std::uint32_t rt_count = 0;
  std::uint64_t rt0_view = 0;
  std::uint32_t vb0_stride = 0;
  std::uint32_t ib_index_size = 0;
  std::uint32_t index_count = 0;
  std::uint32_t instance_count = 0;
  std::uint32_t first_index = 0;
  std::int32_t vertex_offset = 0;
  std::uint32_t first_instance = 0;
};

UnderwaterDistortionPassRole ClassifyUnderwaterDistortionPixelShaderContainer(
    const void* code, std::size_t size) noexcept;

UnderwaterDistortionMeshKind ClassifyUnderwaterDistortionDraw(
    const UnderwaterDistortionDrawMetrics& metrics) noexcept;

}  // namespace wuwa_tfr
