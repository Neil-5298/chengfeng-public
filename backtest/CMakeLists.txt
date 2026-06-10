cmake_minimum_required(VERSION 3.18)
project(backtest LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Qt MOC (Meta-Object Compiler) 自动处理
set(CMAKE_AUTOMOC ON)

# ── 第三方依赖（本地化，零网络依赖） ──────────────────────

# nlohmann/json — C++ JSON 库 (header-only, vendored)
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE
    ${CMAKE_SOURCE_DIR}/third_party/nlohmann
)

# 共享基础库 (提供单一 vendored sqlite3 目标 + cf::net)
add_subdirectory(${CMAKE_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)

# ── 核心库（纯 C++17，无 Qt / 无 pybind11） ────────────────

# 源文件目录
set(CORE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/src/core
    ${CMAKE_SOURCE_DIR}/src/strategy
    ${CMAKE_SOURCE_DIR}/src/data
    ${CMAKE_SOURCE_DIR}/src/binding
)

# 核心源文件
set(CORE_SOURCES
    src/core/account.cpp
    src/core/matcher.cpp
    src/core/stats.cpp
    src/core/engine.cpp
)

# 策略源文件
set(STRATEGY_SOURCES
    src/strategy/ma_cross.cpp
)

# 合并为核心静态库（行情读取已上移至 chengfeng_common 的 cf::data）
add_library(backtest-core STATIC
    ${CORE_SOURCES}
    ${STRATEGY_SOURCES}
)

target_include_directories(backtest-core PUBLIC ${CORE_INCLUDE_DIRS})
target_link_libraries(backtest-core PUBLIC nlohmann_json sqlite3)

# ── 独立回测服务 backtest-server ──────────────────────────

find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_executable(backtest-server
    src/main.cpp
)

target_link_libraries(backtest-server PRIVATE
    backtest-core
    chengfeng_common
    Qt6::Core
    Qt6::Network
)

target_include_directories(backtest-server PRIVATE
    ${CORE_INCLUDE_DIRS}
    src/network
)

# ── Python 模块 backtest.so（保留） ──────────────────────────

# pybind11 从 venv 找
if(NOT DEFINED pybind11_DIR)
    set(pybind11_DIR "/opt/chengfeng/.venv/lib/python3.12/site-packages/pybind11/share/cmake/pybind11")
endif()
find_package(pybind11 REQUIRED)
find_package(Python COMPONENTS Interpreter Development REQUIRED)

pybind11_add_module(backtest
    src/binding/py_binding.cpp
    ${CORE_SOURCES}
)

target_include_directories(backtest PRIVATE ${CORE_INCLUDE_DIRS})
target_link_libraries(backtest PRIVATE Python::Module)

set_target_properties(backtest PROPERTIES
    OUTPUT_NAME backtest
    PREFIX ""
    SUFFIX "${CMAKE_SHARED_MODULE_SUFFIX}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
