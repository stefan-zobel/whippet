TESTS = quads mt-gcbench ephemerons finalizers lospace stress
COLLECTORS = \
	bdw \
	semi \
	\
	pcc \
	generational-pcc \
	\
	mmc \
	stack-conservative-mmc \
	heap-conservative-mmc \
	\
	parallel-mmc \
	stack-conservative-parallel-mmc \
	heap-conservative-parallel-mmc \
	\
	generational-mmc \
	stack-conservative-generational-mmc \
	heap-conservative-generational-mmc \
	\
	parallel-generational-mmc \
	stack-conservative-parallel-generational-mmc \
	heap-conservative-parallel-generational-mmc

DEFAULT_BUILD := opt

BUILD_CFLAGS_opt      = -O2 -g
BUILD_CFLAGS_optdebug = -Og -g
BUILD_CFLAGS_debug    = -O0 -g

BUILD_CPPFLAGS_opt      = -DNDEBUG
BUILD_CPPFLAGS_optdebug = -DGC_DEBUG=1
BUILD_CPPFLAGS_debug    = -DGC_DEBUG=1

BUILD_CFLAGS = $(BUILD_CFLAGS_$(or $(BUILD),$(DEFAULT_BUILD)))
BUILD_CPPFLAGS = $(BUILD_CPPFLAGS_$(or $(BUILD),$(DEFAULT_BUILD)))

USE_LTTNG_0 :=
USE_LTTNG_1 := 1
USE_LTTNG := $(shell pkg-config --exists lttng-ust && echo 1 || echo 0)
LTTNG_CPPFLAGS := $(if $(USE_LTTNG_$(USE_LTTNG)), $(shell pkg-config --cflags lttng-ust),)
LTTNG_LIBS := $(if $(USE_LTTNG_$(USE_LTTNG)), $(shell pkg-config --libs lttng-ust),)
TRACEPOINT_CPPFLAGS = $(if $(USE_LTTNG_$(USE_LTTNG)),$(LTTNG_CPPFLAGS) -DGC_TRACEPOINT_LTTNG=1,)
TRACEPOINT_LIBS = $(LTTNG_LIBS)

LTO_CFLAGS_GCC_0 :=
LTO_CFLAGS_GCC_1 := -flto -fno-fat-lto-objects
LTO_LDFLAGS_GCC_0 :=
LTO_LDFLAGS_GCC_1 := -flto=auto

LTO_CFLAGS_CLANG_0 :=
LTO_CFLAGS_CLANG_1 := -flto=thin
LTO_LDFLAGS_CLANG_0 :=
LTO_LDFLAGS_CLANG_1 := -flto=thin

CC       = gcc
GCC      = $(if $(findstring gcc,$(shell $(CC) --version)),1,0)
CLANG    = $(if $(findstring clang,$(shell $(CC) --version)),1,0)
LTO_CFLAGS = $(LTO_CFLAGS_GCC_$(GCC)) $(LTO_CFLAGS_CLANG_$(CLANG))
LTO_LDFLAGS = $(LTO_LDFLAGS_GCC_$(GCC)) $(LTO_LDFLAGS_CLANG_$(CLANG))
CFLAGS   = -Wall $(LTO_CFLAGS) -fno-strict-aliasing -fvisibility=hidden -Wno-unused -Wno-gnu-folding-constant $(BUILD_CFLAGS)
CPPFLAGS = -Iapi $(TRACEPOINT_CPPFLAGS) $(BUILD_CPPFLAGS)
LDFLAGS  = -lpthread $(LTO_LDFLAGS) $(TRACEPOINT_LIBS)
DEPFLAGS = -MMD -MP -MF $(@:obj/%.o=.deps/%.d)
COMPILE  = $(CC) $(CFLAGS) $(CPPFLAGS) $(DEPFLAGS) -o $@
LINK     = $(CC) $(LDFLAGS) -o $@
UNAME := $(shell uname -s)
PLATFORM = $(if $(filter Windows_NT,$(OS)),windows,$(if $(filter Darwin,$(UNAME)),darwin,gnu-linux))
POSIX_OBJ = $(if $(filter windows,$(PLATFORM)),,obj/gc-platform-posix.o)

