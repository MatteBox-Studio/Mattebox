"""Source-order regressions runnable while native builds are held by integration."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2] / "ui_runtime/cpp/ui"


class PopupInitializationContract(unittest.TestCase):
    def test_popup_owner_retires_pointer_editors_outside_bounds(self):
        menu = (ROOT / "controls/app_menu.cpp").read_text(encoding="utf-8")
        view = (ROOT / "controls/menu_list.cpp").read_text(encoding="utf-8")
        self.assertIn("reconcilePointer", menu)
        self.assertIn("reconcilePointer", view)
        self.assertIn("setActiveAction(nullptr)", menu)

    def test_custom_content_is_installed_before_first_show(self):
        source = (ROOT / "controls/app_dialog.cpp").read_text(encoding="utf-8")
        constructor = source.split("AppDialog *AppDialog::input", 1)[0]
        self.assertIn("body->addWidget(content)", constructor)
        self.assertLess(constructor.index("body->addWidget(content)"), constructor.index("reposition();show();"))

    def test_loading_status_never_enters_properties_layout(self):
        source = (ROOT / "pages/file_properties_page.cpp").read_text(encoding="utf-8")
        self.assertNotIn("layout->addRow(m_status)", source)
        self.assertNotIn("m_status->show()", source)
        self.assertNotIn("m_status->setVisible", source)
        self.assertNotIn("m_status", source)


if __name__ == "__main__":
    unittest.main()
