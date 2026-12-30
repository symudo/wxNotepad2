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

add_executable(note_link_tests note_link_tests.cpp)
target_include_directories(note_link_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    target_compile_definitions(note_link_tests PRIVATE NOTE_LINK_TESTS_WITH_SQLITE=1)
    target_link_libraries(note_link_tests PRIVATE SQLite::SQLite3)
endif()

if(MSVC)
    target_compile_options(note_link_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(note_link_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME note_link_tests COMMAND note_link_tests)
