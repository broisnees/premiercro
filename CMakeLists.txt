# A1Edit with CMake: the same app and tests as a1edit.pro, for
# Windows (MSVC), macOS (an .app bundle) and Linux. qmake keeps working;
# this file reads the same sources, QML, shaders and assets by name.
#
#   cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-cmake --parallel
#   ctest --test-dir build-cmake --output-on-failure
#
# FFmpeg comes from pkg-config when it's there (Linux, Homebrew, MSYS2);
# otherwise point FFMPEG_ROOT at a folder with include/ and lib/ (the
# shared builds from BtbN or gyan.dev on Windows).
cmake_minimum_required(VERSION 3.21)
project(a1edit VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(A1EDIT_TESTS "Build the unit tests" ON)

set(QT_NO_PRIVATE_MODULE_WARNING ON) # rhi headers are Qt private; I pin Qt in CI
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Multimedia Concurrent ShaderTools)
# Qt 6.10 and later want private modules asked for by name.
find_package(Qt6 QUIET COMPONENTS GuiPrivate MultimediaPrivate)
if(A1EDIT_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
endif()
qt_standard_project_setup()

# ---- FFmpeg -------------------------------------------------------------------
set(FFMPEG_ROOT "" CACHE PATH "FFmpeg install with include/ and lib/, when pkg-config can't find it")
set(FFMPEG_LIBRARIES avformat avcodec avutil swscale swresample)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT FFMPEG_ROOT)
    pkg_check_modules(FFMPEG IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
endif()
if(TARGET PkgConfig::FFMPEG)
    add_library(a1edit_ffmpeg INTERFACE)
    target_link_libraries(a1edit_ffmpeg INTERFACE PkgConfig::FFMPEG)
else()
    find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h HINTS "${FFMPEG_ROOT}/include")
    if(NOT FFMPEG_INCLUDE_DIR)
        message(FATAL_ERROR "FFmpeg headers not found: install FFmpeg's development files or set FFMPEG_ROOT")
    endif()
    add_library(a1edit_ffmpeg INTERFACE)
    target_include_directories(a1edit_ffmpeg INTERFACE "${FFMPEG_INCLUDE_DIR}")
    foreach(name IN LISTS FFMPEG_LIBRARIES)
        find_library(FFMPEG_${name}_LIBRARY NAMES ${name} HINTS "${FFMPEG_ROOT}/lib")
        if(NOT FFMPEG_${name}_LIBRARY)
            message(FATAL_ERROR "FFmpeg library ${name} not found: set FFMPEG_ROOT")
        endif()
        target_link_libraries(a1edit_ffmpeg INTERFACE "${FFMPEG_${name}_LIBRARY}")
    endforeach()
endif()

# ---- Sources ------------------------------------------------------------------
set(SRC "${CMAKE_CURRENT_SOURCE_DIR}/src")
file(GLOB A1EDIT_SOURCES CONFIGURE_DEPENDS "${SRC}/*.cpp" "${SRC}/*.h")
list(REMOVE_ITEM A1EDIT_SOURCES "${SRC}/main.cpp")

# Everything but main.cpp, shared by the app and the test binary.
add_library(a1edit_core STATIC ${A1EDIT_SOURCES})
target_include_directories(a1edit_core PUBLIC "${SRC}")
# Vulkan's headers where the system has none (the Windows build): with them
# the interface can try Vulkan before drawing on the CPU (main.cpp).
set(VULKAN_HEADERS_DIR "" CACHE PATH "Folder holding vulkan/vulkan.h, if not on the include path")
if(VULKAN_HEADERS_DIR)
    target_include_directories(a1edit_core PUBLIC "${VULKAN_HEADERS_DIR}")
endif()
target_link_libraries(a1edit_core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia Qt6::Concurrent a1edit_ffmpeg)
if(TARGET Qt6::GuiPrivate)
    target_link_libraries(a1edit_core PUBLIC Qt6::GuiPrivate)
endif()
if(TARGET Qt6::MultimediaPrivate)
    target_link_libraries(a1edit_core PUBLIC Qt6::MultimediaPrivate)
endif()
# The desktop portal file chooser is a Linux thing; macOS and Windows use
# Qt Quick's native dialogs.
if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(a1edit_core PUBLIC Qt6::DBus)
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_PORTAL)
endif()
# Camera RAW SDKs (src/rawsdk.h), each built in when its folder is given.
set(BRAW_SDK_DIR "$ENV{BRAW_SDK_DIR}" CACHE PATH "Blackmagic RAW SDK folder (with Include/), for .braw")
set(R3DSDK_DIR "$ENV{R3DSDK_DIR}" CACHE PATH "RED R3D SDK folder (with Include/ and Lib/), for .r3d")
if(BRAW_SDK_DIR)
    target_sources(a1edit_core PRIVATE "${BRAW_SDK_DIR}/Include/BlackmagicRawAPIDispatch.cpp")
    target_include_directories(a1edit_core PUBLIC "${BRAW_SDK_DIR}/Include")
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_BRAW)
    target_link_libraries(a1edit_core PUBLIC ${CMAKE_DL_LIBS})
endif()
if(R3DSDK_DIR)
    file(GLOB R3D_LIBS "${R3DSDK_DIR}/Lib/linux64/libR3DSDKPIC*.a")
    target_include_directories(a1edit_core PUBLIC "${R3DSDK_DIR}/Include")
    target_compile_definitions(a1edit_core PUBLIC A1EDIT_R3D)
    target_link_libraries(a1edit_core PUBLIC ${R3D_LIBS} ${CMAKE_DL_LIBS})
