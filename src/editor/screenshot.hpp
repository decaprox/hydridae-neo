// `hy-editor ADDR --screenshot FILE`: the pictures of the user guide (docs/tools/guide_shots.py).
#pragma once

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>

#include "hy/editor_widgets/main_window.hpp"

namespace hy::editor_app {

/// Hidden options: a picture of the running patch is written once the engine has welcomed us and
/// `--shot-delay` has passed; then the editor leaves with 0 (3 on a failure).
struct ScreenshotOptions
{
    QCommandLineOption file;
    QCommandLineOption what;   // patch (cut to the objects), panel (the same), window
    QCommandLineOption delay;  // ms
    QCommandLineOption size;   // WxH of the window
    QCommandLineOption select; // the id of a node to select
    QCommandLineOption
        press; // NODE:INLET,… get `true` at the start: a button pressed for the picture

    QCommandLineOption plain; // leave out the status and error lines under the boxes

    ScreenshotOptions();
    QList<QCommandLineOption> all() const
    {
        return {file, what, delay, size, select, press, plain};
    }
    void start(QApplication &app, editor_widgets::MainWindow &window,
               const QCommandLineParser &parser) const;
};

} // namespace hy::editor_app
