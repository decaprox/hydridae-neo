#include "hy/editor_widgets/widgets_list.hpp"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QVBoxLayout>

#include "hy/editor_widgets/icons.hpp"

namespace hy::editor_widgets {

using editor::Look;
using editor::Rgba;
using editor::WidgetRow;

namespace {
/// A widget made after its parent was shown starts hidden and is shown with the rest; not the
/// windows among the children (the hidden popup of a combo box or a completer, which would take
/// the mouse and the keys of the whole application) nor what was hidden on purpose.
bool shows_with_parent(const QWidget *w, const QWidget *root)
{
    return !w->isWindow() && w->window() == root->window() &&
           !(w->isHidden() && w->testAttribute(Qt::WA_WState_ExplicitShowHide));
}

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

/// A row: the icon of the kind, the text of the box and the `@label`, and the flag On panel. The
/// selected row has the hover fill and a stripe of 2 px at its left.
class Row : public QWidget
{
public:
    Row(const WidgetRow &r, const Look &look, QWidget *parent)
        : QWidget(parent)
        , look_(look)
    {
        setFixedHeight(30);
        auto *lay = new QHBoxLayout(this);
        lay->setContentsMargins(12, 0, 10, 0);
        lay->setSpacing(8);
        auto *icon = new QLabel(this);
        icon->setPixmap(widget_icon(r.kind, 22, monochrome(look)).pixmap(22));
        icon->setFixedSize(22, 22);
        lay->addWidget(icon);
        QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        mono.setPixelSize(12);
        auto *name = new QLabel(QString::fromStdString(r.text), this);
        name->setFont(mono);
        lay->addWidget(name);
        if (!r.label.empty()) {
            auto *label =
                new QLabel(QStringLiteral("@label ") + QString::fromStdString(r.label), this);
            label->setFont(mono);
            label->setObjectName(QStringLiteral("dim"));
            lay->addWidget(label);
        }
        lay->addStretch(1);
        box = new QCheckBox(this);
        box->setChecked(r.on_panel);
        lay->addWidget(box);
    }
    QCheckBox *box;
    bool selected = false;
    std::function<void()> on_click;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        if (selected) {
            p.fillRect(rect(), qc(look_.hover));
            p.fillRect(QRect(0, 0, 2, height()), qc(look_.selection));
        }
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && on_click)
            on_click();
    }

private:
    Look look_;
};

} // namespace

WidgetsList::WidgetsList(QWidget *parent)
    : QWidget(parent)
    , go_(new QPushButton(QStringLiteral("Go to patch"), this))
    , note_(new QPushButton(QStringLiteral("+ Note"), this))
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 8, 0, 0);
    root->setSpacing(0);
    auto *caption = new QLabel(QStringLiteral("WIDGETS OF THE PATCH"), this);
    caption->setObjectName(QStringLiteral("section"));
    auto *top = new QHBoxLayout; // the hairline under the caption is inset, like a table's
    top->setContentsMargins(12, 0, 12, 4);
    top->addWidget(caption);
    root->addLayout(top);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_ = new QWidget;
    list_layout_ = new QVBoxLayout(list_);
    list_layout_->setContentsMargins(0, 0, 0, 0);
    list_layout_->setSpacing(0);
    scroll->setWidget(list_);
    root->addWidget(scroll, 1);
    // the footer: a line over two buttons
    auto *line = new QFrame(this);
    line->setObjectName(QStringLiteral("hairline"));
    line->setFixedHeight(1);
    root->addWidget(line);
    auto *foot = new QWidget(this);
    auto *fl = new QHBoxLayout(foot);
    fl->setContentsMargins(10, 8, 10, 10);
    fl->setSpacing(8);
    for (QPushButton *b : {go_, note_}) {
        b->setFixedHeight(24);
        fl->addWidget(b);
    }
    fl->addStretch(1);
    root->addWidget(foot);
    connect(go_, &QPushButton::clicked, this, [this] { Q_EMIT go_to_patch(); });
    connect(note_, &QPushButton::clicked, this, [this] { Q_EMIT note_requested(); });
    note_->setEnabled(false);
    rebuild();
}

void WidgetsList::set_look(const Look &look)
{
    look_ = look;
    rebuild();
}

void WidgetsList::set_rows(std::vector<WidgetRow> rows)
{
    if (rows == rows_)
        return;
    rows_ = std::move(rows);
    rebuild();
}

void WidgetsList::set_selected(std::optional<NodeId> id)
{
    if (selected_ == id)
        return;
    selected_ = id;
    for (const RowRef &r : refs_) {
        auto *row = static_cast<Row *>(r.widget);
        row->selected = selected_ == r.id;
        row->update();
    }
}

void WidgetsList::set_editable(bool editable)
{
    editable_ = editable;
    for (const RowRef &r : refs_)
        r.box->setEnabled(editable);
}

void WidgetsList::set_note_enabled(bool enabled)
{
    note_->setEnabled(enabled);
}

void WidgetsList::rebuild()
{
    refs_.clear();
    while (QLayoutItem *it = list_layout_->takeAt(0)) {
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
    if (rows_.empty()) {
        auto *none = new QLabel(QStringLiteral("No widgets in this patch."), list_);
        none->setObjectName(QStringLiteral("weak"));
        none->setContentsMargins(12, 4, 12, 4);
        list_layout_->addWidget(none);
    }
    for (const WidgetRow &r : rows_) {
        auto *row = new Row(r, look_, list_);
        row->selected = selected_ == r.id;
        row->box->setEnabled(editable_);
        const NodeId id = r.id;
        row->on_click = [this, id] { Q_EMIT row_clicked(id); };
        connect(row->box, &QCheckBox::clicked, this,
                [this, id](bool on) { Q_EMIT on_panel_toggled(id, on); });
        list_layout_->addWidget(row);
        refs_.push_back({r.id, row, row->box});
    }
    list_layout_->addStretch(1);
    // widgets made after the parent was shown start hidden
    for (QWidget *w : list_->findChildren<QWidget *>())
        if (shows_with_parent(w, list_))
            w->show();
}

QStringList WidgetsList::row_texts() const
{
    QStringList out;
    for (const WidgetRow &r : rows_)
        out << QString::fromStdString(r.text);
    return out;
}

QCheckBox *WidgetsList::checkbox(NodeId id) const
{
    for (const RowRef &r : refs_)
        if (r.id == id)
            return r.box;
    return nullptr;
}

QWidget *WidgetsList::row_widget(NodeId id) const
{
    for (const RowRef &r : refs_)
        if (r.id == id)
            return r.widget;
    return nullptr;
}

} // namespace hy::editor_widgets