ALL_TESTS = $(foreach COLLECTOR,$(COLLECTORS),$(addsuffix .$(COLLECTOR),$(TESTS)))

all: $(ALL_TESTS:%=bin/%)
.deps obj bin: ; mkdir -p $@

include $(wildcard .deps/*)

obj/gc-platform.o: src/gc-platform-$(PLATFORM).c | .deps obj
	$(COMPILE) -c $<
obj/gc-platform-posix.o: src/gc-platform-posix.c | .deps obj
	$(COMPILE) -c $<
obj/gc-stack.o: src/gc-stack.c | .deps obj
	$(COMPILE) -c $<
obj/gc-options.o: src/gc-options.c | .deps obj
	$(COMPILE) -c $<
obj/gc-tracepoint.o: src/gc-tracepoint.c | .deps obj
	$(COMPILE) -c $<
obj/%.gc-ephemeron.o: src/gc-ephemeron.c | .deps obj
	$(COMPILE) -DGC_EMBEDDER=\"../benchmarks/$*-embedder.h\" -c $<
obj/%.gc-finalizer.o: src/gc-finalizer.c | .deps obj
	$(COMPILE) -DGC_EMBEDDER=\"../benchmarks/$*-embedder.h\" -c $<

GC_STEM_bdw   	   = bdw
GC_CPPFLAGS_bdw    = -DGC_CONSERVATIVE_ROOTS=1 -DGC_CONSERVATIVE_TRACE=1
GC_IMPL_CFLAGS_bdw = `pkg-config --cflags bdw-gc`
GC_LIBS_bdw        = `pkg-config --libs bdw-gc` -lm

GC_STEM_semi       = semi
GC_CPPFLAGS_semi   = -DGC_PRECISE_ROOTS=1
GC_LIBS_semi       = -lm

GC_STEM_pcc        = pcc
GC_CPPFLAGS_pcc    = -DGC_PRECISE_ROOTS=1 -DGC_PARALLEL=1
GC_LIBS_pcc        = -lm

GC_STEM_generational_pcc   = $(GC_STEM_pcc)
GC_CPPFLAGS_generational_pcc = $(GC_CPPFLAGS_pcc) -DGC_GENERATIONAL=1
GC_LIBS_generational_pcc   = $(GC_LIBS_pcc)

define mmc_variant
GC_STEM_$(1)       = mmc
GC_CPPFLAGS_$(1)   = $(2)
GC_LIBS_$(1)       = -lm
endef

define generational_mmc_variants
$(call mmc_variant,$(1)mmc,$(2))
$(call mmc_variant,$(1)generational_mmc,$(2) -DGC_GENERATIONAL=1)
endef

define parallel_mmc_variants
$(call generational_mmc_variants,$(1),$(2))
$(call generational_mmc_variants,$(1)parallel_,$(2) -DGC_PARALLEL=1)
endef

define trace_mmc_variants
$(call parallel_mmc_variants,,-DGC_PRECISE_ROOTS=1)
$(call parallel_mmc_variants,stack_conservative_,-DGC_CONSERVATIVE_ROOTS=1)
$(call parallel_mmc_variants,heap_conservative_,-DGC_CONSERVATIVE_ROOTS=1 -DGC_CONSERVATIVE_TRACE=1)
endef

$(eval $(call trace_mmc_variants))

# $(1) is the benchmark, $(2) is the collector configuration
make_gc_var    = $$($(1)$(subst -,_,$(2)))
gc_impl        = $(call make_gc_var,GC_STEM_,$(1)).c
gc_attrs       = $(call make_gc_var,GC_STEM_,$(1))-attrs.h
gc_cppflags    = $(call make_gc_var,GC_CPPFLAGS_,$(1))
gc_cppflags    += -DGC_ATTRS=\"../api/$(call gc_attrs,$(1))\"
gc_impl_cflags = $(call make_gc_var,GC_IMPL_CFLAGS_,$(1))
gc_libs        = $(call make_gc_var,GC_LIBS_,$(1))
define benchmark_template
obj/$(1).$(2).gc.o: src/$(call gc_impl,$(2)) | .deps obj
	$$(COMPILE) $(call gc_cppflags,$(2)) $(call gc_impl_cflags,$(2)) -DGC_EMBEDDER=\"../benchmarks/$(1)-embedder.h\" -c $$<
obj/$(1).$(2).o: benchmarks/$(1).c | .deps obj
	$$(COMPILE) $(call gc_cppflags,$(2)) -c $$<
bin/$(1).$(2): obj/$(1).$(2).gc.o obj/$(1).$(2).o obj/gc-stack.o obj/gc-options.o obj/gc-platform.o $$(POSIX_OBJ) obj/gc-tracepoint.o obj/$(1).gc-ephemeron.o obj/$(1).gc-finalizer.o | bin
	$$(LINK) $$^ $(call gc_libs,$(2)) -lpthread
endef

$(foreach BENCHMARK,$(TESTS),\
  $(foreach COLLECTOR,$(COLLECTORS),\
    $(eval $(call benchmark_template,$(BENCHMARK),$(COLLECTOR)))))

# Tests.  "make check" runs the unit tests, and each benchmark with each
# collector in CHECK_COLLECTORS.  It runs those in RESIZE_TESTS again with
# heaps that start small and resize.  Add BUILD=optdebug to enable
# assertions.
CHECK_COLLECTORS ?= $(filter-out bdw,$(COLLECTORS))
CHECK_THREADS    ?= 4
CHECK_TIMEOUT    ?= 300

# The semi-space collector only supports one mutator thread.
check_threads         = $(if $(filter semi,$(1)),1,$(CHECK_THREADS))
CHECK_ARGS_quads      = 8 4
CHECK_ARGS_mt-gcbench = 4 $(call check_threads,$(1))
CHECK_ARGS_ephemerons = 20000000 4 $(call check_threads,$(1))
CHECK_ARGS_finalizers = 20000000 4 $(call check_threads,$(1))
CHECK_ARGS_lospace    = 1500 256
CHECK_ARGS_stress     = 2 200 $(call check_threads,$(1))

RESIZE_TESTS    = quads mt-gcbench lospace stress
RESIZE_POLICIES = growable adaptive
resize_options  = heap-size-policy=$(1),heap-size=8000000

# "make check-stress" takes about STRESS_SECONDS for each collector in
# STRESS_COLLECTORS and policy in STRESS_POLICIES.
STRESS_COLLECTORS ?= parallel-mmc generational-mmc parallel-generational-mmc \
	stack-conservative-parallel-generational-mmc
STRESS_POLICIES   ?= fixed $(RESIZE_POLICIES)
STRESS_SECONDS    ?= 300
STRESS_THREADS    ?= 4
STRESS_HEAP_MB    ?= 200

RUN_TEST = @sh test/run-test.sh $(@:check-%=%) $(CHECK_TIMEOUT) $(@:check-%=obj/%.log)

UNIT_TESTS        = test-address-map test-address-set test-platform
EXE               = $(if $(filter windows,$(PLATFORM)),.exe,)
UNIT_TEST_CFLAGS  = -Wall $(BUILD_CFLAGS)
UNIT_TEST_LIBS    = -lpthread $(if $(filter windows,$(PLATFORM)),,-ldl)
PLATFORM_SOURCES  = src/gc-platform-$(PLATFORM).c $(if $(filter windows,$(PLATFORM)),,src/gc-platform-posix.c)

# These two take minutes without optimization.
bin/test-address-%$(EXE): test/test-address-%.c src/address-%.h src/address-hash.h | bin
	$(CC) -Wall -O2 -g -DGC_IMPL=1 -Iapi -Isrc -o $@ $<
bin/test-platform$(EXE): test/test-platform.c $(PLATFORM_SOURCES) src/gc-platform.h | bin
	$(CC) $(UNIT_TEST_CFLAGS) $(BUILD_CPPFLAGS) -Iapi -Isrc -o $@ $(filter %.c,$^) $(UNIT_TEST_LIBS)
bin/unload-library.so: test/unload-library.c | bin
	$(CC) $(UNIT_TEST_CFLAGS) -fPIC -shared -o $@ $<

check-test-address-map check-test-address-set: check-%: bin/%$(EXE) | obj
	$(RUN_TEST) $<
check-test-platform: bin/test-platform$(EXE) bin/unload-library.so | obj
	$(RUN_TEST) $^

define check_template
check-$(1).$(2): bin/$(1).$(2) | obj
	$$(RUN_TEST) $$< $(call CHECK_ARGS_$(1),$(2))
endef

$(foreach BENCHMARK,$(TESTS),\
  $(foreach COLLECTOR,$(CHECK_COLLECTORS),\
    $(eval $(call check_template,$(BENCHMARK),$(COLLECTOR)))))

define check_resize_template
check-$(1).$(2).$(3): bin/$(1).$(2) | obj
	$$(RUN_TEST) $$< $(call CHECK_ARGS_$(1),$(2)) $(call resize_options,$(3))
endef

$(foreach BENCHMARK,$(RESIZE_TESTS),\
  $(foreach COLLECTOR,$(CHECK_COLLECTORS),\
    $(foreach POLICY,$(RESIZE_POLICIES),\
      $(eval $(call check_resize_template,$(BENCHMARK),$(COLLECTOR),$(POLICY))))))

define check_stress_template
check-stress-$(1).$(2): CHECK_TIMEOUT = $$$$(($(STRESS_SECONDS) + 300))
check-stress-$(1).$(2): bin/stress.$(1) | obj
	$$(RUN_TEST) $$< $(STRESS_SECONDS) $(STRESS_HEAP_MB) $(STRESS_THREADS) \
	  $(if $(filter fixed,$(2)),,$(call resize_options,$(2)))
endef

$(foreach COLLECTOR,$(STRESS_COLLECTORS),\
  $(foreach POLICY,$(STRESS_POLICIES),\
    $(eval $(call check_stress_template,$(COLLECTOR),$(POLICY)))))

CHECK_BENCHMARKS = $(foreach COLLECTOR,$(CHECK_COLLECTORS),$(addsuffix .$(COLLECTOR),$(TESTS)))
# FIXME: The semi-space collector does not account for a large object that
# it allocates after a collection, and so fails to grow the heap enough.
CHECK_RESIZE     = $(filter-out lospace.semi.%,$(foreach POLICY,$(RESIZE_POLICIES),$(foreach COLLECTOR,$(CHECK_COLLECTORS),$(RESIZE_TESTS:%=%.$(COLLECTOR).$(POLICY)))))
CHECK_STRESS     = $(foreach COLLECTOR,$(STRESS_COLLECTORS),$(STRESS_POLICIES:%=stress-$(COLLECTOR).%))

check-programs: $(UNIT_TESTS:%=bin/%$(EXE)) bin/unload-library.so $(CHECK_BENCHMARKS:%=bin/%)
check-unit: $(UNIT_TESTS:%=check-%)
check-benchmarks: $(CHECK_BENCHMARKS:%=check-%)
check-resize: $(CHECK_RESIZE:%=check-%)
check: check-unit check-benchmarks check-resize
check-stress: $(CHECK_STRESS:%=check-%)

.PHONY: all clean check check-programs check-unit check-benchmarks
.PHONY: check-resize check-stress
.PHONY: $(UNIT_TESTS:%=check-%) $(CHECK_BENCHMARKS:%=check-%)
.PHONY: $(CHECK_RESIZE:%=check-%) $(CHECK_STRESS:%=check-%)

.PRECIOUS: $(ALL_TESTS) $(OBJS)

clean:
	rm -f $(ALL_TESTS)
	rm -rf .deps obj bin

# Clear some of the default rules.
.SUFFIXES:
.SECONDARY:
%.c:;
Makefile:;
