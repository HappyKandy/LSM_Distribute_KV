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
)

target_include_directories(minikv
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_executable(minikv_wal_dump tools/minikv_wal_dump.cpp)
target_link_libraries(minikv_wal_dump PRIVATE minikv)
target_include_directories(minikv_wal_dump PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

include(CTest)

if(BUILD_TESTING)
  foreach(test_name IN ITEMS test_skiplist test_memtable test_wal test_wal_dump)
    add_executable(${test_name} tests/engine/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE minikv)
    target_include_directories(${test_name} PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}
      ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    add_test(NAME ${test_name} COMMAND ${test_name})
  endforeach()
endif()
