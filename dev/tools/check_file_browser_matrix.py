"""Require file-browser owners, mode inventory and executable acceptance rows."""
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
NATIVE_CONTRACTS = {'named_archive_batch','isolated_system_artwork','isolated_default_activation','visible_directory_watches','retained_directory_metadata','isolated_directory_model','cache_only_directory_receipts','bounded_exr_thumbnails','exr_decode_failure','compact_minimum_tile_grid','committed_item_attention','address_bookmark_collection','cancelled_native_grab_paint','legacy_menu_divider_migration','independent_window_feedback_owner','owned_mutation_visibility','settled_operation_feedback','archive_mutation_visibility','collapsed_menu_divider_geometry','context_target_selection_lifetime','rename_hover_handoff','command_held_pointer_retirement','menu_divider_drop_boundary','menu_selection_paint_policy','menu_drag_feedback','contextual_associations','association_execution','default_choice_retention',
                    'retained_menu_order','whole_command_row_drag','retained_native_identity',
                    'native_taskbar_handoff','real_entry_menu_lifetime','packaged_browser_entry'}
NATIVE_CONTRACTS.add('variable_tile_marquee_budget')
FEATURES = {'computer_root_capacity','selected_capacity_track','original_chrome_fade','tree_sibling_creation','background_context_commands','shared_menu_pairs',
            'resolved_drop_outline', 'leaf_disclosure_spacing', 'persistent_bookmarks',
            'segmented_view_switch', 'persistent_view_zoom', 'local_roots', 'hierarchy_identity', 'modes_and_navigation',
            'stable_browser_chrome','bounded_local_columns','check_before_disclosure','header_sort_alternative','shared_details_row_paint',
            'row_whitespace_click','refresh_completion_receipt',
            'embedded_filter_geometry','clickable_tree_header','expanded_empty_suffix','drag_region_cursors','adaptive_hint_separation','list_artwork_zoom',
            'inline_address_and_wheel','circular_selection_all_modes',
            'single_band_owner','content_hit_geometry','gesture_cancel_release','selection_edge_scroll',
            'tree_expansion_selection','whole_row_hover','column_width_state','details_internal_drop',
            'drop_scroll_projection','popup_shadow_ownership','filter_draft_lifetime','current_directory_filter',
            'local_copy_and_rename','responsive_virtual_tiles','context_identity_snapshot','content_sized_segments','icon_text_catalog',
            'address_breadcrumb_drop', 'filter_dates_type_regex', 'selection_and_band',
            'bounded_drag_preview', 'file_mutations', 'theme_artwork', 'page_state_and_reclamation', 'external_drag_preview'}
NATIVE_CONTRACTS.update({'isolated_shell_locations','transient_row_retirement','visible_popup_focus_proxy','input_accessory_retirement'})
NATIVE_CONTRACTS.update({'application_context_choices','application_context_visibility','initial_input_cursor'})
NATIVE_CONTRACTS.update({'tree_header_collapse','command_artwork_scale'})
NATIVE_CONTRACTS.add('star_query_projection')
NATIVE_CONTRACTS.add('bookmark_group_toggle')
NATIVE_CONTRACTS.update({'context_group_identity','context_pending_presentation','context_pending_admission','projection_admission_order'})
NATIVE_CONTRACTS.update({'view_retirement_fence','pointer_native_handoff','filesystem_takeover_scope','system_namespace_admission'})
NATIVE_CONTRACTS.update({'native_shell_selection_services','native_shell_selection_entry'})
REFERENCE_CASES = {
    'test_path_consumes_remaining_width_as_search_grows','test_common_selection_and_folder_interactions',
    'test_persistent_footer_and_flat_current_level','test_icon_view_is_viewport_bounded_and_uses_shared_interactions',
    'test_internal_text_drag_moves_to_folder_and_ctrl_copies','test_drag_press_keeps_existing_multiple_selection',
    'test_drag_noop_skips_move_but_ctrl_can_copy_and_cancel_reclaims_preview','test_public_marquee_selects_tree_rows',
    'test_marquee_can_start_in_tree_indentation','test_header_resize_reuses_pair_width_controller',
    'test_filter_editor_applies_and_releases_without_navigation','test_path_bar_back_and_refresh_use_existing_navigation',
    'test_url_bar_accepts_address_and_has_distinct_history_back','test_drop_targets_do_not_navigate',
    'test_radial_preview_bounds_rows_but_keeps_full_drag_selection','test_context_batch_keeps_the_selection_snapshot',
    'test_disappeared_menu_target_is_not_sent_to_another_row','test_folder_icons_share_a_slot_separate_from_disclosure_and_text',
    'test_tree_scale_changes_rows_and_all_cell_fonts_without_data_changes','test_mutation_input_is_only_shown_for_name_or_address_operations',
}


