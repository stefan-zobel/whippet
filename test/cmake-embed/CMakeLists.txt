# A project that embeds Whippet as the manual describes.  It uses no variables
# of Whippet, which are not visible here.

cmake_minimum_required(VERSION 3.21)
project(cmake-embed LANGUAGES C CXX)

set(checkout ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_subdirectory(${checkout} whippet)
whippet_add_library(my-gc COLLECTOR parallel-generational-mmc
                    EMBEDDER ${checkout}/examples/cxx20/embedder.h)

add_executable(my-runtime ${checkout}/examples/cxx20/main.cc)
target_compile_features(my-runtime PRIVATE cxx_std_20)
target_link_libraries(my-runtime PRIVATE my-gc)

enable_testing()
add_test(NAME my-runtime COMMAND my-runtime)
