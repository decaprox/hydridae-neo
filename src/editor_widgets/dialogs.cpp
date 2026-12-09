#include "hy/editor_widgets/dialogs.hpp"

#include <QHBoxLayout>

#include "hy/editor_widgets/patch_preview.hpp"

#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QStorageInfo>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "hy/editor_core/devices.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {
QString q(const std::string &s)
{
    return QString::fromStdString(s);
}
} // namespace

DevicesWindow::DevicesWindow(client::Session &session, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , s_(&session)
    , table_(new QTableWidget(this))
    , empty_(new QLabel(QStringLiteral("No device or protocol nodes in this patch."), this))
{
    setWindowTitle(QStringLiteral("Devices"));
    resize(560, 280);
    auto *lay = new QVBoxLayout(this);
    table_->setColumnCount(3);
    table_->setHorizontalHeaderLabels(
        {QStringLiteral("node"), QStringLiteral("status"), QStringLiteral("error")});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lay->addWidget(empty_);
    lay->addWidget(table_);
    refresh();
}

QString DevicesWindow::empty_text() const
{
    return empty_->isHidden() ? QString() : empty_->text();
}

void DevicesWindow::refresh()
{
    const auto rows = device_rows(s_->snapshot, s_->node_types);
    empty_->setVisible(rows.empty());
    table_->setVisible(!rows.empty());
    table_->setRowCount(static_cast<int>(rows.size()));
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const DeviceRow &r = rows[static_cast<std::size_t>(i)];
        table_->setItem(i, 0,
                        new QTableWidgetItem(QStringLiteral("#%1  %2").arg(r.id.v).arg(q(r.text))));
        table_->setItem(i, 1, new QTableWidgetItem(q(r.status)));
        // an error is text in its own column: the interface has no red (M12-01)
        table_->setItem(i, 2, new QTableWidgetItem(q(r.error)));
    }
}

