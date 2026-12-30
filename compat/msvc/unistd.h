#ifndef WHIPPET_COMPAT_UNISTD_H
#define WHIPPET_COMPAT_UNISTD_H

#include "pthread.h"

typedef intptr_t ssize_t;

static inline int usleep(unsigned usec) {
  Sleep((usec + 999) / 1000);
  return 0;
}

#endif
