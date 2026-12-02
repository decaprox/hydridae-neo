#include "hy/editor_widgets/panel_window.hpp"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>

#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {
Vec2 v2(QPointF p)
{
    return {static_cast<float>(p.x()), static_cast<float>(p.y())};
}
QRectF qr(const Rect &r)
{
    return {static_cast<qreal>(r.x), static_cast<qreal>(r.y), static_cast<qreal>(r.w),
            static_cast<qreal>(r.h)};
}
} // namespace

// ------------------------------------------------------------------ PanelView

PanelView::PanelView(Editor &editor, PanelCanvas &canvas, QWidget *parent)
    : QWidget(parent)
    , ed_(&editor)
    , pc_(&canvas)
{
    setMinimumSize(240, 160);
    setMouseTracking(true);
}

void PanelView::set_look(const Look &look)
{
    look_ = look;
    update();
}

void PanelView::refresh()
{
    if (pc_->number_edit && !number_)
        open_number_editor();
    update();
}

void PanelView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(look_.bg.r, look_.bg.g, look_.bg.b));
    if (pc_->arrange) { // arranging: a grid under the widgets, like the patch canvas
        const QColor g(look_.grid_major.r, look_.grid_major.g, look_.grid_major.b,
                       look_.grid_major.a);
        p.setPen(QPen(g, 1));
        for (int x = static_cast<int>(panel_margin) % 20; x < width(); x += 20)
            p.drawLine(x, 0, x, height());
        for (int y = static_cast<int>(panel_margin) % 20; y < height(); y += 20)
            p.drawLine(0, y, width(), y);
    }
    flash_.reset_round();
    for (const NodeView *n : pc_->panel_nodes()) {
        Rect r = pc_->rect_of(*n);
        if (const auto live = pc_->live_rect(*n))
            r = *live;
        const bool sel = pc_->arrange && pc_->selected == n->id;
        const Value *st = ed_->session().widget_state(n->id);
        draw_widget(p, *n, qr(r), st, look_, 1.0, sel,
                    n->widget && (*n->widget == "button" || *n->widget == "message")
                        ? flash_.level(n->id.v, st)
                        : 0.0);
        if (pc_->arrange && !sel) { // every widget shows its frame, so that it can be grabbed
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(look_.selection.r, look_.selection.g, look_.selection.b, 120), 1,
                          Qt::DashLine));
            p.drawRect(qr(r).adjusted(-2, -2, 2, 2));
        }
        if (sel) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(look_.selection.r, look_.selection.g, look_.selection.b));
            p.drawRect(QRectF(static_cast<qreal>(r.right() - 7), static_cast<qreal>(r.bottom() - 7),
                              7, 7));
        }
    }
    if (hint_) { // which mode: the same words as the patch canvas
        QFont f = font();
        f.setPointSizeF(8);
        p.setFont(f);
        p.setPen(QColor(look_.weak.r, look_.weak.g, look_.weak.b, look_.weak.a));
        p.drawText(rect().adjusted(8, 4, -8, 0), Qt::AlignTop | Qt::AlignRight,
                   pc_->arrange ? QStringLiteral("arrange  (Ctrl+E to lock)")
                                : QStringLiteral("locked  (Ctrl+E to arrange)"));
    }
    if (flash_.active())
        QTimer::singleShot(16, this, qOverload<>(&QWidget::update));
}

void PanelView::contextMenuEvent(QContextMenuEvent *e)
{
    if (!pc_->arrange || !ed_->session().can_edit())
        return;
    QMenu menu(this);
    QMenu *add = menu.addMenu(QStringLiteral("New widget"));
    for (const char *k :
         {"button", "message", "toggle",    "number", "slider", "knob",    "textedit",
          "menu",   "radio",   "display",   "led",    "gauge",  "bar",     "chart",
          "plot",   "xy",      "histogram", "scope",  "table",  "textlog", "logic"})
        add->addAction(QString::fromLatin1(k), this, [this, k] { pc_->new_widget(k); });
    if (const auto *n = pc_->widget_at(v2(e->pos()))) {
        const NodeId id = n->id;
        menu.addAction(QStringLiteral("Remove from panel"), this,
                       [this, id] { pc_->remove_from_panel(id); });
    }
    menu.exec(e->globalPos());
}

void PanelView::mousePressEvent(QMouseEvent *e)
{
    if (number_) {
        QLineEdit *dying = number_.release();
        dying->hide();
        dying->deleteLater();
        pc_->number_edit.reset();
    }
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton);
    refresh();
}

void PanelView::mouseDoubleClickEvent(QMouseEvent *e)
{
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton, true);
    refresh();
}

void PanelView::mouseMoveEvent(QMouseEvent *e)
{
    pc_->move(v2(e->position()), e->modifiers().testFlag(Qt::ShiftModifier));
    update();
}

void PanelView::mouseReleaseEvent(QMouseEvent *e)
{
    pc_->release(v2(e->position()));
    update();
}

