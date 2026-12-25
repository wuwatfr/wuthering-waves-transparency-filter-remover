// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

namespace wuwa_tfr {

constexpr std::uint32_t kUidMaxIndexCount = 600;
constexpr std::uint32_t kUiProbeMaxIndexCount = 4096;

enum class NonFiniteVertexPolicy : std::uint8_t {
  RejectDraw,
  SkipVertex,
};

struct IndexedBufferBoundsRequest {
  std::uint64_t ib_size = 0;
  std::uint64_t ib_offset = 0;
  std::uint32_t ib_index_size = 0;
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  std::int32_t vertex_offset = 0;
  std::uint64_t vb_size = 0;
  std::uint64_t vb_offset = 0;
  std::uint32_t vb_stride = 0;
  NonFiniteVertexPolicy non_finite_policy = NonFiniteVertexPolicy::RejectDraw;
};

struct IndexedVertexBounds {
  float min_x = 0.0f;
  float max_x = 0.0f;
  float min_y = 0.0f;
  float max_y = 0.0f;
  float min_z = 0.0f;
  float max_z = 0.0f;
};

inline bool CheckedAddU64(
    std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
  if (a > std::numeric_limits<std::uint64_t>::max() - b) return false;
  out = a + b;
  return true;
}

inline bool CheckedMulU64(
    std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) return false;
  out = a * b;
  return true;
}

inline bool ComputeIndexReadRange(std::uint64_t ib_size,
    std::uint64_t ib_offset, std::uint32_t first_index,
    std::uint32_t index_count, std::uint32_t index_size,
    std::uint64_t& out_start, std::uint64_t& out_bytes) noexcept {
  if (index_count == 0 || (index_size != 2 && index_size != 4)) return false;
  std::uint64_t rel = 0;
  if (!CheckedMulU64(first_index, index_size, rel)) return false;
  if (!CheckedAddU64(ib_offset, rel, out_start)) return false;
  if (!CheckedMulU64(index_count, index_size, out_bytes)) return false;
  if (out_bytes == 0 || out_bytes > std::numeric_limits<std::size_t>::max())
    return false;
  return out_start <= ib_size && out_bytes <= ib_size - out_start;
}

inline bool DecodeIndexedVertices(const void* ib_data, std::uint64_t ib_bytes,
    std::uint32_t index_count, std::uint32_t index_size,
    std::int32_t vertex_offset, std::uint32_t* out_vertices,
    std::size_t out_capacity, std::uint32_t& out_min_v,
    std::uint32_t& out_max_v) noexcept {
  if (!ib_data || !out_vertices || index_count == 0 ||
      index_count > out_capacity || (index_size != 2 && index_size != 4))
    return false;
  std::uint64_t required_bytes = 0;
  if (!CheckedMulU64(index_count, index_size, required_bytes) ||
      required_bytes > ib_bytes)
    return false;

  std::uint32_t min_v = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t max_v = 0;
  const auto* bytes = static_cast<const std::uint8_t*>(ib_data);
  for (std::uint32_t i = 0; i < index_count; ++i) {
    std::uint32_t raw = 0;
    const std::size_t elem_offset =
        static_cast<std::size_t>(i) * static_cast<std::size_t>(index_size);
    if (index_size == 2) {
      std::uint16_t v16 = 0;
      std::memcpy(&v16, bytes + elem_offset, 2);
      raw = v16;
    } else {
      std::memcpy(&raw, bytes + elem_offset, 4);
    }
    const std::int64_t adjusted =
        static_cast<std::int64_t>(raw) +
        static_cast<std::int64_t>(vertex_offset);
    if (adjusted < 0 || adjusted > 0x7FFFFFFFll) return false;
    const auto v = static_cast<std::uint32_t>(adjusted);
    out_vertices[i] = v;
    if (v < min_v) min_v = v;
    if (v > max_v) max_v = v;
  }
  if (min_v > max_v) return false;
  out_min_v = min_v;
  out_max_v = max_v;
  return true;
}

inline bool ComputeVertexSpanRange(std::uint64_t vb_size,
    std::uint64_t vb_offset, std::uint32_t min_v, std::uint32_t max_v,
    std::uint32_t vb_stride, std::uint64_t& out_start,
    std::uint64_t& out_span) noexcept {
  if (vb_stride < 12 || min_v > max_v) return false;
  std::uint64_t rel = 0;
  if (!CheckedMulU64(min_v, vb_stride, rel)) return false;
  if (!CheckedAddU64(vb_offset, rel, out_start)) return false;
  const std::uint64_t vertex_count =
      static_cast<std::uint64_t>(max_v - min_v) + 1;
  if (!CheckedMulU64(vertex_count, vb_stride, out_span)) return false;
  if (out_span < 12 || out_span > std::numeric_limits<std::size_t>::max())
    return false;
  return out_start <= vb_size && out_span <= vb_size - out_start;
}

