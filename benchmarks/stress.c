// Run a random but reproducible mix of operations for a given time, and
// check that no live object is lost or damaged.
//
// Each thread owns a table of trees, vectors and byte arrays, small and
// large.  It replaces entries, stores young objects into old ones, and
// keeps ephemerons whose keys are in the table.  The table of the main
// thread lives as long as the program.  The other threads come and go in
// rounds.

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "assert.h"
#include "gc-api.h"
#include "gc-barrier.h"
#include "gc-basic-stats.h"
#include "gc-ephemeron.h"
#include "gc-safepoint.h"
#include "simple-roots-api.h"
#include "stress-types.h"
#include "simple-allocator.h"

#define MAX_THREAD_COUNT 256
#define NSLOTS 64
#define MAX_TREE_DEPTH 10
#define MAX_VEC_LENGTH (1 << 15)
#define VEC_STRIDE 64
#define MAX_BYTES_LENGTH (1 << 19)
#define MAX_EPHEMERONS 1000
#define ROUND_SECONDS 5

typedef HANDLE_TO(Node) NodeHandle;
typedef HANDLE_TO(Vec) VecHandle;
typedef HANDLE_TO(struct gc_ephemeron) EphemeronHandle;

enum slot_kind { SLOT_EMPTY, SLOT_TREE, SLOT_VEC, SLOT_BYTES };

// What a table entry should contain.
struct slot {
  enum slot_kind kind;
  uint64_t seed;
  size_t size; // Tree depth, or length.
};

struct thread {
  struct gc_mutator *mut;
  struct gc_mutator_roots roots;
  uint64_t rng;
  uint64_t iterations;
  size_t ephemeron_count;
  struct slot slots[NSLOTS];
  VecHandle table;
  EphemeronHandle ephemerons;
};

#define CHECK(x)                                                        \
  do {                                                                  \
    if (!(x)) {                                                         \
      fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
      abort();                                                          \
    }                                                                   \
  } while (0)