namespace {
QString size_text(std::uint64_t n)
{
    if (n < 1024)
        return QStringLiteral("%1 B").arg(n);
    if (n < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(static_cast<double>(n) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(static_cast<double>(n) / (1024.0 * 1024.0), 0, 'f', 1);
}

/// A row of the file list: folders before files whatever the column, then by the column's value.
class FileItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool folder = false;
    std::int64_t modified = 0;
    std::uint64_t size = 0;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const auto &b = static_cast<const FileItem &>(o);
        const bool up = treeWidget()->header()->sortIndicatorOrder() == Qt::AscendingOrder;
        if (folder != b.folder)
            return up ? folder : !folder; // folders first both ways
        switch (treeWidget()->sortColumn()) {
        case 1:
            return modified < b.modified;
        case 2:
            return size < b.size;
        default:
            return text(0).compare(b.text(0), Qt::CaseInsensitive) < 0;
        }
    }
};
/// The monochrome icons of the file dialog, drawn in one ink (no files, no colours).
enum class Glyph {
    Folder,
    File,
    Patch,
    Home,
    Drive,
    Root,
    Back,
    Forward,
    Up,
    Reload,
    Bookmark,
    Search,
    NewFolder
};

QIcon glyph(Glyph g, const QColor &ink, int px = 16)
{
    const qreal dpr = 2; // sharp on HiDPI
    QPixmap pm(QSize(px, px) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal u = px / 16.0;
    p.scale(u, u); // drawn on a 16 x 16 grid
    QPen pen(ink, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const auto file_outline = [&] {
        p.drawPolygon(QPolygonF({{3.5, 1.5}, {9.5, 1.5}, {12.5, 4.5}, {12.5, 14.5}, {3.5, 14.5}}));
        p.drawPolyline(QPolygonF({{9.5, 1.5}, {9.5, 4.5}, {12.5, 4.5}}));
    };
    switch (g) {
    case Glyph::Folder:
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawPath([] {
            QPainterPath path;
            path.moveTo(1.5, 3.5);
            path.lineTo(6, 3.5);
            path.lineTo(7.5, 5);
            path.lineTo(14.5, 5);
            path.lineTo(14.5, 13);
            path.lineTo(1.5, 13);
            path.closeSubpath();
            return path;
        }());
        break;
    case Glyph::File:
        file_outline();
        break;
    case Glyph::Patch: // a file with two boxes and a wire
        file_outline();
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawRect(QRectF(5, 6.5, 3, 2));
        p.drawRect(QRectF(7.5, 11, 3, 2));
        p.setPen(QPen(ink, 1));
        p.drawLine(QPointF(6, 8.5), QPointF(6, 10));
        p.drawLine(QPointF(6, 10), QPointF(8.5, 10));
        p.drawLine(QPointF(8.5, 10), QPointF(8.5, 11));
        break;
    case Glyph::Home:
        p.drawPolyline(QPolygonF({{1.5, 8}, {8, 2}, {14.5, 8}}));
        p.drawPolyline(QPolygonF({{3.5, 6.5}, {3.5, 14}, {12.5, 14}, {12.5, 6.5}}));
        p.drawRect(QRectF(6.5, 10, 3, 4));
        break;
    case Glyph::Drive:
        p.drawRoundedRect(QRectF(1.5, 4.5, 13, 7), 1.5, 1.5);
        p.setBrush(ink);
        p.drawEllipse(QPointF(11.5, 8), 0.9, 0.9);
        break;
    case Glyph::Root: // a disc: the whole file system
        p.drawEllipse(QPointF(8, 8), 6, 6);
        p.drawEllipse(QPointF(8, 8), 1.6, 1.6);
        break;
    case Glyph::Back:
    case Glyph::Forward: {
        const qreal d = g == Glyph::Back ? -1 : 1;
        p.drawLine(QPointF(8 - 5 * d, 8), QPointF(8 + 5 * d, 8));
        p.drawPolyline(QPolygonF({{8, 3.5}, {8 + 5 * d, 8}, {8, 12.5}}));
        break;
    }
    case Glyph::Up: // an arrow up out of a folder
        p.drawLine(QPointF(8, 13.5), QPointF(8, 3));
        p.drawPolyline(QPolygonF({{4, 7}, {8, 3}, {12, 7}}));
        p.drawLine(QPointF(3, 13.5), QPointF(13, 13.5));
        break;
    case Glyph::Reload:
        p.drawArc(QRectF(2.5, 2.5, 11, 11), 60 * 16, 290 * 16);
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF({{9.5, 1}, {13.8, 3.2}, {10, 6.2}}));
        break;
    case Glyph::Bookmark:
        p.drawPolygon(QPolygonF({{4, 1.5}, {12, 1.5}, {12, 14.5}, {8, 11}, {4, 14.5}}));
        break;
    case Glyph::Search:
        p.drawEllipse(QPointF(6.5, 6.5), 4.5, 4.5);
        p.drawLine(QPointF(10, 10), QPointF(14.5, 14.5));
        break;
    case Glyph::NewFolder: // a folder outline with a plus
        p.drawPolygon(
            QPolygonF({{1.5, 3.5}, {6, 3.5}, {7.5, 5}, {14.5, 5}, {14.5, 13}, {1.5, 13}}));
        p.drawLine(QPointF(8, 6.8), QPointF(8, 11.2));
        p.drawLine(QPointF(5.8, 9), QPointF(10.2, 9));
        break;
    }
    p.end();
    return QIcon(pm);
}
} // namespace

FileDialog::FileDialog(client::Session &session, bool saving, QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
    , s_(&session)
    , saving_(saving)
    , title_(new QLabel(saving ? QStringLiteral("Save as") : QStringLiteral("Open"), this))
    , back_button_(new QToolButton(this))
    , forward_button_(new QToolButton(this))
    , up_button_(new QToolButton(this))
    , reload_button_(new QToolButton(this))
    , new_dir_button_(new QToolButton(this))
    , new_dir_(new QLineEdit(this))
    , path_(new QLineEdit(this))
    , search_(new QLineEdit(this))
    , bookmarks_list_(nullptr)
    , system_(nullptr)
    , volumes_(nullptr)
    , recent_(nullptr)
    , files_(new QTreeWidget(this))
    , name_(new QLineEdit(this))
    , filter_(new QComboBox(this))
    , preview_(new PatchPreview(this))
    , caption_(new QLabel(this))
{
    setObjectName(QStringLiteral("filedialog"));
    setAttribute(Qt::WA_StyledBackground, true);
    setWindowTitle(title_->text());
    resize(1180, 680);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(10, 6, 10, 10);
    lay->setSpacing(6);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    title_->setCursor(Qt::SizeAllCursor);
    title_->installEventFilter(this); // the window has no frame: it is dragged by its title
    auto *head = new QHBoxLayout();
    head->addWidget(title_, 1);
    // X-48: whose files, the engine's machine or this one (shown by allow_local)
    engine_tab_ = new QPushButton(QStringLiteral("Engine"), this);
    local_tab_ = new QPushButton(QStringLiteral("This computer"), this);
    for (QPushButton *b : {engine_tab_, local_tab_}) {
        b->setObjectName(QStringLiteral("tab"));
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->hide();
        head->addWidget(b);
    }
    engine_tab_->setToolTip(QStringLiteral("The files of the machine the engine runs on"));
    local_tab_->setToolTip(QStringLiteral("The files of this computer"));
    engine_tab_->setChecked(true);
    connect(engine_tab_, &QPushButton::clicked, this, [this] { set_local(false); });
    connect(local_tab_, &QPushButton::clicked, this, [this] { set_local(true); });
    lay->addLayout(head);

    auto *body = new QHBoxLayout();
    body->setSpacing(10);
    // the sections on the left
    auto *side = new QWidget(this);
    side->setFixedWidth(220);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->setSpacing(4);
    auto *add = new QPushButton(QStringLiteral("Add Bookmark"), side);
    add->setObjectName(QStringLiteral("plain"));
    add_bookmark_button_ = add;
    connect(add, &QPushButton::clicked, this, [this] { add_bookmark(); });
    bookmarks_list_ = section(sl, QStringLiteral("Bookmarks"), add);
    bookmarks_list_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(bookmarks_list_, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &at) {
                QListWidgetItem *i = bookmarks_list_->itemAt(at);
                if (!i)
                    return;
                QMenu menu(this);
                menu.addAction(QStringLiteral("Remove bookmark"), this, [this, i] {
                    std::erase(bookmarks_, i->data(Qt::UserRole).toString().toStdString());
                    fill_bookmarks();
                });
                menu.exec(bookmarks_list_->viewport()->mapToGlobal(at));
            });
    system_ = section(sl, QStringLiteral("System"));
    volumes_ = section(sl, QStringLiteral("Volumes"));
    recent_ = section(sl, QStringLiteral("Recent"));
    sl->addStretch(1);
    body->addWidget(side);

    // the bar, the list and the picture
    auto *main = new QVBoxLayout();
    auto *bar = new QHBoxLayout();
    bar->setSpacing(4);
    const struct
    {
        QToolButton *b;
        const char *tip;
    } buttons[] = {{back_button_, "Back"},
                   {forward_button_, "Forward"},
                   {up_button_, "Parent folder"},
                   {reload_button_, "Reload"},
                   {new_dir_button_, "Create a folder here"}};
    for (const auto &b : buttons) {
        b.b->setToolTip(QString::fromLatin1(b.tip));
        b.b->setObjectName(QStringLiteral("nav"));
        b.b->setFixedSize(30, 26);
        b.b->setIconSize({16, 16});
        bar->addWidget(b.b);
    }
    connect(back_button_, &QToolButton::clicked, this, [this] {
        if (back_.empty())
            return;
        forward_.push_back(dir_);
        const QString d = back_.back();
        back_.pop_back();
        visit(d, false);
    });
    connect(forward_button_, &QToolButton::clicked, this, [this] {
        if (forward_.empty())
            return;
        back_.push_back(dir_);
        const QString d = forward_.back();
        forward_.pop_back();
        visit(d, false);
    });
    connect(up_button_, &QToolButton::clicked, this, [this] {
        const QString up = q(parent_dir(dir_.toStdString()));
        if (up != dir_)
            go_to(up.isEmpty() ? QStringLiteral(".") : up);
    });
    connect(reload_button_, &QToolButton::clicked, this, [this] { visit(dir_, false); });
    // a new folder: its name typed in a field beside the button, Enter makes it and goes in
    new_dir_button_->setVisible(saving);
    new_dir_->setObjectName(QStringLiteral("field"));
    new_dir_->setPlaceholderText(QStringLiteral("new folder name"));
    new_dir_->hide();
    new_dir_->installEventFilter(this); // Enter and Esc are the field's, not the dialog's
    connect(new_dir_button_, &QToolButton::clicked, this, [this] {
        new_dir_->setVisible(!new_dir_->isVisible());
        if (new_dir_->isVisible()) {
            new_dir_->clear();
            new_dir_->setFocus();
        }
    });
    bar->addWidget(new_dir_, 1);
    bar->addSpacing(6);
    path_->setObjectName(QStringLiteral("field"));
    search_->setObjectName(QStringLiteral("field"));
    name_->setObjectName(QStringLiteral("field"));
    files_->setObjectName(QStringLiteral("files"));
    files_->setAlternatingRowColors(true);
    files_->setIconSize({16, 16});
    bar->addWidget(path_, 3);
    connect(path_, &QLineEdit::returnPressed, this, [this] { type_path(); });
    search_->setPlaceholderText(QStringLiteral("Search"));
    search_action_ = search_->addAction(glyph(Glyph::Search, ink_), QLineEdit::LeadingPosition);
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, [this] { fill_files(); });
    bar->addWidget(search_, 1);
    filter_->addItems({QStringLiteral("All files"), QStringLiteral("Patches (*.hyp)")});
    connect(filter_, &QComboBox::currentIndexChanged, this, [this](int) { fill_files(); });
    bar->addWidget(filter_);
    main->addLayout(bar);

