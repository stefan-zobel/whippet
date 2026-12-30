// Platform support for 64-bit Windows, built with mingw-w64 and
// winpthreads.

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>

#define GC_IMPL 1

#include "debug.h"
#include "gc-align.h"
#include "gc-assert.h"
#include "gc-platform.h"

#if !defined(_WIN64)
#error Only 64-bit Windows is supported
#endif

// VirtualAlloc places reservations at multiples of this size.
#define ALLOCATION_GRANULARITY ((size_t)64 * 1024)

static void report_error(const char *what) {
  fprintf(stderr, "%s: Windows error %lu\n", what, GetLastError());
}

void gc_platform_init(void) {
  // Nothing to do.
}

uintptr_t gc_platform_current_thread_stack_base(void) {
  ULONG_PTR low, high;
  GetCurrentThreadStackLimits(&low, &high);
  return high;
}

// Visit the committed, writable parts of [START,END).  Page protections
// can differ from what the section header says, so ask the system.
static void visit_writable_pages(uintptr_t start, uintptr_t end,
                                 gc_global_root_visitor visit,
                                 struct gc_heap *heap, void *data) {
  const DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY
    | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  while (start < end) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery((void*)start, &info, sizeof(info)))
      return;
    uintptr_t next = (uintptr_t)info.BaseAddress + info.RegionSize;
    if (next > end)
      next = end;
    if (info.State == MEM_COMMIT && (info.Protect & writable)
        && !(info.Protect & PAGE_GUARD)) {
      uintptr_t low = align_up(start, sizeof(void*));
      uintptr_t high = align_down(next, sizeof(void*));
      if (low < high) {
        DEBUG("found global roots: [%p,%p)\n", (void*)low, (void*)high);
        visit(low, high, heap, data);
      }
    }
    start = next;
  }
}

// FIXME: These calls take the loader lock.  If a mutator that holds the
// loader lock (for example in DllMain) waits for a collection, this
// deadlocks.
void gc_platform_visit_global_conservative_roots(gc_global_root_visitor visit,
                                                 struct gc_heap *heap,
                                                 void *data) {
  HMODULE *modules = NULL;
  DWORD capacity = 0, needed = 0;
  do {
    capacity = needed + 64 * sizeof(HMODULE);
    free(modules);
    modules = malloc(capacity);
    if (!modules
        || !K32EnumProcessModules(GetCurrentProcess(), modules, capacity,
                                  &needed)) {
      report_error("failed to enumerate modules");
      GC_CRASH();
    }
  } while (needed > capacity);

  for (size_t i = 0; i < needed / sizeof(HMODULE); i++) {
    // Take a reference, so that the module stays mapped during the visit.
    HMODULE module;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            (LPCWSTR)modules[i], &module))
      continue; // Unloaded in the meantime.
    uintptr_t base = (uintptr_t)module;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER*)base;
    const IMAGE_NT_HEADERS *nt =
      (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    for (size_t j = 0; j < nt->FileHeader.NumberOfSections; j++, section++) {
      if (!(section->Characteristics & IMAGE_SCN_MEM_WRITE))
        continue;
      uintptr_t start = base + section->VirtualAddress;
      visit_writable_pages(start, start + section->Misc.VirtualSize,
                           visit, heap, data);
    }
    FreeLibrary(module);
  }
  free(modules);
}

int gc_platform_processor_count(void) {
  DWORD_PTR process_mask, system_mask;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask)
      || !process_mask)
    return 1;
  return __builtin_popcountll(process_mask);
}

uint64_t gc_platform_monotonic_nanoseconds(void) {
  LARGE_INTEGER frequency, counter;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&counter);
  uint64_t hz = frequency.QuadPart;
  uint64_t ticks = counter.QuadPart;
  uint64_t ns_per_sec = 1000000000;
  // Split the computation to avoid overflow.
  return ticks / hz * ns_per_sec + ticks % hz * ns_per_sec / hz;
}

size_t gc_platform_page_size(void) {
  SYSTEM_INFO info;
  GetSystemInfo(&info);
  return info.dwPageSize;
}

