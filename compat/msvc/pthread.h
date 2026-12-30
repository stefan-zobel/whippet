// The subset of POSIX threads and clocks that Whippet needs, on top of
// Windows, for compilers that target the Microsoft C runtime.
//
// Locks are not recursive.  pthread_join doesn't provide the thread's
// return value.
#ifndef WHIPPET_COMPAT_PTHREAD_H
#define WHIPPET_COMPAT_PTHREAD_H
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <errno.h>
#include <process.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

typedef SRWLOCK pthread_mutex_t;
typedef CONDITION_VARIABLE pthread_cond_t;
typedef HANDLE pthread_t;
#define PTHREAD_MUTEX_INITIALIZER SRWLOCK_INIT
#define PTHREAD_COND_INITIALIZER CONDITION_VARIABLE_INIT

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
static inline int clock_gettime(int id, struct timespec *ts) {
  uint64_t ticks; // 100 ns
  if (id == CLOCK_MONOTONIC) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    ts->tv_sec = c.QuadPart / f.QuadPart;
    ts->tv_nsec = (long)((c.QuadPart % f.QuadPart) * 1000000000 / f.QuadPart);
    return 0;
  }
  if (id == CLOCK_REALTIME) {
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    ticks = ((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime)
      - 116444736000000000ULL;
  } else {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return -1;
    ticks = ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime)
      + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime);
  }
  ts->tv_sec = ticks / 10000000;
  ts->tv_nsec = (long)(ticks % 10000000) * 100;
  return 0;
}

static inline int pthread_mutex_init(pthread_mutex_t *m, const void *a) {
  InitializeSRWLock(m); return 0;
}
static inline int pthread_mutex_destroy(pthread_mutex_t *m) { return 0; }
static inline int pthread_mutex_lock(pthread_mutex_t *m) {
  AcquireSRWLockExclusive(m); return 0;
}
static inline int pthread_mutex_trylock(pthread_mutex_t *m) {
  return TryAcquireSRWLockExclusive(m) ? 0 : EBUSY;
}
static inline int pthread_mutex_unlock(pthread_mutex_t *m) {
  ReleaseSRWLockExclusive(m); return 0;
}
static inline int pthread_cond_init(pthread_cond_t *c, const void *a) {
  InitializeConditionVariable(c); return 0;
}
static inline int pthread_cond_destroy(pthread_cond_t *c) { return 0; }
static inline int pthread_cond_signal(pthread_cond_t *c) {
  WakeConditionVariable(c); return 0;
}
static inline int pthread_cond_broadcast(pthread_cond_t *c) {
  WakeAllConditionVariable(c); return 0;
}
static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
  return SleepConditionVariableSRW(c, m, INFINITE, 0) ? 0 : EINVAL;
}
static inline int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                                         const struct timespec *until) {
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  int64_t ms = (until->tv_sec - now.tv_sec) * 1000
    + (until->tv_nsec - now.tv_nsec) / 1000000;
  if (SleepConditionVariableSRW(c, m, ms > 0 ? (DWORD)ms : 0, 0)) return 0;
  return GetLastError() == ERROR_TIMEOUT ? ETIMEDOUT : EINVAL;
}

struct whippet_compat_thread_start { void* (*f)(void*); void *arg; };
static inline unsigned __stdcall whippet_compat_thread_main(void *p) {
  struct whippet_compat_thread_start s = *(struct whippet_compat_thread_start*)p;
  free(p);
  s.f(s.arg);
  return 0;
}
static inline int pthread_create(pthread_t *t, const void *a,
                                 void* (*f)(void*), void *arg) {
  struct whippet_compat_thread_start *s =
    (struct whippet_compat_thread_start*)malloc(sizeof *s);
  if (!s) return EAGAIN;
  s->f = f;
  s->arg = arg;
  *t = (HANDLE)_beginthreadex(NULL, 0, whippet_compat_thread_main, s, 0, NULL);
  if (*t) return 0;
  free(s);
  return EAGAIN;
}
static inline int pthread_join(pthread_t t, void **ret) {
  if (WaitForSingleObject(t, INFINITE) != WAIT_OBJECT_0) return EINVAL;
  CloseHandle(t);
  if (ret) *ret = NULL;
  return 0;
}
#endif
