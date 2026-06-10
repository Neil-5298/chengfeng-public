# client/CMakeLists.txt
# ======================
# 乘风系统客户端 — Qt6 Widgets + 自绘K线 + Socket通信

cmake_minimum_required(VERSION 3.16)
project(chengfeng-client VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# 输出目录
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
set(APP_TOP_PATH "${CMAKE_CURRENT_SOURCE_DIR}")

# Qt6
if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "/opt/Qt/6.8.3/gcc_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Charts Network Sql)

set(XKB_LIBRARY "/usr/lib/x86_64-linux-gnu/libxkbcommon.so")
set(XKB_INCLUDE_DIR "/usr/local/include")

# 共享基础库 (vendored sqlite3 目标; cf::net 暂未被 client 使用)
add_subdirectory(${CMAKE_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)

# libklinechart
add_subdirectory(libklinechart)

# libcandlestick_pattern
add_subdirectory(libcandlestick_pattern)

set(SOURCES
    src/main.cpp
    src/core/contract_model.cpp
    src/core/data_reader.cpp
    src/core/macd_storage.cpp
    src/core/window_registry.cpp
    src/core/kline_data_loader.cpp
    src/network/server_connector.cpp
    src/views/main_launcher.cpp
    src/views/main_launcher_ui.cpp
    src/views/main_launcher_modules.cpp
    src/views/main_launcher_server.cpp
    src/views/server_control_widget.cpp
    src/views/accordion_panel.cpp
    src/views/contract_search.cpp
    src/views/contract_info_dialog.cpp
    src/views/contract_info_format.cpp
    src/views/market_scan_task.cpp
    src/views/sync_log_dialog.cpp
    src/views/backtest_control_dialog.cpp
    src/views/quality_check_dialog.cpp
    src/views/market_data_dialog.cpp
    src/views/candlestick_pattern_dialog.cpp
    src/views/candlestick_pattern_detail_dialog.cpp
    src/views/pattern_diagram_widget.cpp
    src/views/pattern_diagram_data.cpp
    src/views/pattern_detail_text.cpp
    src/views/macd_dialog.cpp
    src/views/macd_calc_worker.cpp
    src/views/macd_chart_dialog.cpp
    src/views/frameless_window.cpp
    src/views/title_bar.cpp
    src/views/main_window.cpp
    src/views/main_window_ui.cpp
    src/views/contract_tree.cpp
    src/views/info_panel.cpp
)

set(HEADERS
    src/core/contract_model.h
    src/core/data_reader.h
    src/core/macd_storage.h
    src/core/window_registry.h
    src/network/server_connector.h
    src/views/main_launcher.h
    src/views/server_control_widget.h
    src/views/accordion_panel.h
    src/views/contract_search.h
    src/views/contract_info_dialog.h
    src/views/contract_info_format.h
    src/views/market_scan_task.h
    src/views/sync_log_dialog.h
    src/views/candlestick_pattern_dialog.h
    src/views/candlestick_pattern_detail_dialog.h
    src/views/macd_dialog.h
    src/views/macd_table_model.h
    src/views/macd_calc_worker.h
    src/views/frameless_window.h
    src/views/title_bar.h
    src/views/main_window.h
    src/views/contract_tree.h
    src/views/info_panel.h
)

add_executable(chengfeng-client ${SOURCES} ${HEADERS})
target_include_directories(chengfeng-client PRIVATE
    src
    libklinechart/include
    libcandlestick_pattern/include
    ${CMAKE_SOURCE_DIR}/../third_party
)
target_link_libraries(chengfeng-client PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Charts Qt6::Network Qt6::Sql
    sqlite3 pthread dl
    klinechart
    candlestick_pattern
)
