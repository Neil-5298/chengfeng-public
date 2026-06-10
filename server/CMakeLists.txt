# server/CMakeLists.txt
# ======================
# 乘风系统服务端 — 无 GUI，Qt6 Core + Network

cmake_minimum_required(VERSION 3.16)
project(chengfeng-server VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# 输出目录
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")

# Qt6 路径
if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "/opt/Qt/6.8.3/gcc_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Core Network)

# 共享基础库 (cf::net + vendored sqlite3 目标)
add_subdirectory(${CMAKE_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)

set(SOURCES
    src/main.cpp
    src/network/daemon_client.cpp
    src/services/data_sync_service.cpp
    src/services/data_tools/core/reporter.cpp
    src/services/data_tools/check/quality_check.cpp
    src/services/data_tools/data_tools_service.cpp
    src/services/synth_table_builder.cpp
)

set(HEADERS
    src/network/protocol.h
    src/network/daemon_client.h
    src/services/data_sync_service.h
    src/services/data_tools/core/types.h
    src/services/data_tools/core/reporter.h
    src/services/data_tools/check/quality_check.h
    src/services/data_tools/data_tools_service.h
)

add_executable(chengfeng-server ${SOURCES})
target_include_directories(chengfeng-server PRIVATE
    src
    src/services
    src/services/data_tools
    ${CMAKE_SOURCE_DIR}/../third_party
)
target_link_libraries(chengfeng-server PRIVATE
    chengfeng_common
    Qt6::Core Qt6::Network
    sqlite3 pthread dl
)
