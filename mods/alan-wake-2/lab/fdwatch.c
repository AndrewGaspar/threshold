// fdwatch: who closed this descriptor? A diagnostic for a Wine thread that dies with
// "wine client error: read/write: Invalid argument / Bad file descriptor": some code closed a
// descriptor it no longer owned, and the number had become Wine's pipe.
//
//   gcc -O2 -shared -fPIC -o fdwatch.so fdwatch.c
//   LD_PRELOAD=/path/fdwatch.so FDWATCH_LOG=/path/fdwatch.log <game>
//
// It changes no result. It logs (0) a close() of another thread's Wine reply pipe, (1) each close() of a number that isn't open (a double close that hit
// nothing this time), once per caller, and (2) a read or write that fails with EINVAL or EBADF, with
// what the number is now and the last closes of that number: thread, time, caller; the same for an end
// of file read by Wine's ntdll (a thread that ends normally gives none). Calls that don't go through libc's symbols (raw syscalls) aren't seen.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define FDS 8192
#define KEEP 8
struct ev { uint64_t ns; void* by; int tid; int bad; };
static struct ev hist[FDS][KEEP];
static unsigned at[FDS];
static void* seen[256];
static int owner[FDS];   // the thread whose Wine reply pipe this number is, from its first read

static uint64_t now(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static void out(const char* f, ...) {
  static char path[512]; char b[1024];
  if (!path[0]) { const char* e = getenv("FDWATCH_LOG"); snprintf(path, sizeof path, "%s", e ? e : "/dev/null"); }
  va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a);
  if (n > (int)sizeof b) n = sizeof b;
  long fd = syscall(SYS_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  if (fd < 0) return;
  syscall(SYS_write, fd, b, n); syscall(SYS_close, fd);
}
static const char* name(void* p, char* b, size_t n) {
  Dl_info i = {0};
  if (p && dladdr(p, &i) && i.dli_fname) {
    const char* s = i.dli_fname; for (const char* q = s; *q; q++) if (*q == '/') s = q + 1;
    snprintf(b, n, "%s+0x%lx (%s)", s, (long)((char*)p - (char*)i.dli_fbase), i.dli_sname ? i.dli_sname : "?");
  } else snprintf(b, n, "%p", p);
  return b;
}
static void failed(const char* what, int fd, int err, void* by) {
  static int left = 200;
  if (__atomic_fetch_sub(&left, 1, __ATOMIC_RELAXED) <= 0) return;
  char a[256], l[256] = "closed", p[64]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(p, l, sizeof l - 1); if (n > 0) l[n] = 0;
  out("%.6f pid %d tid %ld: %s fd %d failed, errno %d; it is now: %s; caller %s\n", now() / 1e9, getpid(), syscall(SYS_gettid), what, fd, err, l, name(by, a, sizeof a));
  if (fd < 0 || fd >= FDS) return;
  for (unsigned k = 0, e = __atomic_load_n(&at[fd], __ATOMIC_RELAXED); k < KEEP && k < e; k++) {
    struct ev v = hist[fd][(e - 1 - k) % KEEP];
    out("    closed %.6f by tid %d %s%s\n", v.ns / 1e9, v.tid, name(v.by, a, sizeof a), v.bad ? " (was not open)" : "");
  }
}
int close(int fd) {
  void* by = __builtin_return_address(0);
  // Recorded before the call: once it returns, the number may already be someone else's.
  struct ev* v = NULL;
  if (fd >= 0 && fd < FDS) {
    v = &hist[fd][__atomic_fetch_add(&at[fd], 1, __ATOMIC_RELAXED) % KEEP];
    v->ns = now(); v->by = by; v->tid = syscall(SYS_gettid); v->bad = 0;
    int o = __atomic_exchange_n(&owner[fd], 0, __ATOMIC_RELAXED);
    if (o && o != v->tid) {
      static int left = 100;
      if (__atomic_fetch_sub(&left, 1, __ATOMIC_RELAXED) > 0) {
        char a[256]; out("%.6f pid %d tid %d: CLOSES fd %d, the Wine pipe of tid %d; caller %s\n", v->ns / 1e9, getpid(), v->tid, fd, o, name(by, a, sizeof a));
      }
    }
  }
  int r = syscall(SYS_close, fd), e = errno;
  if (r && e == EBADF && fd >= 0) {
    if (v) v->bad = 1;
    size_t h = ((uintptr_t)by >> 2) % 256;
    static int repeat = 60;   // each caller once, then the first 60 repeats
    if (__atomic_exchange_n(&seen[h], by, __ATOMIC_RELAXED) != by || __atomic_fetch_sub(&repeat, 1, __ATOMIC_RELAXED) > 0) {
      char a[256]; out("%.6f pid %d tid %ld: close of fd %d, which is not open; caller %s\n", now() / 1e9, getpid(), syscall(SYS_gettid), fd, name(by, a, sizeof a));
    }
  }
  errno = e; return r;
}
ssize_t read(int fd, void* b, size_t n) {
  ssize_t r = syscall(SYS_read, fd, b, n); int e = errno;
  errno = e;
  if (r < 0 && (e == EINVAL || e == EBADF)) { failed("read", fd, e, __builtin_return_address(0)); errno = e; }
  // Wine takes an end of file on its reply pipe as the server's order to die, and says nothing.
  if (r > 0 && fd >= 0 && fd < FDS && n == 64 && !__atomic_load_n(&owner[fd], __ATOMIC_RELAXED)) {
    Dl_info i; void* by = __builtin_return_address(0);
    if (dladdr(by, &i) && i.dli_fname && strstr(i.dli_fname, "/ntdll.so")) __atomic_store_n(&owner[fd], (int)syscall(SYS_gettid), __ATOMIC_RELAXED);
  }
  if (!r && (n == 64 || n == 16)) {  // the sizes of its reply and wake-up messages
    Dl_info i; void* by = __builtin_return_address(0);
    if (dladdr(by, &i) && i.dli_fname && strstr(i.dli_fname, "/ntdll.so")) failed("read (end of file)", fd, 0, by);
    errno = e;
  }
  return r;
}
ssize_t write(int fd, const void* b, size_t n) {
  ssize_t r = syscall(SYS_write, fd, b, n); int e = errno;
  if (r < 0 && (e == EINVAL || e == EBADF)) { failed("write", fd, e, __builtin_return_address(0)); errno = e; }
  return r;
}
__attribute__((constructor)) static void hello(void) {
  char l[256] = "?"; ssize_t n = readlink("/proc/self/exe", l, sizeof l - 1); if (n > 0) l[n] = 0;
  out("%.6f pid %d: watching (%s)\n", now() / 1e9, getpid(), l);
}
