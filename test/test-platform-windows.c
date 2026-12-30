// Tests for the Windows platform layer.

#include <windows.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GC_IMPL 1
#include "gc-align.h"
#include "gc-platform.h"
#include "gc-options.h"

#define CHECK(x) do {                                                   \
    if (!(x)) {                                                         \
      fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
      exit(1);                                                          \
    }                                                                   \
  } while (0)

static void *initialized_global = &initialized_global;
static void *zeroed_global;
static volatile int stop;
static volatile LONG reloads;

struct search { uintptr_t addr; int found; };

static void find_addr(uintptr_t start, uintptr_t end, struct gc_heap *heap,
                      void *data) {
  struct search *search = data;
  if (start <= search->addr && search->addr < end)
    search->found++;
}

static void read_all(uintptr_t start, uintptr_t end, struct gc_heap *heap,
                     void *data) {
  uintptr_t sum = 0;
  for (uintptr_t p = start; p < end; p += sizeof(uintptr_t))
    sum += *(volatile uintptr_t*)p;
  *(uintptr_t*)data += sum;
}

static int is_zero(const char *p, size_t size) {
  for (size_t i = 0; i < size; i++)
    if (p[i]) return 0;
  return 1;
}

static void test_memory(void) {
  size_t page = gc_platform_page_size(), align = 4 << 20, size = 16 << 20;
  char *mem = gc_platform_acquire_memory(size, align);
  CHECK(mem && ((uintptr_t)mem & (align - 1)) == 0 && is_zero(mem, size));
  memset(mem, 1, size);
  CHECK(gc_platform_discard_memory(mem + page, page * 3));
  CHECK(mem[page - 1] == 1 && mem[page * 4] == 1);
  CHECK(is_zero(mem + page, page * 3));
  mem[page] = 2;
  // Release a tail, then the rest.
  MEMORY_BASIC_INFORMATION info;
  gc_platform_release_memory(mem + size / 2, size / 2);
  CHECK(mem[size / 2 - 1] == 1);
  CHECK(VirtualQuery(mem + size / 2, &info, sizeof(info)));
  CHECK(info.State != MEM_COMMIT);
  gc_platform_release_memory(mem, size / 2);
  CHECK(VirtualQuery(mem, &info, sizeof(info)) && info.State == MEM_FREE);

  struct gc_reservation r =
    gc_platform_reserve_memory((size_t)256 << 30, 4 << 20);
  CHECK(r.base);
  char *p = gc_platform_acquire_memory_from_reservation(r, (size_t)200 << 30,
                                                        page);
  CHECK(p && is_zero(p, page));
  CHECK(gc_platform_decommit_memory(p, page));
  gc_platform_release_reservation(r);
}

static void* check_stack(void *data) {
  int local;
  uintptr_t base = gc_platform_current_thread_stack_base();
  CHECK((uintptr_t)&local < base);
  CHECK(base - (uintptr_t)&local < 65536);
  return NULL;
}

static void test_roots(void) {
  uintptr_t addrs[] = { (uintptr_t)&initialized_global,
                        (uintptr_t)&zeroed_global };
  for (int i = 0; i < 2; i++) {
    struct search search = { addrs[i], 0 };
    gc_platform_visit_global_conservative_roots(find_addr, NULL, &search);
    CHECK(search.found == 1);
  }
}

static void* reload_library(void *data) {
  while (!stop) {
    HMODULE module = LoadLibraryA(data);
    CHECK(module);
    FreeLibrary(module);
    InterlockedIncrement(&reloads);
  }
  return NULL;
}

int main(int argc, char *argv[]) {
  pthread_t thread;
  test_memory();
  check_stack(NULL);
  CHECK(!pthread_create(&thread, NULL, check_stack, NULL));
  pthread_join(thread, NULL);
  test_roots();
  CHECK(gc_platform_processor_count() > 0);
  uint64_t start = gc_platform_monotonic_nanoseconds();
  Sleep(50);
  uint64_t elapsed = gc_platform_monotonic_nanoseconds() - start;
  CHECK(elapsed > 30000000 && elapsed < 5000000000);

  // Visit roots while another thread loads and unloads a library.
  if (argc > 1) {
    uintptr_t sum = 0;
    CHECK(!pthread_create(&thread, NULL, reload_library, argv[1]));
    for (int i = 0; i < 3000; i++)
      gc_platform_visit_global_conservative_roots(read_all, NULL, &sum);
    stop = 1;
    pthread_join(thread, NULL);
    CHECK(reloads > 0);
    printf("library reloads during visits: %ld\n", reloads);
  }
  printf("ok\n");
  return 0;
}