inline bool ComputeIndexedVertexBounds(const void* vb_data,
    std::uint64_t vb_span, const std::uint32_t* vertices,
    std::uint32_t vertex_count, std::uint32_t min_v, std::uint32_t vb_stride,
    NonFiniteVertexPolicy policy, IndexedVertexBounds& out) noexcept {
  if (!vb_data || !vertices || vertex_count == 0 || vb_stride < 12)
    return false;

  float min_x = std::numeric_limits<float>::infinity();
  float max_x = -std::numeric_limits<float>::infinity();
  float min_y = std::numeric_limits<float>::infinity();
  float max_y = -std::numeric_limits<float>::infinity();
  float min_z = std::numeric_limits<float>::infinity();
  float max_z = -std::numeric_limits<float>::infinity();
  const auto* bytes = static_cast<const std::uint8_t*>(vb_data);
  bool any_finite = false;

  for (std::uint32_t i = 0; i < vertex_count; ++i) {
    if (vertices[i] < min_v) return false;
    std::uint64_t rel = 0;
    if (!CheckedMulU64(vertices[i] - min_v, vb_stride, rel)) return false;
    if (rel > vb_span || sizeof(float) * 3 > vb_span - rel) return false;
    float pos[3]{};
    std::memcpy(pos, bytes + static_cast<std::size_t>(rel), sizeof(pos));
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) ||
        !std::isfinite(pos[2])) {
      if (policy == NonFiniteVertexPolicy::RejectDraw) return false;
      continue;
    }
    any_finite = true;
    min_x = std::min(min_x, pos[0]);
    max_x = std::max(max_x, pos[0]);
    min_y = std::min(min_y, pos[1]);
    max_y = std::max(max_y, pos[1]);
    min_z = std::min(min_z, pos[2]);
    max_z = std::max(max_z, pos[2]);
  }

  if (!any_finite) return false;
  out.min_x = min_x;
  out.max_x = max_x;
  out.min_y = min_y;
  out.max_y = max_y;
  out.min_z = min_z;
  out.max_z = max_z;
  return true;
}

template <typename UnmapFn>
class ScopedMappedBufferRegion {
 public:
  ScopedMappedBufferRegion(const void* data, UnmapFn unmap) noexcept
      : data_(data), unmap_(std::move(unmap)) {}

  ~ScopedMappedBufferRegion() noexcept {
    if (data_) unmap_();
  }

  ScopedMappedBufferRegion(const ScopedMappedBufferRegion&) = delete;
  ScopedMappedBufferRegion& operator=(const ScopedMappedBufferRegion&) = delete;

  const void* data() const noexcept { return data_; }
  explicit operator bool() const noexcept { return data_ != nullptr; }

 private:
  const void* data_ = nullptr;
  UnmapFn unmap_;
};

template <typename MapIbFn, typename UnmapIbFn, typename MapVbFn,
    typename UnmapVbFn>
bool ReadIndexedBufferBounds(const IndexedBufferBoundsRequest& req,
    std::uint32_t* scratch_vertices, std::size_t scratch_capacity,
    MapIbFn&& map_ib, UnmapIbFn&& unmap_ib, MapVbFn&& map_vb,
    UnmapVbFn&& unmap_vb, IndexedVertexBounds& out) {
  if (!scratch_vertices || req.index_count == 0 ||
      req.index_count > scratch_capacity)
    return false;

  std::uint64_t ib_start = 0;
  std::uint64_t ib_bytes = 0;
  if (!ComputeIndexReadRange(req.ib_size, req.ib_offset, req.first_index,
          req.index_count, req.ib_index_size, ib_start, ib_bytes))
    return false;

  std::uint32_t min_v = 0;
  std::uint32_t max_v = 0;
  {
    const void* ib_ptr = map_ib(ib_start, ib_bytes);
    ScopedMappedBufferRegion ib_guard(ib_ptr, [&]() noexcept { unmap_ib(); });
    if (!ib_guard) return false;
    if (!DecodeIndexedVertices(ib_guard.data(), ib_bytes, req.index_count,
            req.ib_index_size, req.vertex_offset, scratch_vertices,
            scratch_capacity, min_v, max_v))
      return false;
  }

  std::uint64_t vb_start = 0;
  std::uint64_t vb_span = 0;
  if (!ComputeVertexSpanRange(req.vb_size, req.vb_offset, min_v, max_v,
          req.vb_stride, vb_start, vb_span))
    return false;

  {
    const void* vb_ptr = map_vb(vb_start, vb_span);
    ScopedMappedBufferRegion vb_guard(vb_ptr, [&]() noexcept { unmap_vb(); });
    if (!vb_guard) return false;
    return ComputeIndexedVertexBounds(vb_guard.data(), vb_span,
        scratch_vertices, req.index_count, min_v, req.vb_stride,
        req.non_finite_policy, out);
  }
}

}  // namespace wuwa_tfr
