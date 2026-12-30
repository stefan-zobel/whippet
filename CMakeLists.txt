# CMake support, mainly for Clang in Visual Studio.  To embed Whippet:
#
#   add_subdirectory(whippet)
#   whippet_add_library(my-gc COLLECTOR parallel-generational-mmc
#                       EMBEDDER ${CMAKE_CURRENT_SOURCE_DIR}/my-embedder.h)
#   target_link_libraries(my-runtime PRIVATE my-gc)
#
# The Makefile remains the primary way to build the benchmarks.

cmake_minimum_required(VERSION 3.21)
project(whippet LANGUAGES C CXX)

if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  message(FATAL_ERROR "Whippet needs Clang or GCC.  With Visual Studio, "
                      "configure with -T ClangCL.")
endif()

set(WHIPPET_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(WHIPPET_COLLECTORS semi pcc generational-pcc)
foreach(roots "" stack-conservative- heap-conservative-)
  foreach(parallel "" parallel-)
    foreach(generational "" generational-)
      list(APPEND WHIPPET_COLLECTORS ${roots}${parallel}${generational}mmc)
    endforeach()
  endforeach()
endforeach()

# Add a static library with the collector COLLECTOR, specialized for the
# object model in the header EMBEDDER.  Targets that link to it get the
# definitions that the API headers need.
#
# The caller is usually in another directory, which sees neither the
# variables nor the imported targets of this one.
set_property(GLOBAL PROPERTY WHIPPET_COLLECTORS ${WHIPPET_COLLECTORS})
function(whippet_add_library target)
  cmake_parse_arguments(PARSE_ARGV 1 ARG "" "COLLECTOR;EMBEDDER" "")
  get_property(collectors GLOBAL PROPERTY WHIPPET_COLLECTORS)
  if(NOT ARG_COLLECTOR IN_LIST collectors)
    message(FATAL_ERROR "Unknown collector '${ARG_COLLECTOR}'")
  endif()
  string(REGEX MATCH "[a-z]+$" impl ${ARG_COLLECTOR})
  set(whippet ${CMAKE_CURRENT_FUNCTION_LIST_DIR})
  set(src ${whippet}/src)
  find_package(Threads REQUIRED)

  if(WIN32)
    set(platform ${src}/gc-platform-windows.c)
  elseif(APPLE)
    set(platform ${src}/gc-platform-darwin.c ${src}/gc-platform-posix.c)
  else()
    set(platform ${src}/gc-platform-gnu-linux.c ${src}/gc-platform-posix.c)
  endif()

  add_library(${target} STATIC
    ${src}/${impl}.c ${src}/gc-ephemeron.c ${src}/gc-finalizer.c
    ${src}/gc-options.c ${src}/gc-stack.c ${src}/gc-tracepoint.c ${platform})
  set_target_properties(${target} PROPERTIES
    C_STANDARD 17 C_EXTENSIONS ON C_VISIBILITY_PRESET hidden)

  target_include_directories(${target} PUBLIC ${whippet}/api)
  target_compile_definitions(${target}
    PUBLIC GC_ATTRS="${impl}-attrs.h" $<$<CONFIG:Debug>:GC_DEBUG=1>
    PRIVATE GC_EMBEDDER="${ARG_EMBEDDER}")
  if(ARG_COLLECTOR MATCHES "heap-conservative")
    target_compile_definitions(${target} PUBLIC
      GC_CONSERVATIVE_ROOTS=1 GC_CONSERVATIVE_TRACE=1)
  elseif(ARG_COLLECTOR MATCHES "stack-conservative")
    target_compile_definitions(${target} PUBLIC GC_CONSERVATIVE_ROOTS=1)
  else()
    target_compile_definitions(${target} PUBLIC GC_PRECISE_ROOTS=1)
  endif()
  if(ARG_COLLECTOR MATCHES "parallel|pcc")
    target_compile_definitions(${target} PUBLIC GC_PARALLEL=1)
  endif()
  if(ARG_COLLECTOR MATCHES "generational")
    target_compile_definitions(${target} PUBLIC GC_GENERATIONAL=1)
  endif()

  target_compile_options(${target} PRIVATE -fno-strict-aliasing -Wno-unused)
  target_link_libraries(${target} PUBLIC Threads::Threads)
  if(MSVC)
    target_include_directories(${target} PRIVATE ${whippet}/compat/msvc)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS
                               _CRT_NONSTDC_NO_WARNINGS)
  else()
    target_link_libraries(${target} PUBLIC m)
  endif()
