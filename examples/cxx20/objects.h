// The object model, shared by the collector (C) and the runtime (C++).
#ifndef EXAMPLE_OBJECTS_H
#define EXAMPLE_OBJECTS_H

#include <stdint.h>

#define FOR_EACH_HEAP_OBJECT_KIND(M) \
  M(integer, Integer, INTEGER) \
  M(pair, Pair, PAIR)

#include "../../benchmarks/heap-objects.h"
#include "../../benchmarks/simple-tagging-scheme.h"

struct Integer {
  struct gc_header header;
  int64_t value;
};

struct Pair {
  struct gc_header header;
  void *first;
  void *second;
};

#endif // EXAMPLE_OBJECTS_H
