"""Build gate for shared command controls and non-interactive document markup."""
from pathlib import Path
import re
from check_file_mutation_contract import body

PAINT_SUSPENSION=r'\bsetUpdatesEnabled\s*\(|\bWA_(?:Force)?UpdatesDisabled\b|name\s*=\s*[\"\x27]updatesEnabled'

def bounded_scale_transaction(source):
    scope=body(source,'void Theme::setScalePercent')
    required=('QApplication::topLevelWidgets()', 'window->isVisible()&&window->updatesEnabled()',
              'presentations.append(window)', 'window->setUpdatesEnabled(false)',
              'emit notifier()->scaleChanged(percent)', 'window->layout()->activate()',
              'window->setUpdatesEnabled(true)')
    if not all(token in scope for token in required):return False
    if len(re.findall(PAINT_SUSPENSION,source))!=2 or len(re.findall(PAINT_SUSPENSION,scope))!=2:return False
    if re.search(r'QTimer|processEvents|invokeMethod|singleShot|\breturn\b',scope[scope.index(required[3]):]):return False
    return [scope.index(token) for token in required]==sorted(scope.index(token) for token in required)

# Qt primitives remain available for composition. Types with an established
# public owner cannot acquire a second implementation in arbitrary UI files.
INPUT_OWNERS={
    'QFileDialog':('AppDialog::selectPaths','controls/app_dialog.cpp'),
    'QLineEdit':('TextInput','controls/text_input.h'),
    'QComboBox':('OptionSelect','controls/option_select.h'),
    'QSlider':('ScaleSlider','controls/scale_slider.h'),
    'QSpinBox':('NumberInput','controls/number_input.h'),
    'QCheckBox':('CheckBox','controls/check_box.h'),
    'QTextBrowser':('MarkdownView','controls/markdown_view.h'),
    'QTextEdit':('MarkdownView','controls/markdown_view.h'),
    'QPlainTextEdit':('WrappedTextInput','controls/wrapped_text_input.h'),
    'QTableView':('FileTable','controls/file_table.h'),
    'QTreeView':('FileTree','controls/file_tree.h'),
    'QListView':('FileTiles','controls/file_tiles.h'),
    'QFileSystemModel':('LocalFiles','models/local_files.h'),
    'QSplitter':('NavigationSplitter','controls/navigation_splitter.h'),
    'QMenu':('AppMenu','controls/app_menu.h'),
    'QProgressBar':('TaskProgress','controls/task_progress.h'),
    'QPushButton':('ActionButton','controls/action_button.h'),
    'QToolButton':('ActionButton','controls/action_button.h'),
    'QCommandLinkButton':('ActionButton','controls/action_button.h'),
    'QRadioButton':('CheckBox','controls/check_box.h'),
    'QProxyStyle':('ScrollStyle','controls/scroll_style.h'),
}

# Adding a rendering owner requires an explicit architectural change rather
# than silently introducing another visual recipe in a page or new component.
PAINT_OWNERS={
    'controls/'+name for name in (
        'action_button','app_tool_tip','app_menu','app_dialog','check_box','color_wheel','entry_slide',
        'file_table','file_viewport_fade','menu_list','markdown_view','image_view','navigation_splitter','number_input','option_select',
        'scale_slider','selectable_label','elided_label','selection_band','separator','side_navigation','surface','task_progress','status_badge',
        'text_input','wrapped_text_input','title_status','title_tab_bar','update_card','version_history_menu','notice_tip','file_tree','file_tiles','segmented_control','icon_gallery','starfield_widget')
}|{'theme/theme_transition', 'nodes/node_canvas', 'nodes/node_canvas_paint',
   'pages/mattebox_compare_canvas', 'pages/mattebox_timeline_bar',
   'pages/mattebox_tool_bar', 'pages/mattebox_preview_label', 'pages/mattebox_page_switch'}
DELEGATE_OWNERS={('FileDelegate','delegates/file_delegate.h'),
                 ('MenuCommandDelegate','controls/menu_list.cpp'),
                 ('BookmarkDelegate','controls/file_bookmarks_menu.cpp'),
                 ('HistoryDelegate','controls/version_history_menu.cpp')}


