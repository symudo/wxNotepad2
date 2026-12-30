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

add_executable(http_append_guard_tests test_http_append_guard.cpp)
target_include_directories(http_append_guard_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(MSVC)
    target_compile_options(http_append_guard_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(http_append_guard_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME http_append_guard_tests COMMAND http_append_guard_tests)
