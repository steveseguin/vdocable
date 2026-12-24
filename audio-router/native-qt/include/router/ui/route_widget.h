#pragma once

#include <QFrame>
#include "router/audio/route_mixer.h"
#include "router/webrtc/receiver_report.h"

class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QProgressBar;
class QSlider;
class QSpinBox;

namespace router::ui {

class RouteWidget : public QFrame {
    Q_OBJECT

  public:
    explicit RouteWidget(QWidget *parent = nullptr);

    QString streamId() const;
    QString room() const;
    QString password() const;
    QString label() const;

    void setStreamId(const QString &value);
    void setRoom(const QString &value);
    void setPassword(const QString &value);
    bool editingPassword() const;
    void setPasswordRequired(bool required);
    void setLabelText(const QString &value);
    void setSourceLabel(const QString &value);
    void setStatusText(const QString &text, bool error);
    void setStreamIdConflict(bool conflict, const QString &tooltip = QString());
    void setViewUrl(const QString &url);
    audio::MixSettings mix() const;
    void setMix(const audio::MixSettings &mix);
    void setMasterMuted(bool muted);
    void setCompact(bool compact);
    void setMeter(const audio::Levels &levels);
    void setFeedback(const webrtc::RouteFeedback &feedback);
    void setLive(bool live);
    void setReplacementAvailable(bool available);
    void setSourceMissing(bool missing);

  signals:
    void startRequested();
    void stopRequested();
    void replaceSourceRequested();
    void findSourceRequested();
    void useDefaultRequested();
    void removeRequested();
    void configurationChanged();
    void mixChanged();

  private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void copyLink();
    void openLink();

    QLabel *sourceLabel_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *feedbackLabel_ = nullptr;
    QWidget *form_ = nullptr;
    QHBoxLayout *linkLayout_ = nullptr;
    QHBoxLayout *actions_ = nullptr;
    QLineEdit *streamIdInput_ = nullptr;
    QLineEdit *roomInput_ = nullptr;
    QLineEdit *passwordInput_ = nullptr;
    QPushButton *useDefaultButton_ = nullptr;
    QLineEdit *labelInput_ = nullptr;
    QString viewUrl_;
    QLineEdit *viewUrlInput_ = nullptr;
    QPushButton *showLinkButton_ = nullptr;
    QProgressBar *meterBar_ = nullptr;
    QSlider *gainSlider_ = nullptr;
    QSpinBox *gainInput_ = nullptr;
    QComboBox *bitrateInput_ = nullptr;
    QPushButton *muteButton_ = nullptr;
    QPushButton *monoButton_ = nullptr;
    bool masterMuted_ = false;
    bool compact_ = false;
    bool running_ = false;
    QPushButton *copyLinkButton_ = nullptr;
    QPushButton *openLinkButton_ = nullptr;
    QPushButton *startButton_ = nullptr;
    QPushButton *stopButton_ = nullptr;
    QPushButton *replaceButton_ = nullptr;
    QPushButton *findButton_ = nullptr;
    QPushButton *removeButton_ = nullptr;
};

}  // namespace router::ui