def input_owner_errors(relative,source,designer=False):
    errors=[]
    if relative.startswith('pages/') and re.search(r'\bQColor\s*\(\s*(?:["\']#|\d+\s*,|Qt::(?:red|green|blue|yellow|black|white))',source):
        errors.append(relative+': literal UI colors belong to shared Theme roles, not page layouts')
    if relative not in {'theme/pixel_paint.cpp','theme/icons.cpp'} and re.search(r'\b(?:drawEllipse|addEllipse)\s*\(',source):
        errors.append(relative+': circular geometry belongs to the shared PixelPaint or Icons owner')
    if re.search(r'\bQFileDialog\s*::\s*get(?:OpenFileNames?|SaveFileName|ExistingDirectory)\s*\(',source):
        errors.append(relative+': synchronous application-modal file choosers bypass AppDialog::selectPaths')
    if re.search(r'\brequestPresentationFrame\s*\(',source) and relative not in {
            'windows/application_window_policy.cpp','windowing/frameless_window.cpp',
            'windowing/frameless_window.h','windowing/window_services.cpp'}:
        errors.append(relative+': layout presentation belongs to the shared WindowServices/FramelessWindow boundary, not an individual UI entry')
    text_owners={'controls/selectable_label.cpp','controls/markdown_view.cpp'}
    if (re.search(r'\bsetTextInteractionFlags\s*\(|(?:setProperty\s*\(|\bname\s*=)\s*[\"\']textInteractionFlags',source)
            and relative not in text_owners):
        errors.append(relative+': selectable text must use SelectableLabel or MarkdownView; Qt implicit menus are forbidden')
    if re.search(r'\bcreateStandardContextMenu\s*\(',source):
        errors.append(relative+': implicit native context menus must use the public AppMenu owners')
    for native,(public,owner) in INPUT_OWNERS.items():
        escaped=re.escape(native)
        raw=(r'\bnew\s+'+escaped+r'\b|\b(?:make_unique|make_shared)\s*<\s*'+escaped+r'\s*>|'
             r'\b'+escaped+r'\s+\w+\s*[({;]|\busing\s+\w+\s*=\s*'+escaped+r'\b|\btypedef\s+'+escaped+r'\b')
        if relative!=owner and re.search(raw,source):errors.append(relative+': '+native+' bypasses public '+public)
        if designer and re.search(r'class\s*=\s*[\"\']'+escaped+r'[\"\']',source):
            errors.append(relative+': Designer must promote '+public+' instead of '+native)
        for inherited in re.finditer(r'\bclass\s+(\w+)(?:\s+final)?\s*:\s*public\s+'+escaped+r'\b',source):
            registered_menu = (native, inherited.group(1), relative) == ('QListView', 'MenuList', 'controls/menu_list.h')
            if (relative!=owner or inherited.group(1)!=public) and not registered_menu:errors.append(relative+': duplicate '+native+' owner; use '+public)
    return errors


