#pragma once
#include "viewer/frame.h"
#include <thread>
#include <condition_variable>
#include <optional>
#include <mutex>
namespace printsdf {
class Scheduler {
  struct Job {
    Snapshot data;
    bool preview, native;
  };
  std::mutex lock;
  std::condition_variable wake;
  std::optional<Job> pending;
  std::unique_ptr<Frame> ready;
  bool closing = false, refining = false;
  std::atomic<bool> cancel{false};
  std::exception_ptr error;
  std::thread worker;
  void loop();

 public:
  Scheduler();
  ~Scheduler();
  void submit(Snapshot s, bool preview, bool native = false);
  std::unique_ptr<Frame> take();
};
}  // namespace printsdf