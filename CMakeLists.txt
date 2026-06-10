# ===================================================================
# CMakeLists.txt — 乘风系统顶层 umbrella 工程
# ===================================================================
#
# 目的: 一条命令构建全部三个模块 (server / client / backtest)。
#
#   cmake -S . -B build
#   cmake --build build            # 依次构建三模块
#   cmake --build build -t client  # 只构建某一模块
#
# 设计:
#   三个模块各自是独立的 CMake 工程 (各有自己的 build 目录、各自
#   add_subdirectory(../common) 链接 chengfeng_common)。本文件不改变
#   这一结构, 仅用 ExternalProject 做编排 —— 每个模块仍在自己的
#   <module>/build 下独立配置与构建, 与单独构建完全等价。
#
#   选用 ExternalProject 而非 add_subdirectory, 是因为三模块会各自
#   add_subdirectory(common) 到同一 ${CMAKE_BINARY_DIR}/common, 直接
#   聚合会造成 chengfeng_common 目标与 binary dir 重复定义。
#
# 约束:
#   - 不影响各模块单独构建 (本文件纯属新增编排层)。
#   - Qt 前缀通过 -DQT_PREFIX=... 覆盖, 默认指向本机 Qt 6.8.3。
# ===================================================================

cmake_minimum_required(VERSION 3.18)
project(chengfeng NONE)

include(ExternalProject)

set(QT_PREFIX "/opt/Qt/6.8.3/gcc_64"
    CACHE PATH "Qt6 安装前缀 (传递给各模块的 CMAKE_PREFIX_PATH)")

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# 各模块共用的配置参数
set(_module_cmake_args
    -DCMAKE_PREFIX_PATH=${QT_PREFIX}
    -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
)

# pybind11（backtest 的 Python 绑定需要）：
#   -DPYBIND11_DIR=$(python -m pybind11 --cmakedir)
set(PYBIND11_DIR "" CACHE PATH "pybind11 CMake 目录 (python -m pybind11 --cmakedir)")
if(PYBIND11_DIR)
    list(APPEND _module_cmake_args -Dpybind11_DIR=${PYBIND11_DIR})
endif()

# 复用模块各自既有的 <module>/build 目录, 保持与单独构建一致。
# BUILD_ALWAYS: 每次 `cmake --build` 都让子工程自行做增量判断。
function(chengfeng_module name)
    ExternalProject_Add(${name}
        SOURCE_DIR        ${CMAKE_CURRENT_SOURCE_DIR}/${name}
        BINARY_DIR        ${CMAKE_CURRENT_SOURCE_DIR}/${name}/build
        CMAKE_ARGS        ${_module_cmake_args}
        BUILD_ALWAYS      TRUE
        CONFIGURE_HANDLED_BY_BUILD TRUE
        INSTALL_COMMAND   ""
        USES_TERMINAL_BUILD TRUE
    )
endfunction()

chengfeng_module(server)
chengfeng_module(client)
chengfeng_module(backtest)
