cmake_minimum_required(VERSION 3.20)
project(wxNotepad2Tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

function(configure_test_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Werror)
    endif()
endfunction()

add_executable(custom_link_tests custom_link_tests.cpp)
target_include_directories(custom_link_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
configure_test_warnings(custom_link_tests)
add_test(NAME custom_link_tests COMMAND custom_link_tests)

# Locate wxWidgets (CONFIG mode for vcpkg on Windows, Module mode for system wx-config on Linux/macOS)
if(WIN32)
    set(wxWidgets_USE_STATIC ON)
endif()
set(WX_TEST_LIBS "")
find_package(wxWidgets CONFIG QUIET COMPONENTS core base stc)
if(TARGET wx::stc)
    set(WX_TEST_LIBS wx::core wx::base wx::stc)
else()
    find_package(wxWidgets QUIET COMPONENTS core base stc)
    if(wxWidgets_FOUND)
        include(${wxWidgets_USE_FILE})
        set(WX_TEST_LIBS ${wxWidgets_LIBRARIES})
    endif()
endif()

if(WX_TEST_LIBS)
    add_executable(find_replace_regression_test find_replace_regression_test.cpp)
    target_include_directories(find_replace_regression_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(find_replace_regression_test PRIVATE ${WX_TEST_LIBS})
    configure_test_warnings(find_replace_regression_test)
    # Keep assert() checks active in Release builds for find_replace_regression_test
    target_compile_options(find_replace_regression_test PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>
    )
    add_test(NAME find_replace_regression_test COMMAND find_replace_regression_test)

    add_executable(replace_all_fast_path_test replace_all_fast_path_test.cpp)
    target_include_directories(replace_all_fast_path_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(replace_all_fast_path_test PRIVATE ${WX_TEST_LIBS})
    configure_test_warnings(replace_all_fast_path_test)
    add_test(NAME replace_all_fast_path_test COMMAND replace_all_fast_path_test)
else()
    message(STATUS "wxWidgets (core/base/stc) not found; skipping wxSTC-based regression tests")
endif()
