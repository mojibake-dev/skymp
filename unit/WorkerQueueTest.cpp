#include "../skyrim-platform/src/platform_se/skyrim_platform/WorkerQueue.h"
#include "../skyrim-platform/src/platform_se/skyrim_platform/HandOff.h"
#include <atomic>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

// The worker's queue (WorkerQueue.h) in place of asio's io_context: the
// Papyrus thread runs the JavaScript thread's native calls in their order,
// stops when the update ends, and keeps what was posted after the stop for
// the next update. These cases need no game: the two threads as
// std::threads. The header is std only, so the server's T0 build reaches it
// by path, as HandOffTest.cpp reaches HandOff.h
namespace {
// a regression fails the case by its timeout instead of hanging the run
constexpr auto kTimeout = std::chrono::seconds(10);
}

TEST_CASE("The worker runs the JavaScript thread's calls on its own thread, "
          "in the order they were posted",
          "[WorkerQueue]")
{
  auto queue = std::make_shared<WorkerQueue>();
  auto order = std::make_shared<std::vector<int>>();
  auto threads = std::make_shared<std::vector<std::thread::id>>();
  queue->Prepare();
  std::promise<std::thread::id> runner;
  auto ran = runner.get_future();
  std::thread worker([queue, &runner] {
    runner.set_value(std::this_thread::get_id());
    queue->Run();
  });
  const std::thread::id workerId = ran.get();

  constexpr int kCalls = 1000;
  auto last = std::make_shared<std::promise<void>>();
  auto lastRan = last->get_future();
  for (int i = 0; i < kCalls; ++i) {
    queue->Post([order, threads, i, last] {
      order->push_back(i);
      threads->push_back(std::this_thread::get_id());
      if (i == kCalls - 1) {
        last->set_value();
      }
    });
  }
  const bool allRan = lastRan.wait_for(kTimeout) == std::future_status::ready;
  queue->Stop();
  worker.join();
  REQUIRE(allRan);

  REQUIRE(order->size() == kCalls);
  for (int i = 0; i < kCalls; ++i) {
    REQUIRE((*order)[i] == i);
    REQUIRE((*threads)[i] == workerId);
  }
}

TEST_CASE("A call posted before the update runs at the update's run",
          "[WorkerQueue]")
{
  WorkerQueue queue;
  bool ran = false;
  queue.Post([&] {
    ran = true;
    queue.Stop();
  });
  queue.Prepare();
  queue.Run();
  REQUIRE(ran);
}

TEST_CASE("The update's stop ends the run, and a call posted after it waits "
          "for the next update",
          "[WorkerQueue]")
{
  WorkerQueue queue;
  queue.Prepare();
  queue.Stop();
  int runs = 0;
  queue.Post([&] { ++runs; });
  // stopped: the run returns at once and the call stays queued
  queue.Run();
  REQUIRE(runs == 0);
  queue.Prepare();
  queue.Post([&] { queue.Stop(); });
  queue.Run();
  REQUIRE(runs == 1);
}

TEST_CASE("A call that throws ends the run with its exception and leaves the "
          "calls after it for the next run",
          "[WorkerQueue]")
{
  WorkerQueue queue;
  queue.Prepare();
  int after = 0;
  queue.Post([] { throw std::runtime_error("a native threw"); });
  queue.Post([&] {
    ++after;
    queue.Stop();
  });
  REQUIRE_THROWS_AS(queue.Run(), std::runtime_error);
  REQUIRE(after == 0);
  queue.Run();
  REQUIRE(after == 1);
}

TEST_CASE("The JavaScript thread's call and wait, as PushToWorkerAndWait "
          "makes them, ends every call once and serves an ask meanwhile",
          "[WorkerQueue]")
{
  struct Update
  {
    WorkerQueue queue;
    HandOff::Desk desk;
    bool complete = false;
    int calls = 0;
    std::atomic<int> served{ 0 };
  };
  auto u = std::make_shared<Update>();
  u->queue.Prepare();
  std::thread worker([u] { u->queue.Run(); });

  constexpr int kCalls = 2000;
  auto jsDone = std::make_shared<std::promise<void>>();
  auto jsReturned = jsDone->get_future();
  std::thread js([u, jsDone] {
    for (int i = 0; i < kCalls; ++i) {
      u->desk.Signal([&] { u->complete = false; });
      u->queue.Post([u] {
        ++u->calls;
        u->desk.Signal([&] { u->complete = true; });
      });
      u->desk.WaitServing([&] { return u->complete; },
                          [](const HandOff::Ticket&) {});
    }
    u->queue.Stop();
    jsDone->set_value();
  });

  // an engine thread's ask while the calls run: the JavaScript thread serves
  // it inside one of its waits on the worker, or in its own turn after
  auto ticket = u->desk.Ask([u] { ++u->served; }, "an ask", 1);
  std::thread asker([u, ticket] { u->desk.Wait(ticket); });

  if (jsReturned.wait_for(kTimeout) != std::future_status::ready) {
    // the threads own their state: left running, the case fails
    js.detach();
    worker.detach();
    asker.detach();
    FAIL("the JavaScript thread's calls did not all end");
  }
  js.join();
  worker.join();
  u->desk.ServeOne();
  asker.join();
  REQUIRE(u->calls == kCalls);
  REQUIRE(u->served == 1);
}
