# M10-02 Проверка cv2 под CPython 3.14

Статус: done (2026-12-03) · Этап: M10 (можно сделать заранее) · После: —
Jira: [HYD-27](https://decaprox.atlassian.net/browse/HYD-27)

**Цель.** Известно, ставится ли `opencv-python-headless` под CPython 3.14 (и free-threaded) на x86_64 и aarch64.

**Читать:**
- `adr/0007-cameras.md`
- `09 §4` — строка риска про `cv2`

**Сделать:**
- В чистом venv CPython 3.14 на каждой платформе: `pip install opencv-python-headless numpy`, затем `python -c "import cv2; print(cv2.__version__)"`.
- То же на free-threaded сборке, если она есть.
- Результат записать в `STATUS.md`. Если wheel нет — оценить сборку из исходников (время, зависимости).

**Готово, когда:**
- Результат в `STATUS.md`; строка риска в `09 §4` обновлена; открытый вопрос про wheel закрыт.

**Не делать:** менять состав `cv.*`.
