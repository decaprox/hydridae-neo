#include "hy/editor_widgets/code_overlay.hpp"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QTextBrowser>
#include <QVBoxLayout>

#include "hy/editor_widgets/code_completer.hpp"
#include "hy/editor_widgets/python_highlighter.hpp"
#include "hy/editor_widgets/python_lsp.hpp"

namespace hy::editor_widgets {

namespace {
QColor qc(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}
} // namespace

CodeOverlay::CodeOverlay(QWidget *host)
    : QWidget(host)
    , frame_(new QWidget(this))
{
    setObjectName(QStringLiteral("codeoverlay"));
    frame_->setObjectName(QStringLiteral("codeframe"));
    frame_->setAttribute(Qt::WA_StyledBackground, true);
    host->installEventFilter(this); // it follows the size of the window
    doc_timer_.setSingleShot(true);
    doc_timer_.setInterval(250);
    connect(&doc_timer_, &QTimer::timeout, this, [this] { ask_doc(); });
    hide();
}

void CodeOverlay::set_look(const editor::Look &look)
{
    look_ = look;
    frame_->setStyleSheet(QStringLiteral("#codeframe { background: %1; border-top: 2px solid %2; "
                                         "border-bottom: 2px solid %2; }")
                              .arg(qc(look.panel).name(), qc(look.rule).name()));
    update();
}

void CodeOverlay::open(const QString &text, int cursor, bool python, PythonLsp *lsp)
{
    delete frame_->layout();
    qDeleteAll(frame_->findChildren<QWidget *>(Qt::FindDirectChildrenOnly));
    doc_ = nullptr;
    lsp_ = python ? lsp : nullptr;
    auto *lay = new QHBoxLayout(frame_);
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(12);
    edit_ = new QPlainTextEdit(frame_);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(13);
    edit_->setFont(mono);
    edit_->setPlainText(text);
    edit_->setTabStopDistance(4 * QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')));
    if (python) {
        new PythonHighlighter(edit_->document(), qc(look_.bg).lightness() < 128);
        if (lsp)
            (new CodeCompleter(edit_, lsp))->set_look(look_);
    }
    QTextCursor c = edit_->textCursor();
    c.setPosition(std::clamp(cursor, 0, static_cast<int>(text.size())));
    edit_->setTextCursor(c);
    edit_->installEventFilter(this);
    lay->addWidget(edit_, 3);
    if (lsp_) { // the docstring of what is under the cursor, on the right
        doc_ = new QTextBrowser(frame_);
        doc_->setObjectName(QStringLiteral("codedoc"));
        doc_->setFrameShape(QFrame::NoFrame);
        doc_->setOpenLinks(false);
        QFont small = mono;
        small.setPixelSize(12);
        doc_->setFont(small);
        doc_->setStyleSheet(
            QStringLiteral("#codedoc { background: %1; color: %2; border-left: 1px "
                           "solid %3; padding-left: 8px; }")
                .arg(qc(look_.panel).name(), qc(look_.text).name(), qc(look_.border).name()));
        lay->addWidget(doc_, 2);
        show_doc({});
        connect(edit_, &QPlainTextEdit::cursorPositionChanged, this,
                [this] { doc_timer_.start(); });
        doc_timer_.start();
    }
    place();
    show();
    raise();
    edit_->setFocus();
}

void CodeOverlay::ask_doc()
{
    if (!doc_ || !lsp_ || !edit_ || !isVisible())
        return;
    const QTextCursor c = edit_->textCursor();
    QPointer<CodeOverlay> self(this);
    QPointer<QTextBrowser> view(doc_);
    lsp_->hover(edit_->toPlainText(), c.blockNumber(), c.positionInBlock(),
                [self, view](QString text) {
                    if (self && view && self->doc_ == view)
                        self->show_doc(text);
                });
}

void CodeOverlay::show_doc(const QString &text)
{
    if (!doc_)
        return;
    if (text.isEmpty() && doc_->property("has_doc").toBool())
        return; // the cursor left the name: the last docstring stays
    doc_->setProperty("has_doc", !text.isEmpty());
    if (text.isEmpty()) { // nothing to say: what the column is for, dim
        doc_->setHtml(QStringLiteral("<p style='color:%1'>The docstring of the function or class "
                                     "under the cursor shows here.</p>")
                          .arg(qc(look_.dim).name()));
        return;
    }
    doc_->setPlainText(text);
}

void CodeOverlay::close_back()
{
    if (!isVisible() || !edit_)
        return;
    hide();
    if (on_close)
        on_close(edit_->toPlainText(), edit_->textCursor().position());
}

void CodeOverlay::place()
{
    if (!parentWidget())
        return;
    setGeometry(parentWidget()->rect());
    const QSize s = size();
    const int w = std::max(420, s.width() * 7 / 10), h = std::max(300, s.height() * 3 / 4);
    frame_->setGeometry((s.width() - std::min(w, s.width())) / 2,
                        (s.height() - std::min(h, s.height())) / 2, std::min(w, s.width()),
                        std::min(h, s.height()));
}

void CodeOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    QColor dim = qc(look_.bg);
    dim.setAlpha(170); // the window behind shows through, darker
    p.fillRect(rect(), dim);
}

void CodeOverlay::mousePressEvent(QMouseEvent *e)
{
    e->accept();
    close_back(); // the click was outside the frame (the frame takes its own)
}

void CodeOverlay::resizeEvent(QResizeEvent *)
{
    place();
}

bool CodeOverlay::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && e->type() == QEvent::Resize && isVisible())
        place();
    if (o == edit_ && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (k->key() == Qt::Key_Escape) {
            close_back();
            return true;
        }
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) &&
            k->modifiers().testFlag(Qt::ControlModifier)) {
            if (on_apply)
                on_apply(edit_->toPlainText());
            return true;
        }
    }
    return false;
}

} // namespace hy::editor_widgets
