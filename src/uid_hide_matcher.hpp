// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <cstddef>
#include <cstdint>

namespace wuwa_tfr {

struct UidDrawCandidateMetrics {
  std::uint32_t rt_width = 0;
  std::uint32_t rt_height = 0;
  float vp_width = 0.0f;
  float vp_height = 0.0f;
  std::uint32_t index_count = 0;
  std::uint32_t instance_count = 0;
  float min_x = 0.0f;
  float max_x = 0.0f;
  float min_y = 0.0f;
  float max_y = 0.0f;
  float min_z = 0.0f;
  float max_z = 0.0f;
};

bool IsUiTextPixelShaderContainer(const void* code, std::size_t size) noexcept;
bool IsBottomRightUidDraw(const UidDrawCandidateMetrics& metrics) noexcept;

}  // namespace wuwa_tfr
