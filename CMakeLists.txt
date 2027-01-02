cmake_minimum_required(VERSION 3.20)
add_compile_options(
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
    $<$<CXX_COMPILER_ID:GNU>:-finput-charset=UTF-8>
    $<$<CXX_COMPILER_ID:GNU>:-fexec-charset=GBK>
)
project(wxNotepad2 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_C_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(WXNOTEPAD2_WARNINGS_AS_ERRORS "Treat compiler warnings as errors on wxNotepad2" ON)

set(wxWidgets_USE_STATIC ON)
find_package(wxWidgets CONFIG REQUIRED COMPONENTS core base stc adv net)
find_package(oniguruma CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(unofficial-tinyexpr CONFIG REQUIRED)
find_package(unofficial-mongoose CONFIG REQUIRED)
find_path(PICOJSON_INCLUDE_DIRS "picojson/picojson.h")

set(SOURCE_FILES
    App.cpp
    events.cpp
    mainFrame.cpp
    BacklinksPanel.cpp
    FindReplaceBar.cpp
    FontStylePanel.cpp
    MainFramePersistence.cpp
    MainFrameTheme.cpp
    MainFrameServer.cpp
    MainFrameWin32.cpp
    MyCardViewPanel.cpp
    MySTC.cpp
    MySTCIndicators.cpp
    MySTCLinks.cpp
    MySTCEditCommands.cpp
    MySTCStyleOutline.cpp
    WikiLinkPopup.cpp
    ImagePreviewPopup.cpp
    CompositeDropTarget.cpp
    MyTreeCtrl.cpp
    MyTreeCtrlPersistence.cpp
    MyTreeCtrlMenus.cpp
    MyTreeCtrlSearchTags.cpp
    MyTreeCtrlImportExport.cpp
    MyTreeCtrlDragDrop.cpp
    Tray.cpp
    Dialogs.cpp
    SettingDialog.cpp
    MongooseServer.cpp)

set(RESOURCE_FILES
    app.rc
    wx_dpi_aware_pmv2.manifest
   )
add_executable(wxNotepad2 ${SOURCE_FILES} ${RESOURCE_FILES} )
target_precompile_headers(wxNotepad2 PRIVATE  "pch.h")
target_include_directories(wxNotepad2 SYSTEM PRIVATE ${PICOJSON_INCLUDE_DIRS})

if(MSVC)
    target_compile_options(wxNotepad2 PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/W4>
        $<$<COMPILE_LANGUAGE:CXX>:/permissive->
        $<$<COMPILE_LANGUAGE:CXX>:/external:anglebrackets>
        $<$<COMPILE_LANGUAGE:CXX>:/external:W0>
    )
    if(WXNOTEPAD2_WARNINGS_AS_ERRORS)
        target_compile_options(wxNotepad2 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/WX>)
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(wxNotepad2 PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
    )
    if(WXNOTEPAD2_WARNINGS_AS_ERRORS)
        target_compile_options(wxNotepad2 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Werror>)
    endif()
endif()

if(WIN32)
    set_target_properties(wxNotepad2 PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
endif()

target_link_libraries(wxNotepad2 PRIVATE
    wx::core wx::base wx::stc wx::adv wx::net
    oniguruma::onig
    unofficial::sqlite3::sqlite3
    unofficial::tinyexpr::tinyexpr
    unofficial::mongoose::mongoose
    dwrite
    dwmapi
)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
