#include "router/ui/main_window.h"

#include "router/ui/preset_dialog.h"
#include "router/ui/route_widget.h"
#include "router/util/router_text.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QDateTime>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <map>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace router::ui {
namespace {
constexpr int MuteShortcutId = 0x5644;
const QString PasswordRequired = QStringLiteral("Re-enter the password or choose Use Default.");

QString sourcePrimaryLabel(const router::app::SourceInfo &source) {
    return QString::fromStdString(router::util::preferredDisplayName(source));
}

QString sourceListText(const router::app::SourceInfo &source) {
    const QString primary = sourcePrimaryLabel(source);
    const QString executable = QString::fromStdString(router::util::trimCopy(source.executableName));
    return QString("%1\n%2  PID %3%4")
        .arg(primary)
        .arg(executable.isEmpty() ? QStringLiteral("Audio session") : executable)
        .arg(source.processId)
        .arg(source.active ? "  /  Active" : "");
}

}  // namespace

MainWindow::MainWindow(QSettings *settings, QWidget *parent, SourceProvider sources)
    : QMainWindow(parent), settings_(settings), presets_(settings), sourceProvider_(std::move(sources)) {
    setupUi();
    applyTheme();
    loadSettings();
    updateMasterMute();
    configureMuteShortcut();
    refreshSources();
    qApp->installEventFilter(this);

    routeTimer_ = new QTimer(this);
    routeTimer_->setInterval(250);
    connect(routeTimer_, &QTimer::timeout, this, &MainWindow::updateRoutes);
    routeTimer_->start();

    sourceRefreshTimer_ = new QTimer(this);
    sourceRefreshTimer_->setInterval(4000);
    connect(sourceRefreshTimer_, &QTimer::timeout, this, &MainWindow::refreshSources);
    sourceRefreshTimer_->start();
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
#ifdef Q_OS_WIN
    if (registeredMute_) {
        UnregisterHotKey(reinterpret_cast<HWND>(winId()), MuteShortcutId);
    }
#endif
    // Focus loss can emit editingFinished after the route vector has already
    // been destroyed by C++ but before Qt has destroyed the child widgets.
    if (auto *field = focusWidget()) {
        field->clearFocus();
    }
    saveSettings();
    for (auto &route : routes_) {
        if (route && route->publisher) {
            route->widget->disconnect(this);
            route->publisher->stop();
        }
    }
}

void MainWindow::showTemporaryNotice() {
    settingsWarning_->setText("Saved settings are in use or unavailable. This temporary window won't save changes.");
    settingsWarning_->show();
}

void MainWindow::configureMuteShortcut() {
#ifdef Q_OS_WIN
    shortcutWarning_->hide();
    if (globalMute_->isChecked() == registeredMute_) {
        return;
    }
    const auto handle = reinterpret_cast<HWND>(winId());
    if (globalMute_->isChecked()) {
        registeredMute_ = RegisterHotKey(handle, MuteShortcutId, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'M');
        // Preserve the preference if another app has temporarily claimed it.
        shortcutWarning_->setVisible(!registeredMute_);
    } else {
        UnregisterHotKey(handle, MuteShortcutId);
        registeredMute_ = false;
    }
#endif
}

