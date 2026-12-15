"""The shared-control gate rejects representative bypasses."""
from pathlib import Path
import sys
import unittest
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from check_control_contract import violations,INPUT_OWNERS
import validate_frame
from unittest.mock import patch


class ControlContractTest(unittest.TestCase):
    def test_pages_cannot_create_private_literal_ui_colors(self):
        for source in ('QColor("#ff0033")','QColor(1,2,3)','QColor(Qt::red)'):
            self.assertTrue(any('literal UI colors' in error for error in self.check('pages/new_page.cpp',source)))
        self.assertFalse(self.check('pages/new_page.cpp','auto color=Theme::statusErrorTextColor();'))
        self.assertFalse(self.check('theme/theme.cpp','QColor("#ff0033")'))
    def test_local_file_drop_rejects_synchronous_and_unbounded_inspection(self):
        source=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/text_input.cpp").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/text_input.cpp",source))
        for token in ("FileShellCommands::inspectEntry","urls.size()>32","m_cancel->store(true)","QEvent::ReadOnlyChange"):
            self.assertTrue(self.check("controls/text_input.cpp",source.replace(token,"bypass()")))
        self.assertTrue(self.check("controls/text_input.cpp",source+"\nvoid extra(){QFileInfo(path).isFile();}\n"))
    def test_entry_slide_requires_bounded_frames_and_retirement(self):
        source=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/entry_slide.cpp").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/entry_slide.cpp",source))
        for token in ("FrameBytes=16*1024*1024","admitted(previous.size())","~SlideOverlay() override{restore();}","QEvent::Hide","m_motion.stop()"):
            self.assertTrue(self.check("controls/entry_slide.cpp",source.replace(token,"bypass()")))
        self.assertTrue(self.check("controls/entry_slide.cpp",source+"\nvoid extra(){QTimer::singleShot(1, []{});}\n"))
    def test_navigation_motion_requires_retirement(self):
        source=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/side_navigation.cpp").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/side_navigation.cpp",source))
        for token in ("motion->deleteLater()","motion->stop()","SideNavigation::hideEvent","m_selectionSlide.stop(this"):
            self.assertTrue(self.check("controls/side_navigation.cpp",source.replace(token,"bypass()")))
        self.assertTrue(self.check("controls/side_navigation.cpp",source+"\nvoid extra(){new QVariantAnimation(this);}\n"))
        slide=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/selection_slide.h").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/selection_slide.h",slide))
        for token in ("m_motion->deleteLater()","&QVariantAnimation::finished","stop(host);"):
            self.assertTrue(self.check("controls/selection_slide.h",slide.replace(token,"bypass()")))

    def test_proxy_row_motion_requires_bounded_retirement(self):
        source=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/proxy_settings.cpp").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/proxy_settings.cpp",source))
        for token in ("rowsLayout->count()>=32","new QVariantAnimation(slot)","widget->deleteLater()","slot->deleteLater()","QVariantAnimation::finished"):
            self.assertTrue(self.check("controls/proxy_settings.cpp",source.replace(token,"bypass()")))
        self.assertTrue(self.check("controls/proxy_settings.cpp",source+"\nvoid extra(){new QVariantAnimation(this);}\n"))
    def test_tree_disclosure_reuses_native_animation(self):
        source=(Path(__file__).resolve().parents[2]/"ui_runtime/cpp/ui/controls/file_tree.cpp").read_text(encoding="utf-8")
        self.assertFalse(self.check("controls/file_tree.cpp",source))
        for token in ("motion.setDuration(60)","FileTree::paintDisclosureAnimation","QVariantAnimation::finished"):
            self.assertTrue(self.check("controls/file_tree.cpp",source.replace(token,"bypass()")))
        self.assertTrue(self.check("controls/file_tree.cpp",source+"\nvoid extra(){new QVariantAnimation(this);}\n"))
    def test_image_view_keeps_shared_input_menu_and_external_open_owners(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/image_view.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/image_view.cpp',source))
        for token in ('painter.drawImage(imageRect(),m_image)','PointerInput::bindCancellation','PointerInput::wheelSteps','new AppMenu','FileShellCommands::openDefault'):
            self.assertTrue(self.check('controls/image_view.cpp',source.replace(token,'bypass()')))
    def test_document_preview_motion_requires_cancellation_and_retirement(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/file_document_preview.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/file_document_preview.cpp',source))
        for token in ('DocumentPreview::cancel(this)','motion->deleteLater()','m_motion->stop()','delete surface.data()','retireContent(true)','surface->deleteLater()','m_surface||m_retiringSurface','PointerInput::bindCancellation'):
            self.assertTrue(self.check('controls/file_document_preview.cpp',source.replace(token,'bypass()')))
        self.assertTrue(self.check('controls/file_document_preview.cpp',source+'\nvoid extra(){new QVariantAnimation(this);}\n'))
    def test_title_tabs_keep_shared_command_surface_and_native_move_owners(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/title_tab_bar.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/title_tab_bar.cpp',source))
        for token in ('new ActionButton(', 'PixelPaint::outlinedPath(', 'Theme::surface', 'Theme::captionTabHoverColor()', 'cancelActivation()', 'windowMoveRequested('):
            self.assertTrue(self.check('controls/title_tab_bar.cpp',source.replace(token,'bypass(')))
    def test_resource_caption_cannot_be_elided_or_defer_its_width(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/title_status.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/title_status.cpp',source))
        self.assertTrue(self.check('controls/title_status.cpp',source.replace('setFixedWidth(sizeHint().width())','updateGeometry()')))
        self.assertTrue(self.check('controls/title_status.cpp',source+' elidedText(m_text);'))
    def test_title_button_spacing_has_one_shared_metric(self):
        path=Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/title_menu_bar.cpp'
        source=path.read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/title_menu_bar.cpp',source))
        self.assertTrue(self.check('controls/title_menu_bar.cpp',source.replace('Theme::captionButtonSpacing','4')))
    def test_native_file_choosers_have_one_async_window_modal_owner(self):
        for name in ('pages/new_page.cpp','controls/future_menu.cpp','controls/app_dialog.cpp'):
            self.assertTrue(self.check(name,'QFileDialog::getExistingDirectory(owner);'))
        self.assertTrue(self.check('pages/new_page.cpp','new QFileDialog(owner);'))
        self.assertFalse(any('file picker' in error or 'FileDialog' in error for error in self.check('controls/app_dialog.cpp','new QFileDialog(owner);')))
    def test_ui_entries_cannot_restore_individual_layout_commit_patches(self):
        for name in ('pages/new_page.cpp','controls/side_navigation.cpp','windows/template_window.cpp'):
            self.assertTrue(self.check(name,'window->requestPresentationFrame();'))
        self.assertFalse(self.check('windows/application_window_policy.cpp','window->requestPresentationFrame();'))
        self.assertTrue(self.check('../windowing/future_window.cpp','window->requestPresentationFrame();'))
        self.assertFalse(self.check('../windowing/window_services.cpp','window->requestPresentationFrame();'))

    def test_pending_command_presentation_has_one_public_owner(self):
        for name in ('pages/new_page.cpp','controls/future_menu.cpp'):
            self.assertTrue(self.check(name,'action->setProperty("sharedCommandPending",true);'))
            self.assertFalse(self.check(name,'ActionButton::setCommandPending(action,true);'))
        self.assertFalse(self.check('controls/action_button.cpp','action->setProperty("sharedCommandPending",true);'))
    def test_base_scroll_module_cannot_depend_on_menu_ui(self):
        self.assertTrue(self.check('controls/smooth_scroll.cpp','#include "app_menu.h"'))
        self.assertTrue(self.check('controls/smooth_scroll.cpp','void route(AppMenu *menu);'))
        self.assertFalse(self.check('controls/smooth_scroll_menu.cpp','#include "app_menu.h"'))
        self.assertTrue(self.check('controls/scroll_style.cpp','#include "menu_list.h"'))
        self.assertTrue(self.check('controls/scroll_style.cpp','dynamic_cast<const MenuList *>(widget);'))
    def test_native_shadow_pixels_have_one_allocation_and_submission_owner(self):
        for name in ('another_shadow.cpp','imported/future_backend.cpp','future_shadow.h'):
            for call in ('CreateDIBSection(dc,info,0,bits,0,0);','UpdateLayeredWindow(hwnd,dc,0,0,dc,0,0,0,0);',
                         'UpdateLayeredWindowIndirect(hwnd,info);'):
                self.assertTrue(self.check('../windowing/'+name,call))
        self.assertFalse(self.check('../windowing/native_shadow_bitmap.cpp','CreateDIBSection(dc,info,0,bits,0,0);'))
    def test_editable_popup_relay_cannot_scan_a_destructing_widget_tree(self):
        path=Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/app_menu.cpp'
        source=path.read_text(encoding='utf-8')
        self.assertFalse(any('editable popup' in error for error in self.check('controls/app_menu.cpp',source)))
        for changed in (source.replace('editorInput&&',''),source.replace('MenuList *list=m_inputList','findChildren<QWidget *>();MenuList *list=m_inputList')):
            self.assertTrue(any('editable popup' in error for error in self.check('controls/app_menu.cpp',changed)))
    def test_menu_forms_cannot_add_private_root_layouts(self):
        for owner in ('pages/new_page.cpp','controls/new_menu.cpp'):
            self.assertTrue(any('menu form layout' in error for error in self.check(owner,'auto *body=new QWidget;auto *layout=new QVBoxLayout(body);menu->addContentWidget(body);')))
            self.assertFalse(self.check(owner,'auto *body=new QWidget;auto *layout=AppMenu::contentLayout(body);menu->addContentWidget(body);'))
    def test_native_file_drags_have_one_heap_owned_lifetime(self):
        self.assertTrue(self.check('delegates/file_delegate.cpp','QDrag drag(view);'))
        self.assertTrue(self.check('pages/new_page.cpp','new QDrag(view);'))
        self.assertTrue(self.check('delegates/file_delegate.cpp','QPointer<QDrag> drag=new QDrag(view);'))
        self.assertTrue(self.check('controls/app_menu.cpp','QPointer<QDrag> drag=new QDrag(view);'))
        self.assertTrue(self.check('controls/app_menu.cpp','drag->setPixmap(row->grab());'))
        self.assertTrue(self.check('controls/app_menu.cpp','QPointer<QDrag> transport; transport->exec(actions);'))
        self.assertTrue(self.check('delegates/file_delegate.cpp','auto *transport=FileDragSource::createNativeDrag(view,data,pixmap,point);transport->exec(actions);'))
    def test_delayed_native_file_rendering_has_one_lifetime_guarded_owner(self):
        self.assertTrue(self.check('pages/new_page.cpp','QEventLoop loop;'))
        self.assertTrue(self.check('controls/future_export.cpp','QEventLoop loop;'))
        self.assertTrue(self.check('controls/file_drag_source.cpp','QEventLoop loop;'))
        owned='QMimeData retrieveData( &QObject::destroyed pending->loop.clear() QEventLoop loop;'
        self.assertFalse(self.check('controls/file_drag_source.cpp',owned))
        self.assertTrue(self.check('controls/file_drag_source.cpp',owned+' QCoreApplication::processEvents();'))
    def test_deferred_menu_can_observe_wheel_but_cannot_own_scrolling(self):
        self.assertFalse(any('wheel' in error for error in self.check('controls/app_menu.cpp','event->type()==QEvent::Wheel;')))
        self.assertTrue(any('wheel' in error for error in self.check('controls/app_menu.cpp','void wheelEvent(QWheelEvent *event) {}')))
        self.assertTrue(self.check('pages/new_page.cpp','event->type()==QEvent::Wheel;'))
        self.assertFalse(any('wheel' in error for error in self.check('controls/app_dialog.cpp','event->type()==QEvent::Wheel;')))
        self.assertTrue(any('wheel' in error for error in self.check('controls/app_dialog.cpp','void wheelEvent(QWheelEvent *event) {}')))
    def test_frozen_acceptance_includes_policy_manifests(self):
        with TemporaryDirectory() as directory:
            root=Path(directory)
            for name in ('CMakeLists.txt','AGENTS.md','README.md'):
                (root/name).write_text('fixture',encoding='utf-8')
            policy=root/'dev/config/policy.json';policy.parent.mkdir(parents=True)
            policy.write_text('{}',encoding='utf-8')
            with patch.object(validate_frame,'ROOT',root):
                before=validate_frame.source_digest()
                policy.write_text('{"changed":true}',encoding='utf-8')
                self.assertNotEqual(before,validate_frame.source_digest())

    def check(self, name, source):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / 'ui_runtime/cpp/ui' / name
            target.parent.mkdir(parents=True)
            target.write_text(source, encoding='utf-8')
            return violations(root)

    def test_raw_button_in_page_fails(self):
        self.assertTrue(self.check('pages/new_page.cpp', 'new QPushButton("Run");'))
        self.assertTrue(self.check('pages/new_page.ui', '<widget class="QToolButton"/>'))
    def test_async_views_cannot_suspend_paint_delivery(self):
        for name in ('pages/new_page.cpp','controls/file_browser.cpp','controls/file_tree.cpp','controls/file_tiles.cpp','controls/file_table.cpp'):
            for call in ('view->setUpdatesEnabled(false);','view->setUpdatesEnabled(enabled);','view->setAttribute(Qt::WA_UpdatesDisabled);','view->setAttribute(Qt::WA_ForceUpdatesDisabled);'):
                self.assertTrue(self.check(name,call),(name,call))
        self.assertTrue(self.check('pages/new_page.ui','<property name="updatesEnabled"><bool>false</bool></property>'))
        self.assertFalse(self.check('windows/application_window_policy.cpp','m_window->setUpdatesEnabled(false); m_window->setUpdatesEnabled(true);'))
    def test_scale_paint_transaction_is_synchronous_and_cannot_expand_its_scope(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/theme/theme.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('theme/theme.cpp',source))
        for old,new in (
            ('window->setUpdatesEnabled(true)','window->update()'),
            ('window->isVisible()&&window->updatesEnabled()','true'),
            ('window->layout()->activate()','window->updateGeometry()'),
            ('emit notifier()->scaleChanged(percent);','emit notifier()->scaleChanged(percent); QCoreApplication::processEvents();'),
        ):
            self.assertTrue(self.check('theme/theme.cpp',source.replace(old,new)))
        self.assertTrue(self.check('theme/theme.cpp',source+'\nvoid anotherRoute(){view->setUpdatesEnabled(false);}\n'))
    def test_file_views_cannot_acquire_private_native_owners(self):
        self.assertFalse(self.check('controls/wrapped_text_input.h','class WrappedTextInput final : public QPlainTextEdit {};'))
        self.assertTrue(self.check('pages/new.h','class WrappedTextInput final : public QPlainTextEdit {};'))
        self.assertTrue(self.check('controls/other.h','class Other final : public QPlainTextEdit {};'))
        for native in ('QTreeView','QListView','QTableView'):
            self.assertTrue(self.check('pages/new.cpp','new '+native+'(parent);'))
            self.assertTrue(self.check('controls/new.h','class Other : public '+native+' {};'))
        self.assertTrue(self.check('controls/version_history_menu.cpp','class Unregistered : public QListView {};'))
        self.assertTrue(self.check('controls/version_history_menu.cpp','class HistoryList : public QListView {};'))
        self.assertTrue(self.check('pages/new.cpp','class MenuList : public QListView {};'))
        self.assertFalse(self.check('controls/menu_list.h','class MenuList final : public QListView {};'))
        self.assertTrue(self.check('controls/icon_gallery.h','class Unregistered : public QListView {};'))
        self.assertTrue(self.check('pages/new.cpp','class IconGallery : public QListView {};'))
        self.assertTrue(self.check('pages/new.cpp','class IconDelegate : public QStyledItemDelegate {};'))
        self.assertTrue(self.check('pages/new.cpp','class MenuCommandDelegate : public QStyledItemDelegate {};'))
        self.assertFalse(self.check('controls/menu_list.cpp','class MenuCommandDelegate final : public QStyledItemDelegate {};'))
    def test_qt_implicit_text_menus_require_the_shared_label(self):
        for name in ('pages/new_page.cpp','controls/future_control.h'):
            for source in ('label->setTextInteractionFlags(Qt::TextSelectableByMouse);',
                           'label->setProperty("textInteractionFlags",flags);',
                           'editor->createStandardContextMenu();'):
                self.assertTrue(self.check(name,source))
            self.assertFalse(self.check(name,'new SelectableLabel(text,parent);'))
        self.assertTrue(self.check('pages/new_page.ui','<property name="textInteractionFlags"><set>Qt::TextSelectableByMouse</set></property>'))
    def test_private_activity_animation_is_rejected(self):
        for path in ('pages/new_page.cpp','controls/future_control.h'):
            for animation in ('QVariantAnimation','QPropertyAnimation','QTimeLine'):
                self.assertTrue(self.check(path,animation+' privateClock;'))
            self.assertFalse(self.check(path,'new ActivitySweep(button);'))
            self.assertTrue(self.check(path,'PixelPaint::activitySweep(p,rect,5,color,phase);'))
    def test_input_outline_motion_has_one_retiring_owner(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/popup_surface.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/popup_surface.cpp',source))
        for token in ('sharedInputOutlineMotion','m_motion.stop()','QVariantAnimation::finished'):
            self.assertTrue(self.check('controls/popup_surface.cpp',source.replace(token,'bypass')))
        self.assertTrue(self.check('controls/popup_surface.cpp',source+'\nvoid extra(){new QVariantAnimation(this);}\n'))
    def test_sidebar_width_motion_is_owned_by_the_existing_splitter(self):
        for path in ('controls/navigation_splitter.h','controls/navigation_splitter.cpp'):
            self.assertFalse(any('animation' in error for error in self.check(path,'QVariantAnimation widthMotion;')))
        self.assertTrue(self.check('pages/sidebar_page.cpp','QVariantAnimation widthMotion;'))
    def test_only_public_dialog_owner_may_animate_handoff_scrims(self):
        self.assertFalse(self.check('controls/app_dialog.cpp','new QVariantAnimation(dialog); buttons->setAlignment(Qt::AlignRight);'))
        for path in ('pages/archive_files_page.cpp','windows/child_window_host.cpp','controls/future_dialog.cpp'):
            self.assertTrue(self.check(path,'new QVariantAnimation(dialog);'))
    def test_release_documents_cannot_bypass_existing_release_renderer(self):
        for name in ('pages/arbitrary.cpp','controls/renamed.cpp'):
            for role in ('ChangeLog.md','release.notes','update-preview'):
                self.assertTrue(self.check(name,'auto view=new MarkdownView; // '+role))
                self.assertFalse(self.check(name,'auto view=new ReleaseNotesView; // '+role))
    def test_new_delegates_cannot_paint_private_selection_or_bare_checks(self):
        for name in ('controls/future_menu.cpp','delegates/new_delegate.cpp','pages/new_page.cpp'):
            for source in ('Theme::selection;', 'PixelPaint::checkIndicator(p,r,8,true,a,b,c);',
                           'PixelPaint::checkGlyph(p,r,c);', 'Icons::paint(p,r,"check",color);',
                           'State_Selected; PixelPaint::roundedSurface(p,r,4,Theme::hover);',
                           'State_Selected; p->drawRoundedRect(r,4,4);',
                           'new QWidgetAction(menu);', 'action->setDefaultWidget(body);'):
                with self.subTest(name=name,source=source):self.assertTrue(self.check(name,source))
            self.assertFalse(self.check(name,'PixelPaint::menuRow(p,r,selected,hovered); PixelPaint::menuCheck(p,slot,label,font,text); menu->addContentWidget(body);'))
    def test_all_registered_inputs_reject_construction_alias_and_duplicate_owner(self):
        for native,(public,owner) in INPUT_OWNERS.items():
            for name in ('pages/arbitrary.cpp','controls/renamed.h','delegates/another.cpp'):
                for source in (f'new {native}(parent);',f'{native} local(parent);',
                               f'auto value=std::make_unique<{native}>();',f'using Hidden={native};',
                               f'typedef {native} Hidden;',f'class Hidden final : public {native} {{}};'):
                    with self.subTest(native=native,name=name,source=source):self.assertTrue(self.check(name,source))
                self.assertFalse(self.check(name,f'new {public}(parent);'))
            self.assertTrue(self.check('pages/new_page.ui',f'<widget class="{native}"/>'))
    def test_moving_widget_creation_outside_ui_does_not_evade_the_gate(self):
        for name in ('main.cpp','runtime/hidden.cpp','windowing/new_wrapper.h'):
            with TemporaryDirectory() as directory:
                root=Path(directory);target=root/'ui_runtime/cpp'/name;target.parent.mkdir(parents=True)
                target.write_text('new QSpinBox(parent);',encoding='utf-8')
                self.assertTrue(violations(root))
    def test_new_renderers_and_delegates_require_registered_public_owners(self):
        for name in ('pages/new_page.cpp','controls/future_widget.h','delegates/new_delegate.cpp'):
            for source in ('void paintEvent(QPaintEvent *) override;',
                           'class Private final : public QStyledItemDelegate {};'):
                with self.subTest(name=name,source=source):self.assertTrue(self.check(name,source))
            self.assertFalse(self.check(name,'new Surface(Surface::Kind::Settings); PixelPaint::menuRow(p,r,selected,hovered);'))
    def test_font_wheel_and_lifetime_bypasses_fail_in_any_new_ui_file(self):
        for name in ('pages/future.cpp','controls/new_widget.cpp','delegates/future.cpp'):
            for source in ('font.setPixelSize(18);','font.setPointSizeF(14);','void wheelEvent(QWheelEvent *);',
                           'if(event->type()==QEvent::Wheel) {}','QTimer timer;','QTimer::singleShot(0,callback);',
                           'QCoreApplication::processEvents();','QEventLoop loop;','menu->adjustSize();'):
                with self.subTest(name=name,source=source):self.assertTrue(self.check(name,source))
            self.assertFalse(self.check(name,'Theme::font(14); Theme::pageMargins(); Theme::controlSpacing; new SettingsCommit(this);'))
    def test_dialogs_and_option_sets_cannot_bypass_public_owners(self):
        for source in ('QMessageBox::information(host,title,text);','QInputDialog::getText(host,title,text);',
                       'new QDialog(host);','new QComboBox(host);', 'class Private : public QComboBox {};'):
            self.assertTrue(self.check('pages/new_page.cpp',source))
        self.assertFalse(self.check('pages/new_page.cpp','AppDialog::input(host,title,label,callback); new OptionSelect(host);'))

    def test_surface_shadow_cannot_be_reimplemented_in_pages(self):
        self.assertTrue(self.check('pages/new_page.cpp','new QGraphicsDropShadowEffect;'))
        self.assertTrue(self.check('pages/new_page.cpp','WindowShadowPaint::Profile::Surface;'))

    def test_private_gradients_and_raw_theme_texture_bypasses_fail(self):
        for gradient in ('QLinearGradient','QRadialGradient','QConicalGradient'):
            self.assertTrue(self.check('pages/new_page.cpp',gradient+' privateBackground;'))
        self.assertTrue(self.check('pages/new_page.cpp','Theme::surfaceField=privateBrush;'))
        self.assertTrue(self.check('pages/new_page.cpp','Theme::surfaceHorizontalField=privateBrush;'))
        self.assertFalse(self.check('pages/new_page.cpp','Theme::surfaceBrush(bounds);'))

    def test_hover_gradient_requires_shared_field_quantization(self):
        self.assertTrue(self.check('theme/field_raster.cpp','void PixelPaint::perspectiveHighlight() {\nQRadialGradient glow;\n}'))
        self.assertTrue(self.check('controls/surface.cpp','class SurfacePerspective { QVariantAnimation m_motion; };'))

    def test_surface_disclosure_requires_viewport_and_motion_retirement(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/surface.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/surface.cpp',source))
        for token in ('delete m_sectionMotion.data()', 'motion->deleteLater()', 'SmoothScroll::preserveViewportDuringLayout'):
            self.assertTrue(self.check('controls/surface.cpp',source.replace(token,'bypass')))

    def test_glass_material_has_one_shared_gradient_owner(self):
        self.assertFalse(self.check('theme/button_material.cpp','QLinearGradient lighting;'))
        for name in ('pages/new_page.cpp','controls/action_button.cpp',
                     'controls/side_navigation.cpp','controls/private_glass.cpp'):
            self.assertTrue(self.check(name,'QLinearGradient privateGlass;'))
        for name in ('controls/action_button.cpp','controls/side_navigation.cpp'):
            self.assertFalse(self.check(name,'Theme::navigationFill(a,b,c); Theme::navigationTextColor(a); '
                'PixelPaint::glassButton(p,r,radius,accent,state);'))

    def test_surfaces_and_splitters_cannot_restore_independent_solid_backgrounds(self):
        self.assertTrue(self.check('controls/surface.cpp','Theme::surface;'))
        self.assertTrue(self.check('controls/markdown_view.cpp','PixelPaint::roundedSurface(p,r,6,Theme::surface);'))
        self.assertTrue(self.check('controls/navigation_splitter.cpp','p.fillRect(rect(),Theme::background);'))
        self.assertTrue(self.check('controls/file_table.cpp','p.fillRect(rect,Theme::surface);'))
        self.assertTrue(self.check('delegates/file_delegate.cpp','p->fillRect(rect,Theme::surface);'))
        self.assertFalse(self.check('controls/surface.cpp','Theme::paintField(p,b,owner); Theme::surfaceBrush(bounds); Theme::surfaceRadius();'))
        self.assertFalse(self.check('controls/markdown_view.cpp','Surface::paintBody(p,bounds);'))
        self.assertTrue(self.check('controls/markdown_view.cpp','Surface::paintBody(p,bounds); Theme::actionRadius();'))
        self.assertFalse(self.check('controls/navigation_splitter.cpp','Theme::paintField(painter,rect(),this); void paintEvent(QPaintEvent *) override {}'))
        self.assertFalse(self.check('controls/file_table.cpp','FileViewportFade::paintHeader(*p,rect,header); viewport()->setAutoFillBackground(false);'))
        self.assertFalse(self.check('delegates/file_delegate.cpp','Surface::paintBackground(*p,option.rect,canvas);'))

    def test_shortcut_platform_logic_cannot_move_into_pages(self):
        self.assertTrue(self.check('pages/new_page.cpp', 'CoCreateInstance(CLSID_ShellLink);'))
        self.assertTrue(self.check('pages/new_page.cpp', 'file.write("[Desktop Entry]");'))

    def test_toast_cannot_bypass_shared_surface_or_lifetime(self):
        self.assertTrue(self.check('controls/app_toast.cpp', 'new QWidget(parent);'))

    def test_toast_cannot_bypass_shared_notification_localization(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/app_toast.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/app_toast.cpp',source))
        self.assertTrue(any('UiText::notification' in item for item in self.check('controls/app_toast.cpp',source.replace('UiText::notification(text,fallback)','text'))))

    def test_new_button_owner_fails(self):
        self.assertTrue(self.check('controls/private_button.h', 'class Private : public QAbstractButton {};'))

    def test_rectangular_input_and_private_slider_recipes_fail(self):
        self.assertTrue(self.check('controls/text_input.cpp','QLineEdit::paintEvent(event);'))
        self.assertTrue(self.check('controls/scale_slider.cpp','Theme::border;'))
        self.assertTrue(self.check('controls/color_wheel.cpp','setCursor(Qt::CrossCursor);'))
        self.assertTrue(self.check('pages/layout_settings_page.cpp','new QWidget;'))

    def test_palette_and_settings_must_reuse_shared_input_owners(self):
        for source in ('new QLineEdit(parent);','new QSlider(parent);','new QColorDialog(parent);'):
            self.assertTrue(self.check('pages/new_page.cpp',source))
        for base in ('QCheckBox','QLineEdit','QSlider'):
            self.assertTrue(self.check('controls/private_input.h',f'class Private : public {base} {{}};'))
        self.assertFalse(self.check('pages/new_page.cpp','new TextInput(parent); new CheckBox(text,parent); new ScaleSlider(parent);'))

    def test_document_picture_button_fails(self):
        self.assertTrue(self.check('controls/release_notes_view.cpp', '<img src="ui-icon:arrow"/>'))

    def test_shared_command_passes(self):
        self.assertFalse(self.check('pages/new_page.cpp', 'new ActionButton(action,"chevron",32);'))

    def test_dialog_footer_alignment_cannot_be_dropped(self):
        self.assertTrue(self.check('controls/app_dialog.cpp','auto *buttons=new WrapLayout(footer);'))
        self.assertFalse(self.check('controls/app_dialog.cpp','auto *buttons=new WrapLayout(footer); buttons->setAlignment(Qt::AlignRight);'))

    def test_independent_windows_cannot_create_page_specific_shells(self):
        self.assertTrue(self.check('windows/settings_window.h','class SettingsWindow : public FramelessWindow {};'))
        self.assertTrue(self.check('pages/new_page.cpp','new FramelessWindow(parent);'))
        self.assertTrue(self.check('pages/new_page.cpp','FramelessWindow child(parent);'))
        self.assertTrue(self.check('pages/new_page.cpp','auto child=std::make_unique<FramelessWindow>();'))
        self.assertTrue(self.check('pages/new_page.cpp','using PrivateWindow = FramelessWindow;'))
        self.assertTrue(self.check('pages/new_page.cpp','new QWidget(nullptr,Qt::Window);'))
        self.assertTrue(self.check('pages/new_page.cpp','class PrivateDialog : public QDialog {};'))
        self.assertTrue(self.check('windows/child_window_host.cpp','#include "../pages/layout_settings_page.h"'))
        self.assertFalse(self.check('pages/new_page.cpp','ChildWindowHost::forOwner(this)->open(key,title,factory);'))
        self.assertFalse(self.check('windows/child_window_host.cpp','new FramelessWindow(owner);'))
        self.assertTrue(self.check('windows/child_window_host.cpp','QCoreApplication::processEvents();'))
        self.assertTrue(self.check('windows/child_window_host.cpp','QTimer::singleShot(0,showContent);'))

    def test_export_cannot_skip_native_file_selection(self):
        self.assertTrue(self.check('windows/template_window.cpp', 'openContainingFolder(path);'))
        self.assertFalse(self.check('windows/template_window.cpp',
            'revealer->reveal(path); m_viewport->widget()->setAutoFillBackground(false);'))
        self.assertTrue(self.check('windows/template_window.cpp','revealer->reveal(path);'))

    def test_navigation_cannot_define_private_interaction_roles(self):
        self.assertTrue(self.check('controls/side_navigation.cpp', 'fill = QColor(240,240,240);'))
        self.assertFalse(self.check('controls/side_navigation.cpp', 'Theme::navigationFill(selected, hovered, down);'))

    def test_menu_construction_bypasses_fail(self):
        for source in ('new QMenu(parent);', 'QMenu menu(parent);',
                       'auto menu=std::make_unique<QMenu>();',
                       'class Private : public QMenu {};', 'using Private = QMenu;'):
            with self.subTest(source=source):
                self.assertTrue(self.check('pages/new_page.cpp', source))
        self.assertFalse(self.check('pages/new_page.cpp', 'new AppMenu(parent);'))

    def test_palette_submenu_must_use_shared_anchor_and_lifetime(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/color_palette_popup.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/color_palette_popup.cpp', source))
        self.assertTrue(self.check('controls/color_palette_popup.cpp', source.replace('setContentAnchor(button,', 'setPrivateAnchor(button,')))
        self.assertTrue(self.check('controls/color_palette_popup.cpp', source.replace('setScreenAnchor(', 'setPrivateScreenAnchor(')))
        self.assertTrue(self.check('controls/color_palette_popup.cpp', source.replace('setRetainParentOnCommand(true)', 'setRetainParentOnCommand(false)')))
        self.assertTrue(self.check('controls/color_palette_popup.cpp', source+'\nvoid bypass(){ AppMenu menu(m_menu); menu.exec(QPoint()); }\n'))

    def test_circular_commands_cannot_bypass_shared_circle_painter(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/action_button.cpp').read_text(encoding='utf-8')
        self.assertFalse(self.check('controls/action_button.cpp',source))
        self.assertTrue(self.check('controls/action_button.cpp',source.replace('PixelPaint::circleSurface(p,visualRect(),fill,outline)', 'PixelPaint::roundedSurface(p,visualRect(),14,fill,outline)')))
        for name in ('pages/new_page.cpp','controls/new_widget.cpp','delegates/new_delegate.cpp'):
            self.assertTrue(self.check(name,'painter.drawEllipse(rect);'))
            self.assertTrue(self.check(name,'path.addEllipse(rect);'))

    def test_notification_surfaces_cannot_use_separate_shadow_strengths(self):
        for name in ('app_toast.cpp','file_drop.cpp'):
            path=Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls'/name
            source=path.read_text(encoding='utf-8')
            self.assertFalse(self.check('controls/'+name,source))
            self.assertTrue(self.check('controls/'+name,source.replace('Surface::setNotificationElevation(', 'Surface::setDayElevationStrength(')))

    def test_delayed_row_open_requires_bounded_hover_lifetime(self):
        name='controls/file_row_actions.cpp'
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui'/name).read_text(encoding='utf-8')
        self.assertFalse(self.check(name,source))
        self.assertTrue(self.check(name,source.replace('setInterval(600)','setInterval(60)')))
        self.assertTrue(self.check(name,source.replace('m_openDelay->stop()','m_openDelay->start()')))

    def test_private_widget_styles_fail(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/title_tab_bar.cpp').read_text(encoding='utf-8')
        self.assertTrue(self.check('controls/title_tab_bar.cpp',source+'\nvoid extra(){new QVariantAnimation(this);}\n'))
        self.assertTrue(self.check('controls/title_tab_bar.cpp',source.replace('reorderDuration=96','reorderDuration=600')))
        self.assertTrue(self.check('controls/title_tab_bar.cpp',source.replace('if(before!=m_hover){','if(before!=m_hover){animateGeometry({});')))
        self.assertTrue(self.check('pages/new_page.cpp', 'button->setStyleSheet("padding:0");'))

    def test_menu_style_identity_cannot_follow_object_name(self):
        self.assertTrue(self.check('controls/app_menu.cpp',
            'Theme::outerOutlineColor(); setStyleSheet("QMenu#appMenu {}");'))

    def test_menu_cannot_enable_native_fade_or_roll_effects(self):
        self.assertTrue(self.check('controls/app_menu.cpp',
            'Theme::outerOutlineColor(); sharedMenuSurface;'))

    def test_native_tooltip_bypass_fails(self):
        self.assertTrue(self.check('pages/new_page.cpp', 'QToolTip::showText(pos, text);'))
        self.assertTrue(self.check('controls/new_tip.cpp', 'QWidget(parent, Qt::ToolTip);'))
        self.assertTrue(self.check('controls/new_tip.cpp', 'setAttribute(Qt::WA_TranslucentBackground);'))
        self.assertFalse(self.check('controls/new_tip.cpp', 'testAttribute(Qt::WA_TranslucentBackground);'))

    def test_menu_cannot_restore_independent_shadow_or_drop_anchor_state(self):
        base='Theme::menuOutlineColor(); sharedMenuSurface; instantPopupSurface; setEffectEnabled(Qt::UI_AnimateMenu,false); setEffectEnabled(Qt::UI_FadeMenu,false); '
        valid=base+'WindowShadowPaint::paint(p,QRectF(rect()),shadowInset(),Theme::dp(Theme::menuRadius),WindowShadowPaint::Profile::Soft); setPopupActive(active);'
        self.assertFalse(self.check('controls/app_menu.cpp',valid))
        self.assertTrue(self.check('controls/app_menu.cpp',valid+'setNativeShadow(target);'))
        self.assertTrue(self.check('controls/app_menu.cpp',valid.replace('paint(p,','paint(otherPainter,')))
        self.assertTrue(self.check('controls/app_menu.cpp',valid.replace('Profile::Soft','Profile::Popup')))
        self.assertTrue(self.check('controls/app_menu.cpp',base+'WindowShadowPaint::paint;'))
        self.assertTrue(self.check('controls/app_menu.cpp',base+'WindowShadowPaint::paint; setPopupActive(active);'))

    def test_shared_popup_passes(self):
        self.assertFalse(self.check('controls/new_tip.cpp', 'QWidget(parent, Qt::ToolTip); PopupSurface::prepare(this);'))

    def test_title_tabs_cannot_bypass_shared_wheel_scalar(self):
        source=(Path(__file__).resolve().parents[2]/'ui_runtime/cpp/ui/controls/title_tab_bar.cpp').read_text(encoding='utf-8')
        self.assertTrue(self.check('controls/title_tab_bar.cpp',source.replace('SmoothScroll::horizontalWheelDelta','privateWheelDelta')))
        self.assertTrue(self.check('controls/title_tab_bar.cpp',source+'\nvoid bad(QWheelEvent *event){event->angleDelta();}\n'))

    def test_popup_outline_and_hint_policy_bypasses_fail(self):
        self.assertTrue(self.check('controls/app_menu.cpp', 'Theme::border;'))
        self.assertTrue(self.check('controls/app_tool_tip.cpp', 'Theme::outerOutlineColor(); body.united(arrow);'))


if __name__ == '__main__':
    unittest.main()
