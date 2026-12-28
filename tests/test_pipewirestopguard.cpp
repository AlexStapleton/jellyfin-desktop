// Does what mpv does when it finds no PipeWire to connect to: start a loop thread
// with the loop locked, unlock, and stop the thread at once. With PipeWire 1.6.0
// to 1.6.11 and without src/player/PipeWireStopGuard.cpp, this hangs within about
// 500 rounds. Other versions do not have the bug, so there it only checks that
// the workaround does no harm.

#include <pipewire/pipewire.h>

#include <dlfcn.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

int main()
{
  // The functions called here must be the workaround's, as in the app.
  Dl_info test{}, stop{};
  dladdr(reinterpret_cast<void*>(&main), &test);
  dladdr(dlsym(RTLD_DEFAULT, "pw_thread_loop_stop"), &stop);
  if (!test.dli_fbase || test.dli_fbase != stop.dli_fbase)
  {
    std::fprintf(stderr, "FAIL: pw_thread_loop_stop is not the workaround's\n");
    return 1;
  }

  pw_init(nullptr, nullptr);
  std::printf("libpipewire %s\n", pw_get_library_version());

  static std::atomic<long> rounds{0};
  std::thread([] {
    for (long last = -1;; std::this_thread::sleep_for(std::chrono::seconds(10)))
    {
      const long now = rounds;
      if (now == last)
      {
        std::fprintf(stderr, "FAIL: stopping a loop hung in round %ld\n", now);
        _exit(1);
      }
      last = now;
    }
  }).detach();

  using Clock = std::chrono::steady_clock;
  const auto end = Clock::now() + std::chrono::seconds(4);
  while (Clock::now() < end)
  {
    pw_thread_loop* loop = pw_thread_loop_new("test", nullptr);
    if (!loop)
    {
      std::fprintf(stderr, "FAIL: no PipeWire loop\n");
      return 1;
    }
    pw_thread_loop_lock(loop);
    if (pw_thread_loop_start(loop) < 0)
    {
      std::fprintf(stderr, "FAIL: the loop thread did not start\n");
      return 1;
    }
    // Vary when the stop comes: from at once to about 100 us later.
    for (volatile int i = 0; i < (rounds % 50) * 1000; i = i + 1) {}
    pw_thread_loop_unlock(loop);
    pw_thread_loop_stop(loop);
    pw_thread_loop_destroy(loop);
    rounds++;
  }
  std::printf("%ld rounds without a hang\n", rounds.load());
  std::fflush(stdout);
  _exit(0); // the watchdog thread is still running
}
