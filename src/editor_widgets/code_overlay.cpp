#include "hy/editor_widgets/code_overlay.hpp"

#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

#include "hy/editor_widgets/code_completer.hpp"
#include "hy/editor_widgets/python_highlighter.hpp"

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
    auto *lay = new QVBoxLayout(frame_);
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(6);
    edit_ = new QPlainTextEdit(frame_);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(13);
    edit_->setFont(mono);
    edit_->setPlainText(text);
    edit_->setTabStopDistance(4 * QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')));
    if (python) {
        new PythonHighlighter(edit_->document(), qc(look_.bg).lightness() < 128);
        if (lsp)
            new CodeCompleter(edit_, lsp);
    }
    QTextCursor c = edit_->textCursor();
    c.setPosition(std::clamp(cursor, 0, static_cast<int>(text.size())));
    edit_->setTextCursor(c);
    edit_->installEventFilter(this);
    lay->addWidget(edit_, 1);
    auto *hint = new QLabel(QStringLiteral("Ctrl+Enter applies  ·  Ctrl+Space completes  ·  Esc "
                                           "or a click outside puts it back in the inspector"),
                            frame_);
    hint->setObjectName(QStringLiteral("dim"));
    lay->addWidget(hint);
    place();
    show();
    raise();
    edit_->setFocus();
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
