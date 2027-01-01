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

find_package(unofficial-sqlite3 CONFIG QUIET)
if(TARGET unofficial::sqlite3::sqlite3)
    set(WXNOTEPAD2_SQLITE3_TARGET unofficial::sqlite3::sqlite3)
else()
    find_package(SQLite3 REQUIRED)
    set(WXNOTEPAD2_SQLITE3_TARGET SQLite::SQLite3)
endif()

add_executable(fts5_style_v2_regression_test fts5_style_v2_regression_test.cpp)
target_include_directories(fts5_style_v2_regression_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fts5_style_v2_regression_test PRIVATE ${WXNOTEPAD2_SQLITE3_TARGET})

if(MSVC)
    target_compile_options(fts5_style_v2_regression_test PRIVATE /utf-8 /W4)
else()
    target_compile_options(fts5_style_v2_regression_test PRIVATE -Wall -Wextra -Werror)
endif()

add_test(NAME fts5_style_v2_regression_test COMMAND fts5_style_v2_regression_test)
