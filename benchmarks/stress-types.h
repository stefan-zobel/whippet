#ifndef STRESS_TYPES_H
#define STRESS_TYPES_H

#include <stddef.h>
#include <stdint.h>

#define FOR_EACH_HEAP_OBJECT_KIND(M) \
  M(node, Node, NODE) \
  M(vec, Vec, VEC) \
  M(bytes, Bytes, BYTES) \
  M(ephemeron, Ephemeron, EPHEMERON)

#include "heap-objects.h"
#include "simple-tagging-scheme.h"

struct Node {
  struct gc_header header;
  Node *left;
  Node *right;
  uint64_t value;
};

struct Vec {
  struct gc_header header;
  size_t length;
  void *items[0];
};

struct Bytes {
  struct gc_header header;
  size_t length;
  uint8_t data[0];
};

#endif // STRESS_TYPES_H
