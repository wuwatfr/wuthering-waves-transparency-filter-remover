// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "indexed_buffer_bounds.hpp"
#include "test_check.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

std::vector<std::uint8_t> MakeVertexBuffer(
    const std::vector<std::array<float, 3>>& positions, std::uint32_t stride,
    std::size_t prefix_bytes = 0) {
  std::vector<std::uint8_t> data(prefix_bytes + positions.size() * stride, 0);
  for (std::size_t i = 0; i < positions.size(); ++i) {
    std::memcpy(
        data.data() + prefix_bytes + i * stride, positions[i].data(), 12);
  }
  return data;
}

template <typename IndexT>
std::vector<std::uint8_t> MakeIndexBuffer(
    const std::vector<IndexT>& indices, std::size_t prefix_bytes = 0) {
  std::vector<std::uint8_t> data(
      prefix_bytes + indices.size() * sizeof(IndexT), 0);
  for (std::size_t i = 0; i < indices.size(); ++i) {
    std::memcpy(data.data() + prefix_bytes + i * sizeof(IndexT), &indices[i],
        sizeof(IndexT));
  }
  return data;
}

struct MockBufferCounters {
  int ib_maps = 0;
  int ib_unmaps = 0;
  int vb_maps = 0;
  int vb_unmaps = 0;
};

void Reads16BitAnd32BitWithOffsetsAndBalancedUnmaps() {
  const auto vb = MakeVertexBuffer(
      {{0.0f, 0.0f, 0.0f}, {10.0f, 20.0f, 0.5f}, {30.0f, 40.0f, 1.0f}}, 24, 16);
  const auto ib16 = MakeIndexBuffer<std::uint16_t>({0, 2, 3}, 8);

  wuwa_tfr::IndexedBufferBoundsRequest req;
  req.ib_size = ib16.size();
  req.ib_offset = 8;
  req.ib_index_size = 2;
  req.first_index = 1;
  req.index_count = 2;
  req.vertex_offset = -1;
  req.vb_size = vb.size();
  req.vb_offset = 16;
  req.vb_stride = 24;
  req.non_finite_policy = wuwa_tfr::NonFiniteVertexPolicy::RejectDraw;

  std::array<std::uint32_t, wuwa_tfr::kUidMaxIndexCount> scratch{};
  wuwa_tfr::IndexedVertexBounds bounds;
  MockBufferCounters c;
  CHECK(wuwa_tfr::ReadIndexedBufferBounds(
      req, scratch.data(), scratch.size(),
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.ib_maps;
        return ib16.data() + start;
      },
      [&]() noexcept { ++c.ib_unmaps; },
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.vb_maps;
        return vb.data() + start;
      },
      [&]() noexcept { ++c.vb_unmaps; }, bounds));
  CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
  CHECK(c.vb_maps == 1 && c.vb_unmaps == 1);
  CHECK(bounds.min_x == 10.0f && bounds.max_x == 30.0f);
  CHECK(bounds.min_y == 20.0f && bounds.max_y == 40.0f);
  CHECK(bounds.min_z == 0.5f && bounds.max_z == 1.0f);

  const auto ib32 = MakeIndexBuffer<std::uint32_t>({1, 2});
  req.ib_size = ib32.size();
  req.ib_offset = 0;
  req.ib_index_size = 4;
  req.first_index = 0;
  req.index_count = 2;
  req.vertex_offset = 0;
  c = {};
  CHECK(wuwa_tfr::ReadIndexedBufferBounds(
      req, scratch.data(), scratch.size(),
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.ib_maps;
        return ib32.data() + start;
      },
      [&]() noexcept { ++c.ib_unmaps; },
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.vb_maps;
        return vb.data() + start;
      },
      [&]() noexcept { ++c.vb_unmaps; }, bounds));
  CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
  CHECK(c.vb_maps == 1 && c.vb_unmaps == 1);
  CHECK(bounds.min_x == 10.0f && bounds.max_x == 30.0f);
}

