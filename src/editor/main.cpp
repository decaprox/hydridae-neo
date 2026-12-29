// `hy-editor [ADDR] [--panel] [--present] [--token T]` (06-editor §2): the editor application.
// With an address it connects at once. `--panel` also opens the panel in a window of its own,
// `--present` shows only the panel in the main window, full screen.
#include <memory>

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include "screenshot.hpp"

#include "hy/editor_core/settings.hpp"
#include "hy/editor_widgets/main_window.hpp"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("hy-editor"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Hydridae editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("addr"),
                                 QStringLiteral("engine address, host:port"),
                                 QStringLiteral("[addr]"));
    QCommandLineOption panel(QStringLiteral("panel"),
                             QStringLiteral("also open the panel in a window of its own"));
    QCommandLineOption present(QStringLiteral("present"),
                               QStringLiteral("only the panel, full screen (a dashboard)"));
    QCommandLineOption token(QStringLiteral("token"), QStringLiteral("access token (or HYD_TOKEN)"),
                             QStringLiteral("T"));
    // for scripts and tests: leave with 0 once the engine has welcomed us (3 after 5 s)
    QCommandLineOption check(QStringLiteral("quit-after-welcome"));
    check.setFlags(QCommandLineOption::HiddenFromHelp);
    const hy::editor_app::ScreenshotOptions shot;
    parser.addOptions({panel, present, token, check});
    parser.addOptions(shot.all());
    parser.process(app);

    hy::editor::Settings settings =
        hy::editor::Settings::load(hy::editor::Settings::default_path());
    if (parser.isSet(shot.file))
        settings = {}; // the same picture on every computer
    const bool persist = !parser.isSet(check) && !parser.isSet(shot.file);
    hy::editor_widgets::MainWindow window(settings, persist);
    window.show();
    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty())
        window.connect_to(args.first(), parser.value(token));
    if (parser.isSet(panel) || parser.isSet(present)) {
        // the panel opens once the engine has welcomed us
        auto *t = new QTimer(&app);
        QObject::connect(t, &QTimer::timeout, &app, [&window, &parser, &present, t] {
            if (window.session() && window.session()->welcomed) {
                window.open_panel(parser.isSet(present));
                t->stop();
            }
        });
        t->start(50);
    }

    if (parser.isSet(shot.file))
        shot.start(app, window, parser);

    if (parser.isSet(check)) {
        auto *t = new QTimer(&app);
        auto ticks = std::make_shared<int>(0);
        QObject::connect(t, &QTimer::timeout, &app, [&window, &app, ticks] {
            if (window.session() && window.session()->welcomed)
                app.exit(0);
            else if (++*ticks > 250)
                app.exit(3);
        });
        t->start(20);
    }
    return app.exec();
}