static double now(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts)) {
    perror("clock_gettime");
    abort();
  }
  return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static uint64_t mix(uint64_t x) {
  x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27; x *= 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

static uint64_t next_random(struct thread *t) {
  t->rng += 0x9e3779b97f4a7c15ULL;
  return mix(t->rng);
}

// Mostly small sizes, sometimes large ones.
static size_t random_size(struct thread *t, size_t max) {
  size_t limit = max >> (next_random(t) % 12);
  return 1 + next_random(t) % limit;
}

static uint64_t child_seed(uint64_t seed, int right) {
  return mix(seed * 2 + right + 1);
}

static Node* allocate_node(struct thread *t, uint64_t value) {
  Node *node = gc_allocate_with_kind(t->mut, ALLOC_KIND_NODE, sizeof(Node));
  node->left = node->right = NULL;
  node->value = value;
  return node;
}

static void set_child(struct thread *t, Node *parent, int right, Node *child) {
  Node **loc = right ? &parent->right : &parent->left;
  gc_write_barrier(t->mut, gc_ref_from_heap_object(parent), sizeof(Node),
                   gc_edge(loc), gc_ref_from_heap_object(child));
  *loc = child;
}

static void set_item(struct thread *t, Vec *vec, size_t i, void *item) {
  gc_write_barrier(t->mut, gc_ref_from_heap_object(vec),
                   sizeof(Vec) + vec->length * sizeof(void*),
                   gc_edge(&vec->items[i]), gc_ref_from_heap_object(item));
  vec->items[i] = item;
}

static Vec* allocate_vec(struct thread *t, size_t length) {
  Vec *vec = gc_allocate_with_kind(t->mut, ALLOC_KIND_VEC,
                                   sizeof(Vec) + length * sizeof(void*));
  vec->length = length;
  return vec;
}

static Node* make_tree(struct thread *t, uint64_t seed, size_t depth) {
  NodeHandle tree = { NULL };
  HANDLE_SET(tree, allocate_node(t, seed));
  if (depth > 1) {
    PUSH_HANDLE(t, tree);
    for (int right = 0; right < 2; right++) {
      Node *child = make_tree(t, child_seed(seed, right), depth - 1);
      set_child(t, HANDLE_REF(tree), right, child);
    }
    POP_HANDLE(t);
  }
  return HANDLE_REF(tree);
}

static void check_tree(Node *tree, uint64_t seed, size_t depth) {
  CHECK(tree);
  CHECK(tree->value == seed);
  if (depth > 1) {
    check_tree(tree->left, child_seed(seed, 0), depth - 1);
    check_tree(tree->right, child_seed(seed, 1), depth - 1);
  } else {
    CHECK(!tree->left);
    CHECK(!tree->right);
  }
}

static void fill_vec(struct thread *t, VecHandle *vec, uint64_t seed) {
  for (size_t i = 0; i < HANDLE_REF(*vec)->length; i += VEC_STRIDE) {
    Node *node = allocate_node(t, mix(seed + i));
    set_item(t, HANDLE_REF(*vec), i, node);
  }
}

static void check_vec(Vec *vec, uint64_t seed, size_t length) {
  CHECK(vec);
  CHECK(vec->length == length);
  for (size_t i = 0; i < length; i++) {
    if (i % VEC_STRIDE)
      CHECK(!vec->items[i]);
    else
      check_tree(vec->items[i], mix(seed + i), 1);
  }
}

static uint8_t byte_at(uint64_t seed, size_t i) {
  return (uint8_t)(seed + i * 13);
}

static Bytes* make_bytes(struct thread *t, uint64_t seed, size_t length) {
  Bytes *bytes = gc_allocate_pointerless_with_kind(t->mut, ALLOC_KIND_BYTES,
                                                   sizeof(Bytes) + length);
  bytes->length = length;
  for (size_t i = 0; i < length; i++)
    bytes->data[i] = byte_at(seed, i);
  return bytes;
}

static void check_bytes(Bytes *bytes, uint64_t seed, size_t length) {
  CHECK(bytes);
  CHECK(bytes->length == length);
  for (size_t i = 0; i < length; i++)
    CHECK(bytes->data[i] == byte_at(seed, i));
}

static void check_slot(struct thread *t, size_t i) {
  struct slot *slot = &t->slots[i];
  void *item = HANDLE_REF(t->table)->items[i];
  switch (slot->kind) {
  case SLOT_EMPTY:
    CHECK(!item);
    break;
  case SLOT_TREE:
    check_tree(item, slot->seed, slot->size);
    break;
  case SLOT_VEC:
    check_vec(item, slot->seed, slot->size);
    break;
  case SLOT_BYTES:
    check_bytes(item, slot->seed, slot->size);
    break;
  }
}

static void replace_slot(struct thread *t, size_t i) {
  struct slot slot = { SLOT_TREE, next_random(t), 0 };
  uint64_t choice = next_random(t) % 16;
  if (choice == 0) {
    slot.kind = SLOT_VEC;
    slot.size = random_size(t, MAX_VEC_LENGTH);
    VecHandle vec = { NULL };
    HANDLE_SET(vec, allocate_vec(t, slot.size));
    PUSH_HANDLE(t, vec);
    fill_vec(t, &vec, slot.seed);
    POP_HANDLE(t);
    set_item(t, HANDLE_REF(t->table), i, HANDLE_REF(vec));
  } else if (choice == 1) {
    slot.kind = SLOT_BYTES;
    slot.size = random_size(t, MAX_BYTES_LENGTH);
    Bytes *bytes = make_bytes(t, slot.seed, slot.size);
    set_item(t, HANDLE_REF(t->table), i, bytes);
  } else {
    slot.size = 1 + next_random(t) % MAX_TREE_DEPTH;
    Node *tree = make_tree(t, slot.seed, slot.size);
    set_item(t, HANDLE_REF(t->table), i, tree);
  }
  t->slots[i] = slot;
}

// Replace part of an entry, which may be old, with young objects that
// have the same contents.
static void renew_part_of_slot(struct thread *t, size_t i) {
  struct slot *slot = &t->slots[i];
  if (slot->kind == SLOT_VEC) {
    VecHandle vec = { HANDLE_REF(t->table)->items[i] };
    PUSH_HANDLE(t, vec);
    fill_vec(t, &vec, slot->seed);
    POP_HANDLE(t);
  } else if (slot->kind == SLOT_TREE && slot->size > 1) {
    size_t steps = next_random(t) % (slot->size - 1);
    uint64_t path = next_random(t);
    uint64_t seed = slot->seed;
    for (size_t step = 0; step <= steps; step++)
      seed = child_seed(seed, (path >> step) & 1);
    Node *child = make_tree(t, seed, slot->size - steps - 1);
    Node *parent = HANDLE_REF(t->table)->items[i];
    for (size_t step = 0; step < steps; step++)
      parent = ((path >> step) & 1) ? parent->right : parent->left;
    set_child(t, parent, (path >> steps) & 1, child);
  }
}

static uint64_t ephemeron_value_for_key(uint64_t key) {
  return mix(key ^ 0x5555);
}

static void add_ephemeron(struct thread *t, size_t i) {
  if (t->slots[i].kind != SLOT_TREE)
    return;
  if (t->ephemeron_count++ == MAX_EPHEMERONS) {
    HANDLE_SET(t->ephemerons, NULL);
    t->ephemeron_count = 1;
  }
  NodeHandle value = { NULL };
  HANDLE_SET(value,
             allocate_node(t, ephemeron_value_for_key(t->slots[i].seed)));
  PUSH_HANDLE(t, value);
  struct gc_ephemeron *ephemeron = gc_allocate_ephemeron(t->mut);
  *tag_word(gc_ref_from_heap_object(ephemeron)) =
    tag_live(ALLOC_KIND_EPHEMERON);
  POP_HANDLE(t);
  void *key = HANDLE_REF(t->table)->items[i];
  gc_ephemeron_init(t->mut, ephemeron, gc_ref_from_heap_object(key),
                    gc_ref_from_heap_object(HANDLE_REF(value)));
  gc_ephemeron_chain_push(HANDLE_LOC(t->ephemerons), ephemeron);
}

static void check_ephemerons(struct thread *t) {
  size_t count = 0;
  for (struct gc_ephemeron *e =
         gc_ephemeron_chain_head(HANDLE_LOC(t->ephemerons));
       e;
       e = gc_ephemeron_chain_next(e)) {
    Node *key = gc_ref_heap_object(gc_ephemeron_key(e));
    Node *value = gc_ref_heap_object(gc_ephemeron_value(e));
    CHECK(key);
    CHECK(value);
    CHECK(value->value == ephemeron_value_for_key(key->value));
    count++;
  }
  CHECK(count <= t->ephemeron_count);
}

static void run_until(struct thread *t, double deadline) {
  while (now() < deadline) {
    for (size_t i = 0; i < 16; i++) {
      size_t slot = next_random(t) % NSLOTS;
      uint64_t choice = next_random(t) % 8;
      if (choice < 4)
        replace_slot(t, slot);
      else if (choice < 6)
        renew_part_of_slot(t, slot);
      else if (choice < 7)
        add_ephemeron(t, slot);
      else
        check_slot(t, slot);
      gc_safepoint(t->mut);
    }
    t->iterations++;
    if (t->iterations % 64 == 0) {
      for (size_t i = 0; i < NSLOTS; i++)
        check_slot(t, i);
      check_ephemerons(t);
    }
    if (t->iterations % 4096 == 0)
      gc_collect(t->mut, GC_COLLECTION_MAJOR);
  }
  for (size_t i = 0; i < NSLOTS; i++)
    check_slot(t, i);
  check_ephemerons(t);
}

static void start_thread(struct thread *t, struct gc_mutator *mut,
                         uint64_t seed) {
  memset(t, 0, sizeof(*t));
  t->mut = mut;
  t->rng = mix(seed);
  gc_mutator_set_roots(mut, &t->roots);
  PUSH_HANDLE(t, t->table);
  PUSH_HANDLE(t, t->ephemerons);
  HANDLE_SET(t->table, allocate_vec(t, NSLOTS));
}

static void finish_thread(struct thread *t) {
  POP_HANDLE(t);
  POP_HANDLE(t);
}

struct worker {
  pthread_t thread;
  struct gc_heap *heap;
  uint64_t seed;
  double deadline;
  uint64_t iterations;
};

static void* run_worker_with_gc(struct gc_stack_addr addr, void *data) {
  struct worker *worker = data;
  struct gc_mutator *mut = gc_init_for_thread(addr, worker->heap);
  struct thread t;
  start_thread(&t, mut, worker->seed);
  run_until(&t, worker->deadline);
  finish_thread(&t);
  worker->iterations = t.iterations;
  gc_finish_for_thread(mut);
  return NULL;
}

static void* run_worker(void *data) {
  return gc_call_with_stack_addr(run_worker_with_gc, data);
}

static void* join_worker(struct gc_mutator *unused, void *data) {
  struct worker *worker = data;
  errno = pthread_join(worker->thread, NULL);
  if (errno) {
    perror("Failed to join thread");
    abort();
  }
  return NULL;
}

struct run {
  struct gc_heap *heap;
  struct gc_mutator *mut;
  struct gc_basic_stats *stats;
  double seconds;
  size_t nthreads;
};

static void* run_main_thread(struct gc_stack_addr unused, void *data) {
  struct run *run = data;
  static struct worker workers[MAX_THREAD_COUNT];
  struct thread t;
  start_thread(&t, run->mut, 0);

  double start = now();
  double end = start + run->seconds;
  uint64_t iterations = 0;
  for (uint64_t round = 1; now() < end; round++) {
    double deadline = now() + ROUND_SECONDS;
    if (deadline > end)
      deadline = end;
    for (size_t i = 1; i < run->nthreads; i++) {
      struct worker *worker = &workers[i];
      *worker = (struct worker){
        .heap = run->heap, .seed = round * MAX_THREAD_COUNT + i,
        .deadline = deadline
      };
      errno = pthread_create(&worker->thread, NULL, run_worker, worker);
      if (errno) {
        perror("Failed to create thread");
        abort();
      }
    }
    run_until(&t, deadline);
    for (size_t i = 1; i < run->nthreads; i++) {
      gc_deactivate_for_call(run->mut, join_worker, &workers[i]);
      iterations += workers[i].iterations;
    }
    printf("%.0f s: %" PRIu64 " iterations, heap size %.3f MB\n",
           now() - start, iterations + t.iterations,
           run->stats->heap_size / 1e6);
    fflush(stdout);
  }
  finish_thread(&t);
  return NULL;
}

int main(int argc, char *argv[]) {
  if (argc < 4 || 5 < argc) {
    fprintf(stderr, "usage: %s SECONDS HEAP-MB NTHREADS [GC-OPTIONS]\n",
            argv[0]);
    return 1;
  }
  struct run run = { .seconds = atof(argv[1]) };
  size_t heap_size = (size_t)atol(argv[2]) << 20;
  long nthreads = atol(argv[3]);
  if (!(run.seconds > 0)) {
    fprintf(stderr, "Failed to parse duration '%s'\n", argv[1]);
    return 1;
  }
  if (nthreads < 1 || nthreads > MAX_THREAD_COUNT) {
    fprintf(stderr, "Expected integer between 1 and %d for thread count, got '%s'\n",
            (int)MAX_THREAD_COUNT, argv[3]);
    return 1;
  }
  run.nthreads = nthreads;

  struct gc_options *options = gc_allocate_options();
  gc_options_set_int(options, GC_OPTION_HEAP_SIZE_POLICY, GC_HEAP_SIZE_FIXED);
  gc_options_set_size(options, GC_OPTION_HEAP_SIZE, heap_size);
  if (argc == 5 && !gc_options_parse_and_set_many(options, argv[4])) {
    fprintf(stderr, "Failed to set GC options: '%s'\n", argv[4]);
    return 1;
  }

  struct gc_basic_stats stats;
  if (!gc_init(options, gc_empty_stack_addr(), &run.heap, &run.mut,
               GC_BASIC_STATS, &stats)) {
    fprintf(stderr, "Failed to initialize GC\n");
    return 1;
  }
  run.stats = &stats;
  gc_call_with_stack_addr(run_main_thread, &run);

  gc_basic_stats_finish(&stats);
  gc_basic_stats_print(&stats, stdout);
  return 0;
}
