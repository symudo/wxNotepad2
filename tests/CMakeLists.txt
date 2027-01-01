cmake_minimum_required(VERSION 3.20)
project(wxNotepad2Tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

function(add_wxnotepad2_test target_name source_file)
    add_executable(${target_name} ${source_file})
    target_include_directories(${target_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Werror)
    endif()

    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

add_wxnotepad2_test(custom_link_tests custom_link_tests.cpp)
add_wxnotepad2_test(quick_switch_matcher_tests QuickSwitchMatcherTest.cpp)
add_wxnotepad2_test(file_url_validator_tests test_file_url_validator.cpp)
add_wxnotepad2_test(helper_regression_tests helper_regression_tests.cpp)
