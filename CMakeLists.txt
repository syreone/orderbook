cmake_minimum_required(VERSION 3.28)
project(raven_orderbook LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# We use no C++20 modules. With scanning on, Clang's compile commands name .modmap
# files that only exist after a build, so clang-tidy fails on a fresh configure.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(ORDERBOOK_BENCH "Build the benchmarks" OFF)
option(ORDERBOOK_SANITIZE "Build with ASan and UBSan" OFF)
option(ORDERBOOK_LIVE "Build the live client (needs OpenSSL)" ON)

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

include(FetchContent)
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  # The release lists no checksum. This one was computed from our own download, so
  # it only guarantees that everyone builds the same file.
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  # SYSTEM keeps warnings from its headers out of our -Werror build.
  SYSTEM
)
FetchContent_Declare(simdjson
  URL https://github.com/simdjson/simdjson/archive/refs/tags/v5.3.0.tar.gz
  # Also computed from our own download.
  URL_HASH SHA256=5e59df8bd3fa760937e6a2ca68193399c85b52b5042716700b149a734737dced
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SYSTEM
)
FetchContent_MakeAvailable(nlohmann_json simdjson)

if(ORDERBOOK_LIVE)
  # The live client's WebSocket and HTTPS client (docs/decisions.md, decision 20).
  set(USE_TLS ON CACHE BOOL "" FORCE)           # TLS through OpenSSL on Linux
  set(USE_ZLIB OFF CACHE BOOL "" FORCE)         # Binance's stream needs no compression
  set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(ixwebsocket
    URL https://github.com/machinezone/IXWebSocket/archive/refs/tags/v13.0.0.tar.gz
    # Computed from our own download, like the two above.
    URL_HASH SHA256=39620f5b7f85f806e8189cffde9c3ffbb37f8374fccf57d3e5aaced929690ea3
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SYSTEM
  )
  FetchContent_MakeAvailable(ixwebsocket)
endif()

add_library(orderbook
  src/decimal.cpp src/decoder.cpp src/json_decoder.cpp src/recording.cpp
  src/simdjson_decoder.cpp)
target_include_directories(orderbook PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(orderbook PRIVATE
  orderbook_warnings nlohmann_json::nlohmann_json simdjson::simdjson)

foreach(tool replay measure)
  add_executable(${tool} tools/${tool}.cpp)
  target_link_libraries(${tool} PRIVATE orderbook orderbook_warnings)
endforeach()

# The sync logic has no network code, so the tests build it without IXWebSocket.
if(ORDERBOOK_LIVE)
  add_library(orderbook_live src/live/ix_transport.cpp)
  target_link_libraries(orderbook_live PUBLIC orderbook PRIVATE orderbook_warnings ixwebsocket)
  add_executable(live tools/live.cpp)
  target_link_libraries(live PRIVATE orderbook orderbook_live orderbook_warnings)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

if(ORDERBOOK_BENCH)
  add_subdirectory(bench)
endif()
