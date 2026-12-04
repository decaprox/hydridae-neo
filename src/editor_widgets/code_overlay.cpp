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
    if (on_keyword()) { // the help of `def` or `for` is not what one wants here
        show_guide();
        return;
    }
    lsp_->hover(edit_->toPlainText(), c.blockNumber(), c.positionInBlock(),
                [self, view](QString text) {
                    if (self && view && self->doc_ == view)
                        self->show_doc(text);
                });
}

bool CodeOverlay::on_keyword() const
{
    if (!edit_)
        return false;
    QTextCursor c = edit_->textCursor();
    c.select(QTextCursor::WordUnderCursor);
    static const QStringList keywords = {
        "False", "None",     "True",  "and",    "as",   "assert", "async",  "await",    "break",
        "class", "continue", "def",   "del",    "elif", "else",   "except", "finally",  "for",
        "from",  "global",   "if",    "import", "in",   "is",     "lambda", "nonlocal", "not",
        "or",    "pass",     "raise", "return", "try",  "while",  "with",   "yield"};
    return keywords.contains(c.selectedText());
}

void CodeOverlay::show_doc(const QString &text)
{
    if (!doc_)
        return;
    if (text.isEmpty() && doc_->property("has_doc").toBool())
        return;           // the cursor left the name: the last docstring stays
    if (text.isEmpty()) { // nothing found yet: how Python works here
        show_guide();
        return;
    }
    doc_->setProperty("has_doc", true);
    doc_->setPlainText(text);
}

void CodeOverlay::show_guide()
{
    if (!doc_)
        return;
    doc_->setProperty("has_doc", false);
    const QString dim = qc(look_.dim).name(), ink = qc(look_.text).name();
    doc_->setHtml(
        QStringLiteral(
            "<div style='color:%1'>"
            "<p><b style='color:%2'>Python in Hydridae</b></p>"
            "<p><code style='color:%2'>def fire(x, y):</code><br>the parameters are the inlets: "
            "the first is hot (a message there calls <code>fire</code>), the others cold (they "
            "keep the last value)</p>"
            "<p><code style='color:%2'>return v</code> sends <code>v</code> from outlet 0; "
            "<code>None</code> sends nothing</p>"
            "<p><code style='color:%2'>emit(n, v)</code> sends from outlet <code>n</code> "
            "(<code>@out N</code>: N outlets)</p>"
            "<p><code style='color:%2'>setup()</code> runs once at the start, "
            "<code style='color:%2'>on_timer(token)</code> after "
            "<code style='color:%2'>schedule(ms, token)</code></p>"
            "<p><code style='color:%2'>state</code> a dict kept between calls; "
            "<code style='color:%2'>args</code>, <code style='color:%2'>attrs</code> the "
            "arguments and attributes of the node</p>"
            "<p><code style='color:%2'>post(…)</code>, <code>print(…)</code> write to the log, "
            "<code style='color:%2'>error(msg)</code> marks the node; "
            "<code style='color:%2'>now()</code> the logical time in seconds, "
            "<code style='color:%2'>inlet()</code> the inlet that fired</p>"
            "<p><code style='color:%2'>bang</code>, <code style='color:%2'>Quantity(v, "
            "unit)</code>, <code style='color:%2'>Waveform(samples, dt)</code> — the values of "
            "the patch; arrays come as NumPy arrays when NumPy is there</p>"
            "<p><code style='color:%2'>@async</code> runs the node on the Python thread, so a "
            "slow call does not hold the patch</p>"
            "<p>Packages come from the engine's venv (Settings → Engine). A node type of your own: "
            "a <code>.py</code> file in a library folder, a class "
            "<code style='color:%2'>@hydridae.node</code> over <code>hydridae.Node</code>.</p>"
            "<p>The docstring of a function or class under the cursor shows here.</p>"
            "</div>")
            .arg(dim, ink));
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
