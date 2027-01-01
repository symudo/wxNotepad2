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

find_package(SQLite3 QUIET)
if(SQLite3_FOUND)
    add_executable(global_search_title_match_test global_search_title_match_test.cpp)
    target_include_directories(global_search_title_match_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(global_search_title_match_test PRIVATE SQLite::SQLite3)
    if(MSVC)
        target_compile_options(global_search_title_match_test PRIVATE /utf-8 /W4)
    else()
        target_compile_options(global_search_title_match_test PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME global_search_title_match_test COMMAND global_search_title_match_test)
endif()
