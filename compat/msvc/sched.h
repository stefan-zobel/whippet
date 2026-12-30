#ifndef WHIPPET_COMPAT_SCHED_H
#define WHIPPET_COMPAT_SCHED_H
#include "pthread.h"
static inline int sched_yield(void) { SwitchToThread(); return 0; }
#endif
