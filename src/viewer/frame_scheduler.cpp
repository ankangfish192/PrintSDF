#include "viewer/frame_scheduler.h"
namespace printsdf {
Scheduler::Scheduler() : worker([this] { loop(); }) {}
Scheduler::~Scheduler() {
  {
    std::lock_guard<std::mutex> guard(lock);
    closing = true;
    cancel = true;
  }
  wake.notify_one();
  worker.join();
}
void Scheduler::submit(Snapshot s, bool preview, bool native) {
  std::lock_guard<std::mutex> guard(lock);
  // Never interrupt a stream of previews with another preview. Only retain the newest pending
  // request.
  if (refining || !preview) cancel = true;
  if (ready && (!ready->preview || !preview)) ready.reset();
  pending.emplace(Job{std::move(s), preview, native});
  wake.notify_one();
}
std::unique_ptr<Frame> Scheduler::take() {
  std::lock_guard<std::mutex> guard(lock);
  if (error) std::rethrow_exception(error);
  return std::move(ready);
}
void Scheduler::loop() {
  std::unique_lock<std::mutex> guard(lock);
  for (;;) {
    wake.wait(guard, [&] { return closing || pending.has_value(); });
    if (closing) return;
    auto job = std::move(*pending);
    pending.reset();
    cancel = false;
    refining = !job.preview;
    guard.unlock();
    try {
      auto result = std::make_unique<Frame>(job.data, job.preview, job.native, &cancel);
      guard.lock();
      if (!cancel) ready = std::move(result);
    } catch (...) {
      guard.lock();
      error = std::current_exception();
      return;
    }
  }
}
}  // namespace printsdf