cmake_minimum_required(VERSION 3.20)
project(wxNotepad2Tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

add_executable(custom_link_tests custom_link_tests.cpp)
target_include_directories(custom_link_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_executable(card_view_layout_tests card_view_layout_tests.cpp)
target_include_directories(card_view_layout_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(MSVC)
    target_compile_options(custom_link_tests PRIVATE /utf-8 /W4)
    target_compile_options(card_view_layout_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(custom_link_tests PRIVATE -Wall -Wextra -Werror)
    target_compile_options(card_view_layout_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME custom_link_tests COMMAND custom_link_tests)
add_test(NAME card_view_layout_tests COMMAND card_view_layout_tests)

find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    add_executable(card_search_tests card_search_tests.cpp)
    target_include_directories(card_search_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(card_search_tests PRIVATE SQLite::SQLite3)
    if(MSVC)
        target_compile_options(card_search_tests PRIVATE /utf-8 /W4)
    else()
        target_compile_options(card_search_tests PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME card_search_tests COMMAND card_search_tests)
endif()
