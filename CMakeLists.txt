cmake_minimum_required(VERSION 3.20)
project(MILA LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

file(GLOB _mila_llvm_include_hints LIST_DIRECTORIES true "/usr/lib/llvm-*/include")
file(GLOB _mila_llvm_lib_hints LIST_DIRECTORIES true "/usr/lib/llvm-*/lib")
list(SORT _mila_llvm_include_hints ORDER DESCENDING)
list(SORT _mila_llvm_lib_hints ORDER DESCENDING)

find_path(MILA_LIBCLANG_INCLUDE_DIR clang-c/Index.h
  HINTS ${_mila_llvm_include_hints} /usr/include
  DOC "Directory containing clang-c/Index.h"
  REQUIRED)
find_library(MILA_LIBCLANG_LIBRARY NAMES clang clang-21 clang-20 clang-19 clang-18
  HINTS ${_mila_llvm_lib_hints} /usr/lib/x86_64-linux-gnu /usr/lib
  DOC "libclang library path"
  REQUIRED)

add_library(mila_tokenizer src/tokenizer/clang_tokenizer.cpp)
target_include_directories(mila_tokenizer PUBLIC include PRIVATE ${MILA_LIBCLANG_INCLUDE_DIR})
target_link_libraries(mila_tokenizer PRIVATE ${MILA_LIBCLANG_LIBRARY})
target_compile_options(mila_tokenizer PRIVATE -Wall -Wextra -Wpedantic)

find_package(Threads REQUIRED)
add_library(mila_core src/pipeline.cpp src/analyzer.cpp src/evaluation.cpp)
target_include_directories(mila_core PUBLIC include)
target_link_libraries(mila_core PUBLIC mila_tokenizer Threads::Threads)
target_compile_options(mila_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(mila src/main.cpp)
target_link_libraries(mila PRIVATE mila_core)
target_compile_options(mila PRIVATE -Wall -Wextra -Wpedantic)

option(BUILD_BENCHMARKS "Build MILA benchmark executable" OFF)
if(BUILD_BENCHMARKS)
  add_executable(mila_bench benchmarks/mila_bench.cpp)
  target_link_libraries(mila_bench PRIVATE mila_core)
  target_compile_options(mila_bench PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(GTest CONFIG REQUIRED)
  include(GoogleTest)

  add_executable(mila_tokenizer_tests tests/unit/tokenizer_test.cpp)
  target_link_libraries(mila_tokenizer_tests PRIVATE mila_tokenizer GTest::gtest_main)
  target_compile_definitions(mila_tokenizer_tests PRIVATE MILA_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata/milestone1")
  target_compile_options(mila_tokenizer_tests PRIVATE -Wall -Wextra -Wpedantic)
  gtest_discover_tests(mila_tokenizer_tests)

  add_executable(mila_cli_tests tests/integration/cli_tokenizer_test.cpp)
  target_link_libraries(mila_cli_tests PRIVATE GTest::gtest_main)
  target_compile_definitions(mila_cli_tests PRIVATE MILA_EXECUTABLE="$<TARGET_FILE:mila>" MILA_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata/milestone1")
  target_compile_options(mila_cli_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_dependencies(mila_cli_tests mila)
  gtest_discover_tests(mila_cli_tests)

  foreach(test_name normalization_similarity fingerprint differential thread_pool batch_report evaluation)
    add_executable(mila_${test_name}_tests tests/unit/${test_name}_test.cpp)
    target_link_libraries(mila_${test_name}_tests PRIVATE mila_core GTest::gtest_main)
    target_compile_options(mila_${test_name}_tests PRIVATE -Wall -Wextra -Wpedantic)
    if(test_name STREQUAL "thread_pool")
      target_compile_definitions(mila_${test_name}_tests PRIVATE MILA_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata/milestone1")
    endif()
    if(test_name STREQUAL "evaluation")
      target_compile_definitions(mila_${test_name}_tests PRIVATE MILA_EVAL_DATA_DIR="${CMAKE_SOURCE_DIR}/testdata/evaluation")
    endif()
    gtest_discover_tests(mila_${test_name}_tests)
  endforeach()

  add_executable(mila_cli_analyze_tests tests/integration/cli_analyze_test.cpp)
  target_link_libraries(mila_cli_analyze_tests PRIVATE mila_core GTest::gtest_main)
  target_compile_definitions(mila_cli_analyze_tests PRIVATE MILA_EXECUTABLE="$<TARGET_FILE:mila>" MILA_EVAL_DATA_DIR="${CMAKE_SOURCE_DIR}/testdata/evaluation")
  target_compile_options(mila_cli_analyze_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_dependencies(mila_cli_analyze_tests mila)
  gtest_discover_tests(mila_cli_analyze_tests)
endif()
