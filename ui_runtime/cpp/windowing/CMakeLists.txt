set(QWINDOWKIT_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_WIDGETS ON CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_QUICK OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_DOCUMENTATIONS OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_ENABLE_WINDOWS_SYSTEM_BORDERS OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${PROJECT_SOURCE_DIR}/dev/third_party/qwindowkit ${PROJECT_BINARY_DIR}/qwindowkit)
add_library(frame_windowing STATIC
    ../ui/theme/application_branding.h ../ui/theme/application_branding.cpp
    frameless_window.h frameless_window.cpp title_bar.h title_bar.cpp
    window_shadow_policy.h window_shadow_policy.cpp
    corner_clip.h corner_clip.cpp
    native_resize_fill_win.h
    shadow_presentation.cpp
    native_shadow_bitmap.h native_shadow_bitmap.cpp
    native_shadow_platform.h native_shadow_platform.cpp
    x11_shadow_surface.h x11_shadow_surface.cpp
    linux_csd_state.h linux_csd_state.cpp imported/linux_csd_state_core.cpp
    window_hierarchy.h window_hierarchy.cpp window_services.h window_services.cpp
    imported/window_hierarchy_core.cpp
    imported/native_widget_host_agent.h imported/native_widget_host_agent.cpp
    imported/external_shadow_controller.h imported/external_shadow_controller.cpp
    imported/native_client_geometry_win.h
    imported/linux_helpers_core.cpp linux_helpers.h
)
target_link_libraries(frame_windowing PUBLIC Qt6::Widgets QWindowKit::Widgets frame_theme frame_update_io)
if(WIN32)
    add_dependencies(frame_windowing qt_windows_backend)
endif()
target_include_directories(frame_windowing PUBLIC ${PROJECT_SOURCE_DIR}/ui_runtime/cpp ${CMAKE_CURRENT_SOURCE_DIR}/imported)
file(GLOB APPLICATION_ICON_ASSETS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/ui_runtime/resources/branding/application-*.png")
qt_add_resources(frame_windowing application_branding PREFIX "/branding"
    BASE "${PROJECT_SOURCE_DIR}/ui_runtime/resources/branding" FILES ${APPLICATION_ICON_ASSETS})
add_custom_target(application_icon_contract
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/generate_application_icon.py --check VERBATIM)
add_dependencies(frame_windowing application_icon_contract)
add_dependencies(frame_update_io application_icon_contract)
file(GLOB UI_ICON_ASSETS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/ui_runtime/resources/icons/ui/light/*.png"
    "${PROJECT_SOURCE_DIR}/ui_runtime/resources/icons/ui/dark/*.png")
qt_add_resources(frame_windowing window_assets PREFIX "/" BASE "${PROJECT_SOURCE_DIR}"
    FILES "${PROJECT_SOURCE_DIR}/ui_runtime/resources/window_shadow.png"
    "${PROJECT_SOURCE_DIR}/ui_runtime/resources/color_wheel.png" ${UI_ICON_ASSETS})
if(WIN32)
    target_sources(frame_windowing PRIVATE resize_growth_fill_win.cpp)
    target_link_libraries(frame_windowing PRIVATE windowsapp dwmapi user32 gdi32 ole32 uuid)
    target_compile_options(frame_windowing PRIVATE /utf-8)
elseif(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED COMPONENTS Xext Xrender)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)
    target_link_libraries(frame_windowing PRIVATE X11::X11 X11::Xext X11::Xrender PkgConfig::XCB)
    target_compile_definitions(frame_windowing PUBLIC FRAMELESS_NATIVE_HAS_X11_SHAPE=1 FRAMELESS_NATIVE_HAS_XCB=1 FRAMELESS_NATIVE_HAS_XRENDER=1)
endif()
