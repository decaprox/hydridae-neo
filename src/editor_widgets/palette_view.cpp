#include "hy/editor_widgets/palette_view.hpp"

#include <cmath>
#include <functional>

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QDrag>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QVBoxLayout>

#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/icons.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {

constexpr int cell = 44, icon_px = 24; // a cell of the grid and its icon (06 §8, M12-03)
constexpr int pad = 10;                // the margin of the window's content

QColor qc(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

/// The header of a group: a chevron, the name, and the number of types at the right (22 px).
class GroupHeader : public QWidget
{
public:
    GroupHeader(const QString &name, int count, bool expanded, const editor::Look &look,
                QWidget *parent)
        : QWidget(parent)
        , name_(name)
        , count_(count)
        , expanded_(expanded)
        , look_(look)
    {
        setFixedHeight(22);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }
    void set_expanded(bool e)
    {
        expanded_ = e;
        update();
    }
    bool expanded() const { return expanded_; }
    std::function<void()> on_click;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        if (underMouse())
            p.fillRect(rect(), qc(look_.hover));
        // the chevron: right when folded, down when open
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(qc(look_.weak), 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF c(pad + 5, height() / 2.0);
        if (expanded_)
            p.drawPolyline(QPolygonF(
                {{c.x() - 3.5, c.y() - 2}, {c.x(), c.y() + 1.5}, {c.x() + 3.5, c.y() - 2}}));
        else
            p.drawPolyline(QPolygonF(
                {{c.x() - 2, c.y() - 3.5}, {c.x() + 1.5, c.y()}, {c.x() - 2, c.y() + 3.5}}));
        QFont f = font();
        f.setPixelSize(12);
        f.setBold(expanded_);
        p.setFont(f);
        p.setPen(qc(expanded_ ? look_.text : look_.weak));
        p.drawText(QRect(pad + 16, 0, width() - 2 * pad - 16, height()),
                   Qt::AlignVCenter | Qt::AlignLeft, name_);
        f.setBold(false);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(qc(look_.dim));
        p.drawText(QRect(pad, 0, width() - 2 * pad, height()), Qt::AlignVCenter | Qt::AlignRight,
                   QString::number(count_));
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && on_click)
            on_click();
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QString name_;
    int count_;
    bool expanded_;
    editor::Look look_;
};

/// A hit of a query: the name (monospace, bold) and the category at the right, then the description
/// in up to three lines. The current row has the hover fill and a 2 px stripe at its left.
class ResultDelegate : public QAbstractItemDelegate
{
public:
    explicit ResultDelegate(const editor::Look &look, QObject *parent)
        : QAbstractItemDelegate(parent)
        , look_(look)
    {}
    int current = 0;

    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        const int w =
            opt.widget ? static_cast<const QListWidget *>(opt.widget)->viewport()->width() : 200;
        const QFontMetrics fm(desc_font());
        const int avail = std::max(40, w - 2 * pad);
        const int lines =
            std::min(3, std::max(1, fm.boundingRect(QRect(0, 0, avail, 10000), Qt::TextWordWrap,
                                                    idx.data(Qt::UserRole + 2).toString())
                                            .height() /
                                        std::max(1, fm.lineSpacing())));
        return {w, 8 + 17 + 3 + lines * fm.lineSpacing() + 8};
    }
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        const QRect r = opt.rect;
        const bool hover = opt.state & QStyle::State_MouseOver;
        if (hover || idx.row() == current)
            p->fillRect(r, qc(look_.hover));
        if (idx.row() == current)
            p->fillRect(QRect(r.left(), r.top(), 2, r.height()), qc(look_.selection));
        p->save();
        QFont name = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        name.setPixelSize(12);
        name.setBold(true);
        p->setFont(name);
        p->setPen(qc(look_.text));
        const QRect row1(r.left() + pad, r.top() + 8, r.width() - 2 * pad, 17);
        p->drawText(row1, Qt::AlignVCenter | Qt::AlignLeft, idx.data(Qt::UserRole).toString());
        QFont cat = desc_font();
        p->setFont(cat);
        p->setPen(qc(look_.dim));
        p->drawText(row1, Qt::AlignVCenter | Qt::AlignRight, idx.data(Qt::UserRole + 1).toString());
        p->setPen(qc(look_.weak));
        const QFontMetrics fm(cat);
        const QRect box(r.left() + pad, r.top() + 8 + 17 + 3, r.width() - 2 * pad,
                        3 * fm.lineSpacing());
        // up to three lines; the last one is elided when the text is longer
        const QString text = idx.data(Qt::UserRole + 2).toString();
        QStringList lines;
        QString rest = text;
        for (int i = 0; i < 3 && !rest.isEmpty(); ++i) {
            if (i == 2) {
                lines << fm.elidedText(rest, Qt::ElideRight, box.width());
                break;
            }
            qsizetype cut = rest.size();
            while (cut > 0 && fm.horizontalAdvance(rest.left(cut)) > box.width())
                cut = rest.lastIndexOf(QLatin1Char(' '), cut - 1);
            if (cut <= 0) // a word longer than the line
                cut = std::max<qsizetype>(1, rest.size() * box.width() /
                                                 std::max(1, fm.horizontalAdvance(rest)));
            lines << rest.left(cut).trimmed();
            rest = rest.mid(cut).trimmed();
        }
        for (int i = 0; i < lines.size(); ++i)
            p->drawText(QPoint(box.left(), box.top() + fm.ascent() + i * fm.lineSpacing()),
                        lines[i]);
        p->restore();
    }

