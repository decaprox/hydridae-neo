#include "hy/editor_widgets/reference_window.hpp"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeySequence>
#include <QShortcut>
#include <QVBoxLayout>

#include "hy/editor_widgets/patch_view.hpp"

namespace hy::editor_widgets {

std::optional<std::string> system_clipboard_patch()
{
    const QClipboard *c = QGuiApplication::clipboard();
    if (!c)
        return std::nullopt;
    const QString text = c->text();
    if (!text.trimmed().startsWith(QLatin1Char('{')))
        return std::nullopt;
    std::string s = text.toStdString();
    if (!Patch::from_json_str(s))
        return std::nullopt;
    return s;
}

void put_on_system_clipboard(const client::Session &s, std::uint64_t &seen)
{
    if (s.clipboard_serial == seen || !s.clipboard)
        return;
    seen = s.clipboard_serial;
    if (QClipboard *c = QGuiApplication::clipboard())
        c->setText(QString::fromStdString(*s.clipboard));
}

ReferenceWindow::ReferenceWindow(Patch patch, const QString &path, std::vector<NodeDoc> types,
                                 client::NodeHints hints, editor::Theme theme, QWidget *parent)
    : QWidget(parent, Qt::Window)
{
    setAttribute(Qt::WA_DeleteOnClose);
    const QString name = patch.meta.name.empty() ? QFileInfo(path).completeBaseName()
                                                 : QString::fromStdString(patch.meta.name);
    setWindowTitle(QStringLiteral("%1 — for reference (read-only)").arg(name));
    transport_ = std::make_unique<client::ReferenceTransport>(std::move(patch), path.toStdString(),
                                                              std::move(types), std::move(hints));
    session_ = std::make_unique<client::Session>(*transport_, path.toStdString());
    session_->poll(); // the Welcome
    editor_ = std::make_unique<editor::Editor>(*session_);
    editor_->clipboard_text = system_clipboard_patch;
    view_ = new PatchView(*editor_, this);
    view_->set_theme(theme);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addWidget(view_);
    auto *close = new QShortcut(QKeySequence(QStringLiteral("Ctrl+W")), this);
    connect(close, &QShortcut::activated, this, &QWidget::close);
    resize(960, 640);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    timer_.start(30);
    view_->refresh();
    view_->setFocus();
}

ReferenceWindow::~ReferenceWindow()
{
    timer_.stop();
    delete view_; // before the editor it refers to
    view_ = nullptr;
}

void ReferenceWindow::set_theme(editor::Theme t)
{
    if (view_)
        view_->set_theme(t);
}

void ReferenceWindow::poll()
{
    session_->poll();
    put_on_system_clipboard(*session_, seen_clipboard_);
    if (session_->revision() != seen_revision_) {
        seen_revision_ = session_->revision();
        view_->refresh();
    }
}

} // namespace hy::editor_widgets