#ifdef Q_OS_WIN
bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result) {
    const auto *msg = static_cast<const MSG *>(message);
    if (msg->message == WM_HOTKEY && msg->wParam == MuteShortcutId && registeredMute_) {
        muteAllButton_->setChecked(true);
        *result = 0;
        return true;
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    // Window shortcuts are suspended by modal dialogs, including nested
    // confirmation prompts. Limit this override to dialogs owned by this window.
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) &&
        QApplication::activeModalWidget()) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_M && key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
            for (QObject *owner = QApplication::activeModalWidget(); owner; owner = owner->parent()) {
                if (owner == this) {
                    key->accept();
                    if (event->type() == QEvent::KeyPress) {
                        muteAllButton_->setChecked(true);
                    }
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (auto *field = focusWidget()) {
        field->clearFocus();
    }
    saveSettings();
    QMainWindow::closeEvent(event);
}

void MainWindow::setupUi() {
    setWindowTitle("VDO Cable");
    resize(QSize(1360, 860).boundedTo(screen()->availableGeometry().size() - QSize(32, 64)));

    auto *central = new QWidget(this);
    auto *rootLayout = new QHBoxLayout(central);
    rootLayout->setContentsMargins(18, 18, 18, 18);
    rootLayout->setSpacing(18);

    auto *leftPanel = new QVBoxLayout();
    leftPanel->setSpacing(12);

    auto *sourceHeader = new QLabel("Sources", central);
    sourceHeader->setObjectName("panelTitle");
    leftPanel->addWidget(sourceHeader);

    sourceHint_ = new QLabel(central);
    sourceHint_->setWordWrap(true);
    sourceHint_->setObjectName("panelHint");
    leftPanel->addWidget(sourceHint_);
    search_ = new QLineEdit(central);
    search_->setObjectName("sourceSearch");
    search_->setPlaceholderText("Find app or PID    Ctrl+F");
    search_->setClearButtonEnabled(true);
    leftPanel->addWidget(search_);
    auto *find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [this] { search_->setFocus(); search_->selectAll(); });
    connect(search_, &QLineEdit::textChanged, this, &MainWindow::filterSources);

    sourceList_ = new QListWidget(central);
    sourceList_->setSelectionMode(QAbstractItemView::SingleSelection);
    sourceList_->setMinimumWidth(284);
    sourceList_->setMinimumHeight(120);
    leftPanel->addWidget(sourceList_, 1);

    auto *sourceButtonRow = new QHBoxLayout();
    refreshSourcesButton_ = new QPushButton("Refresh", central);
    refreshSourcesButton_->setProperty("secondary", true);
    addRouteButton_ = new QPushButton("Add Route", central);
    addRouteButton_->setObjectName("addRoute");
    addRouteButton_->setEnabled(false);
    sourceButtonRow->addWidget(refreshSourcesButton_);
    sourceButtonRow->addWidget(addRouteButton_);
    leftPanel->addLayout(sourceButtonRow);

    auto *settingsBox = new QGroupBox("Publisher Defaults", central);
    auto *settingsLayout = new QGridLayout(settingsBox);
    serverInput_ = new QLineEdit("wss://wss.vdo.ninja", settingsBox);
    saltInput_ = new QLineEdit("vdo.ninja", settingsBox);
    viewerLimitSpin_ = new QSpinBox(settingsBox);
    viewerLimitSpin_->setObjectName("maxViewers");
    viewerLimitSpin_->setRange(1, 64);
    viewerLimitSpin_->setValue(8);
    settingsLayout->addWidget(new QLabel("WebSocket", settingsBox), 0, 0);
    settingsLayout->addWidget(serverInput_, 0, 1);
    settingsLayout->addWidget(new QLabel("Salt", settingsBox), 1, 0);
    settingsLayout->addWidget(saltInput_, 1, 1);
    settingsLayout->addWidget(new QLabel("Max Viewers", settingsBox), 2, 0);
    settingsLayout->addWidget(viewerLimitSpin_, 2, 1);
    globalMute_ = new QCheckBox("Use Ctrl+Shift+M in other apps", settingsBox);
    globalMute_->setObjectName("globalMuteShortcut");
    globalMute_->setToolTip("Reserve this shortcut in Windows while VDO Cable is running. It only mutes.");
    settingsLayout->addWidget(globalMute_, 3, 0, 1, 2);
    shortcutWarning_ = new QLabel("Shortcut busy. Mute works only here. Turn this option off and on to retry.", settingsBox);
    shortcutWarning_->setObjectName("shortcutWarning");
    shortcutWarning_->setWordWrap(true);
    shortcutWarning_->hide();
    settingsLayout->addWidget(shortcutWarning_, 4, 0, 1, 2);
    connect(globalMute_, &QCheckBox::toggled, this, [this] {
        configureMuteShortcut();
        saveSettings();
    });
    leftPanel->addWidget(settingsBox);

    rootLayout->addLayout(leftPanel, 0);

    auto *rightPanel = new QVBoxLayout();
    rightPanel->setSpacing(12);

    auto *routesHeader = new QLabel("Routes", central);
    routesHeader->setObjectName("panelTitle");
    auto *titleRow = new QHBoxLayout();
    titleRow->addWidget(routesHeader);
    setupStatus_ = new QLabel(central);
    setupStatus_->setObjectName("setupStatus");
    titleRow->addWidget(setupStatus_);
    titleRow->addStretch();
    auto *presets = new QPushButton("Presets", central);
    presets->setProperty("secondary", true);
    presets->setObjectName("routePresets");
    presets->setToolTip("Save a setup, load stopped routes or apply levels to matching routes.");
    connect(presets, &QPushButton::clicked, this, &MainWindow::showPresets);
    titleRow->addWidget(presets);
    rightPanel->addLayout(titleRow);

    auto *routesHint = new QLabel(
        "Start a route and copy its link to share audio. To reuse a stopped route, select an app and click Replace Source.",
        central);
    routesHint->setWordWrap(true);
    routesHint->setObjectName("panelHint");
    rightPanel->addWidget(routesHint);
    settingsWarning_ = new QLabel(central);
    settingsWarning_->setObjectName("settingsWarning");
    settingsWarning_->setWordWrap(true);
    settingsWarning_->hide();
    rightPanel->addWidget(settingsWarning_);

    auto *bulkRow = new QHBoxLayout();
    startAllButton_ = new QPushButton("Start All", central);
    stopAllButton_ = new QPushButton("Stop All", central);
    stopAllButton_->setProperty("secondary", true);
    muteAllButton_ = new QPushButton("Mute All", central);
    muteAllButton_->setObjectName("muteAll");
    muteAllButton_->setCheckable(true);
    muteAllButton_->setProperty("secondary", true);
    muteAllButton_->setToolTip("Ctrl+Shift+M silences every route. Restore the previous mix with this button.");
    auto *muteShortcut = new QShortcut(QKeySequence("Ctrl+Shift+M"), this);
    muteShortcut->setObjectName("muteShortcut");
    muteShortcut->setAutoRepeat(false);
    connect(muteShortcut, &QShortcut::activated, this, [this] { muteAllButton_->setChecked(true); });
    connect(muteAllButton_, &QPushButton::toggled, this, [this] {
        updateMasterMute();
        saveSettings();
    });
    compact_ = new QCheckBox("Compact mixer", central);
    compact_->setObjectName("compactMixer");
    connect(compact_, &QCheckBox::toggled, this, [this](bool compact) {
        for (auto &route : routes_) {
            route->widget->setCompact(compact);
        }
        saveSettings();
    });
    bulkRow->addWidget(startAllButton_);
    bulkRow->addWidget(stopAllButton_);
    bulkRow->addWidget(muteAllButton_);
    bulkRow->addStretch();
    auto *diagnosticsButton = new QPushButton("Copy Diagnostics", central);
    diagnosticsButton->setProperty("secondary", true);
    diagnosticsButton->setToolTip("Copy route health to the clipboard without app names, stream IDs, rooms, links or passwords.");
    auto *resetText = new QTimer(diagnosticsButton);
    resetText->setSingleShot(true);
    connect(diagnosticsButton, &QPushButton::clicked, this, [this, diagnosticsButton, resetText] {
        QGuiApplication::clipboard()->setText(diagnostics());
        diagnosticsButton->setText("Copied");
        resetText->start(2000);
    });
    connect(resetText, &QTimer::timeout, diagnosticsButton, [diagnosticsButton] {
        diagnosticsButton->setText("Copy Diagnostics");
    });
    bulkRow->addWidget(diagnosticsButton);
    bulkRow->addSpacing(6);
    bulkRow->addWidget(compact_);
    rightPanel->addLayout(bulkRow);

    auto *scrollArea = new QScrollArea(central);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    routeContainer_ = new QWidget(scrollArea);
    routeLayout_ = new QVBoxLayout(routeContainer_);
    routeLayout_->setContentsMargins(0, 0, 0, 0);
    routeLayout_->setSpacing(12);
    emptyRoutes_ = new QLabel("Select a source and click Add Route to set up your first stream.", routeContainer_);
    emptyRoutes_->setObjectName("emptyRoutes");
    emptyRoutes_->setWordWrap(true);
    emptyRoutes_->setAlignment(Qt::AlignCenter);
    routeLayout_->addWidget(emptyRoutes_);
    routeLayout_->addStretch();
    scrollArea->setWidget(routeContainer_);
    rightPanel->addWidget(scrollArea, 1);

    rootLayout->addLayout(rightPanel, 1);
    setCentralWidget(central);

    connect(refreshSourcesButton_, &QPushButton::clicked, this, &MainWindow::refreshSources);
    connect(addRouteButton_, &QPushButton::clicked, this, &MainWindow::addRouteFromSelection);
    connect(sourceList_, &QListWidget::currentRowChanged, this, &MainWindow::updateSelection);
    connect(sourceList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        addRouteFromSelection();
    });
    connect(startAllButton_, &QPushButton::clicked, this, [this]() {
        for (auto &route : routes_) {
            if (route) {
                startRoute(*route);
            }
        }
    });
    connect(stopAllButton_, &QPushButton::clicked, this, [this]() {
        for (auto &route : routes_) {
            if (route) {
                stopRoute(*route);
            }
        }
    });
    connect(serverInput_, &QLineEdit::textChanged, this, [this]() {
        saveSettings();
    });
    connect(saltInput_, &QLineEdit::textChanged, this, [this]() {
        updateRouteConflictIndicators();
        saveSettings();
    });
    connect(viewerLimitSpin_,
            qOverload<int>(&QSpinBox::valueChanged),
            this,
            [this](int) {
                saveSettings();
            });
}

