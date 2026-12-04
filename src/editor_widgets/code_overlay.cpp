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
        new PythonIndent(edit_); // before the completion: its list takes the keys first
        if (lsp)
            (new CodeCompleter(edit_, lsp))->set_look(look_);
    }
    QTextCursor c = edit_->textCursor();
    c.setPosition(std::clamp(cursor, 0, static_cast<int>(text.size())));
    edit_->setTextCursor(c);
    edit_->installEventFilter(this);
    lay->addWidget(edit_, 5);
    if (lsp_) { // the docstring of what is under the cursor, on the right
        doc_ = new QTextBrowser(frame_);
        doc_->setObjectName(QStringLiteral("codedoc"));
        doc_->setFrameShape(QFrame::NoFrame);
        doc_->setOpenLinks(false);
        QFont small = mono;
        small.setPixelSize(11);
        doc_->setFont(small);
        doc_->setStyleSheet(
            QStringLiteral("#codedoc { background: %1; color: %2; border-left: 1px "
                           "solid %3; padding-left: 8px; }")
                .arg(qc(look_.panel).name(), qc(look_.text).name(), qc(look_.border).name()));
        lay->addWidget(doc_, 4);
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
    // dense, so that it fits the column without scrolling: a heading, an example, then a line for
    // each thing a node can do
    doc_->setHtml(
        QStringLiteral(
            "<style>p{margin:0 0 5px 0} code{color:%2} pre{margin:2px 0 6px 0;color:%2} "
            "b{color:%2}</style><div style='color:%1'>"
            "<p><b>Python in Hydridae</b></p>"
            "<pre>def setup(): state['n'] = 0\ndef fire(x, k=2):\n    state['n'] += 1\n"
            "    return x * k</pre>"
            "<p><b>Inlets</b> — the parameters of <code>fire</code>: the first hot (a message "
            "calls it), the others cold (they keep the last value; one with a default may stay "
            "unconnected).</p>"
            "<p><b>Outlets</b> — <code>return v</code> sends from outlet 0 (<code>None</code>: "
            "nothing); <code>emit(n, v)</code> from outlet <code>n</code>, any number of times; "
            "<code>@out N</code>: N outlets.</p>"
            "<p><b>Time</b> — <code>setup()</code> once at the start; <code>schedule(ms, "
            "token)</code> calls <code>on_timer(token)</code> later; <code>now()</code> logical "
            "time, s; <code>inlet()</code> the inlet that fired.</p>"
            "<p><b>Data</b> — <code>state</code> a dict kept between calls; <code>args</code>, "
            "<code>attrs</code> the arguments and @attributes of the box.</p>"
            "<p><b>Values</b> — numbers, strings, lists, dicts, <code>bang</code>, "
            "<code>Quantity(v, unit)</code>, <code>Waveform(samples, dt)</code>; arrays come as "
            "NumPy arrays when NumPy is there.</p>"
            "<p><b>Messages</b> — <code>print</code>, <code>post</code> to the log; "
            "<code>error(msg)</code> marks the node; an exception: its last line on the node, "
            "the traceback in the log.</p>"
            "<p><b>Slow work</b> — <code>@async</code> runs the node on the Python thread; a "
            "call over the engine's timeout is stopped.</p>"
            "<p><b>Packages</b> — from the engine's venv (Settings → Engine). Types of your own: "
            "a <code>.py</code> file in a library folder, <code>@hydridae.node</code> "
            "classes.</p>"
            "<p>On a name: its docstring here; the functions one by one below.</p>"
            // the reference: every name a node sees, with what it takes and gives (owner,
            // 2026-12-04); below the overview, which fits without scrolling
            "<hr><p><b>Functions</b></p>"
            "<p><code>def fire(x, y=0)</code> — called by a message on the first inlet; the "
            "arguments are the values on the inlets (a cold one: its last value; until one came, "
            "its default, or None for a parameter without one).</p>"
            "<p><code>def setup()</code> — once, when the node starts (the patch loads, the code "
            "is applied).</p>"
            "<p><code>def on_timer(token)</code> — when a <code>schedule</code> comes due; "
            "<code>token</code> says which.</p>"
            "<p><code>emit(outlet, value)</code> — sends <code>value</code> from outlet number "
            "<code>outlet</code> (0 is the first), after the call returns, in the order of the "
            "calls.</p>"
            "<p><code>post(*parts)</code> — a line in the log: the parts as text, with spaces "
            "between (<code>print</code> does the same).</p>"
            "<p><code>error(message)</code> — marks the node in error (red, the message under "
            "it); the next call that ends without one clears it.</p>"
            "<p><code>schedule(ms, token=0)</code> — calls <code>on_timer(token)</code> after "
            "<code>ms</code> milliseconds of logical time.</p>"
            "<p><code>now()</code> — the logical time of this call, seconds since the engine "
            "started. <code>inlet()</code> — the number of the inlet that called.</p>"
            "<p><code>bang</code> — the bang value: <code>if x is bang:</code>, "
            "<code>return bang</code>.</p>"
            "<p><code>Quantity(value, unit)</code> — a number with a unit: <code>.value</code>, "
            "<code>.unit</code>, <code>float(q)</code>.</p>"
            "<p><code>Waveform(samples, dt, t0=0, unit=None)</code> — evenly spaced samples: "
            "<code>.samples</code> (an array or a list), <code>.dt</code> (s between samples), "
            "<code>.t0</code> (ns since 1970), <code>.unit</code>; <code>len(w)</code>.</p>"
            "<p><code>array(values, kind='f64')</code> — an array of the patch from numbers (a "
            "list, a range, a generator); <code>kind</code>: f64, f32, i64, u8, bool. Without "
            "NumPy arrays come in as <code>Array</code> (a list with <code>.kind</code>) and go "
            "out as arrays; a NumPy array goes out as an array too.</p>"
            "<p><code>state</code> — a dict of the node, kept between calls (not saved with the "
            "patch). <code>args</code> — the arguments of the box, a list. <code>attrs</code> — "
            "its @attributes, a dict.</p>"
            "<p><b>Values</b> — a number comes as <code>int</code> or <code>float</code>, a word "
            "as <code>str</code>, a list as <code>list</code>, a dict as <code>dict</code>, an "
            "image as a NumPy array (height, width, channels), bytes as <code>bytes</code>. Going "
            "out: <code>str</code> is a word, a <code>tuple</code> a list, <code>None</code> sends "
            "nothing, NumPy numbers are numbers.</p>"
            "<p><b>A type of your own</b> — in a <code>.py</code> file of a library folder:</p>"
            "<pre>import hydridae\n\n@hydridae.node(description=\"Doubles\",\n"
            "               inlets=[\"x\", \"k:cold\"])\nclass double(hydridae.Node):\n"
            "    def setup(self):\n        self.n = 0\n    def fire(self, x, k=2):\n"
            "        return x * k</pre>"
            "<p>The box is <code>&lt;file&gt;.double</code>; <code>self.args</code>, "
            "<code>self.attrs</code>, <code>self.emit</code>, <code>self.post</code>, "
            "<code>self.error</code>, <code>self.schedule</code>, <code>self.now</code> as above; "
            "<code>outlets=[…]</code> names the outlets, <code>asynchronous=True</code> runs it on "
            "the Python thread.</p>"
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
        if (k->key() == Qt::Key_Escape && edit_->property("hy_completing").toBool())
            return false;                 // Esc closes the completion list first
        if (k->key() == Qt::Key_Escape) { // done: what was typed is applied (owner, 2026-12-04)
            if (on_apply)
                on_apply(edit_->toPlainText());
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
