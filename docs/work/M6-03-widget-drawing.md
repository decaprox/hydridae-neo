# M6-03 Рисование всех видов виджетов

Статус: done · Этап: M6 · После: M6-02
Jira: HYD-126 (эпик HYD-124)

**Сделать:** `editor_widgets::draw_widget` — button, toggle, number, slider, knob, textedit, menu, radio, display, led, gauge, bar, chart, plot, xy, histogram, table, textlog, logic; рамка с именем для `video` и неизвестных; цвета серий и `@color`; `@label`; `PatchView` рисует виджеты ими, с состоянием из `Session::widget_state`.

**Готово, когда:** `editor_widgets.widgets`: каждый вид рисуется, состояние видно в пикселях.

**Не делать:** иконки видов (M6-05), `video` (M10).
