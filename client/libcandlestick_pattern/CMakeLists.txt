# libcandlestick_pattern/CMakeLists.txt
# ================================================================
# 蜡烛图形态识别库 — 纯算法，仅依赖 Qt6::Core
# 参考: 丁圣元《日本蜡烛图技术》
# ================================================================
cmake_minimum_required(VERSION 3.16)
project(libcandlestick_pattern VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "/opt/Qt/6.8.3/gcc_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Core)

set(SOURCES
    src/single_patterns.cpp
    src/double_patterns.cpp
    src/triple_patterns.cpp
    src/scanner.cpp
)

set(HEADERS
    include/candlestick_pattern.h
    include/pattern_types.h
    include/body_metrics.h
)

add_library(candlestick_pattern SHARED ${SOURCES} ${HEADERS})
target_include_directories(candlestick_pattern PUBLIC include PRIVATE src)
target_link_libraries(candlestick_pattern PUBLIC Qt6::Core)
