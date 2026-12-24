#include "router/ui/main_window.h"
#include "router/ui/route_widget.h"

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>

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
        settings.setValue("processId", i == 0 ? 0xfffffffeu : 101u);
        settings.setValue("label", i == 0 ? "Game" : "Voice");
        settings.setValue("executableName", "player.exe");
        settings.setValue("streamId", QString("mix_%1").arg(i));
        settings.setValue("room", "studio");
        settings.setValue("password", "example");
    }
    settings.endArray();

    {
        std::vector<router::app::SourceInfo> sources{{101, "player.exe", "Player A"}, {102, "player.exe", "Player B"}};
        router::ui::MainWindow window(&settings, nullptr, [&] { return sources; });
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
        auto *list = window.findChild<QListWidget *>();
        list->setCurrentRow(1);
        auto *replace = routes[0]->findChild<QPushButton *>("replaceSource");
        expect(replace && replace->isEnabled(), "selected source should be available for a stopped route");
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1024, 640);
        window.show();
        app.processEvents();
        expect(window.width() <= 1024 && window.height() <= 640, "window exceeds a laptop display");
        routes[1]->setStatusText("Live - 1 viewer", false);
        const auto *viewerStatus = routes[1]->findChild<QLabel *>("routeStatus");
        expect(viewerStatus && !viewerStatus->wordWrap(), "short live status should fit on one line");
        const auto *link = routes[1]->findChild<QLineEdit *>("viewUrl");
        auto *showLink = routes[1]->findChild<QPushButton *>("showLink");
        auto *copy = routes[1]->findChild<QPushButton *>("copyLink");
        auto *open = routes[1]->findChild<QPushButton *>("openLink");
        const QString privateLink = "https://vdo.ninja/?view=edited&room=studio&solo&password=a%2Bb";
        routes[1]->setViewUrl(privateLink);
        expect(link->text().isEmpty() && showLink->isVisible() && copy->isEnabled() && open->isEnabled(),
               "password links should be hidden but usable");
        showLink->pressed();
        routes[1]->setViewUrl(privateLink);
        expect(link->text() == privateLink, "a held preview should survive status updates");
        showLink->released();
        expect(link->text().isEmpty(), "release must hide the password again");
        showLink->pressed();
        auto *timer = routes[1]->findChild<QTimer *>("linkPreviewTimer");
        expect(timer && timer->isActive() && timer->interval() == 10000, "password preview should time out");
        QMetaObject::invokeMethod(timer, "timeout");
        expect(link->text().isEmpty(), "timeout must conceal an abandoned preview");
        const auto preview = qEnvironmentVariable("VDO_TEST_PREVIEW");
        if (!preview.isEmpty()) {
            window.resize(1200, 820);
            routes[1]->setLive(true);
            routes[1]->setMeter(0.19f, 0.57f);
            app.processEvents();
            expect(window.grab().save(preview), "failed to save example route preview");
        }
        const QString publicLink = "https://vdo.ninja/?view=edited&password=false";
        routes[1]->setViewUrl(publicLink);
        expect(link->text() == publicLink && showLink->isHidden(), "public links should be readable");
        routes[1]->setViewUrl(privateLink);
        showLink->pressed();
        routes[1]->setViewUrl({});
        expect(link->text().isEmpty() && showLink->isHidden() && !copy->isEnabled() && !open->isEnabled(),
               "a stopped route must clear the link even during preview");
        routes[0]->setLive(true);
        expect(!replace->isEnabled(), "cannot change a live route's source");
        routes[0]->setLive(false);
        list->setCurrentRow(0);
        list->setCurrentRow(1);
        replace->click();
        expect(settings.value("routes/1/processId").toUInt() == 102 && !replace->isEnabled(),
               "replacement should use only the selected process");
        expect(routes[0]->streamId() == "mix_0" && routes[0]->room() == "studio" &&
               routes[0]->password() == "example", "replacement must retain route settings");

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