    auto *split = new QSplitter(Qt::Horizontal, this);
    files_->setColumnCount(3);
    files_->setHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Date Modified"), QStringLiteral("Size")});
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->setAllColumnsShowFocus(true);
    files_->setSortingEnabled(true);
    files_->sortByColumn(0, Qt::AscendingOrder);
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    files_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    // Enter on a row: into a folder, or open the file; never the dialog's default button too
    files_->installEventFilter(this);
    connect(files_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *i, int) { activate(i); });
    connect(files_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem *i, int) { activate(i); });
    connect(files_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *i, QTreeWidgetItem *) { show_preview(i); });
    split->addWidget(files_);
    auto *right = new QWidget(split);
    preview_box_ = right;
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(preview_, 1);
    caption_->setObjectName(QStringLiteral("weak"));
    caption_->setWordWrap(true);
    rl->addWidget(caption_);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    main->addWidget(split, 1);

    // the name and the buttons
    auto *bottom = new QHBoxLayout();
    name_->setPlaceholderText(saving ? QStringLiteral("file name (.hyp)") : QString());
    bottom->addWidget(name_, 1);
    auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
    cancel->setObjectName(QStringLiteral("plain"));
    auto *ok = new QPushButton(saving ? QStringLiteral("Save") : QStringLiteral("Open"), this);
    ok_ = ok;
    ok->setObjectName(QStringLiteral("accent"));
    ok->setDefault(true);
    for (QPushButton *b : {cancel, ok})
        b->setMinimumWidth(130);
    bottom->addWidget(cancel);
    bottom->addWidget(ok);
    main->addLayout(bottom);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [this] { accept_name(); });
    connect(name_, &QLineEdit::returnPressed, this, [this] { accept_name(); });
    body->addLayout(main, 1);
    lay->addLayout(body, 1);

    for (QListWidget *l : {bookmarks_list_, system_, volumes_, recent_})
        connect(l, &QListWidget::itemClicked, this,
                [this](QListWidgetItem *i) { go_to(i->data(Qt::UserRole).toString()); });
    // the engine's working folder: by its absolute path once the engine has said it (X-33)
    go_to(QStringLiteral("."));
    s_->ask_places();
    fill_bookmarks();
    fill_places();
    fill_recent();
}

QListWidget *FileDialog::section(QVBoxLayout *into, const QString &title, QWidget *extra)
{
    // a section, as a panel of Blender: its title bar (a click folds it), what goes above the
    // list, the list in a darker inset
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("sidepanel"));
    auto *pl = new QVBoxLayout(panel);
    pl->setContentsMargins(6, 4, 6, 6);
    pl->setSpacing(4);
    auto *head = new QToolButton(panel);
    head->setText(title);
    head->setCheckable(true);
    head->setChecked(true);
    head->setArrowType(Qt::DownArrow);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setObjectName(QStringLiteral("section"));
    head->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    pl->addWidget(head);
    if (extra) {
        extra->setParent(panel);
        pl->addWidget(extra);
    }
    auto *list = new QListWidget(panel);
    list->setObjectName(QStringLiteral("places"));
    list->setFrameShape(QFrame::NoFrame);
    list->setIconSize({16, 16});
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pl->addWidget(list);
    into->addWidget(panel);
    connect(head, &QToolButton::toggled, this, [head, list, extra](bool open) {
        head->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        list->setVisible(open);
        if (extra)
            extra->setVisible(open);
    });
    return list;
}

namespace {
/// A list of places as tall as its rows (the side scrolls as a whole, not each list).
void fit_rows(QListWidget *l)
{
    l->setFixedHeight(std::max(1, l->count()) * 22 + 4);
}
} // namespace

void FileDialog::set_look(const editor::Look &look)
{
    preview_->set_look(look);
    const auto col = [](editor::Rgba x) { return QColor(x.r, x.g, x.b); };
    ink_ = col(look.text);
    dim_ = col(look.dim);
    // the shades of Blender's file browser, from the theme: the window, the panels a step
    // lighter, the insets and fields a step darker, the buttons lighter still
    const QColor window = col(look.panel), deep = col(look.bg);
    const bool dark = window.lightness() < 128;
    const QColor panel = dark ? window.lighter(118) : window.darker(104);
    const QColor button = dark ? window.lighter(150) : window.darker(112);
    const QColor field = dark ? deep.lighter(110) : deep;
    const QColor stripe = dark ? deep.lighter(118) : deep.darker(103);
    const QColor chosen = dark ? window.lighter(190) : window.darker(125);
    const QColor accent(71, 114, 179); // Blender's blue for the one button that does it
    const auto c = [](const QColor &q) { return q.name(); };
    setStyleSheet(
        QStringLiteral(
            "#filedialog { background: %1; border: 1px solid %9; }"
            "#filedialog QLabel { background: transparent; }"
            "QFrame#sidepanel { background: %2; border-radius: 5px; }"
            "QToolButton#section { border: none; background: transparent; color: %6; "
            "font-weight: bold; text-align: left; padding: 1px 0; }"
            "QListWidget#places { background: %4; border-radius: 4px; outline: none; "
            "padding: 2px; }"
            "QListWidget#places::item { padding: 2px 4px; color: %6; border-radius: 3px; }"
            "QListWidget#places::item:selected { background: %8; color: %6; }"
            "QListWidget#places::item:hover { background: %5; }"
            "QToolButton#nav { background: %3; border: none; border-radius: 4px; }"
            "QToolButton#nav:hover { background: %8; }"
            "QToolButton#nav:disabled { background: %2; }"
            "QLineEdit#field { background: %4; color: %6; border: 1px solid %9; "
            "border-radius: 4px; padding: 3px 6px; }"
            "QLineEdit#field:focus { border: 1px solid %7; }"
            "QComboBox { background: %3; border: none; border-radius: 4px; padding: 3px 8px; }"
            "QTreeWidget#files { background: %4; alternate-background-color: %5; border: none; "
            "border-radius: 4px; outline: none; color: %6; }"
            "QTreeWidget#files::item { padding: 2px 4px; border: none; }"
            "QTreeWidget#files::item:selected { background: %8; color: %6; }"
            "QHeaderView::section { background: %2; color: %6; border: none; "
            "border-right: 1px solid %1; padding: 4px 8px; }"
            "QPushButton#plain { background: %3; color: %6; border: none; border-radius: 4px; "
            "padding: 5px 12px; }"
            "QPushButton#plain:hover { background: %8; }"
            "QPushButton#accent { background: %7; color: white; border: none; "
            "border-radius: 4px; padding: 5px 12px; }"
            "QPushButton#tab { background: %3; color: %6; border: none; padding: 4px 12px; "
            "border-radius: 4px; }"
            "QPushButton#tab:checked { background: %7; color: white; }"
            "QSplitter::handle { background: %1; }")
            .arg(c(window), c(panel), c(button), c(field), c(stripe), c(ink_), c(accent), c(chosen),
                 c(col(look.rule))));
    // the icons in the ink of the theme
    back_button_->setIcon(glyph(Glyph::Back, ink_));
    forward_button_->setIcon(glyph(Glyph::Forward, ink_));
    up_button_->setIcon(glyph(Glyph::Up, ink_));
    reload_button_->setIcon(glyph(Glyph::Reload, ink_));
    new_dir_button_->setIcon(glyph(Glyph::NewFolder, ink_));
    if (add_bookmark_button_)
        add_bookmark_button_->setIcon(glyph(Glyph::Bookmark, ink_));
    if (search_action_)
        search_action_->setIcon(glyph(Glyph::Search, dim_));
    fill_bookmarks();
    fill_recent();
    if (places_shown_ || !s_->places) {
        const QString keep = dir_;
        fill_places();
        if (dir_ != keep)
            dir_ = keep;
    }
    shown_dir_ = QStringLiteral("\x01"); // the rows again, with the new icons
    fill_files();
}

