#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

// The worker's queue: the Papyrus thread inside the update (main.cpp's
// OnUpdate) runs the JavaScript thread's native calls here, oldest first,
// until the update stops it (SkyrimPlatform::PushToWorkerAndWait posts each
// call and waits on HandOff's desk for its end).
//
// A std::mutex and std::condition_variable, so a call's post and the
// worker's wake are a wait on an address in the process (MSVC's STL:
// SleepConditionVariableSRW and WakeConditionVariable, stl/src/primitives.hpp;
// under Wine an address wait is a futex, ntdll unix/sync.c
// NtWaitForAlertByThreadId). asio's io_context on Windows queues each handler
// as a packet on an I/O completion port (asio/detail/win_iocp_io_context.hpp),
// a kernel post and a kernel wake for every native call, and under Wine each
// of those is a wineserver request (NtSetIoCompletion, NtRemoveIoCompletion).
//
// It keeps the io_context's order and stop: tasks run in the order they were
// posted, Stop ends Run once the task it runs (if any) returns, Run returns at
// once while stopped, a task posted while stopped waits for the next Run, and
// Prepare lets a stopped queue run again (io_context::restart).
//
// Std only, so the server's T0 build reaches it by path
// (unit/WorkerQueueTest.cpp), as HandOff.h is.
class WorkerQueue
{
public:
  // a stopped queue runnable again, at the update's start
  void Prepare()
  {
    std::lock_guard<std::mutex> lock(m);
    stopped = false;
  }

  // the task queued after every task before it, and a waiting Run woken
  void Post(std::function<void()> task)
  {
    {
      std::lock_guard<std::mutex> lock(m);
      tasks.push_back(std::move(task));
    }
    cv.notify_one();
  }

  // the worker's loop: each queued task, oldest first, run outside the lock,
  // until Stop. A task that throws ends Run with its exception and leaves the
  // tasks after it queued, as io_context::run does
  void Run()
  {
    std::unique_lock<std::mutex> lock(m);
    for (;;) {
      cv.wait(lock, [this] { return stopped || !tasks.empty(); });
      if (stopped) {
        return;
      }
      std::function<void()> task = std::move(tasks.front());
      tasks.pop_front();
      lock.unlock();
      task();
      lock.lock();
    }
  }

  // Run returns once the task it runs, if any, returns; tasks still queued
  // stay for the next Run
  void Stop()
  {
    {
      std::lock_guard<std::mutex> lock(m);
      stopped = true;
    }
    cv.notify_all();
  }

private:
  std::mutex m;
  std::condition_variable cv;
  std::deque<std::function<void()>> tasks;
  bool stopped = false;
};
