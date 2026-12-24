#include "router/ui/main_window.h"
#include "router/ui/preset_dialog.h"
#include "router/ui/route_widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>

#include <cstdlib>
#include <iostream>

namespace {

using namespace router::ui;

void expect(bool success, const char *message) {
    if (!success) {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

RouteSetup example() {
    return {"wss://local.invalid", "salt", 5, {
        {{111, "game.exe", "Game", true, 133713371337133713ULL},
            "game_audio", "Studio", "private-pass", "Game", {-7, 192, false, false}},
        {{222, "chat.exe", "Voice", true, 333}, "voice", "", "false", "Voice", {-2, 96, true, true}}
    }};
}

void libraryTest(const QString &path) {
    const auto original = example();
    QString id;
    {
        QSettings settings(path, QSettings::IniFormat);
        PresetLibrary presets(&settings);
        expect(!presets.save("   ", original) && !presets.save("Empty", {}), "reject empty presets");
        expect(presets.save("  Friday / A  ", original), "save a preset");
        id = presets.findName("FRIDAY / A");
        expect(!id.isEmpty() && !presets.save("friday / a", original), "no implicit overwrite");
        const auto bytes = settings.value("routePresets/" + id).toByteArray();
        expect(!bytes.isEmpty() && !bytes.contains("private-pass") && !bytes.contains("game_audio"),
               "preset stored cleartext credentials");
        settings.setValue("routePresets/unknown", QByteArray("unreadable"));
    }
    QSettings settings(path, QSettings::IniFormat);
    PresetLibrary restored(&settings);
    expect(restored.hasUnreadable() && restored.entries().size() == 1, "skip unreadable preset only");
    const auto saved = restored.entries().value(id).setup;
    expect(saved.routes.size() == 2 && saved.server == original.server && saved.salt == original.salt &&
           saved.maxViewers == original.maxViewers && saved.routes[0].password == "private-pass" &&
           saved.routes[0].source.createdAt == original.routes[0].source.createdAt &&
           saved.routes[1].source.processId == 222 && saved.routes[1].mix.muted &&
           saved.routes[1].mix.bitrateKbps == 96 && saved.routes[1].mix.mono, "preset did not round trip");
    expect(restored.save("Other", saved) && !restored.save("OTHER", saved, id), "rename cannot collide");
    expect(restored.save("Updated", saved, id) && restored.findName("Updated") == id, "stable rename");
    expect(restored.remove(id) && !restored.remove(id) && !settings.contains("routePresets/" + id) &&
           settings.value("routePresets/unknown").toByteArray() == "unreadable", "delete only selected preset");
}

void levelsTest() {
    auto preset = example();
    auto current = preset;
    std::swap(current.routes[0], current.routes[1]);
    current.routes[1].mix = {1, 64, true, true};
    current.routes[0].mix = {0, 192, false, false};
    auto levels = matchingLevels(current, preset);
    expect(levels && levels->size() == 2 && levels->at(0).gainDb == -2 && !levels->at(0).muted &&
           levels->at(0).mono && levels->at(0).bitrateKbps == 96 && levels->at(1).muted &&
           levels->at(1).gainDb == -7, "levels should follow routes, preserving both mute choices");
    current.routes[0].password.clear();
    expect(!matchingLevels(current, preset), "levels must reject a changed link");
    current = preset;
    current.routes[0].source.createdAt++;
    expect(!matchingLevels(current, preset), "levels must reject a reused process ID");
    current = preset;
    current.routes.pop_back();
    expect(!matchingLevels(current, preset), "no partial recall");
    preset.routes[1] = preset.routes[0];
    expect(!matchingLevels(preset, preset), "reject ambiguous matches");
    PresetLibrary temporary(nullptr);
    expect(temporary.save("Test", current), "in-memory presets unavailable");
    PresetDialog live(temporary, current, {current.routes[0].source}, true, nullptr);
    expect(!live.findChild<QPushButton *>("loadPreset")->isEnabled() &&
           live.findChild<QPushButton *>("applyLevels")->isEnabled(), "live presets can only change levels");
}

void respond(QMessageBox::StandardButton answer);

void passwordTest(const QString &path) {
    auto sources = [] { return std::vector{example().routes[0].source}; };
    const QString secret = QString::fromUtf8("private + # / \xC3\xA9");
    QByteArray saved;
    {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue("routes/size", 1);
        settings.setValue("routes/1/processId", 111);
        settings.setValue("routes/1/executableName", "game.exe");
        settings.setValue("routes/1/password", secret);
        MainWindow window(&settings, nullptr, sources);
        auto *route = window.findChild<RouteWidget *>();
        expect(route->password() == secret, "old password lost before migration");
        route->setLabelText("Game");
        saved = settings.value("routes/1/protectedPassword").toByteArray();
        expect(!saved.isEmpty() && !saved.contains(secret.toUtf8()) && !settings.contains("routes/1/password"),
               "legacy password left in autosave");
        route->findChild<QSpinBox *>("gainDb")->setValue(-9);
        expect(settings.value("routes/1/protectedPassword").toByteArray() == saved, "slider reprotected password");
    }
    QSettings settings(path, QSettings::IniFormat);
    {
        MainWindow window(&settings, nullptr, sources);
        expect(window.findChild<RouteWidget *>()->password() == secret, "protected password failed to round trip");
    }
    settings.setValue("routes/1/password", "old-build-edit");
    {
        MainWindow window(&settings, nullptr, sources);
        expect(window.findChild<RouteWidget *>()->password() == "old-build-edit", "ignored a later legacy edit");
    }
    settings.setValue("routes/1/password", "");
    {
        MainWindow window(&settings, nullptr, sources);
        auto *route = window.findChild<RouteWidget *>();
        expect(route->password().isEmpty() && !route->findChild<QPushButton *>("useDefaultPassword")->isHidden(),
               "old build's blank password must not silently reuse a different route's password");
    }
    {
        MainWindow window(&settings, nullptr, sources);
        auto *button = window.findChild<QPushButton *>("useDefaultPassword");
        expect(!button->isHidden(), "ambiguous password silently unlocked after reopening");
        respond(QMessageBox::Cancel);
        button->click();
        expect(settings.contains("routes/1/protectedPassword"), "canceled reset erased password");
        respond(QMessageBox::Yes);
        button->click();
        expect(!settings.contains("routes/1/protectedPassword") && button->isHidden(), "explicit reset failed");
    }
    settings.setValue("compactMixer", true);
    settings.setValue("routes/1/protectedPassword", QByteArray("unreadable"));
    {
        MainWindow window(&settings, nullptr, sources);
        auto *route = window.findChild<RouteWidget *>();
        route->startRequested();
        expect(route->findChild<QLabel *>("routeStatus")->text().contains("Re-enter") &&
               !window.findChild<QCheckBox *>("compactMixer")->isChecked(), "missing password did not block start");
        route->setStreamId("new_id");
        expect(settings.value("routes/1/protectedPassword").toByteArray() == "unreadable",
               "autosave discarded unavailable credential");
        window.show();
        auto *field = route->findChild<QLineEdit *>("routePassword");
        field->setFocus();
        QApplication::processEvents();
        field->insert("changed");
        window.findChild<QPushButton *>("muteAll")->setChecked(true);
        expect(settings.value("routes/1/protectedPassword").toByteArray() == "unreadable",
               "a partial password replaced the saved value");
        field->editingFinished();
        expect(settings.value("routes/1/protectedPassword").toByteArray() != "unreadable", "re-entry was ignored");
        // Leave focus here. Closing can emit editingFinished during teardown.
        field->insert("-final");
    }
    {
        MainWindow window(&settings, nullptr, sources);
        auto *route = window.findChild<RouteWidget *>();
        expect(route->password() == "changed-final", "closing a focused password field lost the final edit");
        route->setPassword({});
        expect(!settings.contains("routes/1/protectedPassword"), "clearing password left data behind");
    }
}

void windowsSettingsTest() {
    // Exercise the native registry format on the disposable Windows runner.
    const auto app = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString org = "VDOCableTest";
    QSettings settings(org, app);
    PresetLibrary presets(&settings);
    expect(presets.save("Native", example()), "save a native Windows preset");
    const auto id = presets.findName("native");
    {
        QSettings reopened(org, app);
        PresetLibrary loaded(&reopened);
        expect(!id.isEmpty() && loaded.findName("native") == id && loaded.remove(id),
               "different native settings path on reopen");
    }
    QSettings parent("HKEY_CURRENT_USER\\Software\\" + org, QSettings::NativeFormat);
    parent.remove(app);
}

void respond(QMessageBox::StandardButton answer) {
    QTimer::singleShot(0, [answer] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        expect(box && box->defaultButton() == box->button(QMessageBox::Cancel), "missing safe confirmation");
        box->button(answer)->click();
    });
}

template<typename Callback>
void openPresets(MainWindow &window, Callback callback) {
    QTimer::singleShot(0, [callback] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        expect(dialog && dialog->findChild<QListWidget *>("presetList"), "missing preset dialog");
        callback(dialog);
    });
    window.findChild<QPushButton *>("routePresets")->click();
}

void uiTest(const QString &path) {
    QSettings settings(path, QSettings::IniFormat);
    auto sample = example();
    auto sources = std::vector{sample.routes[0].source, sample.routes[1].source};
    const auto preview = qEnvironmentVariable("VDO_PRESET_PREVIEW");
    {
        MainWindow window(&settings, nullptr, [&] { return sources; });
        window.show();
        auto *list = window.findChild<QListWidget *>();
        list->setCurrentRow(0);
        window.findChild<QPushButton *>("addRoute")->click();
        auto *route = window.findChild<RouteWidget *>();
        route->setStreamId("studio_game");
        route->setRoom("Rehearsal");
        route->setPassword("example-password");
        route->findChild<QSpinBox *>("gainDb")->setValue(-8);
        window.findChild<QSpinBox *>("maxViewers")->setValue(6);
        openPresets(window, [&](QDialog *dialog) {
            auto *name = dialog->findChild<QLineEdit *>("presetName");
            auto *save = dialog->findChild<QPushButton *>("savePreset");
            name->setText("Show / A");
            save->click();
            auto *presets = dialog->findChild<QListWidget *>("presetList");
            expect(presets->count() == 1 && presets->currentItem()->text() == "Show / A", "save preset");
            name->setText("show / a");
            respond(QMessageBox::Cancel);
            save->click();
            expect(presets->count() == 1, "canceling an overwrite changed presets");
            QTimer::singleShot(0, [] {
                auto *rename = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                expect(rename != nullptr, "rename dialog missing");
                QKeyEvent mute(QEvent::KeyPress, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
                QApplication::sendEvent(rename, &mute);
                rename->setTextValue("Game only");
                rename->accept();
            });
            dialog->findChild<QPushButton *>("renamePreset")->click();
            expect(window.findChild<QPushButton *>("muteAll")->isChecked(), "mute failed in a nested prompt");
            expect(presets->currentItem()->text() == "Game only", "rename preset");
            dialog->reject();
        });
        auto *master = window.findChild<QPushButton *>("muteAll");
        master->click();
        route->findChild<QSpinBox *>("gainDb")->setValue(3);
        route->findChild<QPushButton *>("routeMute")->click();
        master->click();
        expect(route->mix().muted && master->isChecked(), "start recall with both mutes engaged");
        openPresets(window, [](QDialog *dialog) { dialog->findChild<QPushButton *>("applyLevels")->click(); });
        expect(route->mix().gainDb == -8 && route->mix().muted && master->isChecked(), "recall altered mutes");
        list->setCurrentRow(1);
        window.findChild<QPushButton *>("addRoute")->click();
        auto *second = window.findChildren<RouteWidget *>().at(1);
        second->setPassword("other-password");
        window.findChild<QSpinBox *>("maxViewers")->setValue(16);
        window.findChild<QCheckBox *>("compactMixer")->click();
        sources[0].createdAt++;
        sources.push_back({999, "game.exe", "Game B", true, 777});
        openPresets(window, [&](QDialog *dialog) {
            auto *choices = dialog->findChild<QComboBox *>("presetSource");
            expect(choices && choices->count() == 3 && choices->currentIndex() == 0 &&
                   !dialog->findChild<QPushButton *>("applyLevels")->isEnabled(), "no implicit PID rebinding");
            if (!preview.isEmpty()) {
                QApplication::processEvents();
                expect(dialog->grab().save(preview + "/missing.png"), "missing preset screenshot");
            }
            respond(QMessageBox::Cancel);
            dialog->findChild<QPushButton *>("loadPreset")->click();
            dialog->reject();
        });
        expect(window.findChildren<RouteWidget *>().size() == 2 && settings.contains("routes/2/protectedPassword"),
               "cancel must preserve the working setup");
        auto *find = route->findChild<QPushButton *>("findSource");
        expect(find && find->isVisible(), "missing source recovery should be visible in compact mode");
        find->click();
        expect(window.findChild<QLineEdit *>("sourceSearch")->text() == "game.exe" &&
               list->currentRow() == -1 && !list->item(0)->isHidden() && list->item(1)->isHidden() &&
               !window.findChild<QCheckBox *>("compactMixer")->isChecked(), "Find App should filter without selecting");
        openPresets(window, [](QDialog *dialog) {
            dialog->findChild<QComboBox *>("presetSource")->setCurrentIndex(2);
            respond(QMessageBox::Yes);
            dialog->findChild<QPushButton *>("loadPreset")->click();
        });
        auto loaded = window.findChildren<RouteWidget *>();
        expect(loaded.size() == 1 && loaded[0]->password() == "example-password" &&
               loaded[0]->room() == "Rehearsal" && loaded[0]->streamId() == "studio_game" &&
               !loaded[0]->mix().muted && master->isChecked() && loaded[0]->mix().gainDb == -8 &&
               loaded[0]->findChild<QLabel *>("routeStatus")->text() == "Stopped" &&
               window.findChild<QSpinBox *>("maxViewers")->value() == 6, "load must restore stopped routes and defaults");
        expect(!settings.contains("routes/2/protectedPassword") && settings.value("routes/1/processId").toUInt() == 999 &&
               settings.value("routes/1/createdAt").toULongLong() == 777, "old credentials or wrong instance saved");
        expect(!window.diagnostics().contains("Game only"), "preset names must stay out of diagnostics");
    }
    MainWindow reopened(&settings, nullptr, [&] { return sources; });
    expect(reopened.findChild<RouteWidget *>()->password() == "example-password", "loaded preset lost password");
    openPresets(reopened, [](QDialog *dialog) {
        auto *list = dialog->findChild<QListWidget *>("presetList");
        expect(list->count() == 1 && list->currentItem()->text() == "Game only", "preset missing after restart");
        auto *choice = dialog->findChild<QComboBox *>("presetSource");
        expect(choice && choice->currentIndex() == 0, "load mutated a saved preset");
        respond(QMessageBox::Yes);
        dialog->findChild<QPushButton *>("deletePreset")->click();
        expect(!list->count(), "preset was not deleted");
        dialog->reject();
    });
    expect(reopened.findChildren<RouteWidget *>().size() == 1, "deleting a preset removed a working route");
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir folder;
    expect(folder.isValid(), "missing temporary settings directory");
    libraryTest(folder.filePath("library.ini"));
    {
        MainWindow empty(nullptr, nullptr, [] { return std::vector<router::app::SourceInfo>{}; });
        empty.showTemporaryNotice();
        empty.findChild<QPushButton *>("muteAll")->setChecked(true);
        expect(empty.windowTitle().contains("Temporary") && empty.windowTitle().contains("muted") &&
               !empty.findChild<QLabel *>("settingsWarning")->isHidden(), "temporary session lacks a warning");
    }
    if (qEnvironmentVariable("GITHUB_ACTIONS") == "true") {
        windowsSettingsTest();
    }
    passwordTest(folder.filePath("passwords.ini"));
    levelsTest();
    uiTest(folder.filePath("ui.ini"));
    std::cout << "PASS: preset storage, source recovery, live levels, mute and confirmation checks" << std::endl;
    return 0;
}