void NonFinitePolicyDistinguishesProductionAndProbe() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const auto vb =
      MakeVertexBuffer({{nan, 1.0f, 0.0f}, {5.0f, 6.0f, 0.25f}}, 12);
  const auto ib = MakeIndexBuffer<std::uint16_t>({0, 1});

  wuwa_tfr::IndexedBufferBoundsRequest req;
  req.ib_size = ib.size();
  req.ib_index_size = 2;
  req.index_count = 2;
  req.vb_size = vb.size();
  req.vb_stride = 12;

  std::array<std::uint32_t, 8> scratch{};
  wuwa_tfr::IndexedVertexBounds bounds;
  MockBufferCounters c;

  req.non_finite_policy = wuwa_tfr::NonFiniteVertexPolicy::RejectDraw;
  CHECK(!wuwa_tfr::ReadIndexedBufferBounds(
      req, scratch.data(), scratch.size(),
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.ib_maps;
        return ib.data() + start;
      },
      [&]() noexcept { ++c.ib_unmaps; },
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.vb_maps;
        return vb.data() + start;
      },
      [&]() noexcept { ++c.vb_unmaps; }, bounds));
  CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
  CHECK(c.vb_maps == 1 && c.vb_unmaps == 1);

  c = {};
  req.non_finite_policy = wuwa_tfr::NonFiniteVertexPolicy::SkipVertex;
  CHECK(wuwa_tfr::ReadIndexedBufferBounds(
      req, scratch.data(), scratch.size(),
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.ib_maps;
        return ib.data() + start;
      },
      [&]() noexcept { ++c.ib_unmaps; },
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.vb_maps;
        return vb.data() + start;
      },
      [&]() noexcept { ++c.vb_unmaps; }, bounds));
  CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
  CHECK(c.vb_maps == 1 && c.vb_unmaps == 1);
  CHECK(bounds.min_x == 5.0f && bounds.max_x == 5.0f);
  CHECK(bounds.min_y == 6.0f && bounds.max_y == 6.0f);
  CHECK(bounds.min_z == 0.25f && bounds.max_z == 0.25f);

  const auto all_nan_vb = MakeVertexBuffer({{nan, nan, nan}}, 12);
  const auto single_ib = MakeIndexBuffer<std::uint16_t>({0});
  req.ib_size = single_ib.size();
  req.index_count = 1;
  req.vb_size = all_nan_vb.size();
  c = {};
  CHECK(!wuwa_tfr::ReadIndexedBufferBounds(
      req, scratch.data(), scratch.size(),
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.ib_maps;
        return single_ib.data() + start;
      },
      [&]() noexcept { ++c.ib_unmaps; },
      [&](std::uint64_t start, std::uint64_t) -> const void* {
        ++c.vb_maps;
        return all_nan_vb.data() + start;
      },
      [&]() noexcept { ++c.vb_unmaps; }, bounds));
  CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
  CHECK(c.vb_maps == 1 && c.vb_unmaps == 1);
}

void OverflowAndOutOfBoundsAreRejected() {
  std::uint64_t start = 0;
  std::uint64_t bytes = 0;
  const std::uint64_t u64_max = std::numeric_limits<std::uint64_t>::max();

  CHECK(!wuwa_tfr::CheckedAddU64(u64_max, 1, start));
  CHECK(!wuwa_tfr::CheckedMulU64(0x100000000ull, 0x100000000ull, bytes));
  CHECK(!wuwa_tfr::ComputeIndexReadRange(
      1024, u64_max - 2, 1, 2, 4, start, bytes));
  CHECK(!wuwa_tfr::ComputeIndexReadRange(
      1024, 1020, 0, 2, 4, start, bytes));
  CHECK(!wuwa_tfr::ComputeIndexReadRange(1024, 0, 0, 0, 2, start, bytes));
  CHECK(!wuwa_tfr::ComputeIndexReadRange(1024, 0, 0, 4, 3, start, bytes));

  CHECK(!wuwa_tfr::ComputeVertexSpanRange(
      1024, u64_max - 8, 1, 2, 16, start, bytes));
  CHECK(!wuwa_tfr::ComputeVertexSpanRange(
      u64_max, 0x100000000ull, 0, 0xFFFFFFFFu, 0xFFFFFFFFu, start, bytes));
  CHECK(!wuwa_tfr::ComputeVertexSpanRange(
      100, 0, 0, 10, 12, start, bytes));
  CHECK(!wuwa_tfr::ComputeVertexSpanRange(1024, 0, 3, 2, 16, start, bytes));
  CHECK(!wuwa_tfr::ComputeVertexSpanRange(1024, 0, 0, 1, 8, start, bytes));

  std::array<std::uint32_t, 4> scratch{};
  std::uint32_t min_v = 0;
  std::uint32_t max_v = 0;
  const auto ib_neg = MakeIndexBuffer<std::uint16_t>({0});
  CHECK(!wuwa_tfr::DecodeIndexedVertices(
      ib_neg.data(), ib_neg.size(), 1, 2, -1, scratch.data(), scratch.size(),
      min_v, max_v));

  const auto ib_hi = MakeIndexBuffer<std::uint32_t>({0x80000000u});
  CHECK(!wuwa_tfr::DecodeIndexedVertices(
      ib_hi.data(), ib_hi.size(), 1, 4, 0, scratch.data(), scratch.size(),
      min_v, max_v));

  const auto ib_two = MakeIndexBuffer<std::uint16_t>({0, 1});
  CHECK(!wuwa_tfr::DecodeIndexedVertices(
      ib_two.data(), ib_two.size(), 2, 2, 0, scratch.data(), 1, min_v, max_v));
}

