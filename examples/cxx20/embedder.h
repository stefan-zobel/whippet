// Tells the collector about the object model.  Compiled as C, as part of
// the collector.
#ifndef EXAMPLE_EMBEDDER_H
#define EXAMPLE_EMBEDDER_H

#include "gc-config.h"
#include "objects.h"

struct gc_heap;

static inline size_t integer_size(Integer *obj) { return sizeof(*obj); }
static inline size_t pair_size(Pair *obj) { return sizeof(*obj); }

static inline void
visit_integer_fields(Integer *obj,
                     void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                                   void *visit_data),
                     struct gc_heap *heap, void *visit_data) {
}
static inline void
visit_pair_fields(Pair *obj,
                  void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                                void *visit_data),
                  struct gc_heap *heap, void *visit_data) {
  visit(gc_edge(&obj->first), heap, visit_data);
  visit(gc_edge(&obj->second), heap, visit_data);
}

// Reuse the forwarding and root tracing of the benchmarks.
#include "../../benchmarks/simple-gc-embedder.h"

#endif // EXAMPLE_EMBEDDER_H
