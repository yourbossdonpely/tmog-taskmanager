cmake_minimum_required(VERSION 3.24)

project(TaskManagerOG
    VERSION 0.3.2
    DESCRIPTION "TaskManagerOG by Don PELY"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Network)
qt_standard_project_setup()

add_library(tmog_core STATIC
    src/core/app_history.cpp
    src/core/app_history.h
    src/core/audit.cpp
    src/core/audit.h
    src/core/benchmark.cpp
    src/core/benchmark.h
    src/core/deep_space.cpp
    src/core/deep_space.h
    src/core/drivers.h
    src/core/drivers_parse.cpp
    src/core/drivers_parse.h
    src/core/flight_recorder.cpp
    src/core/flight_recorder.h
    src/core/settings.cpp
    src/core/settings.h
    src/core/version.h
    src/core/metrics.cpp
    src/core/metrics.h
    src/core/metrics_parse.cpp
    src/core/metrics_parse.h
    src/core/metrics_internal.h
    src/core/smc.cpp
    src/core/smc.h
    src/core/process_actions.h
    src/core/updater.cpp
    src/core/updater.h
    src/core/startup_actions.h
    src/core/startup_common.cpp
)

target_include_directories(tmog_core PUBLIC src)
target_link_libraries(tmog_core PUBLIC Qt6::Core Qt6::Gui)

