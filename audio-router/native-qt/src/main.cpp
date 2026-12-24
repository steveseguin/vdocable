#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QLockFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <memory>

#include "router/ui/main_window.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("VDO.Ninja");
    QApplication::setOrganizationDomain("vdo.ninja");
    QApplication::setApplicationName("VDOCable");
    QApplication::setApplicationVersion(APP_VERSION);

    QCommandLineParser parser;
    parser.setApplicationDescription("VDO Cable for VDO.Ninja");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption smokeTestOption("smoke-test", "Launch the UI and exit automatically after a short delay.");
    QCommandLineOption temporaryOption("temporary", "Use a blank session without reading or saving routes and presets.");
    QCommandLineOption autoExitMsOption("auto-exit-ms", "Exit after the given number of milliseconds.", "ms", "0");
    parser.addOption(smokeTestOption);
    parser.addOption(temporaryOption);
    parser.addOption(autoExitMsOption);
    parser.process(app);

    std::unique_ptr<QLockFile> profile;
    std::unique_ptr<QSettings> settings;
    if (!parser.isSet(smokeTestOption) && !parser.isSet(temporaryOption)) {
        const QDir directory(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
        profile = std::make_unique<QLockFile>(directory.filePath("settings.lock"));
        profile->setStaleLockTime(0);
        if (directory.mkpath(".") && profile->tryLock()) {
            settings = std::make_unique<QSettings>("VDO.Ninja", "VDOCable");
        }
    }
    router::ui::MainWindow window(settings.get());
    if (profile && !settings) {
        window.showTemporaryNotice();
    }
    window.show();

    int autoExitMs = parser.value(autoExitMsOption).toInt();
    if (parser.isSet(smokeTestOption) && autoExitMs <= 0) {
        autoExitMs = 2500;
    }
    if (autoExitMs > 0) {
        QTimer::singleShot(autoExitMs, &app, &QCoreApplication::quit);
    }

    return app.exec();
}