endif()
if(MSVC)
    # Sources are UTF-8 (the × and · in labels), and FFmpeg's headers want
    # the C99 macros MSVC hides by default.
    target_compile_options(a1edit_core PUBLIC /utf-8 /permissive- /Zc:__cplusplus)
    target_compile_definitions(a1edit_core PUBLIC NOMINMAX _USE_MATH_DEFINES __STDC_CONSTANT_MACROS)
endif()

# ---- Resources: QML, shaders, catalogs, looks, templates -------------------------
# qmldir is written here as qmake writes it: Style and Ui are singletons,
# every other .qml file is a component.
file(GLOB QML_FILES CONFIGURE_DEPENDS "${SRC}/qml/*.qml")
set(QMLDIR_TEXT "singleton Style 1.0 Style.qml\nsingleton Ui 1.0 Ui.qml\n")
foreach(file IN LISTS QML_FILES)
    get_filename_component(component "${file}" NAME_WE)
    if(NOT component MATCHES "^(Style|Ui|Main)$")
        string(APPEND QMLDIR_TEXT "${component} 1.0 ${component}.qml\n")
    endif()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/qmldir" CONTENT "${QMLDIR_TEXT}")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/qmldir" PROPERTIES QT_RESOURCE_ALIAS "qml/qmldir")

file(GLOB I18N_FILES CONFIGURE_DEPENDS "${SRC}/i18n/*.json")
file(GLOB TEMPLATE_FILES CONFIGURE_DEPENDS "${SRC}/templates/*.json")
file(GLOB LOOK_FILES CONFIGURE_DEPENDS "${SRC}/looks/*.cube")
file(GLOB MODEL_FILES CONFIGURE_DEPENDS "${SRC}/models/*.xml") # the face cascade (facefind.cpp)
file(GLOB SHADER_FILES CONFIGURE_DEPENDS "${SRC}/shaders/*.vert" "${SRC}/shaders/*.frag")
set(ASSET_FILES ${QML_FILES} ${I18N_FILES} ${TEMPLATE_FILES} ${LOOK_FILES} ${MODEL_FILES} "${SRC}/skill/SKILL.md" "${SRC}/icon.svg")

# Resources go on each executable so nothing depends on static
# initializers surviving the link. Each gets its own names: two targets
# sharing one generated qrc_*.cpp race to write it in a parallel build.
function(a1edit_add_resources target)
    qt_add_resources(${target} ${target}_assets PREFIX "/" BASE "${SRC}"
        FILES ${ASSET_FILES} "${CMAKE_CURRENT_BINARY_DIR}/qmldir")
    # The same qsb step as qmake: SPIR-V plus GLSL, HLSL and MSL, served
    # at :/shaders/<name>.qsb. PRECOMPILE (Windows only) stores Direct3D
    # bytecode made by fxc at build time: left as HLSL source, the shaders
    # are compiled by D3DCompile when first drawn, which for these large
    # shaders takes minutes and freezes the monitor (or stalls an export).
    qt_add_shaders(${target} ${target}_shaders PREFIX "/" BASE "${SRC}" PRECOMPILE
        GLSL "100 es,120,150" HLSL 50 MSL 12 FILES ${SHADER_FILES})
endfunction()

# ---- The app ---------------------------------------------------------------------
qt_add_executable(a1edit WIN32 MACOSX_BUNDLE "${SRC}/main.cpp")
target_link_libraries(a1edit PRIVATE a1edit_core)
a1edit_add_resources(a1edit)
set_target_properties(a1edit PROPERTIES
    OUTPUT_NAME a1edit
    MACOSX_BUNDLE_BUNDLE_NAME "A1Edit"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.a1edit"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    # bin/package-macos.sh makes a1edit.icns from src/icon.svg.
    MACOSX_BUNDLE_ICON_FILE a1edit.icns
    # Ours adds the microphone's usage description for voice-overs.
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/assets/Info.plist.in")
if(APPLE AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns")
    target_sources(a1edit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/a1edit.icns" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
if(WIN32 AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/a1edit.ico")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/a1edit.rc"
         CONTENT "IDI_ICON1 ICON \"${CMAKE_CURRENT_BINARY_DIR}/a1edit.ico\"\n")
    target_sources(a1edit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/a1edit.rc")
endif()

install(TARGETS a1edit BUNDLE DESTINATION . RUNTIME DESTINATION bin)
if(UNIX AND NOT APPLE)
    install(FILES "${SRC}/icon.svg" DESTINATION share/icons/hicolor/scalable/apps RENAME a1edit.svg)
    install(FILES pkgbuild/a1edit.desktop DESTINATION share/applications)
    install(FILES pkgbuild/a1edit-mime.xml DESTINATION share/mime/packages RENAME a1edit.xml)
    install(FILES pkgbuild/a1edit-project.svg DESTINATION share/icons/hicolor/scalable/mimetypes
            RENAME application-x-a1edit-project.svg)
endif()

# ---- Tests ----------------------------------------------------------------------
if(A1EDIT_TESTS)
    enable_testing()
    qt_add_executable(a1edit_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/a1edit_tests.cpp")
    target_link_libraries(a1edit_tests PRIVATE a1edit_core Qt6::Test)
    a1edit_add_resources(a1edit_tests)
    add_test(NAME a1edit_tests COMMAND a1edit_tests)
    # No display on CI machines; the tests render on the CPU anyway.
    set_tests_properties(a1edit_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