QString FileDialog::absolute(const QString &dir) const
{
    if (dir.startsWith(QLatin1Char('/')))
        return dir;
    if (local_)
        return QDir(dir).absolutePath();
    const QString root = s_->places ? q(s_->places->root) : QString();
    if (dir.isEmpty() || dir == QStringLiteral("."))
        return root.isEmpty() ? QStringLiteral(".") : root;
    return root.isEmpty() ? dir : q(join_path(root.toStdString(), dir.toStdString()));
}

void FileDialog::type_path()
{
    // any path of the engine's machine: an absolute one as it is, a relative one from here
    QString t = path_->text().trimmed();
    if (t.isEmpty())
        return;
    if (!t.startsWith(QLatin1Char('/')))
        t = q(join_path(absolute(dir_).toStdString(), t.toStdString()));
    while (t.size() > 1 && t.endsWith(QLatin1Char('/')))
        t.chop(1);
    go_to(t);
}

void FileDialog::set_bookmarks(std::vector<std::string> b)
{
    bookmarks_ = std::move(b);
    fill_bookmarks();
}

void FileDialog::start_in(const QString &dir)
{
    if (dir.isEmpty())
        return;
    started_elsewhere_ = true;
    back_.clear();
    visit(dir, false);
}

void FileDialog::set_recent(std::vector<std::string> r, std::vector<std::string> local)
{
    recent_dirs_ = std::move(r);
    recent_local_dirs_ = std::move(local);
    fill_recent();
}

void FileDialog::start_at_last()
{
    QString engine, here;
    for (const std::string &d : recent_dirs_)
        if (d.starts_with('/')) {
            engine = q(d);
            break;
        }
    for (const std::string &d : recent_local_dirs_)
        if (QFileInfo(q(d)).isDir()) { // a folder of this computer that has gone is skipped
            here = q(d);
            break;
        }
    if (local_) {
        if (!engine.isEmpty())
            engine_dir_ = engine;
        start_in(here);
    } else {
        if (!here.isEmpty())
            local_dir_ = here;
        start_in(engine);
    }
}

void FileDialog::add_bookmark()
{
    const std::string d = absolute(dir_).toStdString();
    if (std::ranges::find(bookmarks_, d) == bookmarks_.end()) {
        bookmarks_.push_back(d);
        fill_bookmarks();
    }
}

void FileDialog::fill_bookmarks()
{
    bookmarks_list_->clear();
    for (const std::string &b : bookmarks_) {
        const QString d = q(b);
        auto *i = new QListWidgetItem(
            glyph(Glyph::Bookmark, ink_),
            d == QStringLiteral("/") ? d : d.section(QLatin1Char('/'), -1), bookmarks_list_);
        i->setToolTip(absolute(d));
        i->setData(Qt::UserRole, d);
    }
    fit_rows(bookmarks_list_);
}

void FileDialog::fill_recent()
{
    recent_->clear();
    for (const std::string &r : local_ ? recent_local_dirs_ : recent_dirs_) {
        const QString d = q(r);
        auto *i = new QListWidgetItem(
            glyph(Glyph::Folder, ink_),
            d == QStringLiteral("/") ? d : d.section(QLatin1Char('/'), -1), recent_);
        i->setToolTip(absolute(d));
        i->setData(Qt::UserRole, d);
    }
    fit_rows(recent_);
}

void FileDialog::fill_places()
{
    system_->clear();
    volumes_->clear();
    const auto add = [this](QListWidget *l, Glyph icon, const QString &name, const QString &path) {
        auto *i = new QListWidgetItem(glyph(icon, ink_), name, l);
        i->setToolTip(path);
        i->setData(Qt::UserRole, path);
    };
    if (local_) { // this machine: home, the root, the volumes mounted for the user
        add(system_, Glyph::Home, QStringLiteral("Home"), QDir::homePath());
        add(system_, Glyph::Root, QStringLiteral("/"), QStringLiteral("/"));
        for (const QStorageInfo &v : QStorageInfo::mountedVolumes()) {
            const QString at = v.rootPath();
            if (at.startsWith(QStringLiteral("/media/")) ||
                at.startsWith(QStringLiteral("/run/media/")) ||
                at.startsWith(QStringLiteral("/mnt/")))
                add(volumes_, Glyph::Drive, at.section(QLatin1Char('/'), -1), at);
        }
    } else if (!s_->places) { // an engine without X-33: its working folder only
        add(system_, Glyph::Folder, QStringLiteral("Work folder"), QStringLiteral("."));
    } else {
        const QString root = q(s_->places->root);
        add(system_, Glyph::Folder,
            QStringLiteral("Work folder (%1)").arg(root.section(QLatin1Char('/'), -1)), root);
        for (const protocol::res::Place &p : s_->places->places)
            if (p.section == "system")
                add(system_, p.name == "Home" ? Glyph::Home : Glyph::Root, q(p.name), q(p.path));
            else
                add(volumes_, Glyph::Drive, q(p.name), q(p.path));
        places_shown_ = true;
        if (dir_ == QStringLiteral(".") && !started_elsewhere_) // the start by its absolute path
            visit(root, false);
    }
    fit_rows(system_);
    fit_rows(volumes_);
    volumes_->setVisible(volumes_->count() > 0);
}

