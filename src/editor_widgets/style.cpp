#include "hy/editor_widgets/style.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOption>

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QString c(Rgba x)
{
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(x.r)
        .arg(x.g)
        .arg(x.b)
        .arg(x.a / 255.0, 0, 'f', 3);
}

/// Fusion, with the check box drawn as a frame and a tick in the colours of the theme, and dialog
/// buttons without icons.
class AppStyle : public QProxyStyle
{
public:
    AppStyle()
        : QProxyStyle(QStyleFactory::create(QStringLiteral("fusion")))
    {}
    editor::Look look = editor::Look::dark();

    void drawPrimitive(PrimitiveElement pe, const QStyleOption *opt, QPainter *p,
                       const QWidget *w) const override
    {
        if (pe != PE_IndicatorCheckBox) {
            QProxyStyle::drawPrimitive(pe, opt, p, w);
            return;
        }
        const bool on = opt->state & State_On, enabled = opt->state & State_Enabled;
        const auto col = [](Rgba x) { return QColor(x.r, x.g, x.b, x.a); };
        const QRect r = opt->rect.adjusted(0, 0, -1, -1);
        p->save();
        p->setRenderHint(QPainter::Antialiasing, false);
        p->fillRect(opt->rect, col(look.bg));
        // a thin frame in the weak ink; checked: the frame and the tick in that of the selection
        const Rgba ink = !enabled ? look.dim : on ? look.selection : look.weak;
        p->setPen(QPen(col(ink), static_cast<qreal>(editor::line_thin)));
        p->setBrush(Qt::NoBrush);
        p->drawRect(r);
        if (on) { // the tick
            p->setRenderHint(QPainter::Antialiasing, true);
            p->setPen(QPen(col(ink), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF a = QPointF(r.left(), r.top());
            const double s = r.width() / 12.0;
            p->drawPolyline(QPolygonF({{a.x() + 2.5 * s, a.y() + 6.5 * s},
                                       {a.x() + 5 * s, a.y() + 9 * s},
                                       {a.x() + 9.5 * s, a.y() + 3.5 * s}}));
        }
        p->restore();
    }
    int styleHint(StyleHint h, const QStyleOption *opt, const QWidget *w,
                  QStyleHintReturn *r) const override
    {
        if (h == SH_DialogButtonBox_ButtonsHaveIcons)
            return 0; // OK, Cancel… are words only
        return QProxyStyle::styleHint(h, opt, w, r);
    }
    int pixelMetric(PixelMetric m, const QStyleOption *opt, const QWidget *w) const override
    {
        if (m == PM_IndicatorWidth || m == PM_IndicatorHeight)
            return 14;
        return QProxyStyle::pixelMetric(m, opt, w);
    }
};

} // namespace

void install_app_style(const editor::Look &look)
{
    static AppStyle *style = [] {
        auto *st = new AppStyle; // owned by the application
        QApplication::setStyle(st);
        return st;
    }();
    style->look = look;
}

namespace {
/// A chevron pointing down, in `ink`, as a PNG file for the style sheet (`::down-arrow` needs an
/// image: without one the drop-down of a combo box shows nothing and looks like a plain field).
QString down_arrow_file(const QColor &ink)
{
    const QString dir = QDir::tempPath() +
                        QStringLiteral("/hydridae-ui-%1").arg(QCoreApplication::applicationPid());
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/down-%1.png").arg(ink.name(QColor::HexArgb).mid(1));
    if (QFile::exists(path))
        return path;
    QImage img(36, 36, QImage::Format_ARGB32_Premultiplied); // drawn at 4x: sharp when scaled
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(ink, 4.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF({{6, 12}, {18, 24}, {30, 12}}));
    p.end();
    img.save(path);
    return path;
}
} // namespace

QString app_stylesheet(const editor::Look &l, double scale)
{
    const auto px = [scale](int v) { return QString::number(static_cast<int>(v * scale + 0.5)); };
    const QString bg = c(l.bg), panel = c(l.panel), border = c(l.border), hover = c(l.hover),
                  text = c(l.text), weak = c(l.weak), selection = c(l.selection), err = c(l.error),
                  rule = c(l.rule), scroll = c(l.scroll), dim = c(l.dim);
    QString s;
    s += QStringLiteral(R"(
QWidget { background: %1; color: %2; selection-background-color: %3; selection-color: %4; }
QMainWindow, QDialog, QStackedWidget { background: %1; }
QToolTip { background: %6; color: %2; border: none; border-top: 2px solid %12;
  border-bottom: 2px solid %12; padding: 3px 6px; }
QLabel { background: transparent; }
QLabel#error { color: %7; }
QLabel#weak { color: %8; }
QLabel#dim { color: %15; }
QFrame#connerror { background: %6; border: none; border-top: 2px solid %12;
  border-bottom: 2px solid %12; }
QLabel#connerrortitle { font-weight: bold; }
QPushButton#recent { text-align: left; padding: 5px 6px; color: %2; border: none;
  background: transparent; }
QPushButton#recent:hover { background: %11; }
QToolButton#recentforget { color: %15; padding: 5px 8px; }
#floatingwindow QFrame#hairline { background: %5; border: none; }
QLabel#section { color: %15; font-size: 10px; padding-top: 6px; padding-bottom: 3px;
  border-bottom: 1px solid %5; }
