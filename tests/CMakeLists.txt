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

add_executable(export_serializer_tests export_serializer_tests.cpp)
target_include_directories(export_serializer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(MSVC)
    target_compile_options(export_serializer_tests PRIVATE /utf-8 /W4)
else()
    target_compile_options(export_serializer_tests PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME export_serializer_tests COMMAND export_serializer_tests)

find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    add_executable(note_export_tests note_export_tests.cpp)
    target_include_directories(note_export_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(note_export_tests PRIVATE SQLite::SQLite3)
    if(MSVC)
        target_compile_options(note_export_tests PRIVATE /utf-8 /W4)
    else()
        target_compile_options(note_export_tests PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME note_export_tests COMMAND note_export_tests)
endif()