bool FileDialog::eventFilter(QObject *o, QEvent *e)
{
    if (o == new_dir_ && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(e)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            make_dir(new_dir_->text());
            return true;
        }
        if (key == Qt::Key_Escape) {
            new_dir_->hide();
            files_->setFocus();
            return true;
        }
    }
    if (o == files_ && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(e)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (files_->currentItem())
                activate(files_->currentItem());
            else
                accept_name();
            return true;
        }
    }
    if (o == title_) { // the window has no frame: it is dragged by its title
        if (e->type() == QEvent::MouseButtonPress) {
            dragging_ = true;
            drag_from_ = static_cast<QMouseEvent *>(e)->globalPosition().toPoint() - pos();
            return true;
        }
        if (e->type() == QEvent::MouseMove && dragging_) {
            move(static_cast<QMouseEvent *>(e)->globalPosition().toPoint() - drag_from_);
            return true;
        }
        if (e->type() == QEvent::MouseButtonRelease) {
            dragging_ = false;
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}

void FileDialog::go_to(const QString &dir)
{
    visit(dir, true);
}

void FileDialog::visit(const QString &dir, bool record)
{
    if (record && dir != dir_) {
        back_.push_back(dir_);
        forward_.clear();
    }
    dir_ = dir.isEmpty() ? QStringLiteral(".") : dir;
    path_->setText(absolute(dir_));
    back_button_->setEnabled(!back_.empty());
    forward_button_->setEnabled(!forward_.empty());
    up_button_->setEnabled(dir_ != QStringLiteral("/"));
    shown_dir_ = QStringLiteral("\x01"); // anything: the list is made again when the answer comes
    if (local_) {
        local_dir_ = dir_;
        local_dirs_.insert_or_assign(dir_.toStdString(), list_local(dir_));
    } else {
        engine_dir_ = dir_;
        s_->dirs.erase(dir_.toStdString());
        s_->ask_dir(dir_.toStdString());
    }
    fill_files();
}

void FileDialog::fill_files()
{
    const std::string key = dir_.toStdString();
    std::vector<protocol::res::DirEntry> entries;
    if (local_) {
        const auto it = local_dirs_.find(key);
        if (it == local_dirs_.end())
            return;
        entries = it->second;
    } else if (const auto it = s_->dirs.find(key); it != s_->dirs.end())
        entries = it->second;
    else if (const auto old = s_->listings.find(key); old != s_->listings.end())
        for (const protocol::FileEntry &f : old->second) // an engine without X-32
            entries.push_back({f.name, f.is_dir, 0, 0});
    else
        return;
    if (shown_dir_ == dir_ && shown_ == entries && shown_filter_ == filter_->currentIndex() &&
        shown_search_ == search_->text())
        return; // nothing new: the cursor stays where it is
    shown_dir_ = dir_;
    shown_ = entries;
    shown_filter_ = filter_->currentIndex();
    shown_search_ = search_->text();
    files_->setSortingEnabled(false);
    files_->clear();
    const bool only_patches = filter_->currentIndex() == 1;
    const QString needle = search_->text().trimmed();
    const QIcon folder = glyph(Glyph::Folder, ink_), file = glyph(Glyph::File, dim_),
                patch = glyph(Glyph::Patch, ink_);
    for (const protocol::res::DirEntry &e : entries) {
        const QString name = q(e.name);
        if (only_patches && !e.is_dir && !wanted(name))
            continue;
        if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive))
            continue;
        auto *item = new FileItem(files_);
        item->folder = e.is_dir;
        item->modified = e.modified;
        item->size = e.size;
        item->setIcon(0, e.is_dir                                         ? folder
                         : wanted(name) && ext_ == QStringLiteral(".hyp") ? patch
                                                                          : file);
        item->setText(0, name);
        item->setText(1, e.modified > 0 ? QDateTime::fromSecsSinceEpoch(e.modified)
                                              .toString(QStringLiteral("dd MMM yyyy HH:mm"))
                                        : QString());
        item->setText(2, e.is_dir ? QString() : size_text(e.size));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, e.is_dir);
        item->setData(0, Qt::UserRole + 1, q(join_path(dir_.toStdString(), e.name)));
        if (!e.is_dir && !wanted(name)) // a file that is not a patch: shown, not opened
            for (int c = 0; c < 3; ++c)
                item->setForeground(c, dim_);
    }
    files_->setSortingEnabled(true);
    for (int r = 0; r < files_->topLevelItemCount(); ++r) // the first patch is pictured at once
        if (wanted(files_->topLevelItem(r)->text(0)) && !saving_) {
            files_->setCurrentItem(files_->topLevelItem(r));
            break;
        }
}

void FileDialog::make_dir(const QString &typed)
{
    const QString name = typed.trimmed();
    const auto refuse = [this](const QString &why) {
        new_dir_->setToolTip(why);
        QToolTip::showText(new_dir_->mapToGlobal(QPoint(0, new_dir_->height())), why, new_dir_);
    };
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..") ||
        name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')))
        return refuse(QStringLiteral("a folder name, without / or \\"));
    const QString path = q(join_path(dir_.toStdString(), name.toStdString()));
    if (local_) {
        const QString full = absolute(path);
        if (QFileInfo::exists(full))
            return refuse(QStringLiteral("%1 is there already").arg(name));
        if (!QDir().mkdir(full))
            return refuse(QStringLiteral("cannot make %1").arg(full));
        made_dir(path);
        return;
    }
    if (!s_->make_dir(path.toStdString()))
        return refuse(QStringLiteral("this engine cannot make folders"));
    making_dir_ = path; // the answer comes through refresh()
}

void FileDialog::made_dir(const QString &path)
{
    new_dir_->hide();
    new_dir_->setToolTip(QString());
    go_to(path); // into it, to save there
    name_->setFocus();
}

