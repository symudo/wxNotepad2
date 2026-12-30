cmake_minimum_required(VERSION 3.20)
project(wxNotepad2Tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

add_executable(custom_link_tests custom_link_tests.cpp)
target_include_directories(custom_link_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(MSVC)
    target_compile_options(custom_link_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(custom_link_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME custom_link_tests COMMAND custom_link_tests)

add_executable(tree_save_gate_tests tree_save_gate_tests.cpp)
target_include_directories(tree_save_gate_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(MSVC)
    target_compile_options(tree_save_gate_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(tree_save_gate_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME tree_save_gate_tests COMMAND tree_save_gate_tests)
