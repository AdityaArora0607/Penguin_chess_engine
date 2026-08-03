cmake_minimum_required(VERSION 3.20)

project(chess_engine LANGUAGES CXX)

find_package(Threads REQUIRED)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(chess_core
    src/board.cpp
    src/evaluation.cpp
    src/move_input.cpp
    src/search.cpp
)

target_include_directories(chess_core PUBLIC include)
target_link_libraries(chess_core PRIVATE Threads::Threads)

add_executable(penguin_uci src/uci_main.cpp)
target_link_libraries(penguin_uci PRIVATE chess_core Threads::Threads)

if(APPLE)
    add_executable(chess_engine MACOSX_BUNDLE
        src/main.cpp
        src/gui_main.mm
    )
    set_source_files_properties(src/gui_main.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc"
    )
    set_target_properties(chess_engine PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Chess Engine"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.adityaarora.chessengine"
        OBJCXX_STANDARD 20
        OBJCXX_STANDARD_REQUIRED ON
        OBJCXX_EXTENSIONS OFF
    )
    target_link_libraries(chess_engine PRIVATE chess_core "-framework Cocoa")
else()
    add_executable(chess_engine src/main.cpp)
    target_link_libraries(chess_engine PRIVATE chess_core)
endif()