def violations(root):
    errors = []
    for path in (root/'ui_runtime/cpp/windowing').rglob('*'):
        if path.suffix not in {'.cpp','.h'}:continue
        source=path.read_text(encoding='utf-8')
        if path.name!='native_shadow_bitmap.cpp' and re.search(r'\b(?:CreateDIBSection|UpdateLayeredWindow(?:Indirect)?)\s*\(',source):
            errors.append(str(path.relative_to(root))+': shadow pixel allocation/submission must use NativeShadowBitmap leases')
    ui = root / 'ui_runtime/cpp/ui'
    for path in (root/'ui_runtime/cpp').rglob('*'):
        if path.suffix in {'.cpp','.h','.ui'} and not path.is_relative_to(ui):
            errors.extend(input_owner_errors(path.relative_to(root/'ui_runtime/cpp').as_posix(),path.read_text(encoding='utf-8'),path.suffix=='.ui'))
    owners = {'controls/action_button.h', 'controls/side_navigation.cpp'}
    for path in ui.rglob('*'):
        if path.suffix not in {'.cpp', '.h', '.ui'}:
            continue
        source = path.read_text(encoding='utf-8')
        relative = path.relative_to(ui).as_posix()
        if re.search(PAINT_SUSPENSION,source) and relative!='windows/application_window_policy.cpp':
            if relative!='theme/theme.cpp' or not bounded_scale_transaction(source):
                errors.append(relative+': paint suspension belongs only to bounded presentation/scale transactions; asynchronous views must keep painting')
        if re.search(r'\bnew\s+MarkdownView\b',source) and re.search(r'ChangeLog\.md|release\.notes|update-preview',source):
            errors.append(relative+': release documents must use the shared ReleaseNotesView renderer')
        errors.extend(input_owner_errors(relative,source,path.suffix=='.ui'))
        if re.search(r'\bpaintEvent\s*\(',source) and path.relative_to(ui).with_suffix('').as_posix() not in PAINT_OWNERS:
            errors.append(relative+': unregistered renderer bypasses shared visual owners')
        for inherited in re.finditer(r'\bclass\s+(\w+)(?:\s+final)?\s*:\s*public\s+QStyledItemDelegate\b',source):
            if (inherited.group(1),relative) not in DELEGATE_OWNERS:
                errors.append(relative+': unregistered delegate requires shared painting and an acceptance matrix')
        if re.search(r'\badjustSize\s*\(',source) and relative not in {'controls/app_tool_tip.cpp','controls/app_dialog.cpp'}:
            errors.append(relative+': uncontrolled top-level size caps bypass the shared popup/layout owner')
        if re.search(r'\bset(?:Pixel|Point)Size(?:F)?\s*\(',source) and relative!='theme/theme.cpp':
            errors.append(relative+': font scaling belongs to Theme font metrics')
        if 'sharedCommandPending' in source and relative!='controls/action_button.cpp':
            errors.append(relative+': pending command presentation belongs to ActionButton.setCommandPending')
        wheel_owners={'theme/theme.cpp','controls/smooth_scroll.cpp','controls/smooth_scroll_menu.cpp','controls/pointer_input.cpp','controls/pointer_input.h','controls/app_tool_tip.cpp','controls/app_menu.cpp','controls/title_tab_bar.cpp','controls/title_tab_bar.h','controls/image_view.cpp','controls/image_view.h'}
        if relative in {'nodes/node_canvas.h','nodes/node_canvas_input.cpp','pages/mattebox_compare_canvas.h'}:
            wheel_owners.add(relative)
            if re.search(r'\b(?:angleDelta|pixelDelta)\s*\(', source) or (
                    relative != 'nodes/node_canvas.h' and 'PointerInput::verticalWheelSteps' not in source):
                errors.append(relative+': canvas zoom must delegate vertical wheel normalization to PointerInput')
        if relative=='controls/image_view.cpp' and re.search(r'\b(?:angleDelta|pixelDelta)\s*\(',source):
            errors.append(relative+': image zoom must use PointerInput wheel normalization')
        if relative=='controls/title_tab_bar.cpp' and ('SmoothScroll::horizontalWheelDelta' not in source or re.search(r'\b(?:angleDelta|pixelDelta)\s*\(',source)):
            errors.append(relative+': virtual tab wheel routing must delegate interpretation to SmoothScroll')
        if relative=='controls/smooth_scroll.cpp' and re.search(r'#include\s*[<\"]app_menu\.h|\bAppMenu\b',source):
            errors.append(relative+': base scrolling cannot depend on the menu UI; menu routing belongs to smooth_scroll_menu.cpp')
        if relative=='controls/scroll_style.cpp' and re.search(r'#include\s*[<\"]menu_list\.h|dynamic_cast\s*<\s*(?:const\s+)?MenuList',source):
            errors.append(relative+': base style must query QObject type metadata without a concrete menu UI link dependency')
        if relative in {'controls/app_menu.cpp','controls/app_dialog.cpp'} and re.search(r'\bwheelEvent\s*\(',source):
            errors.append(relative+': deferred popup cancellation may observe input, not implement wheel scrolling')
        if re.search(r'\bwheelEvent\s*\(|\bQEvent::Wheel\b',source) and relative not in wheel_owners and relative!='controls/app_dialog.cpp':
            errors.append(relative+': wheel activation and scrolling belong to shared interaction owners')
        lifetime_owners={'controls/app_toast.cpp','controls/app_tool_tip.cpp','controls/settings_commit.h','controls/notice_tip.cpp','controls/notice_tip.h','controls/file_drag_source.cpp','controls/file_drag_dwell.h','controls/file_row_actions.cpp','controls/file_row_actions.h'}
        lifetime_owners.add('controls/task_schedule.h')
        if re.search(r'\bQTimer\b|\bsingleShot\s*\(',source) and relative not in lifetime_owners:
            errors.append(relative+': private UI timers bypass shared lifecycle and commit owners')
        animation_owners={'controls/activity_sweep.cpp','controls/scroll_style.cpp','controls/smooth_scroll.h',
                          'controls/smooth_scroll.cpp','theme/theme_transition.cpp','controls/app_dialog.cpp',
                          'controls/navigation_splitter.h','controls/navigation_splitter.cpp','controls/action_button.h','controls/action_button.cpp',
                          'controls/item_attention.h','controls/item_attention.cpp',
                          'controls/title_tab_bar.h','controls/title_tab_bar.cpp',
                          'controls/side_navigation.h','controls/side_navigation.cpp','controls/selection_slide.h',
                          'controls/entry_slide.h','controls/entry_slide.cpp',
                          'controls/file_tree.cpp',
                          'controls/proxy_settings.cpp',
                          'controls/file_document_preview.h','controls/file_document_preview.cpp','controls/file_row_actions.h','controls/file_row_actions.cpp',
                          'controls/starfield_widget.h','controls/starfield_widget.cpp','controls/popup_surface.cpp','controls/surface.cpp','controls/surface.h'}
        if re.search(r'\bQ(?:VariantAnimation|PropertyAnimation|TimeLine)\b',source) and relative not in animation_owners:
            errors.append(relative+': activity animations must reuse ActivitySweep; other motion requires its registered owner')
        if relative=='controls/surface.cpp' and re.search(r'\b(?:SurfacePerspective|QVariantAnimation|QGraphicsEffect)\b',source) and (len(re.findall(r'\bQVariantAnimation\s+m_motion\b',source))!=1 or any(token not in source for token in ('sharedSurfacePerspective','m_motion.stop()','QEvent::Hide','16*1024*1024','setPerspectiveEnabled','PixelPaint::perspectiveHighlight(')) or re.search(r'new\s+Q(?:VariantAnimation|PropertyAnimation|TimeLine)\s*\(',source.replace('new QVariantAnimation(section)','',1))):
            errors.append(relative+': perspective motion must retain bounded Surface ownership and cancellation')
        if relative=='controls/surface.cpp' and 'setSectionExpanded' in source:
            section_motion=body(source,'void Surface::setSectionExpanded')
            if any(token not in section_motion for token in ('new QVariantAnimation(section)','delete m_sectionMotion.data()',
                    'QVariantAnimation::finished','motion->deleteLater()','SmoothScroll::preserveViewportDuringLayout')) or \
                    'm_sectionMotion->setCurrentTime(m_sectionMotion->duration())' not in body(source,'bool Surface::event'):
                errors.append(relative+': section disclosure requires bounded viewport-preserving motion and retirement')
        if relative=='controls/popup_surface.cpp' and (len(re.findall(r'\bQVariantAnimation\s+m_motion\b',source))!=1 or re.search(r'new\s+Q(?:VariantAnimation|PropertyAnimation|TimeLine)\s*\(',source) or any(token not in source for token in ('sharedInputOutlineMotion','m_motion.stop()','QVariantAnimation::finished'))):
            errors.append(relative+': input outline motion must be demand-owned and retire on completion')
        if relative=='controls/file_row_actions.cpp' and (len(re.findall(r'new\s+QTimer\s*\(',source))!=1 or len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or
                any(token not in source for token in ('setInterval(600)','setTimerType(Qt::PreciseTimer)','m_openDelay->stop()','m_openFade->stop()','fade->deleteLater()','layout->addSpacing(commandSize.width())'))):
            errors.append(relative+': delayed row commands require one bounded cancellable hover timer and fade')
        if relative=='controls/side_navigation.cpp' and re.search(r'\bQVariantAnimation\b',source):
            hide=body(source,'void SideNavigation::hideEvent')
            if (len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or
                any(token not in source for token in ('m_pageMotion[page]','motion->deleteLater()','motion->stop()','m_pageSlots[page]',
                    'm_selectionSlide.start(this','m_selectionSlide.stop(this')) or 'stopSelectionMotion();' not in hide):
                errors.append(relative+': navigation requires bounded availability and selection motion with hide and completion retirement')
        if relative=='controls/selection_slide.h' and (len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or
                any(token not in source for token in ('if(!m_motion)','m_motion->deleteLater()','m_motion=nullptr','&QVariantAnimation::finished','stop(host);'))):
            errors.append(relative+': selection slide requires one demand-only motion and completion retirement')
        if relative=='controls/segmented_control.cpp' and 'm_selectionSlide.start(' in source and (
                'stopSelectionMotion();' not in body(source,'void SegmentedControl::hideEvent') or
                'm_selectionSlide.stop(this)' not in body(source,'void SegmentedControl::stopSelectionMotion')):
            errors.append(relative+': segment selection motion must retire on hide')
        if relative=='controls/proxy_settings.cpp' and (len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or any(token not in source for token in ('rowsLayout->count()>=32','new QVariantAnimation(slot)','widget->deleteLater()','slot->deleteLater()','QVariantAnimation::finished')) or re.search(r'\bQ(?:PropertyAnimation|TimeLine)\b',source)):
            errors.append(relative+': proxy row motion requires bounded slot ownership and retirement')
        if relative=='controls/file_tree.cpp' and (any(token not in source for token in ('treePrivate(this)->animatedOperation','motion.setDuration(60)','FileTree::paintDisclosureAnimation','QVariantAnimation::finished')) or re.search(r'new\s+Q(?:VariantAnimation|PropertyAnimation|TimeLine)\b',source)):
            errors.append(relative+': disclosure motion must reuse the native tree animation and both fade projections')
        if relative=='controls/entry_slide.cpp' and (len(re.findall(r'\bQVariantAnimation\s+m_motion\b',source))!=1 or any(token not in source for token in ('FrameBytes=16*1024*1024','admitted(previous.size())','~SlideOverlay() override{restore();}','QEvent::Hide','m_motion.stop()','m_restored'))):
            errors.append(relative+': entry slide requires bounded frames and one retired transition owner')
        if relative=='controls/text_input.cpp' and 'sharedLocalFileDrop' in source and (any(token not in source for token in ('FileShellCommands::inspectEntry','urls.size()>32','m_cancel->store(true)','QEvent::Hide','QEvent::ReadOnlyChange')) or re.search(r'\bQFileInfo\b',source)):
            errors.append(relative+': file drops require bounded cancellable asynchronous inspection')
        if relative=='controls/file_document_preview.cpp' and (len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or any(token not in source for token in ('retireContent()','retireContent(true)','DocumentPreview::cancel(this)','motion->deleteLater()','m_motion->stop()','delete surface.data()','surface->deleteLater()','m_surface||m_retiringSurface','PointerInput::bindCancellation'))):
            errors.append(relative+': document preview requires one demand-only transition and shared cancellation/content retirement')
        if relative=='controls/title_tab_bar.cpp' and (len(re.findall(r'new\s+QVariantAnimation\s*\(',source))!=1 or 'clearGeometry()' not in source or 'reorderDuration=96' not in source or 'setDuration(reorderDuration)' not in source or len(re.findall(r'\banimateGeometry\s*\(',source))!=2 or re.search(r'\bQ(?:PropertyAnimation|TimeLine)\b',source)):
            errors.append(relative+': hover and reorder must share one demand-only geometry animator and cancellation owner')
        if 'PixelPaint::activitySweep(' in source and relative not in {'controls/activity_sweep.cpp','theme/button_material.cpp'}:
            errors.append(relative+': activity painting must enter the visible-consumer ActivitySweep owner')
        if (re.search(r'\bprocessEvents\s*\(|\bsendPostedEvents\s*\(',source)
                or re.search(r'\bQEventLoop\b',source) and relative != 'controls/file_drag_source.cpp'):
            errors.append(relative+': private event pumping bypasses shared UI lifecycle')
        if relative == 'controls/file_drag_source.cpp' and (
                'QMimeData' not in source or 'retrieveData(' not in source
                or '&QObject::destroyed' not in source or 'pending->loop.clear()' not in source):
            errors.append(relative+': delayed native file rendering must retain the shared lifetime/cancellation contract')
        if (re.search(r'\bQDrag\s+\w+\s*[({]',source)
                or re.search(r'\bnew\s+QDrag\b',source) and relative!='controls/file_drag_source.cpp'):
            errors.append(relative+': native file drags require the shared heap-owned lifetime-safe drag entry')
        if relative!='controls/file_drag_source.cpp':
            drag_variables=re.findall(r'(?:\bQDrag\s*\*\s*|\bQPointer\s*<\s*QDrag\s*>\s*)(\w+)',source)
            drag_variables+=re.findall(r'\bauto\s*\*?\s+(\w+)\s*=\s*FileDragSource::createNativeDrag\s*\(',source)
            if any(re.search(r'\b'+re.escape(name)+r'\s*->\s*exec\s*\(',source) for name in drag_variables):
                errors.append(relative+': native drag execution/retirement must reuse FileDragSource::executeNativeDrag')
        if relative=='controls/app_menu.cpp' and re.search(r'\brow\s*->\s*grab\s*\(',source):
            errors.append(relative+': menu drag previews must use the transparent command preview and shared row painter')
        selection_owners={'theme/pixel_paint.cpp','controls/scroll_style.cpp','delegates/file_delegate.cpp',
                          'theme/theme.cpp','theme/theme.h','theme/theme_appearance.cpp'}
        if 'Theme::selection' in source and relative not in selection_owners:
            errors.append(relative+': selection colors belong to shared row owners')
        indicator_owners={'controls/app_menu.cpp','controls/check_box.cpp','delegates/file_delegate.cpp',
                          'theme/pixel_paint.cpp','theme/pixel_paint.h','theme/icons.cpp'}
        if re.search(r'PixelPaint::check(?:Indicator|Glyph)\s*\(',source) and relative not in indicator_owners:
            errors.append(relative+': selection indicators must use the shared control or PixelPaint menuCheck')
        if re.search(r'Icons::paint\([^;]*[\"\']check[\"\']',source,re.S) and relative not in {'theme/icons.cpp','controls/check_box.cpp'}:
            errors.append(relative+': bare check icons bypass shared selection indicators')
        if 'State_Selected' in source and relative not in {'controls/app_menu.cpp','delegates/file_delegate.cpp'} and re.search(
                r'PixelPaint::roundedSurface\s*\(|(?:->|\.)drawRoundedRect\s*\(',source):
            errors.append(relative+': delegate selection backgrounds must use PixelPaint menuRow')
        if relative!='controls/app_menu.cpp' and re.search(r'new\s+QWidgetAction\b|\bsetDefaultWidget\s*\(',source):
            errors.append(relative+': embedded menu content must use AppMenu addContentWidget')
        if relative!='controls/app_menu.cpp':
            for root in re.findall(r'\baddContentWidget\s*\(\s*(\w+)\s*[,)]',source):
                declaration=re.search(r'\b'+re.escape(root)+r'\s*=\s*new\s+(\w+)\b',source)
                if declaration and declaration.group(1)=='QWidget' and not re.search(r'AppMenu::contentLayout\s*\(\s*'+re.escape(root)+r'\s*[,)]',source):
                    errors.append(relative+': menu form layout must reuse AppMenu contentLayout')
            if re.search(r'setProperty\s*\(\s*"sharedMenuForm"',source):errors.append(relative+': menu content policy belongs to AppMenu contentLayout')
        if 'QGraphicsDropShadowEffect' in source:
            errors.append(relative+': live blur effects bypass shared bounded shadow assets')
        if 'WindowShadowPaint::Profile::Surface' in source and relative!='controls/surface.cpp':
            errors.append(relative+': card elevation belongs to Surface')
        gradient_owners={'theme/icons.cpp','theme/button_material.cpp','controls/popup_surface.cpp','controls/scroll_style.cpp',
                         'controls/starfield_widget.cpp','theme/mattebox_colors.h'}
        if relative=='theme/theme.cpp':
            for name in ('progressFillBrush','avatarFaceBrush','avatarOutlineBrush'):
                brush=re.search(r'QBrush Theme::'+name+r'\([^\n]*\)\{[^{}]*\}',source)
                if brush:
                    source=source.replace(brush[0],brush[0].replace('QLinearGradient','SharedThemeGradient'))
        if relative=='theme/field_raster.cpp':
            highlight=re.search(r'void PixelPaint::perspectiveHighlight\(.*?\n\}',source,re.S)
            if highlight and all(token in highlight[0] for token in ('ensureWorkTiles(buffers)','threshold()','deviceTransform()','clip.intersects(tile)')):
                source=source.replace(highlight[0],highlight[0].replace('QRadialGradient','SharedFieldGradient'))
        if re.search(r'\bQ(?:Linear|Radial|Conical)Gradient\b',source) and relative not in gradient_owners:
            errors.append(relative+': independent gradients bypass the shared theme field owner')
        if re.search(r'Theme::(?:backgroundField|surfaceField|surfaceHorizontalField)\b',source) and relative not in {'theme/theme.cpp','theme/theme.h','theme/theme_appearance.cpp'}:
            errors.append(relative+': raw theme textures belong to the shared field owner')
        if relative=='controls/app_menu.cpp' and 'bool AppMenu::eventFilter' in source:
            relay=source.split('bool AppMenu::eventFilter',1)[1].split('if(m_orderChanged)',1)[0]
            if 'editorInput&&' not in relay or 'm_inputList' not in relay or 'findChildren<' in relay:
                errors.append(relative+': editable popup input must gate event kinds and use a weak bound target; recursive discovery during destruction is unsafe')
        contracts={
            'controls/surface.cpp':('Theme::surfaceBrush(', 'Theme::paintField(', 'Theme::surfaceRadius()'),
            'theme/field_raster.cpp':('PixelPaint::roundedSurfaceBrush','Theme::surfaceOutlineColor()',
                                      'paintThemeBrushes(','Theme::backgroundBrush(','Theme::surfaceBrush('),
            'controls/markdown_view.cpp':('Surface::paintBody(',),
            'controls/image_view.cpp':('painter.drawImage(imageRect(),m_image)', 'PointerInput::bindCancellation', 'PointerInput::wheelSteps', 'new AppMenu', 'FileShellCommands::openDefault'),
            'controls/navigation_splitter.cpp':('void paintEvent(QPaintEvent *) override {}',),
            'controls/file_table.cpp':('FileViewportFade::paintHeader(*p,rect,','viewport()->setAutoFillBackground(false)'),
            'controls/file_viewport_fade.cpp':('Surface::paintBackground','PixelPaint::edgeFade','setAttribute(Qt::WA_TransparentForMouseEvents)'),
            'delegates/file_delegate.cpp':('Surface::paintBackground(*p,option.rect,canvas)',),
            'controls/text_input.cpp':('sharedRoundedInput','PixelPaint::roundedSurface'),
            'controls/icon_gallery.cpp':('new WrapLayout(this,WrapLayout::Purpose::Gallery)',
                                         'Theme::actionHeight()-Theme::dp(Theme::controlSpacing)','extent+Theme::dp(Theme::iconTextSpacing)'),
            'controls/scale_slider.cpp':('Theme::sliderTrackColor()',),
            'controls/color_wheel.cpp':('containsDisc','setMouseTracking(true)'),
            'pages/layout_settings_page.cpp':('Surface::Kind::Settings','Theme::settingsFontPixels()'),
            'controls/app_dialog.cpp':('buttons->setAlignment(Qt::AlignRight)',),
        }
        for token in contracts.get(relative,()):
            if token not in source:errors.append(relative+': missing shared appearance contract: '+token)
        if relative=='controls/file_viewport_fade.cpp':
            for token in ('CompositionMode_Source','CompositionMode_DestinationIn'):
                if token in source:errors.append(relative+': fixed masks cannot project rows or clear the backing store: '+token)
            for token in ('setClipRect(QRect(0,0,width(),end))','value()-m_view->verticalScrollBar()->minimum()<height()','itemDelegateForIndex'):
                if token not in source:errors.append(relative+': near-origin header projection must remain bounded and use the shared row delegate: '+token)
        if relative=='theme/field_raster.cpp' and 'quantize(' in source and any(token not in source for token in ('tileWidth=128,tileHeight=16','std::array<Composite,2>','!ThemeAppearance::nightCardGradient||!owner||surface.isEmpty()','const QRegion systemClip','if(!dark)','paintThemeBrushes(')):
            errors.append(relative+': final quantization requires bounded night-card tiles, dirty clipping and the direct brush fallback')
        if relative=='controls/markdown_view.cpp' and ('Theme::actionRadius()' in source or 'Theme::border' in source):
            errors.append(relative+': document cards must share Surface body geometry and outline')
        if relative in {'controls/file_table.cpp','delegates/file_delegate.cpp'} and re.search(r'fillRect\([^;]*Theme::surface',source):
            errors.append(relative+': item views must not cover their shared surface field with solid fills')
        if relative=='controls/color_wheel.cpp' and 'setCursor(Qt::CrossCursor)' in source:
            errors.append(relative+': cursor must follow the circular hit region, not the rectangular host')
        if 'CLSID_ShellLink' in source or '[Desktop Entry]' in source:
            errors.append(relative + ': desktop shortcuts belong to the native runtime service, not UI code')
        if relative == 'controls/app_toast.cpp':
            for token in ('new Surface(', 'Theme::font(', 'new SelectableLabel',
                          'setSingleShot(true)', 'QObject::deleteLater', 'UiText::notification(text,fallback)'):
                if token not in source:
                    errors.append(relative + ': command feedback must reuse the shared surface and bounded lifetime: ' + token)
        if relative in {'controls/app_toast.cpp','controls/file_drop.cpp'}:
            if 'Surface::setNotificationElevation(' not in source:
                errors.append(relative + ': notification cards must share Surface notification elevation')
        if relative not in {'controls/app_menu.cpp', 'controls/app_menu.h'} and re.search(
                r'\bQMenu\s*(?:\(|\{|\*?\s+\w+\s*[({])|'
                r'(?:new\s+|public\s+|=\s*)QMenu\b|'
                r'(?:make_unique|make_shared)\s*<\s*QMenu\s*>', source):
            errors.append(relative + ': menu construction must use AppMenu')
        if relative == 'controls/color_palette_popup.cpp':
            for token in ('new AppMenu(m_menu)', 'setContentAnchor(button,', 'setScreenAnchor(', 'setRetainParentOnCommand(true)', 'palettePresetContextMenu', 'QObject::deleteLater'):
                if token not in source:
                    errors.append(relative + ': preset context menus must use the shared anchored submenu lifetime: ' + token)
            if re.search(r'\bAppMenu\s+\w+\s*\(\s*m_menu\s*\)', source) or re.search(r'\b(?:menu|child)\s*(?:\.|->)\s*exec\s*\(', source):
                errors.append(relative + ': preset context menus must not run a stack-owned nested event loop')
        if relative == 'controls/action_button.cpp':
            circle = re.search(r'if\s*\(\s*m_circle\s*\)\s*\{([^{}]*)\}',source)
            if (circle and ('PixelPaint::circleSurface(' not in circle.group(1) or re.search(r'drawEllipse|addEllipse|roundedSurface',circle.group(1)))) or ('ActionButton::paintEvent' in source and not circle):
                errors.append(relative + ': circular commands must use the shared antialiased circleSurface owner')
        if relative == 'controls/app_menu.cpp':
            if not re.search(r'WindowShadowPaint::paint\s*\(\s*p\s*,\s*QRectF\s*\(\s*rect\s*\(\s*\)\s*\)\s*,\s*shadowInset\s*\(\s*\)\s*,\s*Theme::dp\s*\(\s*Theme::menuRadius\s*\)\s*,\s*WindowShadowPaint::Profile::Soft\b',source) or 'setNativeShadow(' in source:
                errors.append(relative + ': menu body and shadow must share one backing store')
            if 'setPopupActive(active)' not in source:
                errors.append(relative + ': popup anchors must use shared button interaction state')
            if 'QMenu#' in source or 'sharedMenuSurface' not in source:
                errors.append(relative + ': shared menu style must not depend on accessible object names')
            for token in ('setEffectEnabled(Qt::UI_AnimateMenu,false)', 'setEffectEnabled(Qt::UI_FadeMenu,false)', 'instantPopupSurface'):
                if token not in source:
                    errors.append(relative + ': shared menus must appear immediately: ' + token)
        elif re.search(r'\bsetStyleSheet\s*\(', source):
            errors.append(relative + ': private widget styles bypass shared control owners')
        if relative == 'controls/title_menu_bar.cpp':
            for token in ('new ActionButton(', 'new AppMenu(', 'Theme::captionButtonSpacing', 'cancelActivation()', 'Density::TitleBar'):
                if token not in source:
                    errors.append(relative + ': title commands must reuse ' + token)
        if relative == 'controls/title_tab_bar.cpp':
            for token in ('new ActionButton(', 'PixelPaint::outlinedPath(', 'Theme::surface', 'Theme::captionTabHoverColor()', 'cancelActivation()', 'windowMoveRequested('):
                if token not in source:errors.append(relative + ': title tabs must reuse ' + token)
        if relative == 'controls/title_status.cpp':
            if 'setFixedWidth(sizeHint().width())' not in source or 'elidedText(m_text' in source:
                errors.append(relative + ': title resource text must commit its complete measured width')
        if relative == 'windows/template_window.cpp':
            if 'm_viewport->widget()->setAutoFillBackground(false)' not in source:
                errors.append(relative + ': all active pages must preserve the shared background field')
            if 'revealer->reveal(path)' not in source or 'QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()))' in source:
                errors.append(relative + ': exported archives must enter the shared native file selection owner')
        if re.search(r'new\s+FramelessWindow\b|(?:make_unique|make_shared)\s*<\s*FramelessWindow\s*>|\bFramelessWindow\s+\w+\s*[({;]|\busing\s+\w+\s*=\s*FramelessWindow\b|\btypedef\s+FramelessWindow\b', source) and relative != 'windows/child_window_host.cpp':
            errors.append(relative + ': independent windows must use ChildWindowHost')
        shells = re.findall(r'class\s+(\w+)(?:\s+final)?\s*:\s*public\s+FramelessWindow\b', source)
        registered_shell = relative == 'windows/mattebox_main_window.h' and shells == ['MatteBoxMainWindow']
        if re.search(r':\s*public\s+FramelessWindow\b', source) and relative != 'windows/template_window.h' and not registered_shell:
            errors.append(relative + ': page-specific window shells bypass ChildWindowHost')
        if re.search(r'Qt::(?:Window|Dialog)\b|new\s+Q(?:Window|MainWindow|Dialog)\b|:\s*public\s+QDialog\b',source):
            errors.append(relative + ': private top-level UI shells bypass the shared window/dialog owners')
        if relative in {'windows/child_window_host.cpp','windows/child_window_host.h'}:
            if re.search(r'#include\s*[<\"][^>\"]*pages/|\b(?:LayoutSettingsPage|AboutPage|FilesPage)\b',source):
                errors.append(relative + ': generic child host must not depend on page layouts')
            if re.search(r'\b(?:processEvents|sendPostedEvents|singleShot|QEventLoop|QTimer)\b',source):
                errors.append(relative + ': first presentation must not pump events or delay shell/content')
        if relative == 'controls/side_navigation.cpp' and 'Theme::navigationFill(' not in source:
            errors.append(relative + ': navigation interaction colors must use shared theme roles')
        if 'QToolTip::showText' in source:
            errors.append(relative + ': use AppToolTip, not a native tooltip bypass')
        if re.search(r'\bsetAttribute\s*\(\s*Qt::WA_TranslucentBackground\b', source) and relative != 'controls/popup_surface.cpp':
            errors.append(relative + ': transparent popups must use PopupSurface::prepare')
        if re.search(r'Qt::(?:ToolTip|Popup)\b', source) and path.suffix == '.cpp' and 'PopupSurface::prepare' not in source:
            errors.append(relative + ': popup creation must enter PopupSurface::prepare')
        outline_role = 'Theme::menuOutlineColor()' if relative == 'controls/app_menu.cpp' else 'Theme::outerOutlineColor()'
        if relative in {'controls/app_menu.cpp', 'controls/app_tool_tip.cpp'} and outline_role not in source:
            errors.append(relative + ': outer surfaces must use the shared outline role')
        if relative == 'controls/app_tool_tip.cpp':
            if '.united(' in source:
                errors.append(relative + ': callout must use one continuous perimeter, not touching shape unions')
            if 'Theme::hoverTipDelayMs' not in source:
                errors.append(relative + ': hover intent must use the shared delay')
        if re.search(r'new\s+Q(?:PushButton|ToolButton|CommandLinkButton|CheckBox|RadioButton)\b', source):
            errors.append(relative + ': use the shared control owner, not a raw button')
        if re.search(r'new\s+Q(?:LineEdit|Slider|ColorDialog)\b', source):
            errors.append(relative + ': use TextInput, ScaleSlider or ColorPalettePopup')
        if re.search(r'\bQ(?:MessageBox|InputDialog|Dialog)\s*(?:::|\(|\{|\*)|new\s+QComboBox\b',source):
            errors.append(relative + ': dialogs and option sets must use AppDialog and OptionSelect')
        for base, owner in (('QCheckBox', 'controls/check_box.h'), ('QLineEdit', 'controls/text_input.h'),
                            ('QSlider', 'controls/scale_slider.h'), ('QComboBox','controls/option_select.h')):
            if re.search(r':\s*public\s+' + base + r'\b', source) and relative != owner:
                errors.append(relative + ': unregistered shared input owner')
        if re.search(r':\s*public\s+QAbstractButton\b', source) and relative not in owners:
            errors.append(relative + ': unregistered button implementation owner')
        if path.suffix == '.ui' and re.search(r'class="Q(?:PushButton|ToolButton|CheckBox|RadioButton)"', source):
            errors.append(relative + ': Designer must use the shared promoted control')
        if path.name == 'release_notes_view.cpp':
            if '<img' in source or 'ui-icon:' in source:
                errors.append(relative + ': document images must not imitate disclosure buttons')
            if 'new ActionButton(' not in source:
                errors.append(relative + ': disclosure must use ActionButton')
    return errors


if __name__ == '__main__':
    errors = violations(Path(__file__).resolve().parents[2])
    if errors:
        raise SystemExit('\n'.join(errors))
    print('Shared command control ownership verified')
