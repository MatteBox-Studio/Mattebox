find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(paint_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_paint_contract.py VERBATIM)
add_custom_target(source_ownership_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_source_ownership.py VERBATIM)
add_custom_target(control_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_resource_contract.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_control_contract.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_file_mutation_contract.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_component_catalog.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_interaction_contract.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_widget_test_entry.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_file_browser_matrix.py
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_template_identity.py VERBATIM)
add_custom_target(appearance_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_appearance_contract.py VERBATIM)
add_custom_target(runtime_paths_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_runtime_paths.py VERBATIM)
add_custom_target(user_data_crypto_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_user_data_crypto.py --check VERBATIM)
add_library(frame_paths STATIC runtime/runtime_paths.h runtime/runtime_paths_internal.h runtime/runtime_paths.cpp runtime/runtime_user_data.cpp runtime/tab_manifest_store.h runtime/tab_manifest_store.cpp
  runtime/background_process.h runtime/background_process.cpp
  runtime/imported/user_data_crypto.cpp runtime/imported/user_data_crypto.h)
set_target_properties(frame_paths PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_link_libraries(frame_paths PUBLIC Qt6::Core)
if(WIN32)
  target_link_libraries(frame_paths PRIVATE shell32 ole32)
endif()
add_dependencies(frame_paths runtime_paths_contract)
add_dependencies(frame_paths user_data_crypto_contract)
target_include_directories(frame_paths PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
add_custom_target(update_import_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_update_backend.py --check VERBATIM)
set(FRAME_UPDATE_CRYPTO_SOURCES runtime/update/signature.h runtime/update/imported/signature.cpp runtime/update/digest.cpp)
add_library(frame_update_crypto STATIC ${FRAME_UPDATE_CRYPTO_SOURCES})
set_target_properties(frame_update_crypto PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(frame_update_crypto PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(frame_update_core STATIC runtime/update/versions.h
  runtime/update/manifest.h runtime/update/manifest.cpp
  runtime/update/artifact_download.h runtime/update/artifact_download.cpp
  runtime/update/imported/versions.cpp
  runtime/update/imported/asset_selector.cpp)
set_target_properties(frame_update_core PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(frame_update_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(frame_update_core PUBLIC Qt6::Core frame_update_crypto)
if(WIN32)
  target_link_libraries(frame_update_crypto PRIVATE bcrypt crypt32)
  target_link_libraries(frame_paths PRIVATE bcrypt)
else()
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  target_link_libraries(frame_update_crypto PRIVATE OpenSSL::Crypto)
  target_link_libraries(frame_paths PRIVATE OpenSSL::Crypto)
endif()
add_dependencies(frame_update_crypto update_import_contract)
add_dependencies(frame_update_core update_import_contract)
set(FRAME_UPDATE_IO_SOURCES runtime/update/native_io.h runtime/update/native_io.cpp
  runtime/update/desktop_integration.h runtime/update/imported/desktop_integration.cpp
  runtime/application_identity.h runtime/application_identity.cpp runtime/generated_application_icon.h
  runtime/update/launcher_theme.h runtime/update/launcher_theme.cpp)
add_library(frame_update_io STATIC ${FRAME_UPDATE_IO_SOURCES})
set_target_properties(frame_update_io PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(frame_update_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(frame_update_io PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
if(WIN32)
  target_link_libraries(frame_update_io PUBLIC shell32 ole32 propsys uuid)
endif()
target_link_libraries(frame_update_core PUBLIC frame_update_io)
set(FRAME_UPDATE_PACKAGE_SOURCES runtime/update/package_contract.h runtime/update/package_contract.cpp
  runtime/update/version_history.h runtime/update/version_history.cpp
  runtime/update/stable_launcher.h runtime/update/stable_launcher.cpp
  runtime/update/history_adapter.h runtime/update/history_adapter.cpp
  runtime/update/imported/history_store_internal.cpp runtime/update/imported/history_delta_internal.cpp
  runtime/update/install_transaction.h runtime/update/install_transaction.cpp
  runtime/update/process_barrier.h runtime/update/process_barrier.cpp
  runtime/update/launcher_service.h runtime/update/launcher_service.cpp
  runtime/update/job_lifecycle.h runtime/update/job_lifecycle.cpp
  runtime/update/launcher_progress.h runtime/update/imported/launcher_progress.cpp
  runtime/update/package_archive.h runtime/update/package_archive.cpp)
add_library(frame_update_package STATIC ${FRAME_UPDATE_PACKAGE_SOURCES})
set_target_properties(frame_update_package PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(frame_update_package PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(frame_update_package PUBLIC frame_update_crypto frame_update_io)
if(WIN32)
  target_link_libraries(frame_update_package PUBLIC gdiplus gdi32 user32)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(FRAME_LAUNCHER_X11 REQUIRED IMPORTED_TARGET x11 xft xrender xext)
  target_compile_definitions(frame_update_package PUBLIC FRAME_LAUNCHER_HAS_X11)
  target_link_libraries(frame_update_package PUBLIC PkgConfig::FRAME_LAUNCHER_X11)
  target_compile_definitions(frame_update_io PRIVATE FRAME_APPLICATION_HAS_X11)
  target_link_libraries(frame_update_io PUBLIC PkgConfig::FRAME_LAUNCHER_X11)
endif()
find_package(Qt6 REQUIRED COMPONENTS Network)
execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/generate_application_info.py
  --source ${FRAME_APPLICATION_CONFIG} --output ${CMAKE_CURRENT_BINARY_DIR}/generated_application_info.h COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FRAME_APPLICATION_CONFIG}
  ${PROJECT_SOURCE_DIR}/dev/tools/generate_application_info.py)
set(FRAME_FULL_PACKAGE_SECRET "" CACHE FILEPATH "Packaging-generated full-package password header (never a signing key)")
set(FRAME_ARCHIVE_GENERATOR_ARGS --output ${CMAKE_CURRENT_BINARY_DIR}/generated_archive_contract.h)
if(FRAME_FULL_PACKAGE_SECRET)
  configure_file(${FRAME_FULL_PACKAGE_SECRET} ${CMAKE_CURRENT_BINARY_DIR}/full_package_secret.h COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FRAME_FULL_PACKAGE_SECRET})
else()
  list(APPEND FRAME_ARCHIVE_GENERATOR_ARGS --empty-secret ${CMAKE_CURRENT_BINARY_DIR}/full_package_secret.h)
endif()
execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/generate_archive_contract.py
  ${FRAME_ARCHIVE_GENERATOR_ARGS} COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${PROJECT_SOURCE_DIR}/dev/config/archive_tools.json ${PROJECT_SOURCE_DIR}/dev/config/full_package_archive.json
  ${PROJECT_SOURCE_DIR}/dev/tools/generate_archive_contract.py ${PROJECT_SOURCE_DIR}/dev/tools/full_package_password.py)
if(WIN32)
  set(FRAME_ARCHIVE_TOOL_SOURCE windows-x64/7z.exe)
  set(FRAME_ARCHIVE_TOOL_NAME 7z.exe)
  configure_file(${PROJECT_SOURCE_DIR}/dev/third_party/7zip/windows-x64/7z.dll
    ${PROJECT_BINARY_DIR}/tools/7zip/7z.dll COPYONLY)
else()
  set(FRAME_ARCHIVE_TOOL_SOURCE linux-x64/7zzs)
  set(FRAME_ARCHIVE_TOOL_NAME 7zzs)
endif()
file(MAKE_DIRECTORY ${PROJECT_BINARY_DIR}/tools/7zip)
configure_file(${PROJECT_SOURCE_DIR}/dev/third_party/7zip/${FRAME_ARCHIVE_TOOL_SOURCE}
  ${PROJECT_BINARY_DIR}/tools/7zip/${FRAME_ARCHIVE_TOOL_NAME} COPYONLY)
add_library(frame_update_client STATIC runtime/update/update_controller.h runtime/update/update_controller.cpp
  runtime/update/offline_repair.h runtime/update/offline_repair.cpp
  runtime/update/release_data.h runtime/update/release_data.cpp
  runtime/proxy_settings.h runtime/proxy_settings.cpp
  runtime/update/update_schedule.h runtime/update/update_schedule.cpp
  runtime/update/update_installation.h runtime/update/update_installation.cpp
  runtime/update/update_history.cpp
  runtime/update/retail_archive.h runtime/update/retail_archive.cpp
  runtime/archive_process.h runtime/archive_process.cpp
  runtime/update/update_transfer.h runtime/update/update_transfer.cpp
  runtime/update/update_presentation.h runtime/update/update_presentation.cpp)
target_link_libraries(frame_update_client PUBLIC frame_update_core Qt6::Network PRIVATE frame_paths frame_update_package)
target_include_directories(frame_update_client PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
configure_file(${PROJECT_SOURCE_DIR}/ui_runtime/config/ChangeLog.md
  ${PROJECT_BINARY_DIR}/ui_runtime/config/ChangeLog.md COPYONLY)
if(BUILD_TESTING)
  qt_add_executable(LauncherUiTests ${PROJECT_SOURCE_DIR}/dev/tests/launcher_ui_test.cpp)
  target_link_libraries(LauncherUiTests PRIVATE frame_update_package Qt6::Widgets Qt6::Test)
  set_target_properties(LauncherUiTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME launcher_ui_contract COMMAND LauncherUiTests -o "${PROJECT_BINARY_DIR}/launcher-ui-contract.txt,txt")
  target_compile_definitions(frame_paths PRIVATE FRAME_RUNTIME_TESTS)
endif()
add_library(frame_theme STATIC ui/theme/theme.h ui/theme/theme.cpp
  windowing/window_shadow_paint.h windowing/window_shadow_paint.cpp
  ui/theme/theme_appearance.h ui/theme/theme_appearance.cpp
  ui/theme/field_raster.cpp
  ui/controls/app_tool_tip.h ui/controls/app_tool_tip.cpp
  ui/controls/activity_sweep.h ui/controls/activity_sweep.cpp
  ui/controls/entry_slide.h ui/controls/entry_slide.cpp
  ui/controls/popup_surface.h ui/controls/popup_surface.cpp
  ui/theme/localized_text.h ui/theme/ui_text.cpp
  ui/theme/pixel_paint.h ui/theme/pixel_paint.cpp ui/theme/button_material.cpp ui/theme/theme_spectrum.h
  ui/theme/raster_icons.h ui/theme/raster_icons.cpp
  ui/controls/separator.h ui/controls/separator.cpp
  ui/theme/theme_transition.h ui/theme/theme_transition.cpp
  ui/controls/scroll_style.h ui/controls/scroll_style.cpp)
target_sources(frame_theme PRIVATE ui/controls/smooth_scroll.h ui/controls/smooth_scroll.cpp
  ui/controls/pointer_input.h ui/controls/pointer_input.cpp)
target_link_libraries(frame_theme PUBLIC Qt6::Widgets frame_paths PRIVATE frame_update_io Qt6::GuiPrivate)
get_filename_component(FRAME_QT_PREFIX "${Qt6_DIR}/../../.." ABSOLUTE)
qt_add_resources(frame_theme chinese_translation PREFIX "/translations"
  BASE "${FRAME_QT_PREFIX}/translations"
  FILES "${FRAME_QT_PREFIX}/translations/qtbase_zh_CN.qm")
add_dependencies(frame_theme paint_contract)
add_dependencies(frame_theme source_ownership_contract)
add_dependencies(frame_theme control_contract)
add_dependencies(frame_theme appearance_contract)
add_subdirectory(windowing)
set(FRAME_MINIZ "${PROJECT_SOURCE_DIR}/dev/third_party/miniz-3.0.2")
set(FRAME_ZIP_SOURCES ${FRAME_MINIZ}/miniz.c ${FRAME_MINIZ}/miniz_tdef.c
  ${FRAME_MINIZ}/miniz_tinfl.c ${FRAME_MINIZ}/miniz_zip.c)
add_library(frame_zip STATIC ${FRAME_ZIP_SOURCES})
set_target_properties(frame_zip PROPERTIES AUTOMOC OFF AUTOUIC OFF)
add_custom_target(archive_backend_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_archive_backend.py VERBATIM)
add_dependencies(frame_zip archive_backend_contract)
include(GenerateExportHeader)
generate_export_header(frame_zip BASE_NAME MINIZ EXPORT_FILE_NAME miniz_export.h)
target_include_directories(frame_zip PUBLIC ${FRAME_MINIZ} ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(frame_zip PUBLIC MINIZ_STATIC_DEFINE MINIZ_NO_STDIO
  MINIZ_NO_ZLIB_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_link_libraries(frame_update_package PRIVATE frame_zip)
set(FRAME_DOCUMENT_XML "${PROJECT_SOURCE_DIR}/dev/third_party/expat-preview")
add_custom_target(document_decoder_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_document_decoder.py VERBATIM)
if(WIN32)
  add_custom_command(OUTPUT "${PROJECT_BINARY_DIR}/document-expat.lib"
    COMMAND ${CMAKE_AR} /nologo /machine:x64 /def:${FRAME_DOCUMENT_XML}/expat.def
      /out:${PROJECT_BINARY_DIR}/document-expat.lib
    DEPENDS "${FRAME_DOCUMENT_XML}/expat.def" VERBATIM)
  add_custom_target(document_xml_runtime
    DEPENDS "${PROJECT_BINARY_DIR}/document-expat.lib"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${FRAME_DOCUMENT_XML}/libexpat-1.dll" "${PROJECT_BINARY_DIR}/libexpat-1.dll")
  add_dependencies(document_xml_runtime document_decoder_contract)
  add_library(frame_document_xml INTERFACE)
  target_link_libraries(frame_document_xml INTERFACE "${PROJECT_BINARY_DIR}/document-expat.lib")
  target_include_directories(frame_document_xml INTERFACE "${FRAME_DOCUMENT_XML}")
  add_dependencies(frame_document_xml document_xml_runtime)
else()
  find_package(EXPAT REQUIRED)
  add_library(frame_document_xml INTERFACE)
  target_link_libraries(frame_document_xml INTERFACE EXPAT::EXPAT)
  add_dependencies(frame_document_xml document_decoder_contract)
endif()
add_library(frame_diagnostics STATIC runtime/imported/crash_diagnostics.cpp runtime/native_snapshot.cpp)
add_custom_target(native_diagnostics_import_check
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_crash_diagnostics.py --check
  VERBATIM)
add_dependencies(frame_diagnostics native_diagnostics_import_check)
set_target_properties(frame_diagnostics PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(frame_diagnostics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
  target_link_libraries(frame_diagnostics PUBLIC dbghelp shell32)
  add_executable(FrameDiagnostics runtime/diagnostics_main.cpp)
  set_target_properties(FrameDiagnostics PROPERTIES AUTOMOC OFF AUTOUIC OFF
    RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  target_link_libraries(FrameDiagnostics PRIVATE frame_diagnostics)
endif()

include(${PROJECT_SOURCE_DIR}/dev/tools/openexr_backend.cmake)
add_library(frame_thumbnail_cache STATIC runtime/file_thumbnail_cache.h runtime/file_thumbnail_cache.cpp runtime/file_image_cache_store.h runtime/file_image_cache_store.cpp)
target_include_directories(frame_thumbnail_cache PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(frame_thumbnail_cache PUBLIC Qt6::Gui frame_paths)
add_library(frame_ui STATIC
  runtime/folder_tab_cache.h runtime/folder_tab_cache.cpp
  runtime/file_shell_window_host.h runtime/file_shell_window_host.cpp
  ui/windows/file_shell_registration.h ui/windows/file_shell_registration.cpp
  runtime/performance_policy.h runtime/performance_policy.cpp
  runtime/native_lifecycle_backend.h runtime/imported/native_lifecycle_backend.cpp
  runtime/log_export.h runtime/log_export.cpp
  runtime/file_reveal.h runtime/file_reveal.cpp
  runtime/process_stats_backend.h runtime/imported/process_stats_backend.cpp runtime/process_stats_gpu.cpp
  runtime/resource_monitor.h runtime/resource_monitor.cpp runtime/system_stats.cpp
  runtime/runtime_log.h runtime/runtime_log.cpp
  runtime/mapped_raster.h runtime/mapped_raster.cpp
  runtime/file_path_request.h runtime/file_path_request.cpp
  runtime/directory_monitor.h runtime/directory_monitor.cpp
  runtime/directory_fallback.h runtime/directory_fallback.cpp
  runtime/file_directory_snapshot.h runtime/file_directory_snapshot.cpp
  runtime/desktop_shortcut_service.h runtime/desktop_shortcut_service.cpp
  runtime/file_shortcut_properties.h runtime/file_shortcut_properties.cpp
  runtime/file_manager_integration.h runtime/file_manager_integration.cpp
  runtime/file_manager_takeover.h runtime/file_manager_takeover.cpp runtime/file_manager_takeover_host.cpp
  runtime/file_shell_window_adapter.h runtime/file_shell_window_adapter.cpp
  runtime/application_behavior.h runtime/application_behavior.cpp
  runtime/runtime_health_monitor.h runtime/runtime_health_monitor.cpp
  runtime/file_manager_channel.h runtime/file_manager_channel.cpp
  runtime/browser_hints.h runtime/browser_hints.cpp
  ui/controls/app_toast.h ui/controls/app_toast.cpp
  ui/controls/notice_tip.h ui/controls/notice_tip.cpp
  ui/controls/app_dialog.h ui/controls/app_dialog.cpp
  ui/controls/task_progress.h ui/controls/task_progress.cpp
  ui/controls/status_badge.h ui/controls/status_badge.cpp
  ui/controls/update_card.h ui/controls/update_card.cpp
  ui/controls/version_history_menu.h ui/controls/version_history_menu.cpp
  ui/controls/option_select.h ui/controls/option_select.cpp
  ui/controls/developer_settings.h ui/controls/developer_settings.cpp
  ui/controls/markdown_view.h ui/controls/markdown_view.cpp
  ui/controls/image_view.h ui/controls/image_view.cpp
  ui/controls/release_notes_view.h ui/controls/release_notes_view.cpp
  ui/controls/changelog_formatter.h ui/controls/changelog_formatter.cpp
  ui/controls/navigation_splitter.h ui/controls/navigation_splitter.cpp
  ui/controls/title_menu_bar.h ui/controls/title_menu_bar.cpp
  ui/controls/title_tab_bar.h ui/controls/title_tab_bar.cpp
  ui/windows/window_folder_tabs.h ui/windows/window_folder_tabs.cpp
  ui/controls/color_palette_popup.h ui/controls/color_palette_popup.cpp
  ui/controls/color_wheel.h ui/controls/color_wheel.cpp
  ui/controls/text_input.h ui/controls/text_input.cpp
  ui/controls/wrapped_text_input.h ui/controls/wrapped_text_input.cpp
  ui/controls/text_drag_selection.h ui/controls/text_drag_selection.cpp
  ui/controls/selectable_label.h ui/controls/selectable_label.cpp ui/controls/elided_label.h
  ui/controls/check_box.h ui/controls/check_box.cpp
  ui/controls/title_status.h ui/controls/title_status.cpp
  ui/controls/title_bar_settings.h ui/controls/title_bar_settings.cpp
  ui/pages/about_page.h ui/pages/about_page.cpp ui/pages/console_page.h ui/pages/console_page.cpp
  ui/pages/component_library_page.h ui/pages/component_library_page.cpp
  ui/theme/icons.h ui/theme/icons.cpp
  ui/controls/action_button.h ui/controls/action_button.cpp
  ui/controls/file_row_actions.h ui/controls/file_row_actions.cpp
  ui/controls/file_browser_hints.cpp
  ui/controls/folder_tab_hint.h ui/controls/folder_tab_hint.cpp
  ui/controls/surface.h ui/controls/surface.cpp
  ui/controls/app_menu.h ui/controls/app_menu.cpp
  ui/controls/smooth_scroll_menu.cpp
  ui/controls/file_table.h ui/controls/file_table.cpp
  ui/controls/file_browser.h ui/controls/file_browser.cpp ui/controls/file_browser_search.cpp ui/controls/file_browser_tabs.cpp
  ui/controls/file_busy_resolution.h ui/controls/file_busy_resolution.cpp
  ui/controls/file_document_preview.h ui/controls/file_document_preview.cpp
  runtime/document_preview.h runtime/document_preview.cpp
  runtime/document_preview_office.h runtime/document_preview_office.cpp
  runtime/document_xml_stream.h
  ui/controls/file_drop.h ui/controls/file_drop.cpp
  ui/controls/file_tree.h ui/controls/file_tree.cpp
  ui/controls/file_tiles.h ui/controls/file_tiles.cpp
  ui/controls/file_viewport_fade.h ui/controls/file_viewport_fade.cpp
  ui/controls/item_attention.h ui/controls/item_attention.cpp
  ui/controls/item_view_accessibility.h ui/controls/item_view_accessibility.cpp
  ui/models/file_directory_model.h ui/models/file_directory_model.cpp
  ui/controls/tile_thumbnails.h ui/controls/tile_thumbnails.cpp
  ui/models/system_file_icons.h ui/models/system_file_icons.cpp
  runtime/file_shell_commands.h runtime/file_shell_commands.cpp runtime/file_shell_host.cpp runtime/file_shell_thumbnails.cpp runtime/file_shell_dialog.cpp
  runtime/mime_classification_cache.h runtime/mime_classification_cache.cpp runtime/mime_classification_service.h runtime/mime_classification_service.cpp runtime/mime_batch_owner.h runtime/mime_batch_owner.cpp runtime/mime_provider_identity.h runtime/mime_provider_identity.cpp runtime/mime_classifier_host.h runtime/mime_classifier_host.cpp
  runtime/native_bitmap_image.h runtime/native_bitmap_image.cpp
  runtime/file_exr_thumbnail.h
  runtime/file_locations.h runtime/file_locations.cpp
  ui/controls/item_rename_gesture.h ui/controls/item_rename_gesture.cpp
  ui/controls/icon_gallery.h ui/controls/icon_gallery.cpp
  ui/controls/path_bar.h ui/controls/path_bar.cpp
  ui/controls/segmented_control.h ui/controls/segmented_control.cpp
  ui/controls/selection_band.h ui/controls/selection_band.cpp
  ui/controls/side_navigation.h ui/controls/side_navigation.cpp
  ui/controls/scale_slider.h ui/controls/scale_slider.cpp
  ui/models/file_model.h ui/models/file_model.cpp
  ui/models/file_hierarchy.h ui/models/file_hierarchy.cpp
  ui/models/file_star_results.h ui/models/file_star_results.cpp
  ui/models/local_files.h ui/models/local_files.cpp
  ui/models/local_file_snapshot.h ui/models/local_file_snapshot.cpp
  ui/models/live_snapshot_capture.h ui/models/live_snapshot_capture.cpp
  runtime/native_file_operations.h runtime/native_file_operations.cpp
  runtime/native_file_operation_host.h runtime/native_file_operation_host.cpp
  runtime/file_operations.h runtime/file_operations.cpp
  runtime/file_mutation.h runtime/file_mutation.cpp
  runtime/file_lock_resolution.h runtime/file_lock_resolution.cpp
  runtime/directory_events.h runtime/directory_events.cpp
  runtime/file_image_preview.h runtime/file_image_preview.cpp
  runtime/directory_events_windows.h runtime/directory_events_windows.cpp
  runtime/file_operation_history.h runtime/file_operations_history.cpp
  runtime/file_history_storage.cpp
  runtime/file_history_storage.h
  runtime/file_trash.h runtime/file_trash.cpp
  runtime/file_creation.h runtime/file_creation.cpp runtime/file_operations_creation.cpp
  runtime/file_operations_archives.cpp runtime/file_archive.h runtime/file_archive.cpp
  ui/pages/archive_files_page.h ui/pages/archive_files_page.cpp
  ui/controls/file_drag_source.h ui/controls/file_drag_source.cpp
  ui/pages/files_page_creation.cpp
  ui/pages/files_page_shell.cpp
  runtime/file_statistics.h runtime/file_statistics.cpp
  runtime/file_bookmarks.h runtime/file_bookmarks.cpp
  ui/controls/menu_list.h ui/controls/menu_list.cpp
  ui/controls/file_bookmarks_menu.h ui/controls/file_bookmarks_menu.cpp
  ui/delegates/file_delegate.h ui/delegates/file_delegate.cpp
  ui/pages/files_page.h ui/pages/files_page.cpp
  ui/pages/file_properties_page.h ui/pages/file_properties_page.cpp
  ui/pages/layout_settings_page.h ui/pages/layout_settings_page.cpp
  ui/controls/proxy_settings.h ui/controls/proxy_settings.cpp ui/controls/settings_commit.h
  ui/controls/number_input.h
  ui/controls/starfield_widget.h ui/controls/starfield_widget.cpp
  ui/controls/starfield_login.h ui/controls/starfield_login.cpp
  ui/scene/thin_line_raster.h ui/scene/thin_line_raster.cpp
  # MatteBox Phase 1：演示窗口 TemplateWindow 不编译进产品（被
  # MatteBoxMainWindow 替代；两个文件留在树里，作为 component catalogue
  # 的载体，见 Win_box 的做法）。模板演示页 FilesPage 仍在上面链接，
  # 左导航第 6 项直接建它。
  ui/windows/mattebox_main_window.h ui/windows/mattebox_main_window.cpp
  ui/windows/mattebox_main_window_project.cpp
  # 注意（第 27 轮 Linux 首跑）：试过把 template_window.cpp 加回来
  # 解决 ApplicationWindowPolicy 的链接问题，但它编不过——MatteBox
  # 把 SideNavigation 的页枚举换成了自己的 6 页，演示窗口要的
  # AboutPage/LayoutPage/FilesPage/ItemsPage/ConsolePage 都没了。
  # 所以演示窗口不能简单加回来，链接问题见 TEST_REPORT 第 27 轮。
  # 补在 template_window_presentation.cpp 里：只有那两个方法，
  # 并且是 qFatal（产品里走不到，见那个文件的注释）。
  ui/windows/template_window_presentation.cpp
  ui/windows/mattebox_model_manager.h ui/windows/mattebox_model_manager.cpp
  ui/windows/mattebox_shortcuts.h ui/windows/mattebox_shortcuts.cpp
  ui/pages/mattebox_page_utils.h ui/pages/mattebox_page_utils.cpp
  ui/pages/mattebox_param_card.h ui/pages/mattebox_param_card.cpp
  ui/pages/mattebox_number_drag.h ui/pages/mattebox_number_drag.cpp
  ui/pages/mattebox_model_select.h ui/pages/mattebox_model_select.cpp
  ui/pages/mattebox_preview_label.h ui/pages/mattebox_preview_label.cpp
  ui/pages/mattebox_compare_viewer.h ui/pages/mattebox_compare_viewer.cpp
  ui/pages/mattebox_timeline_bar.h ui/pages/mattebox_timeline_bar.cpp
  ui/pages/mattebox_page_switch.h ui/pages/mattebox_page_switch.cpp
  ui/pages/mattebox_tool_bar.h ui/pages/mattebox_tool_bar.cpp
  ui/nodes/node_types.h ui/nodes/node_types_copycat.h
  ui/nodes/graph_model.h ui/nodes/graph_model.cpp
  ui/nodes/node_geometry.h ui/nodes/node_geometry.cpp
  ui/nodes/node_canvas.h ui/nodes/node_canvas.cpp
  ui/nodes/node_canvas_paint.cpp ui/nodes/node_canvas_input.cpp
  ui/nodes/node_canvas_ops.cpp ui/nodes/node_canvas_menus.cpp
  ui/nodes/node_runner.h ui/nodes/node_runner.cpp ui/nodes/progress_display.h
  ui/nodes/node_param_panel.h ui/nodes/node_param_panel.cpp
  ui/nodes/node_param_panel_copycat.cpp
  ui/nodes/node_workspace.h ui/nodes/node_workspace.cpp
  ui/nodes/node_workspace_preview.cpp
  ui/nodes/node_workspace_tools.cpp
  ui/nodes/node_workspace_tracking.cpp
  ui/nodes/node_workspace_roto.cpp
  ui/nodes/node_workspace_copycat.cpp
  runtime/mattebox_bridge_client.h runtime/mattebox_bridge_client.cpp
  runtime/mattebox_error_log.h runtime/mattebox_error_log.cpp
  ui/windows/child_window_host.h ui/windows/child_window_host.cpp
  ui/windows/application_window_policy.h ui/windows/application_window_policy.cpp
)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|i[3-6]86)$")
  target_sources(frame_ui PRIVATE ui/scene/thin_line_avx2.cpp)
  set_source_files_properties(ui/scene/thin_line_raster.cpp PROPERTIES COMPILE_DEFINITIONS STARFIELD_AVX2)
  if(MSVC)
    set_source_files_properties(ui/scene/thin_line_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
  else()
    set_source_files_properties(ui/scene/thin_line_avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2")
  endif()
endif()
target_link_libraries(frame_ui PUBLIC Qt6::Widgets frame_theme frame_windowing frame_update_client PRIVATE Qt6::WidgetsPrivate frame_zip frame_document_xml frame_diagnostics frame_exr frame_thumbnail_cache ${CMAKE_DL_LIBS})
target_sources(frame_ui PRIVATE runtime/file_png_stream.h runtime/file_png_stream.cpp runtime/file_bmp_stream.h runtime/file_bmp_stream.cpp runtime/file_stream_scale.h runtime/file_stream_scale.cpp runtime/file_share_properties.h runtime/file_share_properties.cpp
  ui/models/file_presentation_candidates.h ui/models/file_presentation_candidates.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Qt6 REQUIRED COMPONENTS DBus)
  find_package(PNG REQUIRED)
  target_link_libraries(frame_ui PRIVATE Qt6::DBus PNG::PNG)
endif()
if(WIN32)
  find_package(Qt6BundledLibpng REQUIRED)
  target_link_libraries(frame_ui PRIVATE Qt6::BundledLibpng)
  target_link_libraries(frame_ui PRIVATE ole32 shell32 oleaut32 uuid psapi shlwapi mpr advapi32 pdh netapi32 dwmapi)
endif()
option(FRAME_FIRST_SCREEN_PROFILE "Compile the explicit first-screen performance diagnostic" OFF)
if(FRAME_FIRST_SCREEN_PROFILE)
  set_property(SOURCE ui/controls/file_browser_tabs.cpp ui/windows/window_folder_tabs.cpp APPEND PROPERTY COMPILE_DEFINITIONS FRAME_FIRST_SCREEN_PROFILE=1)
endif()
target_include_directories(frame_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
qt_add_executable(${FRAME_PRODUCT} main.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(FrameSessionGuardian runtime/linux_session_guardian.cpp)
  set_target_properties(FrameSessionGuardian PROPERTIES AUTOMOC OFF AUTOUIC OFF
    OUTPUT_NAME "${FRAME_PRODUCT}-session" RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_dependencies(${FRAME_PRODUCT} FrameSessionGuardian)
endif()
if(WIN32)
  add_dependencies(${FRAME_PRODUCT} FrameDiagnostics)
endif()
add_executable(FrameLauncher runtime/package_launcher.cpp)
if(WIN32)
  enable_language(RC)
  set(FRAME_APPLICATION_ICON "${PROJECT_SOURCE_DIR}/ui_runtime/resources/branding/application.ico")
  configure_file(runtime/application_icon.rc.in "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc" @ONLY)
  target_sources(${FRAME_PRODUCT} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc")
  target_sources(FrameLauncher PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc")
  if(TARGET LauncherUiTests)
    target_sources(LauncherUiTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc")
  endif()
endif()
set_target_properties(FrameLauncher PROPERTIES AUTOMOC OFF AUTOUIC OFF
  RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
if(WIN32)
  # One canonical implementation, compiled against the launcher's static CRT.
  # Never mix /MD Qt libraries with /MT or add VC runtime DLLs to the package root.
  add_library(frame_launcher_backend STATIC ${FRAME_UPDATE_CRYPTO_SOURCES} ${FRAME_UPDATE_IO_SOURCES} ${FRAME_UPDATE_PACKAGE_SOURCES} ${FRAME_ZIP_SOURCES})
  set_target_properties(frame_launcher_backend PROPERTIES AUTOMOC OFF AUTOUIC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_include_directories(frame_launcher_backend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${FRAME_MINIZ} ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_definitions(frame_launcher_backend PRIVATE MINIZ_STATIC_DEFINE MINIZ_NO_STDIO
    MINIZ_NO_ZLIB_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
  target_link_libraries(frame_launcher_backend PRIVATE bcrypt crypt32 gdiplus gdi32 user32 shell32 ole32 propsys uuid)
  add_dependencies(frame_launcher_backend update_import_contract archive_backend_contract application_icon_contract)
  set_target_properties(FrameLauncher PROPERTIES WIN32_EXECUTABLE TRUE
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_libraries(FrameLauncher PRIVATE user32 shell32 frame_launcher_backend)
else()
  target_link_libraries(FrameLauncher PRIVATE frame_update_package)
endif()
target_include_directories(FrameLauncher PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(${FRAME_PRODUCT} PRIVATE frame_ui)
set_target_properties(${FRAME_PRODUCT} PROPERTIES OUTPUT_NAME "${FRAME_PRODUCT}" RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}
  WIN32_EXECUTABLE TRUE)
if(WIN32)
  # Direct EXE/desktop launches must not depend on a development shell's PATH.
  add_dependencies(${FRAME_PRODUCT} source_image_codecs)
  add_custom_command(TARGET ${FRAME_PRODUCT} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<FILTER:$<TARGET_RUNTIME_DLLS:${FRAME_PRODUCT}>,EXCLUDE,[/\\]Qt6Gui\\.dll$> $<TARGET_FILE_DIR:${FRAME_PRODUCT}>
    COMMAND_EXPAND_LISTS VERBATIM)
  if(FRAME_TEST_QTGUI_CANDIDATE)
    add_dependencies(${FRAME_PRODUCT} qtgui_candidate)
    add_custom_command(TARGET ${FRAME_PRODUCT} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_BINARY_DIR}/qtgui_candidate/bin/Qt6Gui.dll" "${PROJECT_BINARY_DIR}/Qt6Gui.dll"
      VERBATIM)
    add_custom_target(qtgui_candidate_runtime ALL
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_BINARY_DIR}/qtgui_candidate/bin/Qt6Gui.dll" "${PROJECT_BINARY_DIR}/Qt6Gui.dll"
      DEPENDS ${FRAME_PRODUCT} qtgui_candidate VERBATIM)
  endif()
endif()
if(BUILD_TESTING)
  add_test(NAME archive_backend_integrity COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_archive_backend.py)
  add_test(NAME native_diagnostics_import_contract COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_crash_diagnostics.py --check)
  qt_add_executable(NativeDiagnosticsTests ${PROJECT_SOURCE_DIR}/dev/tests/native_diagnostics_test.cpp runtime/runtime_health_monitor.cpp)
  target_link_libraries(NativeDiagnosticsTests PRIVATE frame_diagnostics Qt6::Test)
  set_target_properties(NativeDiagnosticsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  if(WIN32)
    add_dependencies(NativeDiagnosticsTests FrameDiagnostics)
  endif()
  add_test(NAME native_diagnostics_contract COMMAND NativeDiagnosticsTests -o ${PROJECT_BINARY_DIR}/native-diagnostics-contract.txt,txt)
  add_test(NAME appearance_import_integrity COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_appearance_contract.py)
  add_test(NAME dev_cache_cleanup_contract COMMAND ${Python3_EXECUTABLE} -m pytest -p no:cacheprovider ${PROJECT_SOURCE_DIR}/dev/tests/test_dev_cache_cleanup.py -q)
  add_test(NAME release_notes_contract COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_release_notes.py)
  if(WIN32)
    add_executable(FrameCapture ${PROJECT_SOURCE_DIR}/dev/tools/native/frame_capture.cpp)
    target_link_libraries(FrameCapture PRIVATE d3d11 dxgi user32)
    set_target_properties(FrameCapture PROPERTIES AUTOMOC OFF AUTOUIC OFF RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  endif()
  add_test(NAME physical_paint_ownership COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_paint_contract.py)
  add_test(NAME symbol_asset_integrity COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_icon_assets.py)
  add_test(NAME linux_desktop_environment COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_linux_desktop_environment.py)
  add_test(NAME source_ownership COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_source_ownership.py)
  add_test(NAME windows_context_import_contract COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_windows_context_contract.py)
  add_test(NAME shared_control_ownership COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_control_contract.py)
  add_test(NAME resource_ownership_contract COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_resource_contract.py)
  add_test(NAME resource_gate_adversarial COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_resource_contract.py)
  add_test(NAME interaction_ownership_contract COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_interaction_contract.py)
  add_test(NAME interaction_ownership_gate_tests COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_interaction_contract.py)
  add_test(NAME shared_control_gate_tests COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_control_contract.py)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  qt_add_executable(FileManagerTakeoverTests ${PROJECT_SOURCE_DIR}/dev/tests/file_manager_takeover_test.cpp)
  target_link_libraries(FileManagerTakeoverTests PRIVATE frame_ui frame_zip Qt6::Test)
  set_target_properties(FileManagerTakeoverTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_manager_takeover_contract COMMAND FileManagerTakeoverTests -o "${PROJECT_BINARY_DIR}/file-manager-takeover-contract.txt,txt")
  qt_add_executable(RuntimePolicyTests ${PROJECT_SOURCE_DIR}/dev/tests/runtime_policy_test.cpp)
  target_link_libraries(RuntimePolicyTests PRIVATE frame_ui Qt6::Test)
  if(WIN32)
    target_link_libraries(RuntimePolicyTests PRIVATE oleaut32)
  endif()
  set_target_properties(RuntimePolicyTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME runtime_policy_contract COMMAND RuntimePolicyTests -o "${PROJECT_BINARY_DIR}/runtime-policy-contract.txt,txt")
  qt_add_executable(FeatureControlsTests ${PROJECT_SOURCE_DIR}/dev/tests/feature_controls_test.cpp)
  target_link_libraries(FeatureControlsTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FeatureControlsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME shared_feature_controls COMMAND FeatureControlsTests -o "${PROJECT_BINARY_DIR}/feature-controls-contract.txt,txt")
  qt_add_executable(ControlLifetimeTests ${PROJECT_SOURCE_DIR}/dev/tests/control_lifetime_test.cpp)
  qt_add_executable(FileShellPipelineTests ${PROJECT_SOURCE_DIR}/dev/tests/file_shell_pipeline_test.cpp)
  if(WIN32)
    add_library(ShellSourceFixture SHARED ${PROJECT_SOURCE_DIR}/dev/tests/helpers/shell_source_fixture.cpp ${PROJECT_SOURCE_DIR}/dev/tests/helpers/shell_source_fixture.def)
    target_link_libraries(ShellSourceFixture PRIVATE ole32 shell32 uuid)
    set_target_properties(ShellSourceFixture PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} PREFIX "")
    add_dependencies(FileShellPipelineTests ShellSourceFixture)
  endif()
  qt_add_executable(GpuCounterTests ${PROJECT_SOURCE_DIR}/dev/tests/gpu_counter_test.cpp)
  qt_add_executable(FolderTabsTests ${PROJECT_SOURCE_DIR}/dev/tests/folder_tabs_test.cpp)
  target_link_libraries(FolderTabsTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(FolderTabsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME folder_tabs_contract COMMAND FolderTabsTests -o "${PROJECT_BINARY_DIR}/folder-tabs-contract.txt,txt")
  qt_add_executable(FolderTabRecoveryTests ${PROJECT_SOURCE_DIR}/dev/tests/folder_tab_recovery_test.cpp)
  target_link_libraries(FolderTabRecoveryTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  if(FRAME_FIRST_SCREEN_PROFILE)
    target_compile_definitions(FolderTabRecoveryTests PRIVATE FRAME_FIRST_SCREEN_PROFILE=1)
  endif()
  set_target_properties(FolderTabRecoveryTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME folder_tab_recovery_contract COMMAND FolderTabRecoveryTests -o "${PROJECT_BINARY_DIR}/folder-tab-recovery-contract.txt,txt")
  qt_add_executable(LiveSnapshotCaptureTests ${PROJECT_SOURCE_DIR}/dev/tests/live_snapshot_capture_test.cpp)
  target_link_libraries(LiveSnapshotCaptureTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(LiveSnapshotCaptureTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME live_snapshot_capture_contract COMMAND LiveSnapshotCaptureTests -o "${PROJECT_BINARY_DIR}/live-snapshot-capture-contract.txt,txt")
  qt_add_executable(FolderTabCacheTests ${PROJECT_SOURCE_DIR}/dev/tests/folder_tab_cache_test.cpp)
  target_link_libraries(FolderTabCacheTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FolderTabCacheTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME folder_tab_cache_contract COMMAND FolderTabCacheTests -o "${PROJECT_BINARY_DIR}/folder-tab-cache-contract.txt,txt")
  qt_add_executable(MatteboxPreviewLabelTests ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_preview_label_test.cpp)
  target_link_libraries(MatteboxPreviewLabelTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(MatteboxPreviewLabelTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME mattebox_preview_label_resource COMMAND MatteboxPreviewLabelTests -o "${PROJECT_BINARY_DIR}/mattebox-preview-label-resource.txt,txt")
  qt_add_executable(MatteboxNodeGraphTests ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_node_graph_test.cpp)
  target_link_libraries(MatteboxNodeGraphTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(MatteboxNodeGraphTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME mattebox_node_graph_contract COMMAND MatteboxNodeGraphTests -o "${PROJECT_BINARY_DIR}/mattebox-node-graph-contract.txt,txt")
  qt_add_executable(MatteboxNodeCanvasTests ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_node_canvas_test.cpp)
  target_link_libraries(MatteboxNodeCanvasTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(MatteboxNodeCanvasTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME mattebox_node_canvas_contract COMMAND MatteboxNodeCanvasTests -o "${PROJECT_BINARY_DIR}/mattebox-node-canvas-contract.txt,txt")
  qt_add_executable(MatteboxNodeCanvasDemo ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_node_canvas_demo.cpp)
  target_link_libraries(MatteboxNodeCanvasDemo PRIVATE frame_ui)
  set_target_properties(MatteboxNodeCanvasDemo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxNodeMainDemo ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_node_main_demo.cpp)
  target_link_libraries(MatteboxNodeMainDemo PRIVATE frame_ui)
  set_target_properties(MatteboxNodeMainDemo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxCorridorKeyProbe ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_corridorkey_probe.cpp)
  target_link_libraries(MatteboxCorridorKeyProbe PRIVATE frame_ui)
  set_target_properties(MatteboxCorridorKeyProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxRound1Probe ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_round1_probe.cpp)
  target_link_libraries(MatteboxRound1Probe PRIVATE frame_ui)
  set_target_properties(MatteboxRound1Probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxRound3Probe ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_round3_probe.cpp)
  target_link_libraries(MatteboxRound3Probe PRIVATE frame_ui)
  set_target_properties(MatteboxRound3Probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxTitleBarProbe ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_titlebar_probe.cpp)
  target_link_libraries(MatteboxTitleBarProbe PRIVATE frame_ui)
  foreach(probe MatteboxTitleBarProbe MatteboxRound3Probe MatteboxRound1Probe MatteboxCorridorKeyProbe MatteboxNodeMainDemo MatteboxNodeCanvasDemo)
    target_link_libraries(${probe} PRIVATE Qt6::Test)
  endforeach()
  set_target_properties(MatteboxTitleBarProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(MatteboxViewerResourceTests ${PROJECT_SOURCE_DIR}/dev/tests/mattebox_viewer_resource_test.cpp)
  target_link_libraries(MatteboxViewerResourceTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(MatteboxViewerResourceTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME mattebox_viewer_resource COMMAND MatteboxViewerResourceTests -o "${PROJECT_BINARY_DIR}/mattebox-viewer-resource.txt,txt")
  target_link_libraries(GpuCounterTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(GpuCounterTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME gpu_counter_contract COMMAND GpuCounterTests -o "${PROJECT_BINARY_DIR}/gpu-counter-contract.txt,txt")
  target_link_libraries(FileShellPipelineTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(FileShellPipelineTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_shell_pipeline_contract COMMAND FileShellPipelineTests -o "${PROJECT_BINARY_DIR}/file-shell-pipeline-contract.txt,txt")
  target_link_libraries(ControlLifetimeTests PRIVATE frame_ui Qt6::Test Qt6::WidgetsPrivate)
  set_target_properties(ControlLifetimeTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME shared_control_lifetimes COMMAND ControlLifetimeTests -o "${PROJECT_BINARY_DIR}/control-lifetime-contract.txt,txt")
  qt_add_executable(GlassButtonTests ${PROJECT_SOURCE_DIR}/dev/tests/glass_button_test.cpp)
  target_link_libraries(GlassButtonTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(GlassButtonTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME glass_button_contract COMMAND GlassButtonTests -o ${PROJECT_BINARY_DIR}/glass-button-results.txt,txt)
  qt_add_executable(ReleaseSpacingTests ${PROJECT_SOURCE_DIR}/dev/tests/release_spacing_test.cpp)
  target_link_libraries(ReleaseSpacingTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(ReleaseSpacingTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME release_card_spacing COMMAND ReleaseSpacingTests)
  qt_add_executable(WindowOpenBenchmark ${PROJECT_SOURCE_DIR}/dev/tests/window_open_benchmark.cpp)
  target_link_libraries(WindowOpenBenchmark PRIVATE frame_ui Qt6::Test)
  set_target_properties(WindowOpenBenchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME window_open_events COMMAND WindowOpenBenchmark ${PROJECT_BINARY_DIR}/window-open-benchmark.json)
  add_test(NAME lifecycle_import_contract COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_lifecycle_import.py)
  qt_add_executable(RuntimePathsTests ${PROJECT_SOURCE_DIR}/dev/tests/runtime_paths_test.cpp)
  target_link_libraries(RuntimePathsTests PRIVATE frame_paths Qt6::Test)
  set_target_properties(RuntimePathsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME runtime_paths_contract COMMAND RuntimePathsTests)
  add_test(NAME runtime_paths_ownership COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/check_runtime_paths.py)
  add_test(NAME runtime_paths_gate_adversarial COMMAND ${Python3_EXECUTABLE} -m unittest discover
    -s ${PROJECT_SOURCE_DIR}/dev/tests -p test_runtime_paths_gate.py)
  qt_add_executable(DesktopLaunchProbe ${PROJECT_SOURCE_DIR}/dev/tests/desktop_launch_probe.cpp)
  target_link_libraries(DesktopLaunchProbe PRIVATE Qt6::Core)
  set_target_properties(DesktopLaunchProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  qt_add_executable(DesktopShortcutTests ${PROJECT_SOURCE_DIR}/dev/tests/desktop_shortcut_test.cpp)
  add_dependencies(DesktopShortcutTests DesktopLaunchProbe)
  target_link_libraries(DesktopShortcutTests PRIVATE frame_ui Qt6::Test)
  if(WIN32)
    target_link_libraries(DesktopShortcutTests PRIVATE ole32 shell32)
    target_sources(DesktopShortcutTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc")
  endif()
  set_target_properties(DesktopShortcutTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME desktop_shortcut_contract COMMAND DesktopShortcutTests)
  qt_add_executable(FileShareTests ${PROJECT_SOURCE_DIR}/dev/tests/file_share_test.cpp runtime/file_share_properties.cpp)
  target_include_directories(FileShareTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(FileShareTests PRIVATE Qt6::Core Qt6::Test)
  if(WIN32)
    target_compile_definitions(FileShareTests PRIVATE NetShareEnum=TestNetShareEnum NetShareGetInfo=TestNetShareGetInfo NetShareAdd=TestNetShareAdd NetShareSetInfo=TestNetShareSetInfo NetShareDel=TestNetShareDel NetApiBufferFree=TestNetApiBufferFree)
    target_link_libraries(FileShareTests PRIVATE advapi32 shell32)
  endif()
  set_target_properties(FileShareTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME file_share_contract COMMAND FileShareTests)
  qt_add_executable(TitleMenuTests ${PROJECT_SOURCE_DIR}/dev/tests/title_menu_test.cpp)
  target_link_libraries(TitleMenuTests PRIVATE frame_ui frame_zip Qt6::Test)
  set_target_properties(TitleMenuTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME title_menu_contract COMMAND TitleMenuTests -o "${PROJECT_BINARY_DIR}/title-menu-contract.txt,txt")
  qt_add_executable(AppearanceTests ${PROJECT_SOURCE_DIR}/dev/tests/appearance_test.cpp)
  target_link_libraries(AppearanceTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(AppearanceTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME appearance_contract COMMAND AppearanceTests -o "${PROJECT_BINARY_DIR}/appearance-contract.txt,txt")
  qt_add_executable(PalettePresetTests ${PROJECT_SOURCE_DIR}/dev/tests/palette_preset_test.cpp)
  target_link_libraries(PalettePresetTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(PalettePresetTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME palette_preset_contract COMMAND PalettePresetTests -o "${PROJECT_BINARY_DIR}/palette-preset-contract.txt,txt")
  qt_add_executable(FieldRasterTests ${PROJECT_SOURCE_DIR}/dev/tests/field_raster_test.cpp)
  qt_add_executable(UpdateProtocolTests ${PROJECT_SOURCE_DIR}/dev/tests/update_protocol_test.cpp)
  target_link_libraries(UpdateProtocolTests PRIVATE frame_update_core Qt6::Test)
  target_compile_definitions(UpdateProtocolTests PRIVATE FRAME_UPDATE_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_protocol.json")
  set_target_properties(UpdateProtocolTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_protocol_contract COMMAND UpdateProtocolTests)
  qt_add_executable(UpdateDownloadTests ${PROJECT_SOURCE_DIR}/dev/tests/update_download_test.cpp)
  target_link_libraries(UpdateDownloadTests PRIVATE frame_update_core Qt6::Test)
  set_target_properties(UpdateDownloadTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_download_contract COMMAND UpdateDownloadTests)
  qt_add_executable(UpdateClientTests ${PROJECT_SOURCE_DIR}/dev/tests/update_client_test.cpp)
  target_link_libraries(UpdateClientTests PRIVATE frame_update_client Qt6::Test)
  target_compile_definitions(UpdateClientTests PRIVATE FRAME_UPDATE_CLIENT_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_client.json")
  target_compile_definitions(UpdateClientTests PRIVATE FRAME_UPDATE_PREPARATION_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_preparation.json")
  target_compile_definitions(UpdateClientTests PRIVATE FRAME_UPDATE_IDENTITY_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_preparation_identity.json")
  set_target_properties(UpdateClientTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_client_contract COMMAND UpdateClientTests -o "${PROJECT_BINARY_DIR}/update-client-contract.txt,txt")
  qt_add_executable(RetailArchiveTests ${PROJECT_SOURCE_DIR}/dev/tests/retail_archive_test.cpp)
  target_link_libraries(RetailArchiveTests PRIVATE frame_update_client frame_update_package Qt6::Test)
  set_target_properties(RetailArchiveTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME retail_archive_contract COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/dev/tools/run_retail_archive_test.py $<TARGET_FILE:RetailArchiveTests>)
  qt_add_executable(UpdateUiTests ${PROJECT_SOURCE_DIR}/dev/tests/update_ui_test.cpp)
  qt_add_executable(UpdateAttentionTests ${PROJECT_SOURCE_DIR}/dev/tests/update_attention_test.cpp)
  qt_add_executable(SelectableTextTests ${PROJECT_SOURCE_DIR}/dev/tests/selectable_text_test.cpp)
  qt_add_executable(PopupLifetimeTests ${PROJECT_SOURCE_DIR}/dev/tests/popup_lifetime_test.cpp)
  target_link_libraries(PopupLifetimeTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(PopupLifetimeTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME popup_lifetime_contract COMMAND PopupLifetimeTests -o "${PROJECT_BINARY_DIR}/popup-lifetime-contract.txt,txt")
  if(WIN32)
    add_executable(QtDragButtonStateTests ${PROJECT_SOURCE_DIR}/dev/tests/qt_drag_button_state_test.cpp)
    set_target_properties(QtDragButtonStateTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
    add_test(NAME qt_drag_button_state_contract COMMAND QtDragButtonStateTests)
  endif()
  qt_add_executable(FileBrowserTests ${PROJECT_SOURCE_DIR}/dev/tests/file_browser_test.cpp)
  qt_add_executable(FileSearchTests ${PROJECT_SOURCE_DIR}/dev/tests/file_search_test.cpp)
  target_link_libraries(FileSearchTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FileSearchTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_search_contract COMMAND FileSearchTests -o "${PROJECT_BINARY_DIR}/file-search-contract.txt,txt")
  qt_add_executable(DocumentPreviewTests ${PROJECT_SOURCE_DIR}/dev/tests/document_preview_test.cpp)
  target_link_libraries(DocumentPreviewTests PRIVATE frame_ui frame_zip Qt6::Test)
  set_target_properties(DocumentPreviewTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME document_preview_contract COMMAND DocumentPreviewTests -o ${PROJECT_BINARY_DIR}/document-preview-contract.txt,txt)
  qt_add_executable(FileSynchronizationTests ${PROJECT_SOURCE_DIR}/dev/tests/file_synchronization_test.cpp)
  add_executable(FileOpenProbe WIN32 ${PROJECT_SOURCE_DIR}/dev/tests/native/file_open_probe.cpp)
  set_target_properties(FileOpenProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_dependencies(FileSynchronizationTests FileOpenProbe)
  target_compile_definitions(FileSynchronizationTests PRIVATE FRAME_OPEN_PROBE_PATH="$<TARGET_FILE:FileOpenProbe>")
  target_link_libraries(FileSynchronizationTests PRIVATE frame_ui Qt6::Test)
  if(WIN32)
    target_link_libraries(FileSynchronizationTests PRIVATE oleaut32)
  endif()
  set_target_properties(FileSynchronizationTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_synchronization_contract COMMAND FileSynchronizationTests -o "${PROJECT_BINARY_DIR}/file-synchronization-contract.txt,txt")
  qt_add_executable(FileAccessibilityTests ${PROJECT_SOURCE_DIR}/dev/tests/file_accessibility_test.cpp)
  target_link_libraries(FileAccessibilityTests PRIVATE frame_ui Qt6::Test)
  if(WIN32)
    target_link_libraries(FileAccessibilityTests PRIVATE oleaut32)
  endif()
  set_target_properties(FileAccessibilityTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME native_file_accessibility_synthetic_contract COMMAND FileAccessibilityTests
    nativeUiaSiblingTraversalTerminatesAfterTreeReorder:synthetic
    -o "${PROJECT_BINARY_DIR}/native-file-accessibility-synthetic.txt,txt")
  add_test(NAME native_file_accessibility_filesystem_contract COMMAND FileAccessibilityTests
    nativeUiaSiblingTraversalTerminatesAfterTreeReorder:filesystem
    -o "${PROJECT_BINARY_DIR}/native-file-accessibility-filesystem.txt,txt")
  set_tests_properties(native_file_accessibility_synthetic_contract native_file_accessibility_filesystem_contract PROPERTIES RUN_SERIAL TRUE)
  qt_add_executable(WorkspaceMemoryTests ${PROJECT_SOURCE_DIR}/dev/tests/workspace_memory_test.cpp)
  target_compile_definitions(WorkspaceMemoryTests PRIVATE FRAME_TLS_SERVER_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/helpers/local_tls_server.py")
  target_link_libraries(WorkspaceMemoryTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  target_compile_definitions(WorkspaceMemoryTests PRIVATE FRAME_MEMORY_OUTPUT="${PROJECT_SOURCE_DIR}/dev/artifacts/memory-035")
  set_target_properties(WorkspaceMemoryTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME workspace_memory_contract COMMAND WorkspaceMemoryTests -o "${PROJECT_BINARY_DIR}/workspace-memory-contract.txt,txt")
  add_test(NAME single_window_memory_contract COMMAND WorkspaceMemoryTests warmPageViewAndChildChurnWithoutHotMemoryTrimming -o "${PROJECT_BINARY_DIR}/single-window-memory-contract.txt,txt")
  set_tests_properties(single_window_memory_contract PROPERTIES RUN_SERIAL TRUE ENVIRONMENT "FRAME_MEMORY_SINGLE_WINDOW=1;FRAME_WORKSPACE_MEMORY_REPORT=${PROJECT_BINARY_DIR}/single-window-memory.json")
  set_tests_properties(workspace_memory_contract PROPERTIES RUN_SERIAL TRUE ENVIRONMENT "FRAME_MEMORY_SINGLE_WINDOW=0")
  qt_add_executable(NativeClipboardTests ${PROJECT_SOURCE_DIR}/dev/tests/native_clipboard_test.cpp)
  target_link_libraries(NativeClipboardTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(NativeClipboardTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME native_clipboard_contract COMMAND NativeClipboardTests -o "${PROJECT_BINARY_DIR}/native-clipboard-contract.txt,txt")
  qt_add_executable(FileArchiveTests ${PROJECT_SOURCE_DIR}/dev/tests/file_archive_test.cpp)
  target_link_libraries(FileArchiveTests PRIVATE frame_ui frame_zip Qt6::Test)
  set_target_properties(FileArchiveTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_archive_contract COMMAND FileArchiveTests -o "${PROJECT_BINARY_DIR}/file-archive-contract.txt,txt")
  qt_add_executable(FileHitTests ${PROJECT_SOURCE_DIR}/dev/tests/file_hit_test.cpp)
  target_link_libraries(FileHitTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(FileHitTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_hit_contract COMMAND FileHitTests -o "${PROJECT_BINARY_DIR}/file-hit-contract.txt,txt")
  qt_add_executable(NativeFileOperationsTests ${PROJECT_SOURCE_DIR}/dev/tests/native_file_operations_test.cpp)
  qt_add_executable(FileBusyResolutionTests ${PROJECT_SOURCE_DIR}/dev/tests/file_busy_resolution_test.cpp)
  target_link_libraries(FileBusyResolutionTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FileBusyResolutionTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME file_busy_resolution_contract COMMAND FileBusyResolutionTests -o "${PROJECT_BINARY_DIR}/file-busy-resolution-contract.txt,txt")
  target_link_libraries(NativeFileOperationsTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(NativeFileOperationsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME native_file_operations_contract COMMAND NativeFileOperationsTests -o "${PROJECT_BINARY_DIR}/native-file-operations-contract.txt,txt")
  qt_add_executable(FileOperationHistoryTests ${PROJECT_SOURCE_DIR}/dev/tests/file_operation_history_test.cpp)
  target_link_libraries(FileOperationHistoryTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_property(SOURCE runtime/directory_events_windows.cpp APPEND PROPERTY COMPILE_DEFINITIONS FRAME_DIRECTORY_TESTS)
  target_compile_definitions(FileOperationHistoryTests PRIVATE FRAME_DIRECTORY_TESTS)
  set_target_properties(FileOperationHistoryTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_operation_history_contract COMMAND FileOperationHistoryTests -o "${PROJECT_BINARY_DIR}/file-operation-history-contract.txt,txt")
  option(FRAME_OWNED_NATIVE_PHASE_TESTS "Build the private native phase test targets" OFF)
  if(WIN32 AND FRAME_OWNED_NATIVE_PHASE_TESTS)
    # A private helper with deterministic phase gates. The shipping product
    # never links this generated source or accepts its test environment.
    set(owned_native_phase_dir "${PROJECT_BINARY_DIR}/owned-native-phase")
    set(owned_native_phase_engine "${owned_native_phase_dir}/native_file_operations.cpp")
    add_custom_command(OUTPUT "${owned_native_phase_engine}"
      COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/dev/tools/generate_owned_native_phase_source.py"
              "${CMAKE_CURRENT_SOURCE_DIR}/runtime/native_file_operations.cpp" "${owned_native_phase_engine}"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/native_file_operations.cpp"
              "${PROJECT_SOURCE_DIR}/dev/tools/generate_owned_native_phase_source.py" VERBATIM)
    qt_add_executable(OwnedNativePhaseHelper "${PROJECT_SOURCE_DIR}/dev/tests/owned_native_phase_helper.cpp" "${owned_native_phase_engine}")
    target_include_directories(OwnedNativePhaseHelper PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime" "${PROJECT_SOURCE_DIR}/dev/tests/helpers")
    target_link_libraries(OwnedNativePhaseHelper PRIVATE frame_ui)
    set_target_properties(OwnedNativePhaseHelper PROPERTIES OUTPUT_NAME "${FRAME_PRODUCT}" RUNTIME_OUTPUT_DIRECTORY "${owned_native_phase_dir}")
    qt_add_executable(OwnedNativePhaseDispatchTests "${PROJECT_SOURCE_DIR}/dev/tests/owned_native_phase_dispatch_test.cpp")
    target_link_libraries(OwnedNativePhaseDispatchTests PRIVATE frame_ui Qt6::Test)
    add_dependencies(OwnedNativePhaseDispatchTests OwnedNativePhaseHelper)
    set_target_properties(OwnedNativePhaseDispatchTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${owned_native_phase_dir}")
    add_test(NAME owned_native_phase_dispatch_contract COMMAND OwnedNativePhaseDispatchTests -o "${owned_native_phase_dir}/result.txt,txt")
    set_tests_properties(owned_native_phase_dispatch_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM_PLUGIN_PATH=${PROJECT_BINARY_DIR}/platforms"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${PROJECT_BINARY_DIR}")
  endif()
  qt_add_executable(TileThumbnailsTests ${PROJECT_SOURCE_DIR}/dev/tests/tile_thumbnails_test.cpp)
  target_link_libraries(TileThumbnailsTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(TileThumbnailsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME tile_thumbnails_contract COMMAND TileThumbnailsTests -o "${PROJECT_BINARY_DIR}/tile-thumbnails-contract.txt,txt")
  qt_add_executable(SystemFileIconsTests ${PROJECT_SOURCE_DIR}/dev/tests/system_file_icons_test.cpp)
  target_link_libraries(SystemFileIconsTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(SystemFileIconsTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME system_file_icons_contract COMMAND SystemFileIconsTests -o "${PROJECT_BINARY_DIR}/system-file-icons-contract.txt,txt")
  qt_add_executable(FileImagePreviewTests ${PROJECT_SOURCE_DIR}/dev/tests/file_image_preview_test.cpp)
  target_link_libraries(FileImagePreviewTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FileImagePreviewTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_image_preview_contract COMMAND FileImagePreviewTests -o "${PROJECT_BINARY_DIR}/file-image-preview-contract.txt,txt")
  qt_add_executable(ImageDecodeTests ${PROJECT_SOURCE_DIR}/dev/tests/image_decode_test.cpp)
  target_link_libraries(ImageDecodeTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(ImageDecodeTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME image_decode_contract COMMAND ImageDecodeTests -o "${PROJECT_BINARY_DIR}/image-decode-contract.txt,txt")
  qt_add_executable(FileThumbnailCacheTests ${PROJECT_SOURCE_DIR}/dev/tests/file_thumbnail_cache_test.cpp)
  target_link_libraries(FileThumbnailCacheTests PRIVATE frame_thumbnail_cache Qt6::Test)
  set_target_properties(FileThumbnailCacheTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_thumbnail_cache_contract COMMAND FileThumbnailCacheTests -o "${PROJECT_BINARY_DIR}/file-thumbnail-cache-contract.txt,txt")
  qt_add_executable(ExrThumbnailTests ${PROJECT_SOURCE_DIR}/dev/tests/exr_thumbnail_test.cpp)
  target_link_libraries(ExrThumbnailTests PRIVATE frame_ui Qt6::Test)
  target_compile_definitions(ExrThumbnailTests PRIVATE FRAME_EXR_FIXTURES="${PROJECT_SOURCE_DIR}/dev/assets/exr/")
  set(FRAME_HDR_FIXTURE_ROOT "" CACHE PATH "Explicit external public HDR fixture directory")
  if(FRAME_HDR_FIXTURE_ROOT)
    set(FRAME_HDR_SAMPLES "${FRAME_HDR_FIXTURE_ROOT}")
  else()
    set(FRAME_HDR_SAMPLES "${PROJECT_BINARY_DIR}/unconfigured-external-hdr-fixtures")
  endif()
  target_compile_definitions(ExrThumbnailTests PRIVATE FRAME_EXR_REAL_SAMPLES="${FRAME_HDR_SAMPLES}/")
  target_compile_definitions(ExrThumbnailTests PRIVATE FRAME_RADIANCE_REAL_SAMPLES="${FRAME_HDR_SAMPLES}/stress/workload-20261103-180135/radiance/")
  set_target_properties(ExrThumbnailTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME exr_thumbnail_contract COMMAND ExrThumbnailTests -o "${PROJECT_BINARY_DIR}/exr-thumbnail-contract.txt,txt")
  target_link_libraries(FileBrowserTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(FileBrowserTests PRIVATE Qt6::DBus)
  endif()
  set_target_properties(FileBrowserTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME file_browser_contract COMMAND FileBrowserTests -o ${PROJECT_BINARY_DIR}/file-browser-contract.txt,txt)
  target_link_libraries(SelectableTextTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(SelectableTextTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME selectable_text_contract COMMAND SelectableTextTests -o ${PROJECT_BINARY_DIR}/selectable-text-contract.txt,txt)
  qt_add_executable(ApplicationBehaviorTests ${PROJECT_SOURCE_DIR}/dev/tests/application_behavior_test.cpp)
  target_link_libraries(ApplicationBehaviorTests PRIVATE frame_ui Qt6::Test)
  qt_add_executable(UpdateExitHelper ${PROJECT_SOURCE_DIR}/dev/tests/update_exit_helper.cpp)
  target_link_libraries(UpdateExitHelper PRIVATE frame_update_package Qt6::Core Qt6::Network)
  set_target_properties(UpdateExitHelper PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_dependencies(ApplicationBehaviorTests UpdateExitHelper)
  target_compile_definitions(ApplicationBehaviorTests PRIVATE FRAME_UPDATE_EXIT_HELPER="$<TARGET_FILE:UpdateExitHelper>")
  set_target_properties(ApplicationBehaviorTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME application_behavior_contract COMMAND ApplicationBehaviorTests -o ${PROJECT_BINARY_DIR}/application-behavior-contract.txt,txt)
  target_link_libraries(UpdateAttentionTests PRIVATE frame_ui Qt6::Test)
  target_compile_definitions(UpdateAttentionTests PRIVATE
    FRAME_ATTENTION_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_client.json"
    FRAME_ATTENTION_OUTPUT="${PROJECT_BINARY_DIR}")
  set_target_properties(UpdateAttentionTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_attention_contract COMMAND UpdateAttentionTests)
  target_link_libraries(UpdateUiTests PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  target_compile_definitions(UpdateUiTests PRIVATE FRAME_UPDATE_CLIENT_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_client.json"
    FRAME_HISTORY_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_history_current.json"
    FRAME_UPDATE_UI_OUTPUT="${PROJECT_SOURCE_DIR}/dev/artifacts/updates")
  set_target_properties(UpdateUiTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_ui_contract COMMAND UpdateUiTests -o "${PROJECT_BINARY_DIR}/update-ui-contract.txt,txt")
  qt_add_executable(UpdatePresentationTests ${PROJECT_SOURCE_DIR}/dev/tests/update_presentation_test.cpp)
  target_link_libraries(UpdatePresentationTests PRIVATE frame_update_client Qt6::Test)
  set_target_properties(UpdatePresentationTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_presentation_contract COMMAND UpdatePresentationTests -o "${PROJECT_BINARY_DIR}/update-presentation-contract.txt,txt")
  qt_add_executable(UpdatePackageTests ${PROJECT_SOURCE_DIR}/dev/tests/update_package_test.cpp)
  target_link_libraries(UpdatePackageTests PRIVATE frame_update_package Qt6::Test)
  qt_add_executable(UpdateTransactionTests ${PROJECT_SOURCE_DIR}/dev/tests/update_transaction_test.cpp)
  qt_add_executable(ReleaseDataTests ${PROJECT_SOURCE_DIR}/dev/tests/release_data_test.cpp)
  target_link_libraries(ReleaseDataTests PRIVATE frame_update_client frame_update_package Qt6::Test)
  target_compile_definitions(ReleaseDataTests PRIVATE FRAME_RELEASE_DATA_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/release_data.json")
  set_target_properties(ReleaseDataTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME release_data_contract COMMAND ReleaseDataTests -o -,txt)
  qt_add_executable(VersionHistoryTests ${PROJECT_SOURCE_DIR}/dev/tests/version_history_test.cpp)
  target_link_libraries(VersionHistoryTests PRIVATE frame_update_package Qt6::Test)
  target_compile_definitions(VersionHistoryTests PRIVATE FRAME_HISTORY_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_history_current.json")
  set_target_properties(VersionHistoryTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME version_history_contract COMMAND VersionHistoryTests -o -,txt)
  set_target_properties(UpdateTransactionTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_executable(UpdateInstallProbe ${PROJECT_SOURCE_DIR}/dev/tests/update_install_probe.cpp)
  add_executable(UpdateHandoffProbe ${PROJECT_SOURCE_DIR}/dev/tests/update_handoff_probe.cpp)
  qt_add_executable(UpdateRetailHandoffProbe ${PROJECT_SOURCE_DIR}/dev/tests/update_retail_handoff_probe.cpp)
  target_link_libraries(UpdateRetailHandoffProbe PRIVATE frame_update_client)
  set_target_properties(UpdateRetailHandoffProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_retail_handoff_contract COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/dev/tests/test_update_retail_handoff.py
    --parent $<TARGET_FILE:UpdateRetailHandoffProbe> --worker $<TARGET_FILE:UpdateHandoffProbe>)
  set_target_properties(UpdateHandoffProbe PROPERTIES AUTOMOC OFF AUTOUIC OFF)
  if(WIN32)
    set_target_properties(UpdateHandoffProbe PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_libraries(UpdateHandoffProbe PRIVATE frame_launcher_backend)
  else()
    target_link_libraries(UpdateHandoffProbe PRIVATE frame_update_package)
  endif()
  add_test(NAME update_handoff_contract COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/dev/tests/test_update_handoff.py --probe $<TARGET_FILE:UpdateHandoffProbe>)
  set_target_properties(UpdateInstallProbe PROPERTIES AUTOMOC OFF AUTOUIC OFF)
  target_link_libraries(UpdateInstallProbe PRIVATE frame_update_package)
  add_dependencies(UpdateTransactionTests UpdateInstallProbe)
  target_link_libraries(UpdateTransactionTests PRIVATE frame_update_package frame_zip Qt6::Test)
  target_compile_definitions(UpdateTransactionTests PRIVATE
    FRAME_UPDATE_DEPLOYMENT_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_deployment.json"
    FRAME_INSTALL_PROBE="$<TARGET_FILE:UpdateInstallProbe>")
  add_test(NAME update_transaction_contract COMMAND UpdateTransactionTests)
  qt_add_executable(ProcessBarrierTests ${PROJECT_SOURCE_DIR}/dev/tests/process_barrier_test.cpp)
  target_link_libraries(ProcessBarrierTests PRIVATE frame_update_package Qt6::Test)
  set_target_properties(ProcessBarrierTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME process_barrier_contract COMMAND ProcessBarrierTests -o "${PROJECT_BINARY_DIR}/process-barrier-contract.txt,txt")
  target_compile_definitions(UpdatePackageTests PRIVATE FRAME_UPDATE_PACKAGE_FIXTURE="${PROJECT_SOURCE_DIR}/dev/tests/fixtures/update_package.json")
  set_target_properties(UpdatePackageTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME update_package_contract COMMAND UpdatePackageTests)
  add_test(NAME update_import_contract COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_update_backend.py --check)
  target_link_libraries(FieldRasterTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(FieldRasterTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME field_raster_contract COMMAND FieldRasterTests -o "${PROJECT_BINARY_DIR}/field-raster-contract.txt,txt")
  add_executable(IconAssets ${PROJECT_SOURCE_DIR}/dev/tools/icon_assets.cpp)
  target_link_libraries(IconAssets PRIVATE Qt6::Widgets)
  target_include_directories(IconAssets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  set_target_properties(IconAssets PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_executable(IconPaintBenchmark ${PROJECT_SOURCE_DIR}/dev/tests/icon_paint_benchmark.cpp)
  target_link_libraries(IconPaintBenchmark PRIVATE frame_ui)
  set_target_properties(IconPaintBenchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_executable(ShadowPaintBenchmark ${PROJECT_SOURCE_DIR}/dev/tests/shadow_paint_benchmark.cpp)
  add_executable(BackgroundPaintBenchmark ${PROJECT_SOURCE_DIR}/dev/tests/background_paint_benchmark.cpp)
  target_link_libraries(BackgroundPaintBenchmark PRIVATE Qt6::Gui)
  set_target_properties(BackgroundPaintBenchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  target_link_libraries(ShadowPaintBenchmark PRIVATE frame_theme)
  target_include_directories(ShadowPaintBenchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(ShadowPaintBenchmark PRIVATE
    FRAME_BENCH_ASSET="${PROJECT_SOURCE_DIR}/ui_runtime/resources/window_shadow.png"
    FRAME_BENCH_OUTPUT="${PROJECT_SOURCE_DIR}/dev/artifacts/acceptance")
  set_target_properties(ShadowPaintBenchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  if(NOT TARGET Qt6::GuiPrivate)
    find_package(Qt6GuiPrivate REQUIRED)
  endif()
  qt_add_executable(${FRAME_PRODUCT}Acceptance main.cpp ${PROJECT_SOURCE_DIR}/dev/tests/host_acceptance.cpp)
  target_include_directories(${FRAME_PRODUCT}Acceptance PRIVATE ${PROJECT_SOURCE_DIR}/dev/tests)
  target_compile_definitions(${FRAME_PRODUCT}Acceptance PRIVATE FRAME_ENABLE_ACCEPTANCE)
  target_link_libraries(${FRAME_PRODUCT}Acceptance PRIVATE frame_ui Qt6::Test Qt6::GuiPrivate)
  set_target_properties(${FRAME_PRODUCT}Acceptance PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE TRUE)
  if(WIN32)
    target_sources(${FRAME_PRODUCT}Acceptance PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/application_icon.rc")
    target_link_libraries(${FRAME_PRODUCT}Acceptance PRIVATE psapi)
    add_dependencies(${FRAME_PRODUCT}Acceptance FrameDiagnostics source_image_codecs)
    add_custom_command(TARGET ${FRAME_PRODUCT}Acceptance POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<FILTER:$<TARGET_RUNTIME_DLLS:${FRAME_PRODUCT}Acceptance>,EXCLUDE,[/\\]Qt6Gui\\.dll$> $<TARGET_FILE_DIR:${FRAME_PRODUCT}Acceptance>
      COMMAND_EXPAND_LISTS VERBATIM)
    if(FRAME_TEST_QTGUI_CANDIDATE)
      add_dependencies(qtgui_candidate_runtime ${FRAME_PRODUCT}Acceptance)
    endif()
  endif()
  add_test(NAME document_preview_real_entry_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_BINARY_DIR}/document-preview-real-entry.txt"
    --acceptance-test documentPreviewUsesProductionEntryAndIndependentHost)
  add_test(NAME browser_console_churn_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_BINARY_DIR}/browser-console-churn.txt"
    --acceptance-test browserConsoleChurnReleasesPages)
  add_test(NAME native_resize_hover_real_entry_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_BINARY_DIR}/native-resize-hover-real-entry.txt"
    --acceptance-test realHostNativeResizeRestoresNavigationHover
    --acceptance-test realHostTooltipAlphaAndReclamation)
  add_test(NAME browser_real_entry_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_SOURCE_DIR}/dev/artifacts/acceptance/browser-real-entry-${CMAKE_SYSTEM_NAME}.txt"
    --acceptance-test fileContextCommandsKeepTheirRowsAndRetireAcrossRealEntryCycles
    --acceptance-test independentWindowPastePublishesRowsBeforeItsOwnSuccessToast)
  add_test(NAME browser_menu_entry_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_SOURCE_DIR}/dev/artifacts/acceptance/browser-menu-entry-${CMAKE_SYSTEM_NAME}.txt"
    --acceptance-test fileContextCommandsKeepTheirRowsAndRetireAcrossRealEntryCycles
    --acceptance-test nightHaloSettingsSnapshot)
  add_test(NAME normal_image_codec_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance ${PROJECT_BINARY_DIR}/normal-image-codecs.txt
    --acceptance-test imageCodecPathsMatchTheNormalEntryAndItsHelper)
  set_tests_properties(normal_image_codec_contract PROPERTIES
    ENVIRONMENT_MODIFICATION "QT_PLUGIN_PATH=unset:;QT_QPA_PLATFORM_PLUGIN_PATH=unset:")
  add_test(NAME component_library_entry_contract COMMAND ${FRAME_PRODUCT}Acceptance
    --acceptance "${PROJECT_BINARY_DIR}/component-library-entry.txt"
    --acceptance-test componentLibrarySharedExtensionsUseProductionEntry)
  add_test(NAME real_host_qpa COMMAND ${FRAME_PRODUCT}Acceptance --acceptance ${PROJECT_BINARY_DIR}/host-acceptance.txt)
  set_tests_properties(real_host_qpa PROPERTIES ENVIRONMENT "WIDGETS_UI_SCALE=100;WIDGETS_THEME=dark;FRAME_DIAG_SKIP_MEMORY_RELEASE=1")
  if(WIN32)
    add_test(NAME desktop_launch_without_sdk_environment
      COMMAND ${FRAME_PRODUCT}Acceptance --acceptance ${PROJECT_BINARY_DIR}/host-no-sdk-acceptance.txt)
    set_tests_properties(desktop_launch_without_sdk_environment PROPERTIES ENVIRONMENT
      "PATH=$ENV{SystemRoot}/System32;QT_PLUGIN_PATH=;QT_QPA_PLATFORM=windows;WIDGETS_UI_SCALE=100;WIDGETS_THEME=dark;FRAME_DIAG_SKIP_MEMORY_RELEASE=1")
  endif()
  qt_add_executable(${FRAME_PRODUCT}Tests ${PROJECT_SOURCE_DIR}/dev/tests/widgets_test.cpp)
  target_link_libraries(${FRAME_PRODUCT}Tests PRIVATE frame_ui Qt6::Test)
  target_compile_definitions(${FRAME_PRODUCT}Tests PRIVATE FRAME_TEST_ROOT="${PROJECT_SOURCE_DIR}")
  set_target_properties(${FRAME_PRODUCT}Tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR} WIN32_EXECUTABLE FALSE)
  add_test(NAME widgets_contract COMMAND ${FRAME_PRODUCT}Tests -o "${PROJECT_BINARY_DIR}/widgets-contract.txt,txt")
  set_tests_properties(widgets_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  if(WIN32)
    set_tests_properties(widgets_contract PROPERTIES ENVIRONMENT
      "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}\\;${QT_SDK_PLUGIN_DIR}")
    foreach(factor 1 1.25 1.5)
      string(REPLACE "." "_" text_factor "${factor}")
      add_test(NAME native_release_text_${text_factor} COMMAND ${FRAME_PRODUCT}Tests
        releaseDateSharesVersionInkCenter disclosureInkAlignsWithVersionTextAtEveryScale)
      set_tests_properties(native_release_text_${text_factor} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=windows;QT_SCALE_FACTOR=${factor};QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}\\;${QT_SDK_PLUGIN_DIR}")
      add_test(NAME native_popup_surface_${text_factor} COMMAND ${FRAME_PRODUCT}Tests
        allQtTipsShareAppearance tooltipDirectionAlphaAndLifetimeMatrix
        tooltipShadowIsCompactSymmetricAndContinuous
        tooltipHoverStartsAtEntryWithoutNativeHelp tooltipTargetChangeRestartsDelayAndLeaveCancels
        popupOutlineUsesSharedWindowThemeRole)
      set_tests_properties(native_popup_surface_${text_factor} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=windows;QT_SCALE_FACTOR=${factor};QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}\\;${QT_SDK_PLUGIN_DIR}")
    endforeach()
  endif()
  qt_add_executable(WindowShellTests ${PROJECT_SOURCE_DIR}/dev/tests/window_shell_test.cpp)
  target_link_libraries(WindowShellTests PRIVATE frame_windowing Qt6::Test)
  if(WIN32)
    target_link_libraries(WindowShellTests PRIVATE Qt6::GuiPrivate)
  endif()
  set_target_properties(WindowShellTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME native_window_shell COMMAND WindowShellTests -o "${PROJECT_BINARY_DIR}/native-window-shell-contract.txt,txt")
  if(WIN32)
    foreach(factor 1.2 1.4 1.6)
      string(REPLACE "." "_" factor_name "${factor}")
      add_test(NAME native_position_scale_${factor_name}
        COMMAND WindowShellTests repaintPreservesNativePositionAtFractionalDpi)
      set_tests_properties(native_position_scale_${factor_name} PROPERTIES
        ENVIRONMENT "QT_SCALE_FACTOR=${factor}")
    endforeach()
  endif()
  qt_add_executable(ShadowCacheTests ${PROJECT_SOURCE_DIR}/dev/tests/shadow_cache_test.cpp)
  target_link_libraries(ShadowCacheTests PRIVATE frame_ui Qt6::Test)
  set_target_properties(ShadowCacheTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
  add_test(NAME shadow_cache COMMAND ShadowCacheTests -o "${PROJECT_BINARY_DIR}/shadow-cache-contract.txt,txt")
  foreach(test tst_external_shadow_fade tst_native_client_geometry)
    qt_add_executable(${test} ${PROJECT_SOURCE_DIR}/dev/tests/imported/${test}.cpp)
    target_link_libraries(${test} PRIVATE frame_windowing Qt6::Test)
    target_compile_definitions(${test} PRIVATE SP_TEST_ROOT="${PROJECT_SOURCE_DIR}")
    set_target_properties(${test} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
endif()
if(MSVC)
  target_compile_options(frame_ui PRIVATE /utf-8)
  target_compile_options(${FRAME_PRODUCT} PRIVATE /utf-8)
endif()