void FileDialog::refresh()
{
    if (!making_dir_.isEmpty()) {
        const std::string key = making_dir_.toStdString();
        if (const auto it = s_->dir_makes.find(key); it != s_->dir_makes.end()) {
            const QString err = q(it->second);
            const QString path = std::exchange(making_dir_, QString());
            s_->dir_makes.erase(it);
            if (err.isEmpty())
                made_dir(path);
            else {
                const QString why = err.startsWith(QStringLiteral("exists:"))
                                        ? QStringLiteral("it is there already")
                                        : err;
                new_dir_->setToolTip(why);
                QToolTip::showText(new_dir_->mapToGlobal(QPoint(0, new_dir_->height())), why,
                                   new_dir_);
            }
        }
    }
    if (local_) {
        fill_files();
        return;
    }
    if (!places_shown_ && s_->places)
        fill_places();
    update_preview(); // the text of the patch under the cursor may have arrived
    fill_files();
    s_->files.reset();
}

void FileDialog::choose_folder(const QString &title)
{
    folder_mode_ = true;
    saving_ = false;
    title_->setText(title);
    setWindowTitle(title);
    ok_->setText(QStringLiteral("Choose"));
    new_dir_button_->show();     // a folder to choose may have to be made first
    filter_->setCurrentIndex(0); // every file, for the eyes: they are not taken
    filter_->hide();
    name_->clear();
    name_->setReadOnly(true);
    name_->setPlaceholderText(QStringLiteral("the folder that is open"));
    preview_box_->hide();
}

void FileDialog::show_preview(QTreeWidgetItem *item)
{
    if (folder_mode_) { // the name field says which folder the button takes
        name_->setText(item && item->data(0, Qt::UserRole).toBool() ? item->text(0) : QString());
        return;
    }
    preview_shown_.clear();
    if (!item || item->data(0, Qt::UserRole).toBool()) { // a folder: nothing to picture
        preview_->clear();
        caption_->clear();
        return;
    }
    const QString path = item->data(0, Qt::UserRole + 1).toString();
    name_->setText(path.section(QLatin1Char('/'), -1));
    if (!wanted(path) || ext_ != QStringLiteral(".hyp") || local_) {
        preview_->clear();
        caption_->setText(wanted(path) ? QString() : QStringLiteral("not a patch"));
        return;
    }
    preview_shown_ = path;
    s_->ask_patch(path.toStdString());
    update_preview();
}

void FileDialog::update_preview()
{
    if (preview_shown_.isEmpty())
        return;
    const auto it = s_->patch_texts.find(preview_shown_.toStdString());
    if (it == s_->patch_texts.end()) {
        preview_->set_patch(preview_shown_, {}); // "loading…"
        caption_->clear();
        return;
    }
    if (preview_->has_patch() && preview_name_ == preview_shown_)
        return;
    preview_name_ = preview_shown_;
    preview_->set_patch(preview_shown_, it->second);
    caption_->setText(preview_->caption());
}

void FileDialog::activate(QTreeWidgetItem *item)
{
    if (!item)
        return;
    const QString target = item->data(0, Qt::UserRole + 1).toString();
    if (item->data(0, Qt::UserRole).toBool()) {
        go_to(target);
        return;
    }
    if (folder_mode_)
        return; // a file is not a folder
    if (!saving_ && !wanted(target))
        return; // only a patch opens
    path_out_ = target;
    accept();
}

void FileDialog::accept_name()
{
    if (folder_mode_) { // the selected folder, else the one that is open
        const QTreeWidgetItem *item = files_->currentItem();
        const bool folder = item && item->isSelected() && item->data(0, Qt::UserRole).toBool();
        path_out_ = absolute(folder ? item->data(0, Qt::UserRole + 1).toString() : dir_);
        accept();
        return;
    }
    QString name = name_->text().trimmed();
    if (name.isEmpty()) {
        if (!saving_ && files_->currentItem())
            activate(files_->currentItem());
        return;
    }
    if (saving_ && !name.contains(QLatin1Char('.')))
        name += ext_; // the extension of the kind when none is given
    if (!saving_ && !wanted(name))
        return;
    path_out_ = q(join_path(dir_.toStdString(), name.toStdString()));
    accept();
}

bool FileDialog::wanted(const QString &name) const
{
    return ext_.isEmpty() || name.endsWith(ext_, Qt::CaseInsensitive);
}

void FileDialog::set_kind(const QString &label, const QString &ext)
{
    ext_ = ext;
    filter_->setItemText(1, label);
    filter_->setCurrentIndex(1);
    if (saving_)
        name_->setPlaceholderText(QStringLiteral("file name (%1)").arg(ext));
    if (ext != QStringLiteral(".hyp"))
        preview_box_->hide(); // only a patch has a picture
    shown_dir_ = QStringLiteral("\x01");
    fill_files();
}

void FileDialog::set_title(const QString &title)
{
    title_->setText(title);
    setWindowTitle(title);
}

void FileDialog::allow_local(bool start_local)
{
    engine_tab_->show();
    local_tab_->show();
    set_local(start_local);
}

void FileDialog::set_local(bool local)
{
    (local ? local_tab_ : engine_tab_)->setChecked(true);
    if (local == local_ && !(local && local_dir_.isEmpty()))
        return;
    local_ = local;
    // the bookmarks are the engine's; the recent folders are those of the side shown
    bookmarks_list_->parentWidget()->setVisible(!local);
    back_.clear();
    forward_.clear();
    fill_places();
    fill_recent();
    if (local)
        visit(local_dir_.isEmpty() ? QDir::homePath() : local_dir_, false);
    else
        visit(engine_dir_.isEmpty() ? QStringLiteral(".") : engine_dir_, false);
}

std::vector<protocol::res::DirEntry> FileDialog::list_local(const QString &dir) const
{
    std::vector<protocol::res::DirEntry> out;
    const QFileInfoList infos = QDir(dir).entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System, QDir::DirsFirst | QDir::Name);
    for (const QFileInfo &i : infos) {
        protocol::res::DirEntry e;
        e.name = i.fileName().toStdString();
        e.is_dir = i.isDir();
        e.size = e.is_dir ? 0 : static_cast<std::uint64_t>(i.size());
        e.modified = i.lastModified().toSecsSinceEpoch();
        out.push_back(std::move(e));
    }
    return out;
}

LockKeyDialog::LockKeyDialog(const QKeySequence &current,
                             std::function<QString(const QKeySequence &)> taken, QWidget *parent)
    : QDialog(parent)
    , taken_(std::move(taken))
{
    setWindowTitle(QStringLiteral("Lock key"));
    auto *root = new QVBoxLayout(this);
    root->addWidget(new QLabel(
        QStringLiteral("Press the key that locks and unlocks the patch and the panel:"), this));
    edit_ = new QKeySequenceEdit(current, this);
    edit_->setMaximumSequenceLength(1); // one combination, not a chord of several
    edit_->setClearButtonEnabled(true);
    root->addWidget(edit_);
    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("weak"));
    root->addWidget(problem_);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
            [this] { edit_->setKeySequence(QKeySequence(QStringLiteral("Ctrl+E"))); });
    root->addWidget(buttons);
    connect(edit_, &QKeySequenceEdit::keySequenceChanged, this, [this] { check(); });
    check();
    edit_->setFocus();
}

