cmake_minimum_required(VERSION 3.16)
project(minikv LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(minikv
  src/status.cpp
  src/slice.cpp
  src/env_posix.cpp
  src/engine/arena.cpp
  src/engine/coding.cpp
  src/engine/dbformat.cpp
  src/engine/memtable.cpp
  src/engine/crc32c.cpp
  src/engine/wal.cpp
  src/engine/write_batch.cpp
  src/engine/filename.cpp
  src/engine/table.cpp
  src/engine/version_edit.cpp
  src/engine/compaction.cpp
  src/engine/db_impl.cpp
  src/rpc/client.cpp
  src/rpc/codec.cpp
  src/rpc/server.cpp
  src/raft/node.cpp
  src/raft/state_machine.cpp
  src/raft/storage.cpp
  src/raft/tcp_transport.cpp
  src/cluster/shard_cluster.cpp
  src/cluster/cluster_client.cpp
  src/cluster/kv_rpc.cpp
)

find_package(Threads REQUIRED)
target_link_libraries(minikv PUBLIC Threads::Threads)

target_include_directories(minikv
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_executable(minikv_wal_dump tools/minikv_wal_dump.cpp)
target_link_libraries(minikv_wal_dump PRIVATE minikv)
target_include_directories(minikv_wal_dump PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

add_executable(minikv_cli tools/minikv_cli.cpp)
target_link_libraries(minikv_cli PRIVATE minikv)

add_executable(minikv_bench bench/minikv_bench.cpp)
target_link_libraries(minikv_bench PRIVATE minikv)
target_include_directories(minikv_bench PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)

foreach(tool IN ITEMS minikv_cluster_cli minikv_server minikv_node minikv_remote_cli)
  add_executable(${tool} tools/${tool}.cpp)
  target_link_libraries(${tool} PRIVATE minikv)
  target_include_directories(${tool} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endforeach()

add_executable(minikv_cluster_bench bench/minikv_cluster_bench.cpp)
target_link_libraries(minikv_cluster_bench PRIVATE minikv)
target_include_directories(minikv_cluster_bench PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)

include(CTest)

if(BUILD_TESTING)
  function(minikv_add_test test_name source)
    add_executable(${test_name} ${source})
    target_link_libraries(${test_name} PRIVATE minikv)
    target_include_directories(${test_name} PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    add_test(NAME ${test_name} COMMAND ${test_name})
  endfunction()

  set(engine_tests
    test_skiplist
    test_memtable
    test_wal
    test_wal_dump
    test_db
    test_sstable
    test_flush
    test_compaction
    test_engine_e2e
    test_concurrent
    test_crash_recovery
  )
  foreach(test_name IN LISTS engine_tests)
    minikv_add_test(${test_name} tests/engine/${test_name}.cpp)
  endforeach()
  minikv_add_test(test_rpc tests/rpc/test_rpc.cpp)
  minikv_add_test(test_raft_election tests/raft/test_raft_election.cpp)
  minikv_add_test(test_raft_replicate tests/raft/test_raft_replicate.cpp)
  minikv_add_test(test_raft_persist tests/raft/test_raft_persist.cpp)
  minikv_add_test(test_raft_tcp tests/raft/test_raft_tcp.cpp)
  minikv_add_test(test_raft_snapshot tests/raft/test_raft_snapshot.cpp)
  minikv_add_test(test_raft_membership tests/raft/test_raft_membership.cpp)
  minikv_add_test(test_cluster_client tests/cluster/test_cluster_client.cpp)
  minikv_add_test(test_cluster_e2e tests/cluster/test_cluster_e2e.cpp)
  minikv_add_test(test_cluster_rpc tests/cluster/test_cluster_rpc.cpp)
  minikv_add_test(test_failover tests/cluster/test_failover.cpp)
  minikv_add_test(test_shard tests/cluster/test_shard.cpp)
endif()
