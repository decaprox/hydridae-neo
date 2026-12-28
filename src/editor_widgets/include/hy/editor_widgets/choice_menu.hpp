// The list under a `menu` widget (06 §6): a click on an item sends its index, Esc and a click
// elsewhere leave the value as it was.
#pragma once

#include <algorithm>
#include <cstdint>

#include <QMenu>
#include <QRect>

#include "hy/client/session.hpp"

namespace hy::editor_widgets {

/// Opens the list of `n`'s items under `at` (the widget, in the coordinates of `view`) and returns
/// at once. The menu belongs to `view` and is deleted when it closes.
inline void open_choice_menu(QWidget *view, const QRect &at, const protocol::NodeView &n,
                             client::Session &session)
{
    auto *menu = new QMenu(view);
    menu->setObjectName(QStringLiteral("choicemenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setAttribute(Qt::WA_NoMouseReplay); // a second click on the widget closes the list
    menu->setMinimumWidth(at.width());
    const Value *state = session.widget_state(n.id);
    const std::int64_t current = state ? state->as_i64().value_or(0) : 0;
    for (std::size_t i = 0; i < n.args.size(); ++i) {
        const auto index = static_cast<std::int64_t>(i);
        QString text = QString::fromStdString(to_string(n.args[i]));
        text.replace(QLatin1Char('&'), QLatin1String("&&")); // not a mnemonic
        QAction *a = menu->addAction(text);
        a->setCheckable(true);
        a->setChecked(index == current);
        if (index == current)
            menu->setActiveAction(a);
        QObject::connect(a, &QAction::triggered, view, [view, &session, id = n.id, index] {
            session.widget_input(id, Value::from(index));
            view->update();
        });
    }
    menu->popup(view->mapToGlobal(at.bottomLeft() + QPoint(0, 1)));
}

} // namespace hy::editor_widgets
