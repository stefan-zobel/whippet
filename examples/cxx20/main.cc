// A tiny runtime in C++20 on top of Whippet.  Several threads build lists,
// update them, and check them, while creating a lot of garbage.
//
// The collector moves objects and only sees roots that it knows about, so
// a pointer to an object must be in a Rooted when anything allocates.  In
// particular, don't keep such pointers in standard containers.  Objects
// have no destructors.  Exceptions must not leave a function that Whippet
// calls.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>
#include <type_traits>
#include <vector>

#include "gc-api.h"
#include "gc-allocate.h"
#include "gc-barrier.h"
#include "gc-null-event-listener.h"
#include "gc-safepoint.h"
#include "../../benchmarks/simple-roots-types.h"
#include "objects.h"

namespace {

// A thread's connection to the heap.
class Mutator {
public:
  explicit Mutator(gc_mutator *mut) : mut_(mut) {
    gc_mutator_set_roots(mut, &roots_);
  }
  Mutator(const Mutator&) = delete;
  Mutator& operator=(const Mutator&) = delete;

  gc_mutator* get() const { return mut_; }
  handle*& roots() { return roots_.roots; }

private:
  gc_mutator *mut_;
  gc_mutator_roots roots_{};
};

// Keeps an object alive, and follows it if it moves.  Only for local
// variables, as the last one created must be the first one destroyed.
template <typename T>
class Rooted {
public:
  Rooted(Mutator &mut, T *obj) : mut_(mut), handle_{obj, mut.roots()} {
    mut_.roots() = &handle_;
  }
  ~Rooted() { mut_.roots() = handle_.next; }
  Rooted(const Rooted&) = delete;
  Rooted& operator=(const Rooted&) = delete;

  Rooted& operator=(T *obj) { handle_.v = obj; return *this; }
  T* get() const { return static_cast<T*>(handle_.v); }
  T* operator->() const { return get(); }

private:
  Mutator &mut_;
  handle handle_;
};

template <typename T>
T* allocate(Mutator &mut, alloc_kind kind, gc_allocation_kind gc_kind) {
  static_assert(std::is_trivially_destructible_v<T>);
  void *mem = gc_allocate(mut.get(), sizeof(T), gc_kind);
  T *obj = new (mem) T{};
  obj->header.tag = tag_live(kind);
  return obj;
}

Integer* make_integer(Mutator &mut, std::int64_t value) {
  auto *obj = allocate<Integer>(mut, ALLOC_KIND_INTEGER,
                                GC_ALLOCATION_TAGGED_POINTERLESS);
  obj->value = value;
  return obj;
}

Pair* make_pair(Mutator &mut, const Rooted<Integer> &first,
                const Rooted<Pair> &second) {
  auto *obj = allocate<Pair>(mut, ALLOC_KIND_PAIR, GC_ALLOCATION_TAGGED);
  // A new object needs no write barrier.
  obj->first = first.get();
  obj->second = second.get();
  return obj;
}

void set_first(Mutator &mut, Pair *pair, Integer *value) {
  gc_write_barrier(mut.get(), gc_ref_from_heap_object(pair), sizeof(Pair),
                   gc_edge(&pair->first), gc_ref_from_heap_object(value));
  pair->first = value;
}

void check(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "check failed: %s\n", what);
    std::abort();
  }
}

void run(Mutator &mut) {
  constexpr std::int64_t length = 10000;
  constexpr std::int64_t rounds = 200;

  Rooted<Pair> list(mut, nullptr);
  for (std::int64_t i = 0; i < length; i++) {
    Rooted<Integer> value(mut, make_integer(mut, i));
    list = make_pair(mut, value, list);
  }

  for (std::int64_t round = 1; round <= rounds; round++) {
    // Store new objects into old ones.
    Rooted<Pair> pair(mut, list.get());
    for (std::int64_t i = length - 1; i >= 0; i--) {
      Integer *value = make_integer(mut, i + round);
      set_first(mut, pair.get(), value);
      pair = static_cast<Pair*>(pair->second);
      gc_safepoint(mut.get());
    }
    check(!pair.get(), "length of the list");

    std::int64_t sum = 0;
    for (auto *p = list.get(); p; p = static_cast<Pair*>(p->second))
      sum += static_cast<Integer*>(p->first)->value;
    check(sum == length * (length - 1) / 2 + length * round,
          "sum of the list");
  }
}

void run_thread(gc_heap *heap) {
  gc_call_with_stack_addr([](struct gc_stack_addr base, void *data) -> void* {
    gc_mutator *raw = gc_init_for_thread(base, static_cast<gc_heap*>(data));
    {
      Mutator mut(raw);
      run(mut);
    }
    gc_finish_for_thread(raw);
    return nullptr;
  }, heap);
}

} // namespace

int main() {
  gc_options *options = gc_allocate_options();
  gc_options_set_int(options, GC_OPTION_HEAP_SIZE_POLICY,
                     GC_HEAP_SIZE_GROWABLE);
  gc_options_set_size(options, GC_OPTION_HEAP_SIZE, 16 * 1024 * 1024);

  gc_heap *heap;
  gc_mutator *raw;
  if (!gc_init(options, gc_empty_stack_addr(), &heap, &raw,
               GC_NULL_EVENT_LISTENER, nullptr)) {
    std::fprintf(stderr, "failed to initialize the heap\n");
    return 1;
  }

  Mutator mut(raw);
  std::vector<std::thread> threads;
  for (int i = 0; i < 3; i++)
    threads.emplace_back(run_thread, heap);
  run(mut);

  // Let the other threads collect while this one waits.
  gc_deactivate_for_call(raw, [](gc_mutator*, void *data) -> void* {
    for (auto &thread : *static_cast<std::vector<std::thread>*>(data))
      thread.join();
    return nullptr;
  }, &threads);

  std::printf("allocated %.1f MB\n", gc_allocation_counter(heap) / 1e6);
  return 0;
}
