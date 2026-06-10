# common/CMakeLists.txt
# ======================
# chengfeng_common — 乘风系统三模块共享 C++ 基础库
#
# 当前内容：
#   - cf::net  网络层（json_message 封包 + 通用 SocketServer）
# 后续阶段将并入：cf::time（北京时间）、cf::data（行情类型/读取器）、vendored sqlite3。
#
# 用法（各模块 CMakeLists 中）：
#   add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)
#   target_link_libraries(<target> PRIVATE chengfeng_common)

cmake_minimum_required(VERSION 3.16)
project(chengfeng_common LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "/opt/Qt/6.8.3/gcc_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Core Network)

# ── 单一 vendored SQLite3 (3.45.2) ───────────────────────────
# 三模块共用同一份 amalgamation, 消除多副本。THREADSAFE=1 为安全超集。
enable_language(C)
set(SQLITE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite3)
set_source_files_properties(${SQLITE_DIR}/sqlite3.c
    PROPERTIES SKIP_AUTOMOC ON SKIP_AUTOUIC ON SKIP_AUTORCC ON COMPILE_FLAGS "-O2")
add_library(sqlite3 STATIC ${SQLITE_DIR}/sqlite3.c)
target_include_directories(sqlite3 PUBLIC ${SQLITE_DIR})
target_compile_definitions(sqlite3 PRIVATE SQLITE_THREADSAFE=1)

add_library(chengfeng_common STATIC
    src/net/socket_server.cpp
    src/data/market_reader.cpp
    include/cf/net/socket_server.h   # 列入源以触发 AUTOMOC（Q_OBJECT 在此头）
)

target_include_directories(chengfeng_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(chengfeng_common PUBLIC
    Qt6::Core
    Qt6::Network
    sqlite3
)
