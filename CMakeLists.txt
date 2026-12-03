cmake_minimum_required(VERSION 3.28)
project(raven_orderbook LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# We use no C++20 modules. With scanning on, Clang's compile commands name .modmap
# files that only exist after a build, so clang-tidy fails on a fresh configure.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(ORDERBOOK_SANITIZE "Build with ASan and UBSan" OFF)

if(ORDERBOOK_SANITIZE)
  # Set globally so that GoogleTest is instrumented too. Mixing instrumented and
  # plain objects can give false container-overflow reports.
  # no-sanitize-recover makes UBSan findings fail the test instead of only printing.
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# Linked only by our own targets, so dependencies are not built with -Werror.
add_library(orderbook_warnings INTERFACE)
target_compile_options(orderbook_warnings INTERFACE
  -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror)

add_library(orderbook INTERFACE)
target_include_directories(orderbook INTERFACE ${PROJECT_SOURCE_DIR}/include)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
