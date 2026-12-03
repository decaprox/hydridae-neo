// The field over a `number` or `textedit` widget while its value is typed (06 §6): Enter sends the
// value, Esc and leaving the field (a click elsewhere) put back the value it had.
#pragma once

#include <functional>

#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>

namespace hy::editor_widgets {

class TypedField : public QLineEdit
{
public:
    using QLineEdit::QLineEdit;
    /// Called once: `accept` with Enter, not with Esc or when the field loses the focus.
    std::function<void(bool accept)> on_done;

protected:
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
            return done(true);
        if (e->key() == Qt::Key_Escape)
            return done(false);
        QLineEdit::keyPressEvent(e);
    }
    void focusOutEvent(QFocusEvent *e) override
    {
        QLineEdit::focusOutEvent(e);
        if (e->reason() != Qt::PopupFocusReason)
            done(false);
    }

private:
    void done(bool accept)
    {
        if (finished_)
            return;
        finished_ = true;
        if (on_done)
            on_done(accept); // may delete this field later (deleteLater), never at once
    }
    bool finished_ = false;
};

} // namespace hy::editor_widgets
