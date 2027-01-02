cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(wxNotepad2Tests LANGUAGES CXX)
    enable_testing()
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(add_wxnotepad2_test target_name source_file)
    cmake_parse_arguments(ARG "KEEP_ASSERTS" "" "" ${ARGN})

    add_executable(${target_name} ${source_file})
    target_include_directories(${target_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")

    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /W4)
        if(ARG_KEEP_ASSERTS)
            target_compile_options(${target_name} PRIVATE /UNDEBUG)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Werror)
        if(ARG_KEEP_ASSERTS)
            target_compile_options(${target_name} PRIVATE -UNDEBUG)
        endif()
    endif()

    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

add_wxnotepad2_test(custom_link_tests custom_link_tests.cpp)
add_wxnotepad2_test(quick_switch_matcher_tests QuickSwitchMatcherTest.cpp KEEP_ASSERTS)
add_wxnotepad2_test(file_url_validator_tests test_file_url_validator.cpp)
add_wxnotepad2_test(helper_regression_tests helper_regression_tests.cpp)
add_wxnotepad2_test(error_log_tests error_log_tests.cpp KEEP_ASSERTS)

set(WX_TEST_LIBS "")
set(WX_TEST_INCLUDE_DIRS "")
set(WX_TEST_DEFINITIONS "")
set(WX_TEST_CXX_FLAGS "")
if(TARGET wx::stc)
    set(WX_TEST_LIBS wx::core wx::base wx::stc)
else()
    if(WIN32)
        set(wxWidgets_USE_STATIC ON)
    endif()
    find_package(wxWidgets CONFIG QUIET COMPONENTS core base stc)
    if(TARGET wx::stc)
        set(WX_TEST_LIBS wx::core wx::base wx::stc)
    else()
        find_package(wxWidgets QUIET COMPONENTS core base stc)
        if(wxWidgets_FOUND)
            set(WX_TEST_LIBS ${wxWidgets_LIBRARIES})
            set(WX_TEST_INCLUDE_DIRS ${wxWidgets_INCLUDE_DIRS})
            set(WX_TEST_DEFINITIONS ${wxWidgets_DEFINITIONS})
            separate_arguments(WX_TEST_CXX_FLAGS NATIVE_COMMAND "${wxWidgets_CXX_FLAGS}")
        endif()
    endif()
endif()

if(WX_TEST_LIBS)
    foreach(wx_target IN ITEMS find_replace_regression_test replace_all_fast_path_test)
        add_wxnotepad2_test(${wx_target} ${wx_target}.cpp KEEP_ASSERTS)
        target_link_libraries(${wx_target} PRIVATE ${WX_TEST_LIBS})
        if(WX_TEST_INCLUDE_DIRS)
            target_include_directories(${wx_target} PRIVATE ${WX_TEST_INCLUDE_DIRS})
        endif()
        if(WX_TEST_DEFINITIONS)
            target_compile_definitions(${wx_target} PRIVATE ${WX_TEST_DEFINITIONS})
        endif()
        if(WX_TEST_CXX_FLAGS)
            target_compile_options(${wx_target} PRIVATE ${WX_TEST_CXX_FLAGS})
        endif()
        set_tests_properties(${wx_target} PROPERTIES TIMEOUT 60)
    endforeach()
endif()

add_wxnotepad2_test(export_serializer_tests export_serializer_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(tree_save_gate_tests tree_save_gate_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(display_events_test display_events_test.cpp KEEP_ASSERTS)
target_include_directories(display_events_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/wx_stubs")

add_wxnotepad2_test(card_view_layout_tests card_view_layout_tests.cpp KEEP_ASSERTS)

if(NOT TARGET unofficial::sqlite3::sqlite3)
    find_package(unofficial-sqlite3 CONFIG QUIET)
endif()
if(TARGET unofficial::sqlite3::sqlite3)
    set(SQLITE3_TEST_TARGET unofficial::sqlite3::sqlite3)
else()
    find_package(SQLite3 REQUIRED)
    set(SQLITE3_TEST_TARGET SQLite::SQLite3)
endif()

add_wxnotepad2_test(card_search_tests card_search_tests.cpp KEEP_ASSERTS)
target_link_libraries(card_search_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(sqlite_transaction_guard_tests sqlite_transaction_guard_tests.cpp KEEP_ASSERTS)
target_link_libraries(sqlite_transaction_guard_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(note_export_tests note_export_tests.cpp KEEP_ASSERTS)
target_link_libraries(note_export_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(note_revision_tests note_revision_tests.cpp KEEP_ASSERTS)
target_link_libraries(note_revision_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(global_search_title_match_test global_search_title_match_test.cpp KEEP_ASSERTS)
target_link_libraries(global_search_title_match_test PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(structured_search_tests structured_search_tests.cpp KEEP_ASSERTS)
target_link_libraries(structured_search_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(fts5_style_v2_regression_test fts5_style_v2_regression_test.cpp)
target_link_libraries(fts5_style_v2_regression_test PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(sqlite_guard_tests test_sqlite_guard.cpp KEEP_ASSERTS)
target_link_libraries(sqlite_guard_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(note_read_debounce_test note_read_debounce_test.cpp KEEP_ASSERTS)
target_link_libraries(note_read_debounce_test PRIVATE ${SQLITE3_TEST_TARGET})
target_compile_definitions(note_read_debounce_test PRIVATE WXNOTEPAD2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")

add_wxnotepad2_test(web_clipper_query_tests web_clipper_query_tests.cpp KEEP_ASSERTS)
target_link_libraries(web_clipper_query_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(note_link_tests note_link_tests.cpp KEEP_ASSERTS)
target_compile_definitions(note_link_tests PRIVATE NOTE_LINK_TESTS_WITH_SQLITE=1)
target_link_libraries(note_link_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(theme_helper_tests theme_helper_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(http_append_guard_tests test_http_append_guard.cpp KEEP_ASSERTS)
add_wxnotepad2_test(http_server_contract_tests http_server_contract_tests.cpp KEEP_ASSERTS)
target_link_libraries(http_server_contract_tests PRIVATE ${SQLITE3_TEST_TARGET})
target_compile_definitions(http_server_contract_tests PRIVATE WXNOTEPAD2_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

add_wxnotepad2_test(operation_feedback_tests operation_feedback_tests.cpp KEEP_ASSERTS)
add_wxnotepad2_test(navigation_history_tests navigation_history_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(card_menu_action_tests card_menu_action_tests.cpp KEEP_ASSERTS)
target_link_libraries(card_menu_action_tests PRIVATE ${SQLITE3_TEST_TARGET})
target_compile_definitions(card_menu_action_tests PRIVATE WXNOTEPAD2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")

add_wxnotepad2_test(editor_folding_helper_tests editor_folding_helper_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(editor_text_transform_helper_tests editor_text_transform_helper_tests.cpp KEEP_ASSERTS)

add_wxnotepad2_test(tree_db_helper_tests tree_db_helper_tests.cpp KEEP_ASSERTS)
target_link_libraries(tree_db_helper_tests PRIVATE ${SQLITE3_TEST_TARGET})

add_wxnotepad2_test(tree_search_helper_tests tree_search_helper_tests.cpp KEEP_ASSERTS)
target_link_libraries(tree_search_helper_tests PRIVATE ${SQLITE3_TEST_TARGET})
