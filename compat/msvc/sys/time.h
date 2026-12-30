#ifndef WHIPPET_COMPAT_SYS_TIME_H
#define WHIPPET_COMPAT_SYS_TIME_H
#include "../pthread.h"
// Winsock also defines this type.
#if !defined(_WINSOCKAPI_) && !defined(_WINSOCK2API_)
struct timeval { long tv_sec; long tv_usec; };
#endif
static inline int gettimeofday(struct timeval *tv, void *tz) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  tv->tv_sec = (long)ts.tv_sec;
  tv->tv_usec = ts.tv_nsec / 1000;
  return 0;
}
#endif
