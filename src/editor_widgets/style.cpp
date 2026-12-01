#include "hy/editor_widgets/style.hpp"

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QString c(Rgba x)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(x.r).arg(x.g).arg(x.b).arg(x.a / 255.0, 0, 'f', 3);
}

} // namespace

QString app_stylesheet(const editor::Look &l, double scale)
{
    const auto px = [scale](int v) { return QString::number(static_cast<int>(v * scale + 0.5)); };
    const QString bg = c(l.bg), panel = c(l.panel), border = c(l.border), hover = c(l.hover),
                  text = c(l.text), weak = c(l.weak), accent = c(l.accent), err = c(l.error);
    QString s;
    s += QStringLiteral(R"(
QWidget { background: %1; color: %2; selection-background-color: %3; selection-color: %4; }
QMainWindow, QDialog, QStackedWidget { background: %1; }
QMainWindow::separator { background: %5; width: 1px; height: 1px; }
QToolTip { background: %6; color: %2; border: 1px solid %5; padding: 3px 6px; }
QLabel { background: transparent; }
QLabel#error { color: %7; }
QStatusBar { background: %6; border-top: 1px solid %5; }
QStatusBar QLabel { color: %8; }
QToolBar { background: %6; border: none; border-bottom: 1px solid %5; spacing: %9px; padding: 2px 4px; }
QToolBar::separator { background: %5; width: 1px; margin: 4px; }

QMenuBar { background: %6; border-bottom: 1px solid %5; }
QMenuBar::item { background: transparent; padding: %9px %10px; }
QMenuBar::item:selected, QMenuBar::item:pressed { background: %11; }
QMenu { background: %6; border: 1px solid %5; padding: 4px 0; }
QMenu::item { padding: 5px 28px 5px 20px; background: transparent; }
QMenu::item:selected { background: %11; color: %2; }
QMenu::item:disabled { color: %8; }
QMenu::separator { height: 1px; background: %5; margin: 4px 8px; }
QMenu::indicator { width: 12px; height: 12px; margin-left: 6px; }

QDockWidget { titlebar-close-icon: none; titlebar-normal-icon: none; color: %8; }
QDockWidget::title { background: %6; padding: 6px 8px; border-bottom: 1px solid %5; text-align: left; }

QLineEdit, QPlainTextEdit, QTextEdit, QSpinBox, QDoubleSpinBox {
  background: %1; border: 1px solid %5; border-radius: 4px; padding: 3px 6px; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus { border-color: %3; }
QPlainTextEdit, QTextEdit { padding: 2px; border-radius: 0; border-left: none; border-right: none; border-bottom: none; }

QPushButton { background: %6; border: 1px solid %5; border-radius: 4px; padding: 4px 12px; }
QPushButton:hover { background: %11; }
QPushButton:pressed { background: %5; }
QPushButton:default { border-color: %3; }
QPushButton:disabled { color: %8; }
QToolButton { background: transparent; border: none; border-radius: 4px; padding: 3px 6px; }
QToolButton:hover { background: %11; }
QToolButton:pressed, QToolButton:checked { background: %5; }

QCheckBox, QRadioButton { spacing: 6px; background: transparent; }
QCheckBox::indicator, QRadioButton::indicator { width: 13px; height: 13px; border: 1px solid %12; border-radius: 3px; background: %1; }
QRadioButton::indicator { border-radius: 7px; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: %3; border-color: %3; }

QComboBox { background: %6; border: 1px solid %5; border-radius: 4px; padding: 3px 8px; }
QComboBox::drop-down { border: none; width: 16px; }
QComboBox QAbstractItemView { background: %6; border: 1px solid %5; selection-background-color: %11; }

QListWidget, QListView, QTreeView, QTableView { background: transparent; border: none; outline: none; }
QListWidget::item { padding: 3px 4px; border-radius: 3px; }
QListWidget::item:hover { background: %11; }
QListWidget::item:selected { background: %5; color: %2; }
QHeaderView::section { background: %6; border: none; border-bottom: 1px solid %5; padding: 4px; }
QGroupBox { border: 1px solid %5; border-radius: 4px; margin-top: 10px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; color: %8; }
QTabBar::tab { background: transparent; padding: 5px 12px; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { border-bottom-color: %3; }
QSplitter::handle { background: %5; }
QScrollArea { border: none; background: transparent; }
QListWidget#suggestions { background: %6; border: 1px solid %5; border-radius: 4px; }
QListWidget#suggestions::item:selected { background: %11; }
QLabel#signature { background: %6; border: 1px solid %5; border-radius: 4px; padding: 2px 6px; color: %8; }

QScrollBar:vertical { background: transparent; width: %13px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: %13px; margin: 0; }
QScrollBar::handle:vertical { background: %5; border-radius: %14px; min-height: 28px; margin: 1px; }
QScrollBar::handle:horizontal { background: %5; border-radius: %14px; min-width: 28px; margin: 1px; }
QScrollBar::handle:hover { background: %12; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; background: none; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar::up-arrow, QScrollBar::down-arrow, QScrollBar::left-arrow, QScrollBar::right-arrow { background: none; width: 0; height: 0; }
)")
             .arg(bg, text, accent, c(l.bg))          // 1..4
             .arg(border, panel, err, weak)           // 5..8
             .arg(px(4), px(10), hover, c(l.frame))   // 9..12
             .arg(px(9), px(4));                       // 13..14
    return s;
}

} // namespace hy::editor_widgets
