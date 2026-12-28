// Works around a deadlock in PipeWire 1.6.0 to 1.6.11 that froze the app at
// start-up when PipeWire is installed but not running.
//
// When mpv lists the audio devices (and when it opens the audio output) it
// starts a PipeWire loop thread, fails to connect, and stops the thread at
// once. pw_thread_loop_stop() clears the thread's "running" flag itself, without
// waking the thread, if the thread has not entered its loop yet. When the thread
// enters just then, it has already seen the flag set and sleeps forever, and
// pw_thread_loop_stop() waits for it forever. mpv's core hangs in there, and the
// GUI thread hangs in its next mpv call.
// PipeWire: https://gitlab.freedesktop.org/pipewire/pipewire/-/issues/5581,
// fixed in 1.6.12 (27fc19778).
//
// This file is part of the executable, so its pw_thread_loop_start() and
// pw_thread_loop_stop() are found before libpipewire's when libmpv calls them.
// They call the real functions; stop first waits until the thread is in its loop,
// where the real stop does wake it. Remove this once no supported system has an
// affected PipeWire.

#include <pipewire/pipewire.h>

#include <dlfcn.h>
#include <unistd.h>

#include <cerrno>
#include <mutex>
#include <set>

namespace
{

// The loops started and not yet stopped. pw_thread_loop_destroy() stops again,
// and there is no thread to wait for then.
std::mutex g_mutex;
std::set<pw_thread_loop*>& runningLoops()
{
  static auto* loops = new std::set<pw_thread_loop*>; // never destroyed: used until exit
  return *loops;
}

// libpipewire's own function. Not RTLD_NEXT: that misses a libpipewire that was
// loaded with dlopen (SDL and Qt WebEngine do that), whose calls to itself can
// end up here too.
template <typename Function>
Function realFunction(const char* name)
{
  static void* const library = dlopen("libpipewire-0.3.so.0", RTLD_LAZY | RTLD_NOLOAD);
  return library ? reinterpret_cast<Function>(dlsym(library, name)) : nullptr;
}

// Set in the thread that ran probeThread().
thread_local bool t_probeRan = false;

int probeThread(struct spa_loop*, bool, uint32_t, const void*, size_t, void*)
{
  t_probeRan = true;
  return 0;
}

// PipeWire runs an invoked function at once in the calling thread as long as the
// loop has no thread. From then on it queues it for the loop's thread and wakes
// that, which is what the stop needs.
void waitForLoopThread(pw_thread_loop* loop)
{
  static const auto getLoop = realFunction<decltype(&pw_thread_loop_get_loop)>("pw_thread_loop_get_loop");
  if (!getLoop)
    return;

  // At most about 5 s, in case the thread never gets to its loop.
  for (int i = 0; i < 50000; i++)
  {
    t_probeRan = false;
    // Not blocking: before 1.6 a blocking invoke returns with the loop locked when
    // the caller did not hold the lock, and then the thread could never stop.
    if (pw_loop_invoke(getLoop(loop), probeThread, 0, nullptr, 0, false, nullptr) < 0 || !t_probeRan)
      return;
    usleep(100);
  }
}

} // namespace

extern "C" __attribute__((visibility("default"))) int pw_thread_loop_start(struct pw_thread_loop* loop)
{
  static const auto real = realFunction<decltype(&pw_thread_loop_start)>("pw_thread_loop_start");
  if (!real)
    return -ENOSYS;

  const int result = real(loop);
  if (result >= 0)
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    runningLoops().insert(loop);
  }
  return result;
}

extern "C" __attribute__((visibility("default"))) void pw_thread_loop_stop(struct pw_thread_loop* loop)
{
  static const auto real = realFunction<decltype(&pw_thread_loop_stop)>("pw_thread_loop_stop");
  if (!real)
    return;

  bool running;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    running = runningLoops().erase(loop) > 0;
  }
  if (running)
    waitForLoopThread(loop);
  real(loop);
}