void PanelView::open_number_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*pc_->number_edit);
    if (!n || !n->panel)
        return;
    const Rect r = pc_->rect_of(*n);
    number_ = std::make_unique<QLineEdit>(this);
    const Value *st = ed_->session().widget_state(n->id);
    number_->setText(st ? QString::fromStdString(to_string(*st)) : QString());
    number_->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                         static_cast<int>(r.h));
    number_->show();
    number_->setFocus();
    number_->selectAll();
    connect(number_.get(), &QLineEdit::returnPressed, this, [this] {
        const std::string text = number_->text().toStdString();
        QLineEdit *dying = number_.release(); // not deleted inside its own signal
        dying->hide();
        dying->deleteLater();
        pc_->commit_number_edit(text);
        update();
    });
}

// ------------------------------------------------------------------ PanelWindow

PanelWindow::PanelWindow(Editor &editor, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , ed_(&editor)
    , canvas_(editor)
    , view_(new PanelView(editor, canvas_, this))
    , controls_(new QWidget(this))
    , arrange_(new QCheckBox(QStringLiteral("Arrange  Ctrl+E"), controls_))
    , list_(new QListWidget(controls_))
    , kinds_(new QComboBox(controls_))
    , new_(new QPushButton(QStringLiteral("New widget"), controls_))
    , toggle_(new QPushButton(QStringLiteral("put on panel / remove"), controls_))
{
    setWindowTitle(QStringLiteral("Panel"));
    resize(720, 480);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout(controls_);
    row->setContentsMargins(6, 4, 6, 4);
    row->addWidget(arrange_);
    row->addWidget(kinds_);
    row->addWidget(new_);
    row->addWidget(list_, 1);
    row->addWidget(toggle_);
    list_->setMaximumHeight(70);
    for (const char *k :
         {"button", "message", "toggle",    "number", "slider", "knob",    "textedit",
          "menu",   "radio",   "display",   "led",    "gauge",  "bar",     "chart",
          "plot",   "xy",      "histogram", "scope",  "table",  "textlog", "logic"})
        kinds_->addItem(QString::fromLatin1(k));
    root->addWidget(controls_);
    root->addWidget(view_, 1);

    connect(arrange_, &QCheckBox::toggled, this, [this](bool on) {
        canvas_.arrange = on && ed_->session().can_edit();
        if (!canvas_.arrange)
            canvas_.selected.reset();
        new_->setEnabled(canvas_.arrange);
        toggle_->setEnabled(canvas_.arrange);
        view_->update();
    });
    // Ctrl+E locks and unlocks the panel, wherever the focus is in this window
    auto *sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+E")), this);
    sc->setContext(Qt::WindowShortcut);
    connect(sc, &QShortcut::activated, this, [this] { toggle_arrange(); });
    connect(new_, &QPushButton::clicked, this,
            [this] { canvas_.new_widget(kinds_->currentText().toStdString()); });
    connect(toggle_, &QPushButton::clicked, this, [this] {
        const auto *item = list_->currentItem();
        if (!item)
            return;
        const NodeId id{item->data(Qt::UserRole).toUInt()};
        const NodeView *n = ed_->session().snapshot.node(id);
        if (n && n->panel)
            canvas_.remove_from_panel(id);
        else
            canvas_.put_on_panel(id);
    });
    refresh();
}

void PanelWindow::toggle_arrange()
{
    if (present_ || !arrange_->isEnabled())
        return;
    arrange_->setChecked(!arrange_->isChecked());
}

void PanelWindow::set_look(const Look &look)
{
    view_->set_look(look);
}

void PanelWindow::refresh()
{
    const bool edit = ed_->session().can_edit();
    arrange_->setEnabled(edit);
    if (!edit && canvas_.arrange) {
        canvas_.arrange = false;
        arrange_->setChecked(false);
    }
    new_->setEnabled(canvas_.arrange);
    toggle_->setEnabled(canvas_.arrange);
    // the list of the patch's widgets: those on the panel are marked
    const int row = list_->currentRow();
    list_->clear();
    for (const NodeView &n : ed_->session().snapshot.nodes) {
        if (!n.widget)
            continue;
        auto *it = new QListWidgetItem((n.panel ? QStringLiteral("✓ ") : QStringLiteral("  ")) +
                                       QString::fromStdString(n.text));
        it->setData(Qt::UserRole, n.id.v);
        list_->addItem(it);
    }
    if (row >= 0 && row < list_->count())
        list_->setCurrentRow(row);
    view_->refresh();
}

void PanelWindow::set_present(bool on)
{
    present_ = on;
    controls_->setVisible(!on);
    view_->set_mode_hint(!on);
    if (on) {
        canvas_.arrange = false;
        arrange_->setChecked(false);
        showFullScreen();
    } else {
        showNormal();
    }
}

void PanelWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F11) {
        set_present(!present_);
    } else if (e->key() == Qt::Key_Escape && present_) {
        set_present(false);
    } else {
        QWidget::keyPressEvent(e);
    }
}

} // namespace hy::editor_widgets