void MainWindow::applyTheme() {
    setStyleSheet(R"(
        QWidget {
            background: #111418;
            color: #f1eee7;
            font-size: 13px;
        }
        QLabel {
            background: transparent;
        }
        QMainWindow {
            background: #111418;
        }
        QLabel#panelTitle {
            font-size: 22px;
            font-weight: 700;
            color: #f6f0df;
        }
        QLabel#panelHint {
            color: #b8b09b;
        }
        QLabel#presetReady { color: #8cedc0; }
        QLabel#presetWarning, QLabel#setupStatus, QLabel#settingsWarning { color: #ffbb73; }
        QListWidget, QLineEdit, QSpinBox, QComboBox, QGroupBox {
            background: #191d22;
            border: 1px solid #2b323a;
            border-radius: 8px;
        }
        QLineEdit[error="true"] {
            border: 1px solid #cf5f58;
            background: #2a1b1a;
            color: #ffe7e4;
        }
        QLineEdit, QSpinBox, QComboBox {
            padding: 4px 7px;
        }
        QLineEdit:focus, QSpinBox:focus {
            border-color: #d97a2b;
        }
        QListWidget::item {
            padding: 8px;
            border-radius: 6px;
        }
        QListWidget::item:selected {
            background: #d97a2b;
            color: #161616;
        }
        QPushButton {
            background: #d97a2b;
            color: #161616;
            border: none;
            border-radius: 8px;
            padding: 8px 14px;
            font-weight: 700;
        }
        QPushButton[secondary="true"]:enabled {
            background: #303a46;
            color: #e1e8ee;
        }
        QPushButton:disabled {
            background: #232931;
            color: #84909d;
        }
        QPushButton:hover:!disabled {
            background: #ef8d3d;
            color: #161616;
        }
        QPushButton[secondary="true"]:enabled:hover {
            background: #414f5e;
            color: #ffffff;
        }
        QPushButton#routeMute:checked, QPushButton#muteAll:checked {
            background: #993c3a;
            color: #fff2ed;
        }
        QPushButton#mono:checked {
            background: #216753;
            color: #defcf2;
        }
        QWidget#routeSettings, QSlider, QCheckBox {
            background: transparent;
        }
        QCheckBox::indicator {
            width: 13px;
            height: 13px;
            border: 1px solid #7d8995;
            border-radius: 4px;
            background: #111418;
        }
        QCheckBox::indicator:checked {
            background: #d97a2b;
            border: 2px solid #ffdfa9;
            width: 11px;
            height: 11px;
        }
        QSlider::groove:horizontal {
            background: #404a55;
            border-radius: 3px;
            height: 6px;
        }
        QSlider::sub-page:horizontal {
            background: #d97a2b;
            border-radius: 3px;
        }
        QSlider::handle:horizontal {
            background: #ffebca;
            margin: -6px 0;
            width: 12px;
            border-radius: 4px;
        }
        QGroupBox {
            margin-top: 8px;
            padding: 14px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 4px;
        }
        QFrame#routeCard {
            background: #171b20;
            border: 1px solid #2e363f;
            border-radius: 12px;
        }
        QLabel#routeSource {
            font-size: 15px;
            font-weight: 700;
            color: #f6f0df;
        }
        QLabel#routeStatus {
            padding: 6px 10px;
            border-radius: 7px;
            background: #28313a;
            color: #d8e0ea;
        }
        QLabel#routeStatus[publishing="true"] {
            background: #193f35;
            color: #8cedc0;
        }
        QLabel#routeStatus[error="true"] {
            background: #512729;
            color: #ffd3d0;
        }
        QLabel#feedback { color: #9dc4d4; }
        QLabel#feedback[warning="true"], QLabel#shortcutWarning { color: #ffbb73; }
        QLabel#emptyRoutes {
            color: #b8c1ca;
            padding: 36px;
            border: 1px dashed #404a55;
            border-radius: 12px;
        }
        QProgressBar {
            border: 1px solid #303841;
            border-radius: 8px;
            background: #111418;
            text-align: center;
            min-height: 22px;
        }
        QProgressBar::chunk {
            background: #226b57;
            border-radius: 7px;
        }
        QProgressBar[level="high"]::chunk { background: #8c5619; }
        QProgressBar[level="clip"], QProgressBar[level="clip"]::chunk { background: #9e3935; }
        QProgressBar[level="muted"] { background: #4d272a; color: #ffdad5; }
    )");
}

void MainWindow::refreshSources() {
    const int selectedRow = selectedSource();
    const auto selected = selectedRow >= 0 ? sources_.at(selectedRow) : router::app::SourceInfo{};
    const auto scroll = sourceList_->verticalScrollBar()->value();
    const QSignalBlocker blocker(sourceList_);
    sources_ = sourceProvider_();
    sourceList_->clear();
    for (const auto &source : sources_) {
        auto *item = new QListWidgetItem(sourceListText(source));
        sourceList_->addItem(item);
        if (router::util::matchesAudioSource(selected, source)) {
            sourceList_->setCurrentItem(item);
        }
    }
    filterSources();
    sourceList_->verticalScrollBar()->setValue(scroll);

    std::map<uint32_t, router::app::SourceInfo> sourceMap;
    for (const auto &source : sources_) {
        sourceMap[source.processId] = source;
    }

    for (auto &route : routes_) {
        if (!route) {
            continue;
        }
        const auto it = sourceMap.find(route->source.processId);
        route->available = it != sourceMap.end() && router::util::matchesAudioSource(route->source, it->second);
        if (route->available) {
            route->source = it->second;
        }
        route->widget->setSourceLabel(QString::fromStdString(router::app::AudioRoutePublisher::formatSourceLabel(route->source)));
    }
    updateRoutes();
}

void MainWindow::filterSources() {
    const auto query = search_->text().trimmed();
    const QSignalBlocker blocker(sourceList_);
    int matches = 0;
    for (int i = 0; i < sourceList_->count(); ++i) {
        auto *item = sourceList_->item(i);
        const bool visible = item->text().contains(query, Qt::CaseInsensitive);
        item->setHidden(!visible);
        matches += visible;
    }
    if (selectedSource() < 0) {
        sourceList_->setCurrentRow(-1);
    }
    sourceHint_->setText(sources_.empty() ? "Play audio in an app to make it appear here."
        : !matches ? "No matches. Try another app name or PID."
        : "Select an application to add or replace a source.");
    updateSelection();
}

int MainWindow::selectedSource() const {
    const int row = sourceList_->currentRow();
    return row >= 0 && row < static_cast<int>(sources_.size()) && !sourceList_->item(row)->isHidden() ? row : -1;
}

void MainWindow::updateSelection() {
    const int row = selectedSource();
    const bool available = row >= 0;
    addRouteButton_->setEnabled(available);
    for (auto &route : routes_) {
        route->widget->setReplacementAvailable(available && !route->publisher->isRunning() &&
            !router::util::matchesAudioSource(route->source, sources_[row]));
    }
}

void MainWindow::addRouteFromSelection() {
    const int row = selectedSource();
    if (row < 0) {
        return;
    }
    compact_->setChecked(false);

    auto entry = std::make_unique<RouteEntry>();
    entry->source = sources_[static_cast<size_t>(row)];
    entry->publisher = std::make_unique<router::app::AudioRoutePublisher>();
    entry->widget = new RouteWidget(routeContainer_);
    entry->widget->setSourceLabel(QString::fromStdString(router::app::AudioRoutePublisher::formatSourceLabel(entry->source)));
    entry->widget->setLabelText(sourcePrimaryLabel(entry->source));
    entry->widget->setStreamId(makeDefaultStreamId(entry->source));
    attachRoute(std::move(entry));
    updateSelection();
    updateRouteConflictIndicators();
    saveSettings();
}

void MainWindow::attachRoute(std::unique_ptr<RouteEntry> entry) {
    auto *entryPtr = entry.get();
    connect(entry->widget, &RouteWidget::startRequested, this, [this, entryPtr]() {
        startRoute(*entryPtr);
    });
    connect(entry->widget, &RouteWidget::stopRequested, this, [this, entryPtr]() {
        stopRoute(*entryPtr);
    });
    connect(entry->widget, &RouteWidget::replaceSourceRequested, this, [this, entryPtr]() {
        const int row = selectedSource();
        if (entryPtr->publisher->isRunning() || row < 0) {
            return;
        }
        stopRoute(*entryPtr);
        entryPtr->source = sources_[row];
        entryPtr->available = true;
        entryPtr->widget->setSourceLabel(QString::fromStdString(router::util::formatSourceLabel(entryPtr->source)));
        updateRoutes();
        saveSettings();
    });
    connect(entry->widget, &RouteWidget::removeRequested, this, [this, entryPtr]() {
        removeRoute(entryPtr);
    });
    connect(entry->widget, &RouteWidget::useDefaultRequested, this, [this, entryPtr] {
        if (!entryPtr->password.locked() || entryPtr->publisher->isRunning()) {
            return;
        }
        if (QMessageBox::question(this, "Use default password",
                "Discard the unreadable password and use the VDO.Ninja default? The viewing link may change.",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
            entryPtr->password = {};
            entryPtr->widget->setPassword({});
            saveSettings();
            updateRoutes();
        }
    });
    connect(entry->widget, &RouteWidget::findSourceRequested, this, [this, entryPtr] {
        compact_->setChecked(false);
        refreshSources();
        sourceList_->setCurrentRow(-1);
        search_->setText(QString::fromStdString(entryPtr->source.executableName));
        search_->setFocus();
        search_->selectAll();
    });
    connect(entry->widget, &RouteWidget::configurationChanged, this, [this]() {
        updateRouteConflictIndicators();
        saveSettings();
    });
    connect(entry->widget, &RouteWidget::mixChanged, this, [this, entryPtr] {
        applyMix(*entryPtr);
        saveSettings();
    });

    emptyRoutes_->hide();
    entry->widget->setCompact(compact_->isChecked());
    applyMix(*entry);
    routeLayout_->insertWidget(routeLayout_->count() - 1, entry->widget);
    routes_.push_back(std::move(entry));
}

void MainWindow::applyMix(RouteEntry &route) {
    const bool masterMuted = muteAllButton_->isChecked();
    auto mix = route.widget->mix();
    mix.muted |= masterMuted;
    route.publisher->setMix(mix);
    route.widget->setMasterMuted(masterMuted);
    route.widget->setMeter(route.publisher->levels());
}

void MainWindow::updateMasterMute() {
    muteAllButton_->setText(muteAllButton_->isChecked() ? "Restore Mix" : "Mute All");
    QString title = settings_ ? "VDO Cable" : "VDO Cable - Temporary session";
    if (muteAllButton_->isChecked()) {
        title += " - All routes muted";
    }
    setWindowTitle(title);
    for (auto &route : routes_) {
        applyMix(*route);
    }
}

QString MainWindow::diagnostics() const {
    // Construct an allowlist. Even a server alert can contain a private ID.
    QStringList lines;
    lines << QString("VDO Cable %1  /  Qt %2").arg(QCoreApplication::applicationVersion(), qVersion())
          << QString("Routes %1  /  Master mute %2").arg(routes_.size())
                .arg(muteAllButton_->isChecked() ? "on" : "off");
    int index = 0;
    for (const auto &route : routes_) {
        const auto &publisher = *route->publisher;
        const auto mix = route->widget->mix();
        const auto stats = publisher.feedback();
        const auto levels = publisher.levels();
        const auto state = publisher.isLive() ? "live" : publisher.isRunning() ? "connecting"
            : publisher.lastError().empty() ? "stopped" : "error";
        lines << QString("Route %1  /  %2  /  %3 dB  /  %4  /  %5  /  %6 kbps per viewer")
                    .arg(++index).arg(state).arg(mix.gainDb).arg(mix.mono ? "mono" : "stereo")
                    .arg(mix.muted || muteAllButton_->isChecked() ? "muted" : "unmuted")
                    .arg(mix.bitrateKbps);
        if (publisher.isRunning()) {
            lines << QString("  Input %1  /  Clipping %2  /  %3 viewers  /  %4 reporting")
                        .arg(levels.inputActive ? "active" : "quiet").arg(levels.clipped ? "yes" : "no")
                        .arg(stats.viewers).arg(stats.reporting);
            if (stats.reporting) {
                lines << QString("  Highest loss %1%  /  Highest RTT %2")
                            .arg(stats.maxLossPercent, 0, 'f', 1)
                            .arg(stats.maxRttMs < 0 ? "unavailable" : QString("%1 ms").arg(stats.maxRttMs));
            }
        }
    }
    return lines.join('\n');
}

void MainWindow::startRoute(RouteEntry &route) {
    if (route.publisher->isRunning()) {
        return;
    }
    if (route.password.locked()) {
        compact_->setChecked(false);
        route.widget->setStatusText(PasswordRequired, true);
        return;
    }
    router::app::StartOptions options;
    options.streamId = router::util::sanitizeRouteId(route.widget->streamId().trimmed().toStdString(), 64);
    if (options.streamId.empty()) {
        options.streamId = makeDefaultStreamId(route.source).toStdString();
        route.widget->setStreamId(QString::fromStdString(options.streamId));
    }
    options.room = route.widget->room().trimmed().toStdString();
    options.password = route.widget->password().trimmed().toStdString();
    if (router::util::isEncryptionDisabled(options.password)) {
        options.password = "false";
    }
    options.label = route.widget->label().trimmed().toStdString();
    if (options.label.empty()) {
        options.label = sourcePrimaryLabel(route.source).toStdString();
        route.widget->setLabelText(QString::fromStdString(options.label));
    }
    options.server = serverInput_->text().trimmed().isEmpty()
        ? "wss://wss.vdo.ninja"
        : serverInput_->text().trimmed().toStdString();
    options.salt = options.room.empty() || saltInput_->text().trimmed().isEmpty()
        ? "vdo.ninja"
        : saltInput_->text().trimmed().toStdString();
    options.maxViewers = viewerLimitSpin_->value();
    updateRouteConflictIndicators();

    const QString publishKey = routePublishKey(route);
    if (!publishKey.isEmpty()) {
        const int duplicates = static_cast<int>(std::count_if(routes_.begin(), routes_.end(), [this, &route, &publishKey](const auto &entry) {
            return entry && entry.get() != &route && routePublishKey(*entry) == publishKey;
        }));
        if (duplicates > 0) {
            const QString message =
                QString("Another route already resolves to the same published Stream ID (%1). Change the Stream ID or password before starting.")
                    .arg(publishKey);
            route.widget->setStatusText(message, true);
            route.widget->setStreamIdConflict(true, message);
            QMessageBox::warning(this, "Duplicate Stream ID", message);
            return;
        }
    }

    route.widget->setStatusText("Starting...", false);
    route.livePublishKey = publishKey;
    const bool started = route.publisher->start(route.source, options);
    route.widget->setLive(started);
    route.widget->setStatusText(QString::fromStdString(route.publisher->status()),
                                !route.publisher->lastError().empty() && !route.publisher->isLive());
    route.widget->setViewUrl(QString::fromStdString(route.publisher->shareLink()));
    route.lastObservedError.clear();
    saveSettings();
}

void MainWindow::stopRoute(RouteEntry &route) {
    route.publisher->stop();
    route.widget->setLive(false);
    route.widget->setViewUrl(QString());
    route.widget->setStatusText("Stopped", false);
    route.lastObservedError.clear();
    updateSelection();
    updateRouteConflictIndicators();
}

void MainWindow::removeRoute(RouteEntry *route) {
    const auto it = std::find_if(routes_.begin(), routes_.end(), [route](const auto &entry) {
        return entry.get() == route;
    });
    if (it == routes_.end()) {
        return;
    }

    (*it)->publisher->stop();
    (*it)->widget->disconnect(this);
    routeLayout_->removeWidget((*it)->widget);
    (*it)->widget->deleteLater();
    routes_.erase(it);
    emptyRoutes_->setVisible(routes_.empty());
    updateRouteConflictIndicators();
    saveSettings();
}

void MainWindow::updateRoutes() {
    int missing = 0;
    for (auto &route : routes_) {
        if (!route) {
            continue;
        }
        const bool running = route->publisher->isRunning();
        const bool unavailable = !running && !route->available;
        missing += unavailable;
        route->widget->setLive(running);
        route->widget->setSourceMissing(unavailable);
        route->widget->setPasswordRequired(route->password.locked());
        const QString errorText = QString::fromStdString(route->publisher->lastError());
        auto status = QString::fromStdString(route->publisher->status());
        const auto feedback = route->publisher->feedback();
        if (status == "Live") {
            const int count = feedback.viewers;
            status = count == 1 ? "Live - 1 viewer" : QString("Live - %1 viewers").arg(count);
        }
        if (unavailable && errorText.isEmpty()) {
            status = "Source missing";
        }
        if (route->password.locked()) {
            status = PasswordRequired;
        }
        route->widget->setStatusText(status, unavailable || route->password.locked() ||
                                            (!errorText.isEmpty() && !route->publisher->isLive()));
        route->widget->setViewUrl(QString::fromStdString(route->publisher->shareLink()));
        route->widget->setMeter(route->publisher->levels());
        route->widget->setFeedback(feedback);
        if (!errorText.isEmpty() && errorText != route->lastObservedError &&
            router::util::isStreamIdInUseAlert(errorText.toStdString())) {
            route->lastObservedError = errorText;
            QMessageBox::warning(this,
                                 "Stream ID In Use",
                                 QString("%1\n\nThe route was stopped to avoid conflicting publishes.").arg(errorText));
        }
        route->lastObservedError = errorText;
    }
    setupStatus_->setText(missing ? QString("%1 missing").arg(missing) : QString());
    setupStatus_->setVisible(missing > 0);
    updateSelection();
    updateRouteConflictIndicators();
}

RouteSetup MainWindow::currentSetup() const {
    RouteSetup setup{serverInput_->text().trimmed(), saltInput_->text().trimmed(), viewerLimitSpin_->value()};
    for (const auto &route : routes_) {
        auto *widget = route->widget;
        setup.missingPassword |= route->password.locked();
        setup.routes.push_back({route->source, widget->streamId().trimmed(), widget->room().trimmed(),
                                widget->password(), widget->label().trimmed(), widget->mix()});
    }
    return setup;
}

void MainWindow::showPresets() {
    const auto running = [this] {
        return std::any_of(routes_.begin(), routes_.end(), [](const auto &route) {
            return route->publisher->isRunning();
        });
    };
    refreshSources();
    auto available = sources_;
    // A live process can release its Windows audio session during silence.
    // Its publisher still holds the process handle and can safely change gain.
    for (const auto &route : routes_) {
        if (!route->available && route->publisher->isRunning()) {
            available.push_back(route->source);
        }
    }
    PresetDialog dialog(presets_, currentSetup(), std::move(available), running(), this);
    const auto action = dialog.exec();
    if (action == PresetDialog::ApplyLevels) {
        // Sources may have exited while the operator reviewed the preview.
        refreshSources();
        const auto levels = matchingLevels(currentSetup(), dialog.selection());
        if (!levels || std::any_of(routes_.begin(), routes_.end(), [](const auto &route) {
                return !route->available && !route->publisher->isRunning();
            })) {
            QMessageBox::warning(this, "Route presets", "The routes have changed. No levels were applied.");
            return;
        }
        for (size_t i = 0; i < routes_.size(); ++i) {
            routes_[i]->widget->setMix(levels->at(i));
            applyMix(*routes_[i]);
        }
    } else if (action == PresetDialog::LoadRoutes && !running()) {
        restoreSetup(dialog.selection());
        refreshSources();
    } else {
        return;
    }
    saveSettings();
}

void MainWindow::restoreSetup(const RouteSetup &setup) {
    const QSignalBlocker serverBlocker(serverInput_);
    const QSignalBlocker saltBlocker(saltInput_);
    const QSignalBlocker viewerLimitBlocker(viewerLimitSpin_);
    serverInput_->setText(setup.server);
    saltInput_->setText(setup.salt);
    viewerLimitSpin_->setValue(setup.maxViewers);
    for (auto &route : routes_) {
        route->widget->disconnect(this);
        routeLayout_->removeWidget(route->widget);
        delete route->widget;
    }
    routes_.clear();
    emptyRoutes_->setVisible(setup.routes.empty());
    for (const auto &saved : setup.routes) {
        auto entry = std::make_unique<RouteEntry>();
        entry->source = saved.source;
        entry->publisher = std::make_unique<router::app::AudioRoutePublisher>();
        entry->widget = new RouteWidget(routeContainer_);
        entry->widget->setSourceLabel(QString::fromStdString(router::util::formatSourceLabel(saved.source)));
        entry->widget->setStreamId(saved.streamId);
        entry->widget->setRoom(saved.room);
        entry->widget->setPassword(saved.password);
        entry->widget->setLabelText(saved.label);
        entry->widget->setMix(saved.mix);
        attachRoute(std::move(entry));
    }
}

void MainWindow::loadSettings() {
    if (!settings_) {
        return;
    }
    auto &settings = *settings_;
    // Autosave must wait until the route array and all defaults have been restored.
    const QSignalBlocker muteBlocker(muteAllButton_);
    const QSignalBlocker compactBlocker(compact_);
    const QSignalBlocker shortcutBlocker(globalMute_);
    muteAllButton_->setChecked(settings.value("masterMuted", false).toBool());
    compact_->setChecked(settings.value("compactMixer", false).toBool());
    globalMute_->setChecked(settings.value("globalMuteShortcut", false).toBool());
    RouteSetup setup{settings.value("server", "wss://wss.vdo.ninja").toString(),
                     settings.value("salt", "vdo.ninja").toString(), settings.value("maxViewers", 8).toInt()};

    std::vector<RoutePassword> passwords;
    const int routeCount = settings.beginReadArray("routes");
    for (int i = 0; i < routeCount; ++i) {
        settings.setArrayIndex(i);
        router::app::SourceInfo source;
        source.processId = settings.value("processId").toUInt();
        source.createdAt = settings.value("createdAt").toULongLong();
        source.displayName = settings.value("displayName").toString().toStdString();
        source.executableName = settings.value("executableName").toString().toStdString();

        const auto mix = audio::checkedMix(settings.value("gainDb", 0).toInt(),
                                           settings.value("bitrateKbps", audio::DefaultBitrateKbps).toInt(),
                                           settings.value("mono", false).toBool(),
                                           settings.value("muted", false).toBool());
        passwords.push_back(RoutePassword::read(settings));
        if (passwords.back().locked()) {
            compact_->setChecked(false);
        }
        setup.routes.push_back({source, settings.value("streamId").toString(), settings.value("room").toString(),
                                passwords.back().value(),
                                settings.value("label", sourcePrimaryLabel(source)).toString(), mix});
    }
    settings.endArray();
    restoreSetup(setup);
    for (size_t i = 0; i < routes_.size(); ++i) {
        routes_[i]->password = std::move(passwords[i]);
    }
}

void MainWindow::saveSettings() const {
    if (!settings_) {
        return;
    }
    for (auto &route : routes_) {
        const auto value = route->widget->editingPassword() ? route->password.value() : route->widget->password();
        if (!route->password.prepare(value)) {
            settingsWarning_->setText("Windows could not protect a password. Changes have not been saved.");
            settingsWarning_->show();
            return;
        }
    }
    QSettings settings(settings_->fileName(), settings_->format());
    settings.setValue("server", serverInput_->text().trimmed());
    settings.setValue("salt", saltInput_->text().trimmed());
    settings.setValue("maxViewers", viewerLimitSpin_->value());
    settings.setValue("masterMuted", muteAllButton_->isChecked());
    settings.setValue("compactMixer", compact_->isChecked());
    settings.setValue("globalMuteShortcut", globalMute_->isChecked());

    // QSettings leaves old array elements behind when a shorter preset is loaded.
    const int previous = settings.value("routes/size", 0).toInt();
    for (int i = previous; i > static_cast<int>(routes_.size()); --i) {
        settings.remove(QString("routes/%1").arg(i));
    }
    settings.beginWriteArray("routes", static_cast<int>(routes_.size()));
    for (int i = 0; i < static_cast<int>(routes_.size()); ++i) {
        settings.setArrayIndex(i);
        const auto &route = routes_[static_cast<size_t>(i)];
        settings.setValue("processId", route->source.processId);
        settings.setValue("createdAt", qulonglong(route->source.createdAt));
        settings.setValue("displayName", QString::fromStdString(route->source.displayName));
        settings.setValue("executableName", QString::fromStdString(route->source.executableName));
        settings.setValue("streamId", route->widget->streamId().trimmed());
        settings.setValue("room", route->widget->room().trimmed());
        route->password.write(settings);
        settings.setValue("label", route->widget->label().trimmed());
        const auto mix = route->widget->mix();
        settings.setValue("gainDb", mix.gainDb);
        settings.setValue("bitrateKbps", static_cast<int>(mix.bitrateKbps));
        settings.setValue("mono", mix.mono);
        settings.setValue("muted", mix.muted);
    }
    settings.endArray();
    settingsWarning_->setText("Windows could not save the current setup. Check your settings permissions.");
    settingsWarning_->setVisible(settings.status() != QSettings::NoError);
}

QString MainWindow::makeDefaultStreamId(const router::app::SourceInfo &source) const {
    return QString::fromStdString(
        router::util::makeDefaultStreamId(source, static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch())));
}

QString MainWindow::routePublishKey(const RouteEntry &route) const {
    if (route.publisher->isRunning()) {
        return route.livePublishKey;
    }
    const std::string sanitized =
        router::util::sanitizeRouteId(route.widget->streamId().trimmed().toStdString(), 64);
    if (sanitized.empty()) {
        return QString();
    }
    // Only joining a room configures a custom salt on the signaling connection.
    const std::string salt = route.widget->room().trimmed().isEmpty() || saltInput_->text().trimmed().isEmpty()
        ? "vdo.ninja"
        : saltInput_->text().trimmed().toStdString();
    return QString::fromStdString(router::util::effectivePublishedStreamId(
        sanitized,
        route.widget->password().trimmed().toStdString(),
        salt));
}

void MainWindow::updateRouteConflictIndicators() {
    std::map<QString, int> publishKeys;
    for (const auto &route : routes_) {
        if (!route) {
            continue;
        }
        const QString key = routePublishKey(*route);
        if (!key.isEmpty()) {
            publishKeys[key] += 1;
        }
    }

    for (const auto &route : routes_) {
        if (!route) {
            continue;
        }
        const QString key = routePublishKey(*route);
        const bool conflict = !key.isEmpty() && publishKeys[key] > 1;
        const QString tooltip = conflict
            ? QString("Another route in this app resolves to the same published Stream ID: %1").arg(key)
            : QString();
        route->widget->setStreamIdConflict(conflict, tooltip);
    }
}

}  // namespace router::ui
