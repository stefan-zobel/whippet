#ifndef GC_STACK_H
#define GC_STACK_H

#ifndef GC_IMPL
#error internal header file, not part of API
#endif

#include "gc-inline.h"
#include "gc-stack-addr.h"
#include <setjmp.h>

struct gc_stack {
  struct gc_stack_addr cold;
  struct gc_stack_addr hot;
  jmp_buf registers;
#ifdef __x86_64__
  uintptr_t frame_pointer;
#endif
};

struct gc_heap;

GC_INTERNAL void gc_stack_init(struct gc_stack *stack,
                               struct gc_stack_addr base);
GC_INTERNAL void gc_stack_capture_hot_addr(struct gc_stack *stack) GC_NEVER_INLINE;

// On Darwin, setjmp also saves the signal mask, which costs a syscall;
// we only need the callee-saved registers.
#ifdef __APPLE__
#define GC_STACK_SETJMP(buf) _setjmp(buf)
#else
#define GC_STACK_SETJMP(buf) setjmp(buf)
#endif

// In a jmp_buf, glibc mangles the frame pointer, which can hold any
// value if the code is compiled without frame pointers.
#ifdef __x86_64__
#define GC_STACK_SAVE_FRAME_POINTER(stack) \
  __asm__ volatile("movq %%rbp, %0" : "=m"((stack)->frame_pointer))
#else
#define GC_STACK_SAVE_FRAME_POINTER(stack) do {} while (0)
#endif

// Record the callee-saved registers and the extent of the stack.  This
// is a macro because the frame of the function that saves the registers
// has to stay live until the stack has been visited: that function may
// already have reused a callee-saved register, in which case the value of
// its caller is only in its frame.  Functions that call setjmp can't be
// inlined.
#define gc_stack_capture_hot(stack_)                                    \
  do {                                                                  \
    struct gc_stack *stack_to_capture = (stack_);                       \
    GC_STACK_SAVE_FRAME_POINTER(stack_to_capture);                      \
    (void) GC_STACK_SETJMP(stack_to_capture->registers);                \
    gc_stack_capture_hot_addr(stack_to_capture);                        \
  } while (0)

GC_INTERNAL void gc_stack_visit(struct gc_stack *stack,
                                void (*visit)(uintptr_t low, uintptr_t high,
                                              struct gc_heap *heap,
                                              void *data),
                                struct gc_heap *heap,
                                void *data);

#endif // GC_STACK_H
