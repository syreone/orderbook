FetchContent_Declare(benchmark
  URL https://github.com/google/benchmark/archive/refs/tags/v1.10.0.tar.gz
  # Computed from our own download, as the release lists no checksum.
  URL_HASH SHA256=acc5c7c0fbed855c4aaa2d7c3c36fb82b0c15c28f4e151e3f679c2fc0aa404af
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SYSTEM
)
set(BENCHMARK_ENABLE_TESTING OFF)
set(BENCHMARK_ENABLE_INSTALL OFF)
FetchContent_MakeAvailable(benchmark)

foreach(name replay synthetic memory decode micro)
  add_executable(${name}_bench ${name}_bench.cpp)
  target_link_libraries(${name}_bench PRIVATE orderbook orderbook_warnings)
  target_include_directories(${name}_bench PRIVATE ${PROJECT_SOURCE_DIR}/tools)
endforeach()
target_link_libraries(micro_bench PRIVATE benchmark::benchmark)

# Only checks that the programs still run. The made-up sample says nothing about speed.
if(BUILD_TESTING)
  set(sample ${PROJECT_SOURCE_DIR}/tests/sample_recording)
  foreach(book map pool vector vector_front ladder)
    foreach(mode latency cold throughput load pipeline)
      add_test(NAME smoke_replay_${mode}_${book}
        COMMAND replay_bench ${sample} ${book} ${mode} 1)
    endforeach()
    add_test(NAME smoke_synthetic_${book} COMMAND synthetic_bench ${sample} ${book} 100 20000)
    add_test(NAME smoke_memory_${book} COMMAND memory_bench ${sample} ${book})
    add_test(NAME smoke_micro_${book}
      COMMAND micro_bench ${sample} ${book} --benchmark_min_time=1x)
  endforeach()
  add_test(NAME smoke_replay_load_vector_sort_load
    COMMAND replay_bench ${sample} vector_sort_load load 1)
  foreach(decoder nlohmann simdjson)
    add_test(NAME smoke_decode_${decoder} COMMAND decode_bench ${sample} ${decoder} 1)
  endforeach()
endif()
