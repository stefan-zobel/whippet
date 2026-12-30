// Tests for the platform layer, gc-platform.h.
//
// Usage: test-platform [LIBRARY], where LIBRARY is a shared library to
// load and unload while visiting global roots.

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GC_IMPL 1
#include "gc-atomics.h"
#include "gc-platform.h"

#define CHECK(x) do {                                                   \
    if (!(x)) {                                                         \
      fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
      exit(1);                                                          \
    }                                                                   \
  } while (0)

#define VISIT_COUNT 1000

static void *initialized_global = &initialized_global;
static void *zeroed_global;
static int stop;
static size_t reload_count;

static void* load_library(const char *name) {
#ifdef _WIN32
  return (void*)LoadLibraryA(name);
#else
  void *library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
  if (!library)
    fprintf(stderr, "%s\n", dlerror());
  return library;
#endif
}

static int unload_library(void *library) {
#ifdef _WIN32
  return FreeLibrary((HMODULE)library) != 0;
#else
  return dlclose(library) == 0;
#endif
}

static int is_zero(const char *p, size_t size) {
  for (size_t i = 0; i < size; i++)
    if (p[i])
      return 0;
  return 1;
}

static void test_acquire(void) {
  size_t alignment = 4 << 20, size = 16 << 20;
  char *mem = gc_platform_acquire_memory(size, alignment);
  CHECK(mem);
  CHECK(((uintptr_t)mem & (alignment - 1)) == 0);
  CHECK(is_zero(mem, size));
  memset(mem, 1, size);
  gc_platform_release_memory(mem, size);
}

static void test_discard(void) {
  size_t page = gc_platform_page_size();
  char *mem = gc_platform_acquire_memory(page * 8, 0);
  CHECK(mem);
  memset(mem, 1, page * 8);
  CHECK(gc_platform_discard_memory(mem + page, page * 3));
  // Only the discarded pages are zeroed, and they are still writable.
  CHECK(mem[page - 1] == 1);
  CHECK(is_zero(mem + page, page * 3));
  CHECK(mem[page * 4] == 1);
  memset(mem + page, 2, page * 3);
  gc_platform_release_memory(mem, page * 8);
}

// The semi-space collector releases the tail of a mapping when it shrinks
// the heap.
static void test_release_tail(void) {
  size_t size = 16 << 20;
  char *mem = gc_platform_acquire_memory(size, 0);
  CHECK(mem);
  memset(mem, 1, size);
  gc_platform_release_memory(mem + size / 2, size / 2);
  CHECK(mem[0] == 1);
  CHECK(mem[size / 2 - 1] == 1);
#ifdef _WIN32
  MEMORY_BASIC_INFORMATION info;
  CHECK(VirtualQuery(mem + size / 2, &info, sizeof(info)));
  CHECK(info.State != MEM_COMMIT);
#endif
  gc_platform_release_memory(mem, size / 2);
#ifdef _WIN32
  CHECK(VirtualQuery(mem, &info, sizeof(info)));
  CHECK(info.State == MEM_FREE);
#endif
}

static void test_reservation(void) {
  size_t page = gc_platform_page_size();
  size_t alignment = 4 << 20;
  size_t size = (size_t)(sizeof(void*) > 4 ? 65536 : 64) << 20;
  struct gc_reservation reservation =
    gc_platform_reserve_memory(size, alignment);
  CHECK(reservation.base);
  CHECK((reservation.base & (alignment - 1)) == 0);
  CHECK(reservation.size == size);
  size_t offset = size - page;
  char *mem =
    gc_platform_acquire_memory_from_reservation(reservation, offset, page);
  CHECK(mem == (char*)reservation.base + offset);
  CHECK(is_zero(mem, page));
  memset(mem, 1, page);
  CHECK(gc_platform_decommit_memory(mem, page));
  mem = gc_platform_acquire_memory_from_reservation(reservation, offset, page);
  CHECK(mem);
  CHECK(is_zero(mem, page));
  gc_platform_release_reservation(reservation);
}

static void* check_stack_base(void *unused) {
  int local;
  uintptr_t hot = (uintptr_t)&local;
  uintptr_t base = gc_platform_current_thread_stack_base();
  CHECK(hot < base);
  // There are only a few frames between here and the base, but for the
  // main thread the environment may also be there.
  CHECK(base - hot < (1 << 20));
  return NULL;
}

static void test_stack_base(void) {
  pthread_t thread;
  check_stack_base(NULL);
  CHECK(!pthread_create(&thread, NULL, check_stack_base, NULL));
  CHECK(!pthread_join(thread, NULL));
}

struct search {
  uintptr_t addr;
  size_t found;
};

static void find_address(uintptr_t start, uintptr_t end, struct gc_heap *heap,
                         void *data) {
  struct search *search = data;
  if (start <= search->addr && search->addr < end)
    search->found++;
}

static size_t count_ranges_containing(void *addr) {
  struct search search = { (uintptr_t)addr, 0 };
  gc_platform_visit_global_conservative_roots(find_address, NULL, &search);
  return search.found;
}

static void test_global_roots(void) {
  CHECK(count_ranges_containing(&initialized_global) == 1);
  CHECK(count_ranges_containing(&zeroed_global) == 1);
}

static void read_range(uintptr_t start, uintptr_t end, struct gc_heap *heap,
                       void *data) {
  uintptr_t sum = 0;
  for (uintptr_t addr = start; addr < end; addr += sizeof(uintptr_t))
    sum += *(volatile uintptr_t*)addr;
  *(uintptr_t*)data += sum;
}

static void* reload_library(void *name) {
  while (!gc_atomic_load(&stop)) {
    void *library = load_library(name);
    CHECK(library);
    CHECK(unload_library(library));
    gc_atomic_fetch_add(&reload_count, 1);
  }
  return NULL;
}

// A library's data must stay mapped while we visit it, even if another
// thread unloads the library.
static void test_unload_during_visit(char *name) {
  pthread_t thread;
  uintptr_t sum = 0;
  CHECK(!pthread_create(&thread, NULL, reload_library, name));
  while (!gc_atomic_load(&reload_count))
    usleep(1000);
  for (size_t i = 0; i < VISIT_COUNT; i++)
    gc_platform_visit_global_conservative_roots(read_range, NULL, &sum);
  gc_atomic_store(&stop, 1);
  CHECK(!pthread_join(thread, NULL));
  printf("library reloads: %zu\n", reload_count);
}

static void test_clock(void) {
  uint64_t start = gc_platform_monotonic_nanoseconds();
  usleep(50 * 1000);
  uint64_t elapsed = gc_platform_monotonic_nanoseconds() - start;
  // Allow for coarse timers and for busy machines.
  CHECK(elapsed > 30 * 1000 * 1000);
  CHECK(elapsed < (uint64_t)30 * 1000 * 1000 * 1000);
}

int main(int argc, char *argv[]) {
  gc_platform_init();
  CHECK(gc_platform_processor_count() > 0);
  test_acquire();
  test_discard();
  test_release_tail();
  test_reservation();
  test_stack_base();
  test_global_roots();
  test_clock();
  if (argc > 1)
    test_unload_during_visit(argv[1]);
  printf("ok\n");
  return 0;
}
