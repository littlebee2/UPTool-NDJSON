cmake_minimum_required(VERSION 3.16)
project(uart1_json_qt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# MinGW: 源文件与执行字符集均按 UTF-8, 保证界面中文正常
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

find_package(Qt5 5.14 REQUIRED COMPONENTS Widgets SerialPort Svg Concurrent)

add_executable(uart1_json_qt
    main.cpp       darktheme.h
    mainwindow.h   mainwindow.cpp
    seriallink.h   seriallink.cpp
    serialmodule.h serialmodule.cpp
    si3933module.h si3933module.cpp
    cmt2300module.h cmt2300module.cpp
    icon.qrc
)
target_link_libraries(uart1_json_qt PRIVATE Qt5::Widgets Qt5::SerialPort Qt5::Svg Qt5::Concurrent)
