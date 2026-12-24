#include "router/ui/main_window.h"
#include "router/ui/route_widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QProgressBar>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QWheelEvent>

#include <cstdlib>
#include <iostream>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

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
        expect(window.findChild<QSpinBox *>("maxViewers")->value() == 12, "viewer limit was reset");
        routes[1]->setStreamId("edited");
        expect(settings.value("routes/2/streamId") == "edited", "route edits should still save immediately");
        routes[0]->startRequested();
        const auto *status = routes[0]->findChild<QLabel *>("routeStatus");
        expect(status && status->text().contains("source unavailable"), "a missing source must stop before capture");
        auto *list = window.findChild<QListWidget *>();
        list->setCurrentRow(1);
        auto *replace = routes[0]->findChild<QPushButton *>("replaceSource");
        expect(replace && replace->isEnabled(), "selected source should be available for a stopped route");
        auto *search = window.findChild<QLineEdit *>("sourceSearch");
        search->setText("pLAyER A");
        expect(!list->item(0)->isHidden() && list->item(1)->isHidden() && !replace->isEnabled(),
               "a filtered source must not remain selected");
        search->setText("102");
        expect(list->item(0)->isHidden() && !list->item(1)->isHidden(), "search by PID");
        search->clear();
        list->setCurrentRow(1);
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1024, 640);
        window.show();
        app.processEvents();
        expect(window.width() <= 1024 && window.height() <= 640, "window exceeds a laptop display");
        routes[1]->setStatusText("Live - 1 viewer", false);
        routes[1]->setLive(true);
        routes[1]->setFeedback({1});
        const auto *feedback = routes[1]->findChild<QLabel *>("feedback");
        expect(feedback->text().contains("Awaiting"), "missing feedback must not show zero loss");
        routes[1]->setFeedback({2, 1, 3.2, 417});
        expect(feedback->text().contains("3.2%") && feedback->text().contains("417 ms") &&
               feedback->property("warning").toBool(), "viewer stats were not displayed");
        auto *meter = routes[1]->findChild<QProgressBar *>("outputMeter");
        routes[1]->setMeter({0.6f, 1, true, true});
        expect(meter->format().contains("Clipping"), "output clipping must be visible");
        routes[1]->setMeter({});
        expect(meter->format().contains("No input signal"), "silence should have an explanation");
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
            routes[1]->setMeter({0.19f, 0.57f, false, true});
            routes[1]->setFeedback({1, 1, 0.4, 30});
            app.processEvents();
            expect(window.grab().save(preview), "failed to save example route preview");
        }
        auto *mute = routes[1]->findChild<QPushButton *>("routeMute");
        auto *mono = routes[1]->findChild<QPushButton *>("mono");
        auto *slider = routes[1]->findChild<QSlider *>("gainSlider");
        auto *gain = routes[1]->findChild<QSpinBox *>("gainDb");
        auto *rate = routes[1]->findChild<QComboBox *>("bitrate");
        expect(routes[1]->mix().bitrateKbps == 192 && !routes[1]->mix().muted && !routes[1]->mix().mono &&
               routes[1]->mix().gainDb == 0, "old routes should keep the original audio settings");
        slider->setValue(6);
        expect(gain->value() == 6, "fader and gain control disagree");
        routes[1]->findChild<QPushButton *>("resetGain")->click();
        expect(slider->value() == 0 && gain->value() == 0, "reset must return to unity gain");
        gain->setValue(-8);
        rate->setCurrentIndex(rate->findData(96));
        mono->click();
        mute->click();
        routes[1]->setMeter({0.7f, 1, false, true});
        expect(meter->value() == 0 && meter->format().contains("Input active"), "muted meter showing an output");
        const auto savedMix = routes[1]->mix();
        expect(savedMix.mono && savedMix.muted && savedMix.gainDb == -8 && savedMix.bitrateKbps == 96,
               "live mix controls must remain editable");
        for (QWidget *control : std::array<QWidget *, 3>{slider, gain, rate}) {
            QWheelEvent wheel({}, {}, {}, QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(control, &wheel);
            expect(routes[1]->mix().gainDb == -8 && routes[1]->mix().bitrateKbps == 96,
                   "wheel scrolling changed the live mix");
        }
        const auto diagnostics = window.diagnostics();
        expect(diagnostics.contains("96 kbps") && diagnostics.contains("-8 dB") &&
               !diagnostics.contains("example") && !diagnostics.contains("studio") &&
               !diagnostics.contains("edited") && !diagnostics.contains("mix_0") &&
               !diagnostics.contains("player.exe") && !diagnostics.contains("Voice") &&
               !diagnostics.contains("a%2Bb") && !diagnostics.contains("vdo.ninja"),
               "diagnostics should include mix settings and omit identifying data");
        auto *master = window.findChild<QPushButton *>("muteAll");
        auto *shortcut = window.findChild<QShortcut *>("muteShortcut");
        shortcut->activated();
        shortcut->activated();
        expect(master->isChecked() && !mute->isEnabled() && !routes[0]->mix().muted &&
               meter->format().contains("All routes muted"), "master mute shortcut must only silence routes");
        master->click();
        expect(!master->isChecked() && mute->isEnabled() && routes[1]->mix().muted && !routes[0]->mix().muted,
               "master restore must keep individually muted routes muted");
        auto *compact = window.findChild<QCheckBox *>("compactMixer");
        compact->click();
        expect(routes[1]->findChild<QWidget *>("routeSettings")->isHidden() && !replace->isVisible() &&
               copy->isVisible() && mute->isVisible(), "compact view must keep live controls and hide setup");
        if (!preview.isEmpty()) {
            app.processEvents();
            expect(window.grab().save(preview + ".compact.png"), "failed to save compact mixer");
        }
        compact->click();
        routes[1]->setLive(false);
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
        const auto *id = routes[0]->findChild<QLineEdit *>("streamId");
        expect(id && id->property("error").toBool(), "standalone streams should use the default signaling salt");
        routes[0]->setRoom("studio");
        expect(!id->property("error").toBool(), "room streams should use the configured salt");
        master->click();
        compact->click();
    }
    {
        router::ui::MainWindow restored(&settings, nullptr, [] { return std::vector<router::app::SourceInfo>{}; });
        auto routes = restored.findChildren<router::ui::RouteWidget *>();
        expect(restored.findChild<QPushButton *>("muteAll")->isChecked() &&
               restored.findChild<QCheckBox *>("compactMixer")->isChecked(), "lost master mute or compact view");
        expect(routes.size() == 2 && !routes[0]->mix().muted && routes[1]->mix().muted &&
               routes[1]->mix().gainDb == -8 && routes[1]->mix().mono && routes[1]->mix().bitrateKbps == 96,
               "per-route settings did not round trip independently");
    }

    expect(settings.value("server") == "wss://example.test", "custom server was reset");
    expect(settings.value("salt") == "example.test", "custom salt was reset");
    expect(settings.value("routes/size").toInt() == 2, "closing the window discarded routes");