private:
    static QFont desc_font()
    {
        QFont f = QApplication::font();
        f.setPixelSize(11);
        return f;
    }
    editor::Look look_;
};

/// A list whose entries are dragged as palette entries.
class EntryList : public QListWidget
{
public:
    using QListWidget::QListWidget;
    bool grid = false;
    bool results = false; // the hits of a query: rows of their own height
    bool drag_ok = true;  // false for a viewer
    std::function<void(const QString &)> on_drag;

    /// Tall enough for all its entries at the current width (the palette scrolls as a whole).
    void fit_height()
    {
        const int n = count();
        int h;
        if (results) {
            h = 0;
            for (int i = 0; i < n; ++i)
                h += sizeHintForRow(i);
        } else if (grid) {
            const int cols = std::max(1, viewport()->width() / cell);
            h = (n + cols - 1) / cols * cell + 4;
        } else {
            h = n * 22 + 4; // a row is 22 px, like a header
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
    // no margin at the right: with the scroll bar (9 px) the grid still has its four columns
    lay->setContentsMargins(pad, 8, 0, 8);
    lay->setSpacing(6);
    auto *search_row = new QWidget(this);
    auto *sl = new QHBoxLayout(search_row);
    sl->setContentsMargins(0, 0, pad, 0);
    search_ = new QLineEdit(search_row);
    search_->setPlaceholderText(QStringLiteral("search objects"));
    search_->setFixedHeight(24);
    sl->addWidget(search_);
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lay->addWidget(search_row);
    lay->addWidget(scroll_);
    scroll_->viewport()->installEventFilter(this);
    search_->installEventFilter(this); // Up and Down move the current hit
    connect(search_, &QLineEdit::textChanged, this, [this](const QString &t) {
        current_ = 0;
        // a query: the underline of the field is that of the selection, the text that of names
        const bool querying = !t.trimmed().isEmpty();
        if (search_->property("querying").toBool() != querying) {
            search_->setProperty("querying", querying);
            search_->setFont(querying ? QFontDatabase::systemFont(QFontDatabase::FixedFont)
                                      : QApplication::font());
            search_->style()->unpolish(search_);
            search_->style()->polish(search_);
        }
        rebuild();
        Q_EMIT searching(!t.trimmed().isEmpty());
    });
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
    results_ = nullptr;
    body_ = new QWidget;
    auto *lay = new QVBoxLayout(body_);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    const std::string q = search_->text().toStdString();
    const bool querying = q.find_first_not_of(' ') != std::string::npos;
    const auto hits = search(types_, q);
    const auto make_list = [&](bool grid, bool res) {
        auto *list = new EntryList(body_);
        list->grid = grid;
        list->results = res;
        list->setFrameShape(QFrame::NoFrame);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->drag_ok = !read_only_;
        list->on_drag = [this](const QString &t) { Q_EMIT drag_started(t); };
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setMouseTracking(true);
        if (grid) {
            list->setViewMode(QListView::IconMode);
            list->setMovement(QListView::Static);
            list->setResizeMode(QListView::Adjust);
            list->setWrapping(true);
            list->setSpacing(0);
            list->setIconSize({icon_px, icon_px});
            list->setGridSize({cell, cell});
        }
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
            if (!read_only_)
                Q_EMIT chosen(i->data(Qt::UserRole).toString());
        });
        return list;
    };
    if (querying) {
        // the hits in the order of their rank, each with its category and description
        best_.clear();
        current_ = std::clamp(current_, 0, std::max(0, static_cast<int>(hits.size()) - 1));
        if (!hits.empty())
            best_ = QString::fromStdString(hits[static_cast<std::size_t>(current_)]->name);
        auto *list = make_list(false, true);
        auto *delegate = new ResultDelegate(look_, list);
        delegate->current = current_;
        list->setItemDelegate(delegate);
        for (const NodeDoc *d : hits) {
            auto *it = new QListWidgetItem(list);
            it->setData(Qt::UserRole, QString::fromStdString(d->name));
            it->setData(Qt::UserRole + 1, QString::fromStdString(d->category));
            it->setData(Qt::UserRole + 2, QString::fromStdString(d->description));
            it->setToolTip(QString::fromStdString(d->name) + QStringLiteral("  —  ") +
                           QString::fromStdString(d->description));
        }
        lay->addWidget(list);
        blocks_.push_back({QString(), nullptr, list, false, static_cast<int>(hits.size())});
        results_ = list;
    } else {
        best_.clear();
        const auto sections = palette_sections(types_, hits, true);
        for (const Section &s : sections) {
            const QString cat = QString::fromStdString(s.category);
            const bool grid = s.category == "ui";
            auto *head = new GroupHeader(cat, static_cast<int>(s.items.size()), !collapsed(cat),
                                         look_, body_);
            auto *list = make_list(grid, false);
            for (const NodeDoc *d : s.items) {
                auto *it = new QListWidgetItem(list);
                const QString name = QString::fromStdString(d->name);
                it->setData(Qt::UserRole, name);
                it->setToolTip(name + QStringLiteral("  —  ") +
                               QString::fromStdString(d->description));
                if (grid) {
                    it->setIcon(widget_icon(d->name, icon_px, monochrome(look_)));
                    it->setSizeHint({cell, cell});
                } else {
                    it->setText(name);
                    it->setSizeHint({cell, 22});
                }
            }
            head->on_click = [this, cat] { set_collapsed(cat, !collapsed(cat)); };
            list->setVisible(!collapsed(cat));
            lay->addWidget(head);
            lay->addWidget(list);
            blocks_.push_back({cat, head, list, grid, static_cast<int>(s.items.size())});
        }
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
    if (o == search_ && e->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        search_->clear();
        Q_EMIT left();
        return true;
    }
    if (o == search_ && e->type() == QEvent::KeyPress && results_) {
        const int key = static_cast<QKeyEvent *>(e)->key();
        if (key == Qt::Key_Down || key == Qt::Key_Up) {
            move_current(key == Qt::Key_Down ? 1 : -1);
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

void PaletteView::move_current(int by)
{
    if (!results_ || results_->count() == 0)
        return;
    current_ = std::clamp(current_ + by, 0, results_->count() - 1);
    best_ = results_->item(current_)->data(Qt::UserRole).toString();
    static_cast<ResultDelegate *>(results_->itemDelegate())->current = current_;
    results_->viewport()->update();
}

void PaletteView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    fit();
}

bool PaletteView::collapsed(const QString &category) const
{
    const auto it = folded_.find(category);
    return it != folded_.end() ? it->second : category != QStringLiteral("ui");
}

void PaletteView::set_collapsed(const QString &category, bool c)
{
    folded_[category] = c;
    for (const Block &b : blocks_)
        if (b.header && b.category == category) {
            b.list->setVisible(!c);
            static_cast<GroupHeader *>(b.header)->set_expanded(!c);
        }
}

QWidget *PaletteView::header(const QString &category) const
{
    for (const Block &b : blocks_)
        if (b.header && b.category == category)
            return b.header;
    return nullptr;
}

int PaletteView::count(const QString &category) const
{
    for (const Block &b : blocks_)
        if (b.category == category)
            return b.count;
    return 0;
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
        if (b.header) // the hits of a query have no group
            out << b.category;
    return out;
}

} // namespace hy::editor_widgets