QKeySequence LockKeyDialog::key() const
{
    return edit_->keySequence();
}

void LockKeyDialog::check()
{
    QString why;
    const QKeySequence k = key();
    if (k.isEmpty())
        why = QStringLiteral("Press a key.");
    else if (k[0].key() == Qt::Key_Escape)
        why = QStringLiteral("Esc leaves Present and editors; choose another key.");
    else if (const QString owner = taken_ ? taken_(k) : QString(); !owner.isEmpty())
        why = QStringLiteral("Already used: %1.").arg(owner);
    problem_->setText(why);
    ok_->setEnabled(why.isEmpty());
}

// ------------------------------------------------------------------ settings

SettingsDialog::SettingsDialog(const editor::Settings &settings, client::Session *session,
                               const QString &lsp_server, QWidget *parent)
    : QDialog(parent)
    , settings_(settings)
    , session_(session)
{
    setWindowTitle(QStringLiteral("Settings"));
    resize(620, 440);
    auto *root = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    root->addWidget(tabs, 1);

    // --- the editor, on this machine
    auto *ed = new QWidget(tabs);
    auto *ef = new QFormLayout(ed);
    name_ = new QLineEdit(QString::fromStdString(settings.name), ed);
    name_->setObjectName(QStringLiteral("field"));
    name_->setPlaceholderText(QString::fromStdString(editor::Settings{}.client_name()));
    ef->addRow(QStringLiteral("Name"), name_);
    auto *name_note = new QLabel(QStringLiteral("what the engine and the others see; from the "
                                                "next connection"),
                                 ed);
    name_note->setObjectName(QStringLiteral("weak"));
    ef->addRow(QString(), name_note);
    theme_ = new QComboBox(ed);
    theme_->addItems({QStringLiteral("Dark"), QStringLiteral("Light"), QStringLiteral("System")});
    theme_->setCurrentText(QString::fromStdString(settings.theme));
    ef->addRow(QStringLiteral("Theme"), theme_);
    scale_ = new QComboBox(ed);
    for (const int pc : {75, 100, 125, 150, 175, 200})
        scale_->addItem(QStringLiteral("%1 %").arg(pc), pc);
    scale_->setCurrentIndex(
        std::max(0, scale_->findData(static_cast<int>(settings.scale * 100 + 0.5))));
    ef->addRow(QStringLiteral("Scale"), scale_);
    // completion: the engine's language server (X-34), the editor's own only when the engine
    // runs none; nothing to set here (owner, 2026-12-04)
    auto *lsp_note =
        new QLabel(QStringLiteral("Python is completed by the engine's language server; now: %1")
                       .arg(lsp_server.isEmpty() ? QStringLiteral("none started yet") : lsp_server),
                   ed);
    lsp_note->setObjectName(QStringLiteral("weak"));
    lsp_note->setWordWrap(true);
    ef->addRow(QStringLiteral("Completion"), lsp_note);
    tabs->addTab(ed, QStringLiteral("Editor"));

    // --- the engine, on its machine (X-35)
    auto *en = new QWidget(tabs);
    auto *nl = new QVBoxLayout(en);
    auto *nf = new QFormLayout();
    venv_ = new QLineEdit(en);
    venv_->setObjectName(QStringLiteral("field"));
    venv_->setPlaceholderText(QStringLiteral("a venv on the engine's machine: /home/me/venv"));
    auto *venv_row = new QHBoxLayout();
    venv_row->setSpacing(4);
    venv_row->addWidget(venv_, 1);
    venv_browse_ = new QPushButton(QStringLiteral("…"), en);
    venv_browse_->setObjectName(QStringLiteral("plain"));
    venv_browse_->setToolTip(QStringLiteral("Choose the venv's folder on the engine's machine"));
    venv_browse_->setAutoDefault(false);
    venv_browse_->setFixedWidth(32);
    venv_row->addWidget(venv_browse_);
    nf->addRow(QStringLiteral("Python venv"), venv_row);
    timeout_ = new QSpinBox(en);
    timeout_->setRange(0, 3600000);
    timeout_->setSingleStep(100);
    timeout_->setSuffix(QStringLiteral(" ms"));
    timeout_->setSpecialValueText(QStringLiteral("never"));
    nf->addRow(QStringLiteral("Python call timeout"), timeout_);
    engine_lsp_ = new QLineEdit(en);
    engine_lsp_->setObjectName(QStringLiteral("field"));
    engine_lsp_->setPlaceholderText(QStringLiteral("the venv's pylsp, pylsp, jedi-language-server, "
                                                   "python3 with jedi"));
    nf->addRow(QStringLiteral("Language server"), engine_lsp_);
    // folders of libraries and abstractions on the engine's machine, chosen in its file dialog
    libs_ = new QListWidget(en);
    libs_->setObjectName(QStringLiteral("places"));
    libs_->setSelectionMode(QAbstractItemView::SingleSelection);
    libs_->setFixedHeight(84);
    libs_->setToolTip(QStringLiteral("Searched after --lib and HYDRIDAE_LIB_PATH"));
    auto *libs_box = new QVBoxLayout();
    libs_box->setSpacing(4);
    libs_box->addWidget(libs_);
    auto *libs_buttons = new QHBoxLayout();
    lib_add_ = new QPushButton(QStringLiteral("Add…"), en);
    lib_remove_ = new QPushButton(QStringLiteral("Remove"), en);
    for (QPushButton *b : {lib_add_, lib_remove_}) {
        b->setObjectName(QStringLiteral("plain"));
        b->setAutoDefault(false);
        libs_buttons->addWidget(b);
    }
    libs_buttons->addStretch();
    libs_box->addLayout(libs_buttons);
    nf->addRow(QStringLiteral("Libraries"), libs_box);
    nl->addLayout(nf);
    engine_info_ = new QLabel(en);
    engine_info_->setObjectName(QStringLiteral("weak"));
    engine_info_->setWordWrap(true);
    engine_info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nl->addWidget(engine_info_);
    engine_state_ = new QLabel(en);
    engine_state_->setWordWrap(true);
    nl->addWidget(engine_state_);
    nl->addStretch();
    engine_apply_ = new QPushButton(QStringLiteral("Save on the engine"), en);
    engine_apply_->setObjectName(QStringLiteral("plain"));
    engine_apply_->setAutoDefault(false);
    nl->addWidget(engine_apply_, 0, Qt::AlignRight);
    connect(engine_apply_, &QPushButton::clicked, this, [this] { send_engine(); });
    connect(venv_browse_, &QPushButton::clicked, this, [this] {
        if (!browse_)
            return;
        const QString d =
            browse_(QStringLiteral("Choose the Python venv"), venv_->text().trimmed());
        if (!d.isEmpty()) {
            venv_->setText(d);
            update_engine_state();
        }
    });
    connect(lib_add_, &QPushButton::clicked, this, [this] {
        if (!browse_)
            return;
        const QListWidgetItem *cur = libs_->currentItem();
        const QString d =
            browse_(QStringLiteral("Add a library folder"), cur ? cur->text() : QString());
        if (!d.isEmpty() && libs_->findItems(d, Qt::MatchExactly).isEmpty()) {
            libs_->addItem(d);
            libs_->setCurrentRow(libs_->count() - 1);
            update_engine_state();
        }
    });
    connect(lib_remove_, &QPushButton::clicked, this, [this] {
        delete libs_->takeItem(libs_->currentRow());
        update_engine_state();
    });
    connect(libs_, &QListWidget::currentRowChanged, this, [this] { update_engine_state(); });
    for (QLineEdit *e : {venv_, engine_lsp_})
        connect(e, &QLineEdit::textEdited, this, [this] { update_engine_state(); });
    connect(timeout_, &QSpinBox::valueChanged, this, [this] { update_engine_state(); });
    tabs->addTab(en, QStringLiteral("Engine"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        send_engine(); // what changed on the engine's page goes too
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    for (QWidget *w : {static_cast<QWidget *>(venv_), static_cast<QWidget *>(timeout_),
                       static_cast<QWidget *>(engine_lsp_), static_cast<QWidget *>(libs_)})
        w->setEnabled(false); // until the engine has said its settings
    if (session_) {
        session_->engine_settings.reset();
        session_->engine_settings_error.reset();
        session_->ask_engine_settings();
        engine_info_->setText(QStringLiteral("Asking the engine…"));
    } else {
        engine_info_->setText(QStringLiteral("Not connected: the engine's settings are on its "
                                             "machine."));
    }
    update_engine_state();
}

editor::Settings SettingsDialog::settings() const
{
    editor::Settings s = settings_;
    s.name = name_->text().trimmed().toStdString();
    s.theme = theme_->currentText().toStdString();
    s.scale = scale_->currentData().toInt() / 100.0;
    return s;
}

void SettingsDialog::refresh()
{
    if (!session_)
        return;
    if (session_->engine_settings && session_->engine_settings != shown_) {
        const bool first = !shown_;
        if (first || sent_ || !engine_dirty()) // the user's edits are not overwritten
            fill_engine(*session_->engine_settings);
        else
            shown_ = session_->engine_settings;
        sent_ = false;
        update_engine_state();
    }
    if (session_->engine_settings_error != error_shown_) {
        error_shown_ = session_->engine_settings_error;
        sent_ = false;
        update_engine_state();
    }
}

void SettingsDialog::fill_engine(const protocol::res::EngineSettings &s)
{
    shown_ = s;
    venv_->setText(QString::fromStdString(s.settings.python_venv));
    timeout_->setValue(
        static_cast<int>(std::min<std::uint32_t>(s.settings.python_timeout_ms, 3600000)));
    engine_lsp_->setText(QString::fromStdString(s.settings.lsp_command));
    libs_->clear();
    for (const std::string &d : s.settings.lib_dirs)
        libs_->addItem(QString::fromStdString(d));
    for (QWidget *w : {static_cast<QWidget *>(venv_), static_cast<QWidget *>(timeout_),
                       static_cast<QWidget *>(engine_lsp_), static_cast<QWidget *>(libs_)})
        w->setEnabled(true);
    QStringList lines;
    lines << QStringLiteral("Settings file: %1").arg(QString::fromStdString(s.file));
    lines << (s.python.empty()
                  ? QStringLiteral("Python: not built in")
                  : QStringLiteral("Python: %1, venv %2")
                        .arg(QString::fromStdString(s.python),
                             s.venv.empty() ? QStringLiteral("none")
                                            : QStringLiteral("%1 (from %2)")
                                                  .arg(QString::fromStdString(s.venv),
                                                       QString::fromStdString(s.venv_from))));
    lines << QStringLiteral("Language server: %1")
                 .arg(s.lsp.empty() ? QStringLiteral("none found") : QString::fromStdString(s.lsp));
    for (const std::string &n : s.notes)
        lines << QStringLiteral("• %1").arg(QString::fromStdString(n));
    engine_info_->setText(lines.join(QLatin1Char('\n')));
}

void SettingsDialog::set_browse_folder(BrowseFolder f)
{
    browse_ = std::move(f);
    update_engine_state();
}

QStringList SettingsDialog::lib_dirs() const
{
    QStringList out;
    for (int i = 0; i < libs_->count(); ++i)
        out << libs_->item(i)->text();
    return out;
}

protocol::EngineSettings SettingsDialog::edited() const
{
    protocol::EngineSettings now{venv_->text().trimmed().toStdString(),
                                 static_cast<std::uint32_t>(timeout_->value()),
                                 engine_lsp_->text().trimmed().toStdString(),
                                 {}};
    for (const QString &d : lib_dirs())
        now.lib_dirs.push_back(d.toStdString());
    return now;
}

bool SettingsDialog::engine_dirty() const
{
    return shown_ && edited() != shown_->settings;
}

void SettingsDialog::update_engine_state()
{
    const bool can = session_ && session_->can_edit() && shown_;
    engine_apply_->setEnabled(can && engine_dirty() && !sent_);
    // folders are chosen in the engine's file dialog: connected, and the settings are here
    venv_browse_->setEnabled(can && browse_);
    lib_add_->setEnabled(can && browse_);
    lib_remove_->setEnabled(can && libs_->currentRow() >= 0);
    QString text;
    if (error_shown_)
        text = QStringLiteral("The engine refused: %1").arg(QString::fromStdString(*error_shown_));
    else if (sent_)
        text = QStringLiteral("Saving…");
    else if (shown_ && shown_->restart)
        text = QStringLiteral("Saved; it takes effect when hyd starts again.");
    else if (session_ && shown_ && !session_->can_edit())
        text = QStringLiteral("Only the client that holds the edit lock may change them.");
    engine_state_->setText(text);
}

void SettingsDialog::send_engine()
{
    if (!session_ || !session_->can_edit() || !engine_dirty() || sent_)
        return;
    session_->set_engine_settings(edited());
    sent_ = true;
    error_shown_.reset();
    session_->engine_settings_error.reset();
    update_engine_state();
}

} // namespace hy::editor_widgets