struct gc_reservation gc_platform_reserve_memory(size_t size,
                                                 size_t alignment) {
  GC_ASSERT_EQ(size, align_down(size, gc_platform_page_size()));
  GC_ASSERT_EQ(alignment & (alignment - 1), 0);

  if (alignment <= ALLOCATION_GRANULARITY) {
    void *mem = VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
    return (struct gc_reservation){(uintptr_t)mem, mem ? size : 0};
  }

  // Windows cannot trim a reservation.  Instead find a gap that is big
  // enough, release it, and reserve its aligned part.  Another thread may
  // take the gap in between, so retry a few times.
  for (int attempt = 0; attempt < 100; attempt++) {
    void *gap = VirtualAlloc(NULL, size + alignment, MEM_RESERVE,
                             PAGE_NOACCESS);
    if (!gap)
      break;
    uintptr_t base = align_up((uintptr_t)gap, alignment);
    VirtualFree(gap, 0, MEM_RELEASE);
    if (VirtualAlloc((void*)base, size, MEM_RESERVE, PAGE_NOACCESS))
      return (struct gc_reservation){base, size};
  }
  return (struct gc_reservation){0, 0};
}

void*
gc_platform_acquire_memory_from_reservation(struct gc_reservation reservation,
                                            size_t offset, size_t size) {
  GC_ASSERT_EQ(size, align_down(size, gc_platform_page_size()));
  GC_ASSERT(size <= reservation.size);
  GC_ASSERT(offset <= reservation.size - size);

  void *mem = VirtualAlloc((void*)(reservation.base + offset), size,
                           MEM_COMMIT, PAGE_READWRITE);
  if (!mem)
    report_error("failed to commit memory");
  return mem;
}

void gc_platform_release_reservation(struct gc_reservation reservation) {
  if (!VirtualFree((void*)reservation.base, 0, MEM_RELEASE))
    report_error("failed to release reservation");
}

void* gc_platform_acquire_memory(size_t size, size_t alignment) {
  struct gc_reservation reservation =
    gc_platform_reserve_memory(size, alignment);
  if (!reservation.base) {
    report_error("failed to reserve address space");
    GC_CRASH();
  }
  void *mem = gc_platform_acquire_memory_from_reservation(reservation, 0, size);
  if (!mem)
    gc_platform_release_reservation(reservation);
  return mem;
}

int gc_platform_decommit_memory(void *ptr, size_t size) {
  // For VirtualFree, a size of zero would mean the whole reservation.
  if (!size || VirtualFree(ptr, size, MEM_DECOMMIT))
    return 1;
  report_error("failed to decommit memory");
  return 0;
}

// Windows can only release a reservation as a whole.  Releasing from the
// start of a reservation releases all of it: callers only do so once any
// tail has been released.  Releasing just a tail decommits its memory, but
// its address space stays reserved until the rest is released.
void gc_platform_release_memory(void *ptr, size_t size) {
  MEMORY_BASIC_INFORMATION info;
  if (!VirtualQuery(ptr, &info, sizeof(info)))
    report_error("failed to query memory");
  else if (info.AllocationBase != ptr)
    gc_platform_decommit_memory(ptr, size);
  else if (!VirtualFree(ptr, 0, MEM_RELEASE))
    report_error("failed to release memory");
}

int gc_platform_populate_memory(void *ptr, size_t size) {
  WIN32_MEMORY_RANGE_ENTRY range = { ptr, size };
  if (PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0))
    return 1;
  report_error("failed to populate memory");
  return 0;
}

// Callers rely on discarded memory reading back as zero.  MEM_RESET does
// not guarantee that, so decommit the range and commit it again.
int gc_platform_discard_memory(void *ptr, size_t size) {
  if (!size)
    return 1;
  if (!gc_platform_decommit_memory(ptr, size))
    return 0;
  if (VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE))
    return 1;
  // Callers may go on to use the memory, which is now inaccessible.
  report_error("failed to recommit discarded memory");
  GC_CRASH();
}
