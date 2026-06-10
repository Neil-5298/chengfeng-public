# libklinechart/CMakeLists.txt
# ==============================
# 构建 libklinechart.so — K线图动态库
# 作为 data-panel 的子目录构建
#
cmake_minimum_required(VERSION 3.16)
project(libklinechart VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "/opt/Qt/6.8.3/gcc_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

set(SOURCES
    src/kline_chart.cpp
    src/kline_chart_draw.cpp
    src/kline_chart_interaction.cpp
    src/period_synthesizer.cpp
)

set(HEADERS
    include/klinechart_global.h
    include/kline_chart.h
    include/period_synthesizer.h
)

add_library(klinechart SHARED ${SOURCES} ${HEADERS})
target_include_directories(klinechart PUBLIC include)
target_link_libraries(klinechart PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets)
