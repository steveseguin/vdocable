#include "router/ui/preset_dialog.h"

#include "router/util/router_text.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

namespace router::ui {
namespace {

class SourceChoice final : public QComboBox {
  public:
    using QComboBox::QComboBox;

  protected:
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

QLabel *label(const QString &text, QWidget *parent, const QString &style = {}) {
    auto *widget = new QLabel(parent);
    widget->setTextFormat(Qt::PlainText);
    widget->setObjectName(style);
    widget->setWordWrap(true);
    widget->setText(text);
    return widget;
}

QPushButton *button(const QString &text, const QString &name, QWidget *parent, bool primary = false) {
    auto *widget = new QPushButton(text, parent);
    widget->setAutoDefault(false);
    widget->setObjectName(name);
    widget->setProperty("secondary", !primary);
    return widget;
}

}  // namespace

PresetDialog::PresetDialog(PresetLibrary &library, RouteSetup current, std::vector<app::SourceInfo> sources,
                           bool running, QWidget *parent)
    : QDialog(parent), library_(library), current_(std::move(current)), sources_(std::move(sources)), running_(running) {
    setWindowTitle("VDO Cable - Route presets");
    resize(760, 500);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(12);
    layout->addWidget(label("Route presets", this, "panelTitle"));
    layout->addWidget(label(library.persistent()
        ? "Save the current routes, passwords, mixer settings and publisher defaults on this PC."
        : "Temporary session. Presets will disappear when VDO Cable closes.", this, "panelHint"));
    auto *saveRow = new QHBoxLayout();
    name_ = new QLineEdit(this);
    name_->setObjectName("presetName");
    name_->setPlaceholderText(current_.missingPassword ? "Re-enter the missing password before saving"
        : current_.routes.empty() ? "Add a route before saving" : "Name the current setup");
    name_->setMaxLength(64);
    name_->setEnabled(!current_.routes.empty() && !current_.missingPassword);
    saveRow->addWidget(name_, 1);
    auto *saveButton = button("Save Preset", "savePreset", this, true);
    saveButton->setEnabled(false);
    saveRow->addWidget(saveButton);
    layout->addLayout(saveRow);

    auto *content = new QHBoxLayout();
    auto *column = new QVBoxLayout();
    list_ = new QListWidget(this);
    list_->setAccessibleName("Saved presets");
    list_->setObjectName("presetList");
    list_->setSortingEnabled(true);
    list_->setMinimumWidth(196);
    column->addWidget(list_, 1);
    auto *manage = new QHBoxLayout();
    rename_ = button("Rename", "renamePreset", this);
    remove_ = button("Delete", "deletePreset", this);
    manage->addWidget(rename_);
    manage->addWidget(remove_);
    column->addLayout(manage);
    content->addLayout(column, 1);
    preview_ = new QScrollArea(this);
    preview_->setWidgetResizable(true);
    preview_->setFrameShape(QFrame::NoFrame);
    content->addWidget(preview_, 2);
    layout->addLayout(content, 1);
    if (library.hasUnreadable()) {
        layout->addWidget(label("Some presets could not be read and have been left untouched.", this, "presetWarning"));
    }
    hint_ = label({}, this, "panelHint");
    layout->addWidget(hint_);
    auto *actions = new QHBoxLayout();
    auto *close = button("Close", "closePresets", this);
    actions->addWidget(close);
    actions->addStretch();
    levels_ = button("Apply Levels", "applyLevels", this);
    levels_->setToolTip("Change gain, mono and bitrate on matching routes. Keep every mute and live connection.");
    load_ = button("Load Routes", "loadPreset", this, true);
    load_->setToolTip("Replace stopped routes and publisher defaults. Master mute stays as it is.");
    actions->addWidget(levels_);
    actions->addWidget(load_);
    layout->addLayout(actions);

    connect(name_, &QLineEdit::textChanged, this, [saveButton, this](const QString &text) {
        saveButton->setEnabled(name_->isEnabled() && !text.trimmed().isEmpty());
        saveButton->setText(library_.findName(text).isEmpty() ? "Save Preset" : "Update Preset");
    });
    connect(name_, &QLineEdit::returnPressed, saveButton, &QPushButton::click);
    connect(saveButton, &QPushButton::clicked, this, &PresetDialog::save);
    connect(list_, &QListWidget::currentItemChanged, this, &PresetDialog::preview);
    connect(rename_, &QPushButton::clicked, this, &PresetDialog::rename);
    connect(remove_, &QPushButton::clicked, this, &PresetDialog::remove);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(levels_, &QPushButton::clicked, this, [this] { done(ApplyLevels); });
    connect(load_, &QPushButton::clicked, this, [this] {
        if (!running_ && !selection_.routes.empty() && (current_.routes.empty() ||
            confirm("Replace the current routes and publisher defaults? Save any changes you want to keep first. "
                    "The loaded routes will be stopped."))) {
            done(LoadRoutes);
        }
    });
    refreshList();
}

QString PresetDialog::selectedId() const {
    const auto *item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void PresetDialog::refreshList(const QString &selected) {
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (auto it = library_.entries().cbegin(); it != library_.entries().cend(); ++it) {
        auto *item = new QListWidgetItem(it->name);
        item->setData(Qt::UserRole, it.key());
        list_->addItem(item);
        if (it.key() == selected) {
            list_->setCurrentItem(item);
        }
    }
    if (!list_->currentItem()) {
        list_->setCurrentRow(0);
    }
    name_->clear();
    preview();
}

void PresetDialog::preview() {
    const auto it = library_.entries().constFind(selectedId());
    const bool selected = it != library_.entries().cend();
    selection_ = selected ? it->setup : RouteSetup{};
    rename_->setEnabled(selected);
    remove_->setEnabled(selected);
    load_->setEnabled(selected && !running_);
    auto *body = new QWidget();
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(12, 6, 12, 6);
    layout->setSpacing(6);
    int missing = 0;
    for (size_t i = 0; i < selection_.routes.size(); ++i) {
        const auto &route = selection_.routes[i];
        const auto &source = route.source;
        const bool found = std::any_of(sources_.begin(), sources_.end(), [&](const auto &candidate) {
            return util::matchesAudioSource(source, candidate);
        });
        const auto title = route.label.isEmpty() ? QString::fromStdString(util::preferredDisplayName(source)) : route.label;
        layout->addWidget(label(title, body, "routeSource"));
        layout->addWidget(label(QString("%1 dB   /   %2   /   %3 kbps   /   %4")
            .arg(route.mix.gainDb).arg(route.mix.mono ? "Mono" : "Stereo")
            .arg(route.mix.bitrateKbps).arg(route.mix.muted ? "Muted" : "Unmuted"), body, "panelHint"));
        if (found) {
            layout->addWidget(label(QString("Available   /   PID %1").arg(source.processId), body, "presetReady"));
        } else {
            ++missing;
            auto *choices = new SourceChoice(body);
            choices->setObjectName("presetSource");
            choices->setAccessibleName("Replacement for " + title);
            choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            choices->addItem("Missing - keep original source", -1);
            const auto executable = QString::fromStdString(source.executableName);
            for (size_t j = 0; j < sources_.size(); ++j) {
                const auto &candidate = sources_[j];
                if (!executable.isEmpty() &&
                    executable.compare(QString::fromStdString(candidate.executableName), Qt::CaseInsensitive) == 0) {
                    choices->addItem(QString::fromStdString(util::formatSourceLabel(candidate)), int(j));
                }
            }
            choices->setEnabled(choices->count() > 1 && !running_);
            choices->setToolTip("Select a running instance of the saved application or use Replace Source after loading.");
            layout->addWidget(choices);
            connect(choices, &QComboBox::currentIndexChanged, this, [this, choices, i, original = source] {
                const int index = choices->currentData().toInt();
                selection_.routes[i].source = index < 0 ? original : sources_.at(index);
            });
        }
        layout->addSpacing(8);
    }
    if (!selected) {
        layout->addWidget(label("No presets yet. Save a setup to reuse it for another show.", body, "panelHint"));
    }
    layout->addStretch();
    preview_->setWidget(body);
    const bool matches = !missing && matchingLevels(current_, selection_).has_value();
    levels_->setEnabled(matches);
    QString hint = running_ ? "Stop all routes to load a different setup." : "Load Routes leaves publishing stopped.";
    if (matches) {
        hint += " Apply Levels changes gain, mono and bitrate only. All mutes stay as they are.";
    } else if (missing && !running_) {
        hint += " Choose replacements above or use Replace Source later.";
    } else if (selected) {
        hint += " Apply Levels needs the same sources and stream settings.";
    }
    hint_->setText(hint);
}

bool PresetDialog::confirm(const QString &message) {
    QMessageBox box(QMessageBox::Question, "Route presets", {}, QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    box.setText(message);
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}

void PresetDialog::storageError() {
    QMessageBox::warning(this, "Route presets", "Could not save this change in Windows settings.");
}

void PresetDialog::save() {
    const auto name = name_->text().trimmed();
    const auto id = library_.findName(name);
    if (!id.isEmpty() && !confirm("Replace the saved preset '" + name + "' with the current setup?")) {
        return;
    }
    if (!library_.save(name, current_, id)) {
        storageError();
        return;
    }
    refreshList(library_.findName(name));
}

void PresetDialog::rename() {
    const auto id = selectedId();
    const auto entry = library_.entries().value(id);
    QInputDialog dialog(this);
    dialog.setWindowTitle("Rename preset");
    dialog.setLabelText("Preset name");
    dialog.setTextValue(entry.name);
    if (auto *field = dialog.findChild<QLineEdit *>()) {
        field->setMaxLength(64);
    }
    if (!dialog.exec()) {
        return;
    }
    const auto name = dialog.textValue().trimmed();
    const auto existing = library_.findName(name);
    if (name.isEmpty() || (!existing.isEmpty() && existing != id)) {
        QMessageBox::warning(this, "Rename preset", "Choose a unique name for the preset.");
        return;
    }
    if (!library_.save(name, entry.setup, id)) {
        storageError();
        return;
    }
    refreshList(id);
}

void PresetDialog::remove() {
    const auto id = selectedId();
    if (!confirm("Delete the saved preset '" + library_.entries().value(id).name + "'? Current routes will stay unchanged.")) {
        return;
    }
    if (!library_.remove(id)) {
        storageError();
        return;
    }
    refreshList();
}

}  // namespace router::ui
