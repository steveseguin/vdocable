#include "router/ui/main_window.h"
#include "router/ui/route_widget.h"

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>

#include <cstdlib>
#include <iostream>

namespace {

void expect(bool condition, const char *message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    expect(dir.isValid(), "could not create temporary settings directory");
    QSettings settings(dir.filePath("routes.ini"), QSettings::IniFormat);
    settings.setValue("server", "wss://example.test");
    settings.setValue("salt", "example.test");
    settings.setValue("maxViewers", 12);
    settings.beginWriteArray("routes");
    for (int i = 0; i < 2; ++i) {
        settings.setArrayIndex(i);
        settings.setValue("processId", 0xfffffffeu - i);
        settings.setValue("executableName", "player.exe");
        settings.setValue("streamId", QString("mix_%1").arg(i));
        settings.setValue("room", "studio");
        settings.setValue("password", "example");
    }
    settings.endArray();

    {
        router::ui::MainWindow window(&settings);
        const auto routes = window.findChildren<router::ui::RouteWidget *>();
        expect(routes.size() == 2, "loading publisher defaults discarded saved routes");
        expect(routes[0]->streamId() == "mix_0" && routes[1]->streamId() == "mix_1", "route IDs changed");
        expect(routes[1]->room() == "studio" && routes[1]->password() == "example", "route options changed");
        expect(window.findChild<QSpinBox *>()->value() == 12, "viewer limit was reset");
        routes[1]->setStreamId("edited");
        expect(settings.value("routes/2/streamId") == "edited", "route edits should still save immediately");
        routes[0]->startRequested();
        const auto *status = routes[0]->findChild<QLabel *>("routeStatus");
        expect(status && status->text().contains("source unavailable"), "a missing source must stop before capture");

        routes[0]->setRoom("");
        routes[0]->setPassword("a+b @#!");
        routes[1]->setPassword("OFF");
        routes[1]->setStreamId("mix_04f3916");
        const auto *id = routes[0]->findChild<QLineEdit *>();
        expect(id && id->property("error").toBool(), "standalone streams should use the default signaling salt");
        routes[0]->setRoom("studio");
        expect(!id->property("error").toBool(), "room streams should use the configured salt");
    }

    expect(settings.value("server") == "wss://example.test", "custom server was reset");
    expect(settings.value("salt") == "example.test", "custom salt was reset");
    expect(settings.value("routes/size").toInt() == 2, "closing the window discarded routes");
    return 0;
}
