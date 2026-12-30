#ifndef STRESS_EMBEDDER_H
#define STRESS_EMBEDDER_H

#include "gc-config.h"
#include "gc-ephemeron.h"
#include "stress-types.h"

struct gc_heap;

#define DEFINE_METHODS(name, Name, NAME) \
  static inline size_t name##_size(Name *obj) GC_ALWAYS_INLINE; \
  static inline void visit_##name##_fields(Name *obj,\
                                           void (*visit)(struct gc_edge edge, \
                                                         struct gc_heap *heap, \
                                                         void *visit_data), \
                                           struct gc_heap *heap,        \
                                           void *visit_data) GC_ALWAYS_INLINE;
FOR_EACH_HEAP_OBJECT_KIND(DEFINE_METHODS)
#undef DEFINE_METHODS

static inline size_t node_size(Node *obj) { return sizeof(Node); }
static inline size_t vec_size(Vec *vec) {
  return sizeof(*vec) + vec->length * sizeof(void*);
}
static inline size_t bytes_size(Bytes *bytes) {
  return sizeof(*bytes) + bytes->length;
}
static inline size_t ephemeron_size(Ephemeron *obj) {
  return gc_ephemeron_size();
}
static inline void
visit_node_fields(Node *node,
                  void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                                void *visit_data),
                  struct gc_heap *heap, void *visit_data) {
  visit(gc_edge(&node->left), heap, visit_data);
  visit(gc_edge(&node->right), heap, visit_data);
}
static inline void
visit_vec_fields(Vec *vec,
                 void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                               void *visit_data),
                 struct gc_heap *heap, void *visit_data) {
  for (size_t i = 0; i < vec->length; i++)
    visit(gc_edge(&vec->items[i]), heap, visit_data);
}
static inline void
visit_bytes_fields(Bytes *bytes,
                   void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                                 void *visit_data),
                   struct gc_heap *heap, void *visit_data) {
}
static inline void
visit_ephemeron_fields(Ephemeron *ephemeron,
                       void (*visit)(struct gc_edge edge, struct gc_heap *heap,
                                     void *visit_data),
                       struct gc_heap *heap, void *visit_data) {
  gc_trace_ephemeron((struct gc_ephemeron*)ephemeron, visit, heap, visit_data);
}

#include "simple-gc-embedder.h"

#endif // STRESS_EMBEDDER_H
