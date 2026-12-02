#include "hy/editor_widgets/palette_view.hpp"

#include <cmath>
#include <functional>

#include <QApplication>
#include <QDrag>
#include <QEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/icons.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {

constexpr int cell = 44, icon_px = 32; // a cell of the grid and its icon (06 §8)

/// A list whose entries are dragged as palette entries.
class EntryList : public QListWidget
{
public:
    using QListWidget::QListWidget;
    bool grid = false;
    bool drag_ok = true; // false for a viewer
    std::function<void(const QString &)> on_drag;

    /// Tall enough for all its entries at the current width (the palette scrolls as a whole).
    void fit_height()
    {
        const int n = count();
        int h;
        if (grid) {
            const int cols = std::max(1, viewport()->width() / cell);
            h = (n + cols - 1) / cols * cell + 4;
        } else {
            h = n * (fontMetrics().height() + 12) + 4;
        }
        if (h != height())
            setFixedHeight(h);
    }

protected:
    void resizeEvent(QResizeEvent *e) override
    {
        QListWidget::resizeEvent(e);
        fit_height();
    }
    // The drag is started here, not by the item view: an icon grid with static items would
    // otherwise depend on the view's own drag rules.
    void mousePressEvent(QMouseEvent *e) override
    {
        press_ = e->pos();
        pressed_ = e->button() == Qt::LeftButton ? itemAt(e->pos()) : nullptr;
        QListWidget::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (drag_ok && pressed_ && (e->buttons() & Qt::LeftButton) &&
            (e->pos() - press_).manhattanLength() >= QApplication::startDragDistance()) {
            QListWidgetItem *it = pressed_;
            pressed_ = nullptr;
            start_drag(it);
            return;
        }
        QListWidget::mouseMoveEvent(e);
    }

private:
    void start_drag(QListWidgetItem *it)
    {
        const QString type = it->data(Qt::UserRole).toString();
        if (on_drag)
            on_drag(type);
        auto *drag = new QDrag(this);
        drag->setMimeData(PaletteView::mime_of(type));
        const QSize sz = grid ? QSize(icon_px, icon_px)
                              : QSize(std::max(60, fontMetrics().horizontalAdvance(type) + 16), 22);
        QPixmap pm(sz);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setOpacity(0.8);
        if (grid) {
            it->icon().paint(&p, QRect(0, 0, icon_px, icon_px));
        } else {
            p.setPen(palette().color(QPalette::Text));
            p.drawRect(pm.rect().adjusted(0, 0, -1, -1));
            p.drawText(pm.rect(), Qt::AlignCenter, type);
        }
        p.end();
        drag->setPixmap(pm);
        drag->setHotSpot({pm.width() / 2, pm.height() / 2});
        drag->exec(Qt::CopyAction);
    }

    QPoint press_;
    QListWidgetItem *pressed_ = nullptr;
};

} // namespace

QMimeData *PaletteView::mime_of(const QString &type)
{
    auto *m = new QMimeData;
    m->setData(QString::fromLatin1(node_mime), type.toUtf8());
    m->setText(type);
    return m;
}

PaletteView::PaletteView(QWidget *parent)
    : QWidget(parent)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(QStringLiteral("search objects"));
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    lay->addWidget(search_);
    lay->addWidget(scroll_);
    scroll_->viewport()->installEventFilter(this);
    connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        if (!read_only_ && !best_.isEmpty())
            Q_EMIT chosen(best_);
    });
}

void PaletteView::set_types(std::vector<NodeDoc> types)
{
    types_ = std::move(types);
    rebuild();
}

void PaletteView::set_look(const Look &look)
{
    look_ = look;
    rebuild();
}

void PaletteView::set_read_only(bool ro)
{
    read_only_ = ro;
    for (const Block &b : blocks_)
        static_cast<EntryList *>(b.list)->drag_ok = !ro;
}

