/*
 * mpvbench: play one file through a given libmpv as fast as possible and
 * print how long it took.
 *
 *   mpvbench LIBMPV FILE [option=value ...]
 *
 * Loads LIBMPV at run time (so two builds of libmpv can be compared with
 * the same program), sets vo=null, ao=null (both untimed), framedrop=no and
 * hwdec=no, then the options given, and plays FILE to the end. Prints one
 * line:
 *
 *   wall_ms=<n> cpu_ms=<n> pos_s=<n> dropped=<n>
 *
 * wall_ms is the time from loadfile to end-file, cpu_ms the CPU time of the
 * whole process (all threads) over the same span. pos_s is the last playback
 * position seen and dropped the decoder's dropped-frame count, to check that
 * the whole file was decoded. Exit status 0 when the file played
 * to its end, 1 otherwise.
 *
 * Used by .github/workflows/bench-libmpv.yml; see dev/bench/README.md.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
typedef HMODULE lib_t;
static lib_t lib_open(const char *path) { return LoadLibraryA(path); }
static void *lib_sym(lib_t lib, const char *name) { return (void *)GetProcAddress(lib, name); }
static double wall_ms(void)
{
  LARGE_INTEGER f, c;
  QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&c);
  return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static double cpu_ms(void)
{
  FILETIME created, exited, kernel, user;
  GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
  ULARGE_INTEGER k, u;
  k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
  u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
  return (double)(k.QuadPart + u.QuadPart) / 10000.0; /* 100 ns units */
}
#else
#include <dlfcn.h>
#include <time.h>
typedef void *lib_t;
static lib_t lib_open(const char *path) { return dlopen(path, RTLD_NOW); }
static void *lib_sym(lib_t lib, const char *name) { return dlsym(lib, name); }
static double ts_ms(clockid_t id)
{
  struct timespec t;
  clock_gettime(id, &t);
  return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
static double wall_ms(void) { return ts_ms(CLOCK_MONOTONIC); }
static double cpu_ms(void) { return ts_ms(CLOCK_PROCESS_CPUTIME_ID); }
#endif

/* The parts of mpv/client.h this needs, so no header is required. */
enum { EV_NONE = 0, EV_END_FILE = 7, EV_PROPERTY_CHANGE = 22 };
enum { FORMAT_INT64 = 4, FORMAT_DOUBLE = 5 };
typedef struct { int event_id; int error; uint64_t reply_userdata; void *data; } mpv_event;
typedef struct { int reason; int error; } mpv_event_end_file;
typedef struct { const char *name; int format; void *data; } mpv_event_property;

typedef void *(*create_fn)(void);
typedef int (*initialize_fn)(void *);
typedef int (*set_option_string_fn)(void *, const char *, const char *);
typedef int (*command_fn)(void *, const char **);
typedef mpv_event *(*wait_event_fn)(void *, double);
typedef int (*observe_property_fn)(void *, uint64_t, const char *, int);
typedef const char *(*error_string_fn)(int);
typedef void (*terminate_destroy_fn)(void *);

int main(int argc, char **argv)
{
  if (argc < 3) {
    fprintf(stderr, "usage: mpvbench LIBMPV FILE [option=value ...]\n");
    return 2;
  }
  lib_t lib = lib_open(argv[1]);
  if (!lib) {
    fprintf(stderr, "mpvbench: cannot load %s\n", argv[1]);
    return 2;
  }
  create_fn create = (create_fn)lib_sym(lib, "mpv_create");
  initialize_fn initialize = (initialize_fn)lib_sym(lib, "mpv_initialize");
  set_option_string_fn set_option = (set_option_string_fn)lib_sym(lib, "mpv_set_option_string");
  command_fn command = (command_fn)lib_sym(lib, "mpv_command");
  wait_event_fn wait_event = (wait_event_fn)lib_sym(lib, "mpv_wait_event");
  observe_property_fn observe = (observe_property_fn)lib_sym(lib, "mpv_observe_property");
  error_string_fn error_string = (error_string_fn)lib_sym(lib, "mpv_error_string");
  terminate_destroy_fn destroy = (terminate_destroy_fn)lib_sym(lib, "mpv_terminate_destroy");
  if (!create || !initialize || !set_option || !command || !wait_event || !observe ||
      !error_string || !destroy) {
    fprintf(stderr, "mpvbench: %s is missing mpv client API functions\n", argv[1]);
    return 2;
  }

  void *mpv = create();
  const char *fixed[][2] = {
    {"config", "no"}, {"terminal", "yes"}, {"msg-level", "all=error"},
    {"vo", "null"}, {"ao", "null"}, {"untimed", "yes"}, {"framedrop", "no"},
    {"ao-null-untimed", "yes"}, {"hwdec", "no"}, {"audio-display", "no"},
  };
  for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
    set_option(mpv, fixed[i][0], fixed[i][1]);
  for (int i = 3; i < argc; i++) {
    char name[128];
    const char *eq = strchr(argv[i], '=');
    if (!eq || (size_t)(eq - argv[i]) >= sizeof name) {
      fprintf(stderr, "mpvbench: option must be name=value: %s\n", argv[i]);
      return 2;
    }
    memcpy(name, argv[i], (size_t)(eq - argv[i]));
    name[eq - argv[i]] = '\0';
    int err = set_option(mpv, name, eq + 1);
    if (err < 0) {
      fprintf(stderr, "mpvbench: option %s: %s\n", argv[i], error_string(err));
      return 2;
    }
  }
  if (initialize(mpv) < 0) {
    fprintf(stderr, "mpvbench: mpv_initialize failed\n");
    return 2;
  }
  observe(mpv, 1, "time-pos", FORMAT_DOUBLE);
  observe(mpv, 2, "decoder-frame-drop-count", FORMAT_INT64);

  double pos = 0;
  int64_t dropped = 0;
  const char *cmd[] = {"loadfile", argv[2], NULL};
  double wall0 = wall_ms(), cpu0 = cpu_ms();
  command(mpv, cmd);
  for (;;) {
    mpv_event *ev = wait_event(mpv, 600);
    if (ev->event_id == EV_NONE) {
      fprintf(stderr, "mpvbench: no event for 10 minutes\n");
      return 1;
    }
    if (ev->event_id == EV_PROPERTY_CHANGE) {
      mpv_event_property *p = (mpv_event_property *)ev->data;
      if (p->format == FORMAT_INT64 && p->data) {
        if (ev->reply_userdata == 2) dropped = *(int64_t *)p->data;
      }
      if (p->format == FORMAT_DOUBLE && p->data && ev->reply_userdata == 1) {
        double v = *(double *)p->data;
        if (v > pos) pos = v;
      }
    }
    if (ev->event_id == EV_END_FILE) {
      double wall = wall_ms() - wall0, cpu = cpu_ms() - cpu0;
      mpv_event_end_file *ef = (mpv_event_end_file *)ev->data;
      printf("wall_ms=%.0f cpu_ms=%.0f pos_s=%.1f dropped=%lld\n", wall, cpu, pos,
             (long long)dropped);
      fflush(stdout);
      int ok = ef->reason == 0; /* MPV_END_FILE_REASON_EOF */
      if (!ok)
        fprintf(stderr, "mpvbench: playback ended early: %s\n", error_string(ef->error));
      destroy(mpv);
      return ok ? 0 : 1;
    }
  }
}
