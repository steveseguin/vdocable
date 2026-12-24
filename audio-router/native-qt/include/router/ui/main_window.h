#pragma once

#include <QMainWindow>

#include <functional>
#include <memory>
#include <vector>

#include "router/app/audio_route_publisher.h"
#include "router/ui/route_presets.h"

class QCheckBox;
class QLabel;
class QListWidget;
class QLineEdit;
class QPushButton;
class QSettings;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace router::ui {

class RouteWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    using SourceProvider = std::function<std::vector<router::app::SourceInfo>()>;
    explicit MainWindow(QSettings *settings, QWidget *parent = nullptr,
                        SourceProvider sources = router::app::AudioRoutePublisher::listAudioSources);
    ~MainWindow() override;
    QString diagnostics() const;
    void showTemporaryNotice();

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
#endif

  private:
    struct RouteEntry {
        router::app::SourceInfo source;
        std::unique_ptr<router::app::AudioRoutePublisher> publisher;
        RouteWidget *widget = nullptr;
        QString livePublishKey;
        QString lastObservedError;
        RoutePassword password;
        bool available = true;
    };

    void setupUi();
    void applyTheme();
    void refreshSources();
    void filterSources();
    int selectedSource() const;
    void addRouteFromSelection();
    void attachRoute(std::unique_ptr<RouteEntry> entry);
    void updateSelection();
    void applyMix(RouteEntry &route);
    void updateMasterMute();
    void configureMuteShortcut();
    void startRoute(RouteEntry &route);
    void stopRoute(RouteEntry &route);
    void removeRoute(RouteEntry *route);
    void updateRoutes();
    void updateRouteConflictIndicators();
    void showPresets();
    RouteSetup currentSetup() const;
    void restoreSetup(const RouteSetup &setup);
    void loadSettings();
    void saveSettings() const;
    QString makeDefaultStreamId(const router::app::SourceInfo &source) const;
    QString routePublishKey(const RouteEntry &route) const;

    QSettings *settings_;
    PresetLibrary presets_;
    SourceProvider sourceProvider_;
    QListWidget *sourceList_ = nullptr;
    QLineEdit *search_ = nullptr;
    QLabel *sourceHint_ = nullptr;
    QLabel *emptyRoutes_ = nullptr;
    QLabel *setupStatus_ = nullptr;
    QLabel *settingsWarning_ = nullptr;
    QPushButton *refreshSourcesButton_ = nullptr;
    QPushButton *addRouteButton_ = nullptr;
    QPushButton *startAllButton_ = nullptr;
    QPushButton *stopAllButton_ = nullptr;
    QPushButton *muteAllButton_ = nullptr;
    QCheckBox *compact_ = nullptr;
    QCheckBox *globalMute_ = nullptr;
    QLabel *shortcutWarning_ = nullptr;
    bool registeredMute_ = false;
    QLineEdit *serverInput_ = nullptr;
    QLineEdit *saltInput_ = nullptr;
    QSpinBox *viewerLimitSpin_ = nullptr;
    QWidget *routeContainer_ = nullptr;
    QVBoxLayout *routeLayout_ = nullptr;
    QTimer *routeTimer_ = nullptr;
    QTimer *sourceRefreshTimer_ = nullptr;
    std::vector<router::app::SourceInfo> sources_;
    std::vector<std::unique_ptr<RouteEntry>> routes_;
};

}  // namespace router::ui