QLabel#chip { border: 1px solid %5; color: %15; padding: 0 5px; font-size: 11px; }
#floatingwindow QLabel#value { background: %1; border: 1px solid %5; padding: 0 6px; }
QToolButton#crumb { padding: 2px 4px; }
QFrame#presetspopup { background: %6; border: none; border-top: 2px solid %12;
  border-bottom: 2px solid %12; }
QLabel#presetstitle { font-weight: bold; }
QFrame#presetspopup QWidget#presetrow { background: transparent; }
QPushButton#preset, QPushButton#presetactive { text-align: left; padding: 4px 6px; border: none;
  background: transparent; color: %2; }
QPushButton#presetactive { font-weight: bold; border-left: 2px solid %3; }
QPushButton#preset:hover, QPushButton#presetactive:hover { background: %11; }
QPushButton#presetreplace, QPushButton#presetdelete { border: none; background: transparent;
  color: %15; padding: 4px 7px; }
QPushButton#presetreplace:hover, QPushButton#presetdelete:hover { background: %11; color: %2; }

QMenu { background: %6; border: none; border-top: 2px solid %12; border-bottom: 2px solid %12;
  padding: 0; }
QMenu::item { padding: 5px 28px 5px 18px; background: transparent; border-left: 2px solid transparent; }
QMenu::item:selected { background: %11; color: %2; border-left: 2px solid %3; }
QMenu::item:disabled { color: %8; }
QMenu::separator { height: 1px; background: %5; margin: 4px 8px; }
QMenu#mainmenu::separator { margin: 0 0 3px 0; }
QMenu::indicator { width: 12px; height: 12px; margin-left: 4px; }

QLineEdit, QPlainTextEdit, QTextEdit, QSpinBox, QDoubleSpinBox {
  background: transparent; border: none; border-bottom: 1px solid %12; padding: 3px 2px; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus {
  border-bottom: 1px solid %3; }
QLineEdit[querying="true"] { border-bottom: 1px solid %3; }
/* the line edited in place of a node: the node itself, with its outline */
QLineEdit#boxeditor, QLineEdit#boxeditor:focus { background: %1; border: 2px solid %2; padding: 1px 4px; }
#floatingwindow QWidget { background: transparent; }

QPushButton { background: transparent; border: 1px solid %5; padding: 4px 12px; }
#floatingwindow QPushButton { padding: 2px 8px; }
QPushButton:hover, #floatingwindow QPushButton:hover { background: %11; }
QPushButton:pressed { background: %5; }
QPushButton:default { border-color: %3; }
QPushButton:disabled { color: %8; }
QToolButton { background: transparent; border: none; padding: 3px 6px; }
QToolButton:hover { background: %11; }
QToolButton:pressed, QToolButton:checked { background: %5; }

QCheckBox, QRadioButton { spacing: 6px; background: transparent; }
QRadioButton::indicator { width: 13px; height: 13px; border: 1px solid %12; background: %1; }
QRadioButton::indicator:checked { background: %3; border-color: %3; }

QComboBox { background: transparent; border: none; border-bottom: 1px solid %12; padding: 3px 2px; }
QComboBox:focus { border-bottom: 1px solid %3; }
QComboBox::drop-down { border: none; width: 16px; }
QComboBox::down-arrow { image: url(%16); width: 9px; height: 9px; }
QComboBox QAbstractItemView { background: %6; border: none; border-top: 2px solid %12;
  border-bottom: 2px solid %12; selection-background-color: %11; selection-color: %2; }

QListWidget, QListView, QTreeView, QTableView { background: transparent; border: none; outline: none; }
QListWidget::item { padding: 3px 4px; }
QListWidget::item:hover { background: %11; }
QListWidget::item:selected { background: %11; color: %2; border-left: 2px solid %3; }
QHeaderView::section { background: %6; border: none; border-bottom: 1px solid %5; padding: 4px; }
QGroupBox { border: 1px solid %5; margin-top: 10px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; color: %15; }
QTabBar::tab { background: transparent; padding: 5px 12px; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { border-bottom-color: %3; }
QSplitter::handle { background: %5; }
QScrollArea { border: none; background: transparent; }
QListWidget#suggestions { background: %6; border: none; border-top: 2px solid %12;
  border-bottom: 2px solid %12; }
QListWidget#suggestions::item:selected { background: %11; border-left: 2px solid %3; }
QLabel#signature { background: %6; border: none; border-top: 2px solid %12;
  border-bottom: 1px solid %12; padding: 2px 6px; color: %8; }

QScrollBar:vertical { background: transparent; width: %13px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: %13px; margin: 0; }
QScrollBar::handle:vertical { background: %14; min-height: 28px; margin: 1px; }
QScrollBar::handle:horizontal { background: %14; min-width: 28px; margin: 1px; }
QScrollBar::handle:hover { background: %12; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; background: none; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar::up-arrow, QScrollBar::down-arrow, QScrollBar::left-arrow, QScrollBar::right-arrow { background: none; width: 0; height: 0; }
)")
             .arg(bg, text, selection, bg)  // 1..4: selected text is canvas on selection
             .arg(border, panel, err, weak) // 5..8
             .arg(hover, rule)              // 11..12 (%9 and %10 are gone with the bars)
             .arg(px(5), scroll, dim)       // 13..15: thin bars (owner, 2026-12-04)
             .arg(down_arrow_file(QColor(l.weak.r, l.weak.g, l.weak.b))); // 16
    return s;
}

} // namespace hy::editor_widgets
