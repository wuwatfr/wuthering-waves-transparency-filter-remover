// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

#include "device_activity_state.hpp"
#include "wuwa_process.hpp"

#include <atomic>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "test_check.hpp"
#include <chrono>
#include <iostream>
#include <thread>

int main() {
  CHECK(wuwa_tfr::IsWuwaExecutable(
      LR"(C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(wuwa_tfr::IsWuwaExecutable(
      L"D:\\\u6211\u7684\u6E38\u620F\\\u9E23\u6F6E"
      LR"(\Wuthering Waves Game\Client\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(wuwa_tfr::IsWuwaExecutable(
      LR"(D:\SomeGame\Client\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(wuwa_tfr::IsWuwaExecutable(
      LR"(D:\Wuthering Waves Game\Backup\Client\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(wuwa_tfr::IsWuwaExecutable(
      LR"(D:\Games\CLIENT\BINARIES\WIN64\CLIENT-WIN64-SHIPPING.EXE)"));

  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(C:\Epic\Fortnite\FortniteGame\Binaries\Win64\FortniteClient-Win64-Shipping.exe)"));
  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(D:\Steam\TheIsle\Binaries\Win64\TheIsleClient-Win64-Shipping.exe)"));
  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(D:\SomeGame\Client\Binaries\Win64\Client-Win64-Shipping-copy.exe)"));
  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(D:\SomeGame\Client\Backup\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(D:\SomeGame\WrongClient\Binaries\Win64\Client-Win64-Shipping.exe)"));
  CHECK(!wuwa_tfr::IsWuwaExecutable(
      LR"(D:\Client\Binaries\Win64\Client-Win64-Shipping.exe\archive\Client\Binaries\Win64\Other.exe)"));

  wuwa_tfr::DeviceActivityState<int> state;
  CHECK(state.Activate(1));
  CHECK(state.Activate(2));
  CHECK(!state.Activate(1));

  std::atomic<bool> teardown_started{false};
  std::atomic<bool> teardown_acquired{false};
  std::thread teardown;
  {
    auto active = state.Acquire(1);
    CHECK(active);
    teardown = std::thread([&] {
      teardown_started.store(true, std::memory_order_release);
      auto guard = state.Deactivate(1);
      teardown_acquired.store(static_cast<bool>(guard), std::memory_order_release);
    });
    while (!teardown_started.load(std::memory_order_acquire))
      std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(!teardown_acquired.load(std::memory_order_acquire));
  }
  teardown.join();
  CHECK(teardown_acquired.load(std::memory_order_acquire));
  CHECK(!state.Acquire(1));
  CHECK(state.Acquire(2));

  CHECK(state.Activate(1));
  CHECK(!state.Activate(1));
  CHECK(state.Acquire(1));

  {
    auto active1 = state.Acquire(1);
    CHECK(active1);
    auto moved_active1 = std::move(active1);
    CHECK(!active1);
    CHECK(moved_active1);
    CHECK(state.Acquire(1));
    CHECK(state.Activate(3));
    CHECK(state.Acquire(3));
    {
      auto teardown3 = state.Deactivate(3);
      CHECK(teardown3);
      CHECK(!state.Acquire(3));
      CHECK(!state.Activate(3));
      CHECK(!state.Deactivate(3));
      CHECK(state.Acquire(1));
      CHECK(state.Activate(4));
      CHECK(state.Acquire(4));
    }
    CHECK(state.Activate(3));
    CHECK(state.Deactivate(3));
    CHECK(state.Deactivate(4));
  }

  {
    auto active2 = state.Acquire(2);
    CHECK(active2);
    auto teardown1 = state.Deactivate(1);
    CHECK(teardown1);
    auto moved_teardown1 = std::move(teardown1);
    CHECK(!teardown1);
    CHECK(moved_teardown1);
    CHECK(!state.Acquire(1));
    CHECK(!state.Activate(1));
    CHECK(!state.Deactivate(1));
    CHECK(state.Acquire(2));
  }
  CHECK(state.Activate(1));
  CHECK(state.Deactivate(1));
  CHECK(state.Deactivate(2));

  std::cout << "device activity lifecycle tests passed\n";
  return 0;
}
