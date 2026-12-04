FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
  URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  # SYSTEM keeps warnings from its headers out of our -Werror build.
  SYSTEM
)
set(INSTALL_GTEST OFF)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

add_executable(orderbook_tests
  book_test.cpp
  build_info_test.cpp
  decimal_test.cpp
  decoder_test.cpp
  ladder_test.cpp
  live_test.cpp
  random_test.cpp
  replay_test.cpp
  sample_test.cpp
  sequencer_test.cpp
)
target_link_libraries(orderbook_tests PRIVATE orderbook orderbook_warnings GTest::gtest_main)
target_include_directories(orderbook_tests PRIVATE ${PROJECT_SOURCE_DIR}/tools)
target_compile_definitions(orderbook_tests PRIVATE
  SAMPLE_RECORDING="${CMAKE_CURRENT_SOURCE_DIR}/sample_recording")
gtest_discover_tests(orderbook_tests)

# Separate, because it replaces new and delete for the whole program.
add_executable(allocation_tests allocation_test.cpp)
target_link_libraries(allocation_tests PRIVATE orderbook orderbook_warnings GTest::gtest_main)
gtest_discover_tests(allocation_tests)