def violations(root=ROOT):
    try:
        matrix = json.loads((root / 'dev/config/file_browser_matrix.json').read_text(encoding='utf-8'))
        rows = matrix['features']
        assert matrix['version'] == 1
    except (OSError, ValueError, KeyError, AssertionError):
        return ['Missing or invalid file-browser acceptance matrix']
    errors = []
    properties=(root/'ui_runtime/cpp/ui/pages/file_properties_page.cpp').read_text(encoding='utf-8')
    capabilities=(root/'ui_runtime/cpp/ui/pages/file_property_capabilities.h').read_text(encoding='utf-8')
    fields=set(re.findall(r'\b(?:row|field)\(u"[^"]*"\s*,\s*"(properties\w+)"\)',properties))
    rules=set(re.findall(r'field==u"(properties\w+)"',capabilities))
    configured=matrix.get('property_field_capabilities',{})
    if fields!=rules or fields!=set(configured) or not all(configured.values()):
        errors.append('Every properties field needs an explicit applicability and evidence rule')
    if 'FilePropertyCapabilities::visible(QString::fromLatin1(name))' not in properties or 'return false;' not in capabilities or properties.count('layout->addRow(')!=1 or properties.count('form->addRow(')!=1:
        errors.append('Properties fields must use the default-deny shared capability owner')
    text_input=(root/'ui_runtime/cpp/ui/controls/text_input.cpp').read_text(encoding='utf-8')
    if any(token in text_input for token in ('delete m_trailing','delete m_reveal')) or 'void TextInput::retireAccessory' not in text_input:
        errors.append('Input accessories must share dispatch-safe transient retirement')
    row_actions=(root/'ui_runtime/cpp/ui/controls/file_row_actions.cpp').read_text(encoding='utf-8')
    if 'delete m_panel' in row_actions or 'retired->deleteLater()' not in row_actions:
        errors.append('Hovered commands must retire bindings immediately and destroy after Qt pointer dispatch')
    popup=(root/'ui_runtime/cpp/ui/controls/app_menu.cpp').read_text(encoding='utf-8')
    if 'syncInputCursor(PopupSurface::pointerPosition())' not in popup:
        errors.append('Editable popup cursor must be initialized before another pointer move')
    if 'setFocusProxy(isVisible()?editor:nullptr)' not in popup or 'if(m_inputAnchor)setFocusProxy(nullptr);' not in popup:
        errors.append('Editable popup focus proxies must belong only to the visible session')
    locations=(root/'ui_runtime/cpp/runtime/file_locations.cpp').read_text(encoding='utf-8')
    lexical=locations.split('BrowserLocation browserLocation(',1)[-1].split('QVariantMap browserLocationInHelper(',1)[0]
    if any(token in lexical for token in ('SHParseDisplayName','SHGetNameFromIDList','CoInitializeEx')):
        errors.append('Shell namespace binding must stay in the disposable helper, never lexical admission')
    cache=(root/'ui_runtime/cpp/ui/models/file_directory_model.cpp').read_text(encoding='utf-8')
    local=(root/'ui_runtime/cpp/ui/models/local_files.cpp').read_text(encoding='utf-8')
    for name,source in (('FileDirectoryModel',cache),('LocalFiles',local)):
        if any(token in source for token in ('QFileSystemModel','QStorageInfo','QFileInfo','entryInfoList','canonicalFilePath','isReadable(','isWritable(')):
            errors.append(name+': GUI model must consume cached isolated receipts without physical filesystem calls')
    if 'FileShellCommands::readDirectory' not in local:
        errors.append('LocalFiles must use the cancellable isolated directory owner')
    artwork=(root/'ui_runtime/cpp/ui/models/system_file_icons.cpp').read_text(encoding='utf-8')
    request=artwork.split('QImage SystemFileIcons::request(',1)[-1]
    if any(token in request for token in ('=load(', '= load(', 'QStandardPaths::standardLocations', 'GetDriveTypeW', 'SHGetFileInfo')) or 'FileShellCommands::readArtworkInWorker' not in request:
        errors.append('SystemFileIcons must isolate cold native artwork reads instead of querying from GUI paint')
    page=(root/'ui_runtime/cpp/ui/pages/files_page.cpp').read_text(encoding='utf-8')
    if 'QDesktopServices::openUrl' in page or 'FileShellCommands::openDefault' not in page:
        errors.append('FilesPage default activation must use the isolated shared shell owner')
    archive=(root/'ui_runtime/cpp/ui/pages/archive_files_page.cpp').read_text(encoding='utf-8')
    named=archive.split('void extractNamedImpl(',1)[-1].split('void create(',1)[0]
    if 'ExtractionLayout::AlongsideEachArchive' not in named or 'paths.first()' in named:
        errors.append('Named archive extraction must use the shared per-archive layout, never one first-source destination')
    delegate=(root/'ui_runtime/cpp/ui/delegates/file_delegate.cpp').read_text(encoding='utf-8')
    if 'drawRoundedRect' in delegate or '#0078d4' in delegate or 'Icons::zip' in delegate:
        errors.append('FileDelegate must reuse the common row/check/file artwork owners')
    attention=(root/'ui_runtime/cpp/ui/controls/item_attention.cpp').read_text(encoding='utf-8')
    tree=(root/'ui_runtime/cpp/ui/controls/file_tree.cpp').read_text(encoding='utf-8')
    if any(token in attention for token in ('roundedSurface','drawRoundedRect','PositionAtCenter','->setValue(')):
        errors.append('ItemAttention must reuse shared scrolling and ordinary selection painting')
    if 'PixelPaint::menuRow' not in attention or 'SmoothScroll::scrollTo' not in attention:
        errors.append('ItemAttention shared scrolling/selection owner is missing')
    for name,source in (('FileDelegate',delegate),('FileTree branches',tree)):
        if 'ItemAttention::paint' not in source:
            errors.append(name+': attention must include the same complete selection geometry')
    browser=(root/'ui_runtime/cpp/ui/controls/file_browser.cpp').read_text(encoding='utf-8')
    if 'browserEmpty' in browser or 'm_empty' in browser:
        errors.append('FileBrowser cannot reintroduce a layout-shifting status row')
    creation=browser.split('void FileBrowser::createView(){',1)[-1].split('void FileBrowser::commitPreparedView()',1)[0]
    preparation=browser.split('void FileBrowser::prepareCachedPresentation(',1)[-1].split('void FileBrowser::setMode(',1)[0]
    first_frame=(root/'dev/tests/tile_thumbnails_test.cpp').read_text(encoding='utf-8')
    cmake=(root/'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
    synchronization=(root/'ui_runtime/cpp/ui/models/local_files.cpp').read_text(encoding='utf-8')
    sync_test=(root/'dev/tests/file_synchronization_test.cpp').read_text(encoding='utf-8')
    if ('SystemFileIcons::instance()->cacheReady()' not in creation or
            'SystemFileIcons::instance()->whenCacheReady' not in creation or
            'FilePresentationCandidates::select' not in preparation or
            'SystemFileIcons::instance()->preparePresentation' not in preparation or
            'decorationCannotDelayOrRepublishDirectoryReceipt' not in sync_test or
            'm_directoryAdmission.preparePresentation' not in synchronization or
            'firstFrameRestoresPerFileShortcutIcons' not in first_frame or
            'firstFrameWaitsForUncachedShortcutArtwork' not in first_frame or
            'add_test(NAME tile_thumbnails_contract COMMAND TileThumbnailsTests' not in cmake):
        errors.append('Directory receipts must not wait for decoration, while every first populated frame retains atomic shortcut artwork')
    references=matrix.get('reference_cases',[])
    cases=[row.get('case') for row in references]
    if set(cases)!=REFERENCE_CASES or len(cases)!=len(set(cases)):
        errors.append('File-browser reference inventory has missing/duplicate cases')
    covered={feature for reference in references for feature in reference.get('features',[])}
    if not references or covered!=FEATURES or any(not row.get('case','').startswith('test_') or not row.get('features') for row in references):
        errors.append('File-browser reference parity ledger has missing/unknown coverage')
    if not matrix.get('adaptations',{}).get('acceptance_boundary') or not matrix.get('adaptations',{}).get('excluded'):
        errors.append('File-browser adaptation and acceptance boundaries are required')
    ids = [row.get('id') for row in rows]
    if set(ids) != FEATURES or len(ids) != len(set(ids)):
        errors.append('File-browser behavior matrix has missing/duplicate features')
    header = (root / 'ui_runtime/cpp/ui/controls/file_browser.h').read_text(encoding='utf-8')
    modes = re.search(r'enum class Mode\s*\{([^}]+)\}', header)
    if not modes or [part.strip() for part in modes[1].split(',')] != matrix.get('modes'):
        errors.append('File-browser view modes drifted from their acceptance matrix')
    test = ''
    for name in ('file_browser_test.cpp','file_hit_test.cpp'):
        path=root/'dev/tests'/name
        if not path.is_file():errors.append('File-browser acceptance source missing: '+name)
        else:test+='\n'+path.read_text(encoding='utf-8')
    for row in rows:
        owner = root / 'ui_runtime/cpp' / row.get('owner', '')
        if not owner.is_file() or not row.get('entry') or row['entry'] not in owner.read_text(encoding='utf-8'):
            errors.append(str(row.get('id')) + ': shared owner/entry missing')
        if not re.search(r'void\s+' + re.escape(row.get('test', '')) + r'\s*\(', test):
            errors.append(str(row.get('id')) + ': executable acceptance missing')
    cmake = (root / 'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
    native=matrix.get('native_contracts',[])
    native_ids=[row.get('id') for row in native]
    if set(native_ids)!=NATIVE_CONTRACTS or len(native_ids)!=len(set(native_ids)):
        errors.append('Native file-browser contract inventory has missing/duplicate rows')
    for row in native:
        owner=root/'ui_runtime/cpp'/row.get('owner','')
        source=root/'dev/tests'/row.get('source','')
        if not owner.is_file() or not row.get('entry') or row['entry'] not in owner.read_text(encoding='utf-8'):
            errors.append(str(row.get('id'))+': native shared owner missing')
        if not source.is_file() or not re.search(r'void\s+'+re.escape(row.get('test',''))+r'\s*\(',source.read_text(encoding='utf-8')):
            errors.append(str(row.get('id'))+': native executable acceptance missing')
        if not row.get('ctest') or not re.search(r'add_test\(NAME\s+'+re.escape(row['ctest'])+r'\s',cmake):
            errors.append(str(row.get('id'))+': native acceptance not registered')
    if not re.search(r'add_test\(NAME file_browser_contract COMMAND FileBrowserTests(?:\s|\))',cmake):
        errors.append('File-browser acceptance is not registered')
    if not re.search(r'add_test\(NAME file_hit_contract COMMAND FileHitTests(?:\s|\))',cmake):
        errors.append('File-hit and chrome acceptance is not registered')
    return errors


if __name__ == '__main__':
    errors = violations()
    if errors:
        raise SystemExit('\n'.join(errors))
    print('File-browser feature/owner/acceptance matrix verified')
