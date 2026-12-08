cmake_minimum_required(VERSION 3.16)
project(CourseRemoteDesktop LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "Configure this directory with a Windows toolchain. Build the Go relay separately.")
endif()

add_library(desktop_core
    windows/batch_task.cpp
    windows/desktop_tools.cpp
    windows/diagnostics.cpp
    windows/elevation.cpp
    windows/events.cpp
    windows/invitation.cpp
    windows/net.cpp
    windows/profile.cpp
    windows/sharer.cpp
    windows/tunnel.cpp
    windows/viewer.cpp
)
target_compile_features(desktop_core PUBLIC cxx_std_17)
target_compile_definitions(desktop_core PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0601 WINVER=0x0601)
target_link_libraries(desktop_core PUBLIC ole32 oleaut32 uuid ws2_32 bcrypt advapi32 shell32 mpr iphlpapi)
if(MSVC)
    target_compile_options(desktop_core PUBLIC /utf-8 /W4)
else()
    target_compile_options(desktop_core PUBLIC -Wall -Wextra -Wpedantic)
endif()

add_executable(RemoteViewer WIN32 windows/app.cpp windows/app.rc)
add_executable(RemoteSharer WIN32 windows/app.cpp windows/app.rc)
target_compile_definitions(RemoteSharer PRIVATE APP_SHARER)
foreach(app RemoteViewer RemoteSharer)
    target_link_libraries(${app} PRIVATE desktop_core)
    target_include_directories(${app} PRIVATE windows)
    if(MSVC)
        target_link_options(${app} PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_link_options(${app} PRIVATE -municode -static)
    endif()
endforeach()

add_custom_command(TARGET RemoteSharer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:RemoteSharer>/Scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/course-status.bat"
        "$<TARGET_FILE_DIR:RemoteSharer>/Scripts/course-status.bat")
set_property(TARGET RemoteSharer APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/course-status.bat")

include(CTest)
if(BUILD_TESTING)
    add_executable(DesktopSmoke tests/desktop_smoke.cpp)
    target_include_directories(DesktopSmoke PRIVATE windows)
    target_link_libraries(DesktopSmoke PRIVATE desktop_core)
    if(MINGW)
        target_link_options(DesktopSmoke PRIVATE -municode -static)
    endif()
    add_test(NAME DesktopPrimitives COMMAND DesktopSmoke)
endif()