void PaletteView::rebuild()
{
    blocks_.clear();
    body_ = new QWidget;
    auto *lay = new QVBoxLayout(body_);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);
    const std::string q = search_->text().toStdString();
    const auto hits = search(types_, q);
    best_ = hits.empty() ? QString() : QString::fromStdString(hits.front()->name);
    const auto sections =
        palette_sections(types_, hits, q.find_first_not_of(' ') == std::string::npos);
    for (const Section &s : sections) {
        const QString cat = QString::fromStdString(s.category);
        const bool grid = s.category == "ui";
        auto *head = new QToolButton(body_);
        head->setText(cat);
        head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        head->setAutoRaise(true);
        head->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        head->setArrowType(collapsed_.contains(cat) ? Qt::RightArrow : Qt::DownArrow);
        auto *list = new EntryList(body_);
        list->grid = grid;
        list->setFrameShape(QFrame::NoFrame);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->drag_ok = !read_only_;
        list->on_drag = [this](const QString &t) { Q_EMIT drag_started(t); };
        list->setSelectionMode(QAbstractItemView::NoSelection);
        if (grid) {
            list->setViewMode(QListView::IconMode);
            list->setMovement(QListView::Static);
            list->setResizeMode(QListView::Adjust);
            list->setWrapping(true);
            list->setSpacing(0);
            list->setIconSize({icon_px, icon_px});
            list->setGridSize({cell, cell});
        }
        for (const NodeDoc *d : s.items) {
            auto *it = new QListWidgetItem(list);
            const QString name = QString::fromStdString(d->name);
            it->setData(Qt::UserRole, name);
            const QString tip =
                name + QStringLiteral("  —  ") + QString::fromStdString(d->description);
            it->setToolTip(tip);
            if (grid) {
                it->setIcon(widget_icon(d->name, icon_px, look_));
                it->setSizeHint({cell, cell});
            } else {
                it->setText(name);
            }
        }
        const QString c = cat;
        connect(head, &QToolButton::clicked, this,
                [this, c] { set_collapsed(c, !collapsed_.contains(c)); });
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
            if (!read_only_)
                Q_EMIT chosen(i->data(Qt::UserRole).toString());
        });
        list->setVisible(!collapsed_.contains(cat));
        lay->addWidget(head);
        lay->addWidget(list);
        blocks_.push_back({cat, head, list, grid});
    }
    lay->addStretch(1);
    scroll_->setWidget(body_); // deletes the previous body
    fit();
}

void PaletteView::fit()
{
    for (const Block &b : blocks_)
        static_cast<EntryList *>(b.list)->fit_height();
}

bool PaletteView::eventFilter(QObject *o, QEvent *e)
{
    if (o == scroll_->viewport() && e->type() == QEvent::Resize)
        fit();
    return QWidget::eventFilter(o, e);
}

void PaletteView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    fit();
}

void PaletteView::set_collapsed(const QString &category, bool c)
{
    if (c)
        collapsed_.insert(category);
    else
        collapsed_.erase(category);
    for (const Block &b : blocks_)
        if (b.category == category) {
            b.list->setVisible(!c);
            b.header->setArrowType(c ? Qt::RightArrow : Qt::DownArrow);
        }
}

QStringList PaletteView::visible_types() const
{
    QStringList out;
    for (const Block &b : blocks_)
        for (int i = 0; i < b.list->count(); ++i)
            out << b.list->item(i)->data(Qt::UserRole).toString();
    return out;
}

QListWidgetItem *PaletteView::item(const QString &type) const
{
    for (const Block &b : blocks_)
        for (int i = 0; i < b.list->count(); ++i)
            if (b.list->item(i)->data(Qt::UserRole).toString() == type)
                return b.list->item(i);
    return nullptr;
}

QStringList PaletteView::categories() const
{
    QStringList out;
    for (const Block &b : blocks_)
        out << b.category;
    return out;
}

} // namespace hy::editor_widgets
