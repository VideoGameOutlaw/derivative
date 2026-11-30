cmake_minimum_required(VERSION 3.20)
project(derivative VERSION 0.1.0 LANGUAGES CXX)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
option(DERIVATIVE_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(DERIVATIVE_DEV "Build tests, tools and benchmarks" ${PROJECT_IS_TOP_LEVEL})

add_library(derivative
  src/program.cpp src/pike.cpp src/backtrack.cpp src/onepass.cpp src/glushkov.cpp
  src/lazy_dfa.cpp src/literals.cpp src/regex.cpp src/equivalence.cpp)
target_include_directories(derivative PUBLIC include)
target_compile_features(derivative PUBLIC cxx_std_20)
target_compile_options(derivative PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
if(DERIVATIVE_SANITIZE)
  target_compile_options(derivative PUBLIC -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1)
  target_link_options(derivative PUBLIC -fsanitize=address,undefined)
endif()

# Link this as well to use static_regex: it raises the constant evaluation limit.
add_library(derivative_static INTERFACE)
target_link_libraries(derivative_static INTERFACE derivative)
target_compile_options(derivative_static INTERFACE
  $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fconstexpr-steps=200000000>
  $<$<CXX_COMPILER_ID:GNU>:-fconstexpr-ops-limit=2000000000 -fconstexpr-loop-limit=10000000>)

if(DERIVATIVE_DEV)
  find_package(Threads REQUIRED)
  add_executable(dgrep tools/dgrep.cpp)
  target_link_libraries(dgrep PRIVATE derivative Threads::Threads)
  add_executable(dtool tools/dtool.cpp)
  target_link_libraries(dtool PRIVATE derivative)
  add_executable(bench bench/bench.cpp)
  target_link_libraries(bench PRIVATE derivative_static)
  enable_testing()
  add_subdirectory(tests)
endif()