void UnmapsOnEveryFailureAndExceptionPath() {
  const auto vb = MakeVertexBuffer({{1.0f, 2.0f, 3.0f}}, 12);
  const auto ib = MakeIndexBuffer<std::uint16_t>({0, 5});

  wuwa_tfr::IndexedBufferBoundsRequest req;
  req.ib_size = ib.size();
  req.ib_index_size = 2;
  req.index_count = 2;
  req.vb_size = vb.size();
  req.vb_stride = 12;

  std::array<std::uint32_t, 8> scratch{};
  wuwa_tfr::IndexedVertexBounds bounds;

  {
    MockBufferCounters c;
    CHECK(!wuwa_tfr::ReadIndexedBufferBounds(
        req, scratch.data(), scratch.size(),
        [&](std::uint64_t, std::uint64_t) -> const void* {
          ++c.ib_maps;
          return nullptr;
        },
        [&]() noexcept { ++c.ib_unmaps; },
        [&](std::uint64_t, std::uint64_t) -> const void* {
          ++c.vb_maps;
          return vb.data();
        },
        [&]() noexcept { ++c.vb_unmaps; }, bounds));
    CHECK(c.ib_maps == 1 && c.ib_unmaps == 0);
    CHECK(c.vb_maps == 0 && c.vb_unmaps == 0);
  }

  {
    MockBufferCounters c;
    CHECK(!wuwa_tfr::ReadIndexedBufferBounds(
        req, scratch.data(), scratch.size(),
        [&](std::uint64_t start, std::uint64_t) -> const void* {
          ++c.ib_maps;
          return ib.data() + start;
        },
        [&]() noexcept { ++c.ib_unmaps; },
        [&](std::uint64_t, std::uint64_t) -> const void* {
          ++c.vb_maps;
          return vb.data();
        },
        [&]() noexcept { ++c.vb_unmaps; }, bounds));
    CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
    CHECK(c.vb_maps == 0 && c.vb_unmaps == 0);
  }

  {
    const auto ib_ok = MakeIndexBuffer<std::uint16_t>({0});
    req.ib_size = ib_ok.size();
    req.index_count = 1;
    MockBufferCounters c;
    CHECK(!wuwa_tfr::ReadIndexedBufferBounds(
        req, scratch.data(), scratch.size(),
        [&](std::uint64_t start, std::uint64_t) -> const void* {
          ++c.ib_maps;
          return ib_ok.data() + start;
        },
        [&]() noexcept { ++c.ib_unmaps; },
        [&](std::uint64_t, std::uint64_t) -> const void* {
          ++c.vb_maps;
          return nullptr;
        },
        [&]() noexcept { ++c.vb_unmaps; }, bounds));
    CHECK(c.ib_maps == 1 && c.ib_unmaps == 1);
    CHECK(c.vb_maps == 1 && c.vb_unmaps == 0);
  }

  {
    int unmaps = 0;
    bool caught = false;
    try {
      wuwa_tfr::ScopedMappedBufferRegion guard(
          vb.data(), [&]() noexcept { ++unmaps; });
      CHECK(static_cast<bool>(guard));
      throw std::runtime_error("abort");
    } catch (const std::runtime_error&) {
      caught = true;
    }
    CHECK(caught);
    CHECK(unmaps == 1);
  }
}

}  // namespace

int main() {
  Reads16BitAnd32BitWithOffsetsAndBalancedUnmaps();
  NonFinitePolicyDistinguishesProductionAndProbe();
  OverflowAndOutOfBoundsAreRejected();
  UnmapsOnEveryFailureAndExceptionPath();
  return 0;
}