#ifdef Q_OS_WIN
    // Exercise Windows-wide shortcut ownership only on the disposable CI desktop.
    if (qEnvironmentVariable("GITHUB_ACTIONS") == "true") {
        QSettings first(dir.filePath("first.ini"), QSettings::IniFormat);
        QSettings second(dir.filePath("second.ini"), QSettings::IniFormat);
        auto empty = [] { return std::vector<router::app::SourceInfo>{}; };
        router::ui::MainWindow window(&first, nullptr, empty);
        auto *enabled = window.findChild<QCheckBox *>("globalMuteShortcut");
        expect(!enabled->isChecked(), "global shortcut should be opt-in");
        enabled->click();
        if (window.findChild<QLabel *>("shortcutWarning")->isHidden()) {
            SendMessageW(reinterpret_cast<HWND>(window.winId()), WM_HOTKEY, 0x5644, 0);
            expect(window.findChild<QPushButton *>("muteAll")->isChecked(), "native mute shortcut was ignored");
        }
        second.setValue("globalMuteShortcut", true);
        {
            router::ui::MainWindow duplicate(&second, nullptr, empty);
            expect(!duplicate.findChild<QLabel *>("shortcutWarning")->isHidden(),
                   "shortcut conflict should have an inline warning");
        }
        expect(second.value("globalMuteShortcut").toBool(), "shortcut conflict erased the preference");
    }
#endif
    return 0;
}