if(WIN32)
    target_sources(tmog_core PRIVATE src/core/metrics_win.cpp src/core/actions_win.cpp
        src/core/app_actions_win.cpp
        src/core/drivers_win.cpp
        src/core/service_actions_win.cpp
        src/core/startup_win.cpp)
    target_compile_definitions(tmog_core PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(tmog_core PRIVATE iphlpapi pdh psapi dxgi ws2_32 wtsapi32 netapi32
        version wintrust crypt32 ntdll setupapi cfgmgr32 ole32 oleaut32)
elseif(APPLE)
    enable_language(OBJCXX)
    target_sources(tmog_core PRIVATE src/core/metrics_mac.cpp src/core/metrics_mac_thermal.mm
        src/core/actions_posix.cpp
        src/core/users_posix.cpp
        src/core/app_actions_mac.cpp
        src/core/drivers_mac.cpp
        src/core/service_actions_mac.cpp
        src/core/startup_mac.cpp)
    target_link_libraries(tmog_core PRIVATE "-framework IOKit" "-framework Foundation")
elseif(UNIX)
    target_sources(tmog_core PRIVATE src/core/metrics_linux.cpp src/core/actions_posix.cpp
        src/core/users_posix.cpp
        src/core/app_actions_linux.cpp
        src/core/drivers_linux.cpp
        src/core/service_actions_linux.cpp
        src/core/startup_linux.cpp)
endif()
target_compile_definitions(tmog_core PUBLIC
    TMOG_VERSION="${PROJECT_VERSION}"
    TMOG_PRODUCT_NAME="TaskManagerOG by Don PELY"
)

if(MSVC)
    target_compile_options(tmog_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(tmog_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

qt_add_executable(TaskManagerOG
    src/app/main.cpp
    src/ui/main_window.cpp
    src/ui/main_window.h
    src/ui/command_palette.cpp
    src/ui/command_palette.h
    src/ui/destination_page.cpp
    src/ui/destination_page.h
    src/ui/core_grid.cpp
    src/ui/history_chart.cpp
    src/ui/history_chart.h
    src/ui/icons.cpp
    src/ui/icons.h
    src/ui/nav_delegate.cpp
    src/ui/nav_delegate.h
    src/ui/performance_page.cpp
    src/ui/performance_page.h
    src/ui/reading_style.h
    src/ui/settings_dialog.cpp
    src/ui/summary_page.cpp
    src/ui/summary_page.h
    src/ui/settings_dialog.h
    src/ui/theme.cpp
    src/ui/theme.h
    assets/icons/app.qrc
    src/ui/percent_bar.cpp
    src/ui/percent_bar.h
    src/ui/processes_page.cpp
    src/ui/processes_page.h
    src/ui/power_page.cpp
    src/ui/power_page.h
    src/ui/system_info_page.cpp
    src/ui/system_info_page.h
    src/ui/startup_page.cpp
    src/ui/startup_page.h
    src/ui/connections_page.cpp
    src/ui/connections_page.h
    src/ui/benchmarks_page.cpp
    src/ui/benchmarks_page.h
    src/ui/app_history_page.cpp
    src/ui/app_history_page.h
    src/ui/deep_space_page.cpp
    src/ui/deep_space_page.h
    src/ui/drivers_page.cpp
    src/ui/drivers_page.h
    src/ui/flight_recorder_page.cpp
    src/ui/flight_recorder_page.h
    src/ui/installed_apps_page.cpp
    src/ui/installed_apps_page.h
    src/ui/services_page.cpp
    src/ui/services_page.h
    src/ui/users_page.cpp
    src/ui/users_page.h
)
if(WIN32)
    target_sources(TaskManagerOG PRIVATE assets/icons/windows/app.rc)
endif()
target_link_libraries(TaskManagerOG PRIVATE tmog_core Qt6::Widgets Qt6::Network)

if(MSVC)
    target_compile_options(TaskManagerOG PRIVATE /W4 /permissive-)
else()
    target_compile_options(TaskManagerOG PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(TaskManagerOG PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
    OUTPUT_NAME "TaskManagerOG"
    MACOSX_BUNDLE_BUNDLE_NAME "TaskManagerOG"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.donpely.taskmanagerog"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)

if(APPLE)
    set(TMOG_ICONSET ${CMAKE_CURRENT_BINARY_DIR}/AppIcon.iconset)
    set(TMOG_ICNS ${CMAKE_CURRENT_BINARY_DIR}/AppIcon.icns)
    set(TMOG_MASTER ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/logo-master-gold.png)
    add_custom_command(
        OUTPUT ${TMOG_ICNS}
        COMMAND ${CMAKE_COMMAND} -E remove_directory ${TMOG_ICONSET}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${TMOG_ICONSET}
        COMMAND sips -z 16 16 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_16x16.png
        COMMAND sips -z 32 32 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_16x16@2x.png
        COMMAND sips -z 32 32 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_32x32.png
        COMMAND sips -z 64 64 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_32x32@2x.png
        COMMAND sips -z 128 128 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_128x128.png
        COMMAND sips -z 256 256 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_128x128@2x.png
        COMMAND sips -z 256 256 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_256x256.png
        COMMAND sips -z 512 512 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_256x256@2x.png
        COMMAND sips -z 512 512 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_512x512.png
        COMMAND sips -z 1024 1024 ${TMOG_MASTER} --out ${TMOG_ICONSET}/icon_512x512@2x.png
        COMMAND iconutil -c icns ${TMOG_ICONSET} -o ${TMOG_ICNS}
        DEPENDS ${TMOG_MASTER}
        COMMENT "Building AppIcon.icns"
        VERBATIM)
    add_custom_target(tmog_appicon ALL DEPENDS ${TMOG_ICNS})
    target_sources(TaskManagerOG PRIVATE ${TMOG_ICNS})
    set_source_files_properties(${TMOG_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(TaskManagerOG PROPERTIES MACOSX_BUNDLE_ICON_FILE "AppIcon")
    add_dependencies(TaskManagerOG tmog_appicon)
endif()

add_executable(tmog_cli
    src/app/cli_main.cpp
)
target_link_libraries(tmog_cli PRIVATE tmog_core)
set_target_properties(tmog_cli PROPERTIES OUTPUT_NAME "tmog-cli")

if(MSVC)
    target_compile_options(tmog_cli PRIVATE /W4 /permissive-)
else()
    target_compile_options(tmog_cli PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS TaskManagerOG tmog_cli
    BUNDLE DESTINATION .
    RUNTIME DESTINATION bin
)

enable_testing()

add_executable(tmog_tests
    tests/test_main.cpp
    src/ui/theme.cpp
    src/ui/theme.h
)
target_link_libraries(tmog_tests PRIVATE tmog_core Qt6::Widgets)
target_include_directories(tmog_tests PRIVATE src)

if(MSVC)
    target_compile_options(tmog_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(tmog_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME tmog_tests COMMAND tmog_tests)