endfunction()

option(WHIPPET_BUILD_TESTS "Build the example and the tests"
       ${PROJECT_IS_TOP_LEVEL})
if(NOT WHIPPET_BUILD_TESTS)
  return()
endif()

enable_testing()
set(WHIPPET_TEST_COLLECTORS
  mmc parallel-mmc generational-mmc parallel-generational-mmc
  stack-conservative-parallel-generational-mmc
  CACHE STRING "Collectors to test, or \"all\"")
if(WHIPPET_TEST_COLLECTORS STREQUAL "all")
  set(WHIPPET_TEST_COLLECTORS ${WHIPPET_COLLECTORS})
endif()

# The arguments match those in the Makefile.
set(ARGS_quads 8 4)
set(ARGS_mt-gcbench 4 THREADS)
set(ARGS_ephemerons 20000000 4 THREADS)
set(ARGS_finalizers 20000000 4 THREADS)
set(ARGS_lospace 1500 256)
set(ARGS_stress 2 200 THREADS)
set(RESIZE_TESTS quads mt-gcbench lospace stress)

foreach(collector ${WHIPPET_TEST_COLLECTORS})
  set(threads 4)
  if(collector STREQUAL "semi")
    set(threads 1)
  endif()

  foreach(test quads mt-gcbench ephemerons finalizers lospace stress)
    set(name ${test}.${collector})
    whippet_add_library(gc-${name} COLLECTOR ${collector}
      EMBEDDER ${WHIPPET_DIR}/benchmarks/${test}-embedder.h)
    add_executable(${name} benchmarks/${test}.c)
    set_target_properties(${name} PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
    target_compile_options(${name} PRIVATE -fno-strict-aliasing -Wno-unused)
    target_link_libraries(${name} PRIVATE gc-${name})
    if(MSVC)
      target_include_directories(${name} PRIVATE compat/msvc)
      target_compile_definitions(${name} PRIVATE _CRT_SECURE_NO_WARNINGS
                               _CRT_NONSTDC_NO_WARNINGS)
    endif()

    string(REPLACE THREADS ${threads} args "${ARGS_${test}}")
    add_test(NAME ${name} COMMAND ${name} ${args})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300)
    # See the FIXME in the Makefile about the semi-space collector.
    if(test IN_LIST RESIZE_TESTS AND NOT name STREQUAL "lospace.semi")
      foreach(policy growable adaptive)
        add_test(NAME ${name}.${policy} COMMAND ${name} ${args}
                 heap-size-policy=${policy},heap-size=8000000)
        set_tests_properties(${name}.${policy} PROPERTIES TIMEOUT 300)
      endforeach()
    endif()
  endforeach()

  if(NOT collector STREQUAL "semi")
    set(name cxx20.${collector})
    whippet_add_library(gc-${name} COLLECTOR ${collector}
      EMBEDDER ${WHIPPET_DIR}/examples/cxx20/embedder.h)
    add_executable(${name} examples/cxx20/main.cc)
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_link_libraries(${name} PRIVATE gc-${name})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300)
  endif()
endforeach()

# Embed Whippet in another project, as the manual describes.
set(embed_options -DCMAKE_BUILD_TYPE=$<CONFIG>)
if(NOT CMAKE_GENERATOR MATCHES "Visual Studio")
  list(APPEND embed_options -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
       -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})
endif()
add_test(NAME cmake-embed COMMAND ${CMAKE_CTEST_COMMAND}
  --build-and-test ${WHIPPET_DIR}/test/cmake-embed
                   ${CMAKE_CURRENT_BINARY_DIR}/cmake-embed
  --build-generator ${CMAKE_GENERATOR}
  --build-generator-platform "${CMAKE_GENERATOR_PLATFORM}"
  --build-generator-toolset "${CMAKE_GENERATOR_TOOLSET}"
  --build-config $<CONFIG>
  --build-options ${embed_options}
  --test-command ${CMAKE_CTEST_COMMAND} -C $<CONFIG> --output-on-failure)
set_tests_properties(cmake-embed PROPERTIES TIMEOUT 600)
