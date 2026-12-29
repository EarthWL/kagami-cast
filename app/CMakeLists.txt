# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(KagamiCast VERSION 1.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Optimised build unless the caller asks for something else
# (an existing build dir with an empty CMAKE_BUILD_TYPE is switched to Release too).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Product name shown to users; build-all.sh passes the value from product.conf.
set(APP_DISPLAY_NAME "Kagami Cast" CACHE STRING "Product name shown to users (ASCII)")

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets LinguistTools)

# Version and name reach the code through a generated header (no quoted -D values,
# which windres is known to mangle when they also land on the .rc command line).
configure_file(app_config.h.in ${CMAKE_CURRENT_BINARY_DIR}/app_config.h @ONLY)

set(PANEL_SOURCES
    Theme.cpp
    Theme.h
    UiLanguage.cpp
    UiLanguage.h
    MainWindow.cpp
    MainWindow.h
)

set(APP_SOURCES main.cpp)

# Icon + version information embedded in the .exe
if(WIN32)
    enable_language(RC)
    configure_file(app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)
    list(APPEND APP_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
endif()

# WIN32 -> GUI subsystem (no console window pops up)
add_executable(KagamiCast WIN32 ${APP_SOURCES})

# External catalogs, beside the executable in both the build and packaged layouts.
set(TS_FILES
    translations/KagamiCast_en-US.ts
    translations/KagamiCast_th-TH.ts
    translations/KagamiCast_zh-CN.ts
)
set_source_files_properties(${TS_FILES} PROPERTIES OUTPUT_LOCATION "${CMAKE_CURRENT_BINARY_DIR}/translations")
qt_add_lrelease(KagamiCast TS_FILES ${TS_FILES} OPTIONS -nounfinished QM_FILES_OUTPUT_VARIABLE QM_FILES)
if(CMAKE_CONFIGURATION_TYPES)
    add_custom_target(stage_translations
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${QM_FILES} "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/translations"
        DEPENDS ${QM_FILES}
        VERBATIM)
    add_dependencies(KagamiCast stage_translations)
endif()

add_library(KagamiPanel STATIC ${PANEL_SOURCES})
target_include_directories(KagamiPanel PUBLIC ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(KagamiPanel PUBLIC Qt6::Widgets)
if(WIN32)
    target_link_libraries(KagamiPanel PRIVATE dxgi) # OBS adapter lookup
endif()
if(MSVC)
    target_compile_options(KagamiPanel PUBLIC $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()
target_link_libraries(KagamiCast PRIVATE KagamiPanel)

# No machine-specific paths are compiled in: uxplay.exe and the GStreamer runtime
# are found next to KagamiCast.exe (override with UXPLAY_EXE for development).

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(LocalizationTest tests/LocalizationTest.cpp)
    target_link_libraries(LocalizationTest PRIVATE KagamiPanel Qt6::Test)
    add_dependencies(LocalizationTest KagamiCast)
    # Extract into the build tree. CI never rewrites the checked-in TS files.
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/messages.ts"
        COMMAND Qt6::lupdate main.cpp ${PANEL_SOURCES} -locations none -no-obsolete
                -ts "${CMAKE_CURRENT_BINARY_DIR}/messages.ts"
        DEPENDS main.cpp ${PANEL_SOURCES}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM)
    add_custom_target(extract_messages DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/messages.ts")
    add_dependencies(LocalizationTest extract_messages)
    add_test(NAME localization COMMAND LocalizationTest)
    add_executable(AppearanceTest tests/AppearanceTest.cpp)
    target_link_libraries(AppearanceTest PRIVATE KagamiPanel Qt6::Test)
    add_dependencies(AppearanceTest KagamiCast)
    add_test(NAME appearance COMMAND AppearanceTest)
    set_tests_properties(localization appearance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
