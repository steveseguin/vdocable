#include "router/ui/route_widget.h"

#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <cmath>

namespace router::ui {

RouteWidget::RouteWidget(QWidget *parent)
    : QFrame(parent) {
    setObjectName("routeCard");
    setFrameShape(QFrame::StyledPanel);

    auto *outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(14, 12, 14, 12);
    outerLayout->setSpacing(9);

    auto *headerLayout = new QHBoxLayout();
    sourceLabel_ = new QLabel(this);
    sourceLabel_->setObjectName("routeSource");
    sourceLabel_->setTextFormat(Qt::PlainText);
    sourceLabel_->setWordWrap(true);
    statusLabel_ = new QLabel("Stopped", this);
    statusLabel_->setObjectName("routeStatus");
    statusLabel_->setTextFormat(Qt::PlainText);
    statusLabel_->setWordWrap(true);
    feedbackLabel_ = new QLabel(this);
    feedbackLabel_->setObjectName("feedback");
    feedbackLabel_->hide();
    headerLayout->addWidget(sourceLabel_, 1);
    headerLayout->addWidget(feedbackLabel_);
    headerLayout->addWidget(statusLabel_);
    findButton_ = new QPushButton("Find App", this);
    findButton_->setObjectName("findSource");
    findButton_->setProperty("secondary", true);
    findButton_->setToolTip("Find this application in Sources, then select it and click Replace Source.");
    findButton_->hide();
    headerLayout->addWidget(findButton_);
    connect(findButton_, &QPushButton::clicked, this, &RouteWidget::findSourceRequested);
    outerLayout->addLayout(headerLayout);

    form_ = new QWidget(this);
    form_->setObjectName("routeSettings");
    auto *formLayout = new QGridLayout(form_);
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->setHorizontalSpacing(10);
    formLayout->setVerticalSpacing(8);

    streamIdInput_ = new QLineEdit(this);
    streamIdInput_->setObjectName("streamId");
    roomInput_ = new QLineEdit(this);
    passwordInput_ = new QLineEdit(this);
    passwordInput_->setObjectName("routePassword");
    passwordInput_->setEchoMode(QLineEdit::Password);
    labelInput_ = new QLineEdit(this);

    formLayout->addWidget(new QLabel("Stream ID", this), 0, 0);
    formLayout->addWidget(streamIdInput_, 0, 1);
    formLayout->addWidget(new QLabel("Room", this), 0, 2);
    formLayout->addWidget(roomInput_, 0, 3);
    formLayout->addWidget(new QLabel("Password", this), 1, 0);
    auto *passwordRow = new QHBoxLayout();
    passwordRow->addWidget(passwordInput_, 1);
    useDefaultButton_ = new QPushButton("Use Default", this);
    useDefaultButton_->setObjectName("useDefaultPassword");
    useDefaultButton_->setProperty("secondary", true);
    useDefaultButton_->hide();
    passwordRow->addWidget(useDefaultButton_);
    formLayout->addLayout(passwordRow, 1, 1);
    connect(useDefaultButton_, &QPushButton::clicked, this, &RouteWidget::useDefaultRequested);
    formLayout->addWidget(new QLabel("Label", this), 1, 2);
    formLayout->addWidget(labelInput_, 1, 3);
    outerLayout->addWidget(form_);

    auto *controls = new QHBoxLayout();
    muteButton_ = new QPushButton("Mute", this);
    muteButton_->setObjectName("routeMute");
    muteButton_->setCheckable(true);
    muteButton_->setProperty("secondary", true);
    muteButton_->setToolTip("Send silence without disconnecting viewers or muting Windows.");
    gainSlider_ = new QSlider(Qt::Horizontal, this);
    gainSlider_->setObjectName("gainSlider");
    gainSlider_->setAccessibleName("Output gain in decibels");
    gainSlider_->setRange(audio::MinGainDb, audio::MaxGainDb);
    gainSlider_->setMinimumWidth(54);
    gainInput_ = new QSpinBox(this);
    gainInput_->setObjectName("gainDb");
    gainInput_->setRange(audio::MinGainDb, audio::MaxGainDb);
    gainInput_->setSuffix(" dB");
    gainInput_->setKeyboardTracking(false);
    gainInput_->setAccessibleName("Output gain");
    auto *reset = new QPushButton("Reset", this);
    reset->setObjectName("resetGain");
    reset->setProperty("secondary", true);
    reset->setToolTip("Reset gain to 0 dB.");
    monoButton_ = new QPushButton("Mono", this);
    monoButton_->setObjectName("mono");
    monoButton_->setProperty("secondary", true);
    monoButton_->setCheckable(true);
    monoButton_->setToolTip("Average left and right into both channels.");
    bitrateInput_ = new QComboBox(this);
    bitrateInput_->setObjectName("bitrate");
    bitrateInput_->setAccessibleName("Opus bitrate per viewer");
    bitrateInput_->setToolTip("Opus bitrate per viewer. Lower rates use less upload bandwidth.");
    for (const auto kbps : audio::BitratesKbps) {
        bitrateInput_->addItem(QString("%1 kbps").arg(kbps), kbps);
    }
    bitrateInput_->setCurrentIndex(bitrateInput_->findData(audio::DefaultBitrateKbps));
    // Mouse-wheel navigation in the enclosing scroll area must never change a live mix.
    gainSlider_->installEventFilter(this);
    gainInput_->installEventFilter(this);
    bitrateInput_->installEventFilter(this);
    controls->addWidget(muteButton_);
    controls->addWidget(new QLabel("Gain", this));
    controls->addWidget(gainSlider_, 1);
    controls->addWidget(gainInput_);
    controls->addWidget(reset);
    controls->addWidget(monoButton_);
    controls->addWidget(bitrateInput_);
    outerLayout->addLayout(controls);

    connect(gainSlider_, &QSlider::valueChanged, gainInput_, &QSpinBox::setValue);
    connect(gainInput_, &QSpinBox::valueChanged, gainSlider_, &QSlider::setValue);
    connect(gainInput_, &QSpinBox::valueChanged, this, &RouteWidget::mixChanged);
    connect(reset, &QPushButton::clicked, this, [this] { gainInput_->setValue(0); });
    connect(monoButton_, &QPushButton::toggled, this, &RouteWidget::mixChanged);
    connect(bitrateInput_, &QComboBox::currentIndexChanged, this, &RouteWidget::mixChanged);
    connect(muteButton_, &QPushButton::toggled, this, [this](bool muted) {
        muteButton_->setText(muted ? "Unmute" : "Mute");
        emit mixChanged();
    });

    meterBar_ = new QProgressBar(this);
    meterBar_->setObjectName("outputMeter");
    meterBar_->setRange(0, 600);
    meterBar_->setValue(0);
    meterBar_->setFormat("Stopped");
    meterBar_->setToolTip("Output after gain, mono and mute. Reduce gain if the clip warning appears.");
    outerLayout->addWidget(meterBar_);

    linkLayout_ = new QHBoxLayout();
    viewUrlInput_ = new QLineEdit(this);
    viewUrlInput_->setObjectName("viewUrl");
    viewUrlInput_->setReadOnly(true);
    viewUrlInput_->setPlaceholderText("View link will appear after publish");
    showLinkButton_ = new QPushButton("Hold to Show", this);
    showLinkButton_->setObjectName("showLink");
    showLinkButton_->setProperty("secondary", true);
    showLinkButton_->setToolTip("Hold to reveal the link and password for up to 10 seconds.");
    showLinkButton_->hide();
    copyLinkButton_ = new QPushButton("Copy Link", this);
    copyLinkButton_->setObjectName("copyLink");
    openLinkButton_ = new QPushButton("Open", this);
    openLinkButton_->setObjectName("openLink");
    openLinkButton_->setProperty("secondary", true);
    copyLinkButton_->setEnabled(false);
    openLinkButton_->setEnabled(false);
    linkLayout_->addWidget(viewUrlInput_, 1);
    linkLayout_->addWidget(showLinkButton_);
    linkLayout_->addWidget(copyLinkButton_);
    linkLayout_->addWidget(openLinkButton_);
    outerLayout->addLayout(linkLayout_);

    actions_ = new QHBoxLayout();
    startButton_ = new QPushButton("Start", this);
    stopButton_ = new QPushButton("Stop", this);
    removeButton_ = new QPushButton("Remove", this);
    replaceButton_ = new QPushButton("Replace Source", this);
    replaceButton_->setProperty("secondary", true);
    removeButton_->setProperty("secondary", true);
    replaceButton_->setObjectName("replaceSource");
    replaceButton_->setEnabled(false);
    replaceButton_->setToolTip("Stop this route and select an application in Sources to reuse these settings.");
    stopButton_->setEnabled(false);
    actions_->addWidget(startButton_);
    actions_->addWidget(stopButton_);
    actions_->addStretch();
    actions_->addWidget(replaceButton_);
    actions_->addWidget(removeButton_);
    outerLayout->addLayout(actions_);

    connect(startButton_, &QPushButton::clicked, this, &RouteWidget::startRequested);
    connect(stopButton_, &QPushButton::clicked, this, &RouteWidget::stopRequested);
    connect(replaceButton_, &QPushButton::clicked, this, &RouteWidget::replaceSourceRequested);
    connect(removeButton_, &QPushButton::clicked, this, &RouteWidget::removeRequested);
    // Also conceal the link if the window loses a button release event.
    auto *previewTimer = new QTimer(this);
    previewTimer->setObjectName("linkPreviewTimer");
    previewTimer->setSingleShot(true);
    connect(showLinkButton_, &QPushButton::pressed, this, [this, previewTimer] {
        viewUrlInput_->setText(viewUrl_);
        previewTimer->start(10000);
    });
    auto hidePreview = [this, previewTimer] {
        previewTimer->stop();
        if (!showLinkButton_->isHidden()) {
            viewUrlInput_->setText({});
        }
    };
    connect(showLinkButton_, &QPushButton::released, this, hidePreview);
    connect(previewTimer, &QTimer::timeout, this, hidePreview);
    connect(copyLinkButton_, &QPushButton::clicked, this, &RouteWidget::copyLink);
    connect(openLinkButton_, &QPushButton::clicked, this, &RouteWidget::openLink);
    connect(streamIdInput_, &QLineEdit::textChanged, this, &RouteWidget::configurationChanged);
    connect(roomInput_, &QLineEdit::textChanged, this, &RouteWidget::configurationChanged);
    connect(passwordInput_, &QLineEdit::editingFinished, this, [this] {
        passwordInput_->setModified(false);
        emit configurationChanged();
    });
    connect(labelInput_, &QLineEdit::textChanged, this, &RouteWidget::configurationChanged);
}

bool RouteWidget::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::Wheel &&
        (watched == gainSlider_ || watched == gainInput_ || watched == bitrateInput_)) {
        event->ignore();
        return true;
    }
    return QFrame::eventFilter(watched, event);
}

QString RouteWidget::streamId() const {
    return streamIdInput_->text();
}

QString RouteWidget::room() const {
    return roomInput_->text();
}

QString RouteWidget::password() const {
    return passwordInput_->text();
}

QString RouteWidget::label() const {
    return labelInput_->text();
}

void RouteWidget::setStreamId(const QString &value) {
    streamIdInput_->setText(value);
}

void RouteWidget::setRoom(const QString &value) {
    roomInput_->setText(value);
}

void RouteWidget::setPassword(const QString &value) {
    passwordInput_->setText(value);
    emit configurationChanged();
}

bool RouteWidget::editingPassword() const {
    return passwordInput_->hasFocus() && passwordInput_->isModified();
}

void RouteWidget::setPasswordRequired(bool required) {
    useDefaultButton_->setVisible(required);
}

void RouteWidget::setLabelText(const QString &value) {
    labelInput_->setText(value);
}

void RouteWidget::setSourceLabel(const QString &value) {
    sourceLabel_->setText(value);
}

void RouteWidget::setStatusText(const QString &text, bool error) {
    if (statusLabel_->text() == text && statusLabel_->property("error").toBool() == error) {
        return;
    }
    statusLabel_->setText(text);
    statusLabel_->setWordWrap(text.size() > 30);
    statusLabel_->setProperty("publishing", !error && text.startsWith("Live - "));
    statusLabel_->setProperty("error", error);
    style()->unpolish(statusLabel_);
    style()->polish(statusLabel_);
}

void RouteWidget::setStreamIdConflict(bool conflict, const QString &tooltip) {
    if (streamIdInput_->property("error").toBool() == conflict && streamIdInput_->toolTip() == tooltip) {
        return;
    }
    streamIdInput_->setProperty("error", conflict);
    streamIdInput_->setToolTip(conflict ? tooltip : QString());
    style()->unpolish(streamIdInput_);
    style()->polish(streamIdInput_);
}

void RouteWidget::setViewUrl(const QString &url) {
    if (viewUrl_ == url) {
        return;
    }
    viewUrl_ = url.trimmed();
    const bool hasUrl = !viewUrl_.isEmpty();
    // The signaling client uses password=false to indicate an unprotected link.
    const QString password = QUrlQuery(QUrl(viewUrl_)).queryItemValue("password");
    const bool privateLink = !password.isEmpty() && password != "false";
    showLinkButton_->setVisible(privateLink);
    viewUrlInput_->setPlaceholderText(privateLink ? "Copy Link includes the password" : "View link will appear after publish");
    viewUrlInput_->setText(privateLink ? QString() : viewUrl_);
    copyLinkButton_->setEnabled(hasUrl);
    openLinkButton_->setEnabled(hasUrl);
    openLinkButton_->setToolTip(privateLink ? "Opens the full link, including the password, in your browser." : "");
}

audio::MixSettings RouteWidget::mix() const {
    return audio::checkedMix(gainInput_->value(), bitrateInput_->currentData().toInt(),
                             monoButton_->isChecked(), muteButton_->isChecked());
}

void RouteWidget::setMix(const audio::MixSettings &settings) {
    const QSignalBlocker blocker(this);
    gainInput_->setValue(settings.gainDb);
    muteButton_->setChecked(settings.muted);
    monoButton_->setChecked(settings.mono);
    bitrateInput_->setCurrentIndex(bitrateInput_->findData(static_cast<int>(settings.bitrateKbps)));
}

void RouteWidget::setMasterMuted(bool muted) {
    masterMuted_ = muted;
    muteButton_->setEnabled(!muted);
    if (muted) {
        setMeter({});
    }
}

void RouteWidget::setCompact(bool compact) {
    if (compact == compact_) {
        return;
    }
    compact_ = compact;
    form_->setVisible(!compact);
    replaceButton_->setVisible(!compact);
    removeButton_->setVisible(!compact);
    auto *from = compact ? actions_ : linkLayout_;
    auto *to = compact ? linkLayout_ : actions_;
    from->removeWidget(startButton_);
    from->removeWidget(stopButton_);
    to->insertWidget(0, startButton_);
    to->insertWidget(1, stopButton_);
}

void RouteWidget::setMeter(const audio::Levels &levels) {
    const auto db = [](float level) { return 20.0f * std::log10(std::max(level, 0.00001f)); };
    const bool muted = masterMuted_ || muteButton_->isChecked();
    const bool clip = running_ && !muted && levels.clipped;
    const auto peak = db(levels.peak);
    meterBar_->setValue(running_ && !muted ? qBound(0, qRound(600 + peak * 10), 600) : 0);
    QString text;
    if (muted) {
        text = masterMuted_ ? "All routes muted" : "Muted";
        if (running_) {
            text += levels.inputActive ? "  /  Input active" : "  /  Input quiet";
        }
    } else if (!running_) {
        text = "Stopped";
    } else if (clip) {
        text = "Clipping detected  /  Reduce gain";
    } else if (levels.peak < 0.0001f && !levels.inputActive) {
        text = "No input signal  /  Play audio in the selected app";
    } else {
        text = QString("RMS %1    Peak %2 dBFS").arg(db(levels.rms), 0, 'f', 1).arg(peak, 0, 'f', 1);
    }
    meterBar_->setFormat(text);
    const QString state = muted ? "muted" : clip ? "clip" : peak >= -6 ? "high" : "normal";
    if (meterBar_->property("level") != state) {
        meterBar_->setProperty("level", state);
        style()->unpolish(meterBar_);
        style()->polish(meterBar_);
    }
}

void RouteWidget::setFeedback(const webrtc::RouteFeedback &feedback) {
    feedbackLabel_->setVisible(feedback.viewers > 0);
    if (!feedback.viewers) {
        return;
    }
    QString text = "Awaiting stats";
    if (feedback.reporting) {
        text = QString("%1% loss").arg(feedback.maxLossPercent, 0, 'f', 1);
        if (feedback.maxRttMs >= 0) {
            text += QString("   %1 ms RTT").arg(feedback.maxRttMs);
        }
    }
    feedbackLabel_->setText(text);
    feedbackLabel_->setToolTip(QString("%1 of %2 viewers reported in the last 10 seconds. "
        "Shows the highest packet loss and round-trip time reported across viewers.")
        .arg(feedback.reporting).arg(feedback.viewers));
    const bool warning = feedback.maxLossPercent >= 2 || feedback.maxRttMs >= 300;
    if (feedbackLabel_->property("warning").toBool() != warning) {
        feedbackLabel_->setProperty("warning", warning);
        style()->unpolish(feedbackLabel_);
        style()->polish(feedbackLabel_);
    }
}

void RouteWidget::setLive(bool live) {
    running_ = live;
    removeButton_->setEnabled(!live);
    streamIdInput_->setEnabled(!live);
    roomInput_->setEnabled(!live);
    passwordInput_->setEnabled(!live);
    labelInput_->setEnabled(!live);
    startButton_->setEnabled(!live);
    stopButton_->setEnabled(live);
    if (live) {
        replaceButton_->setEnabled(false);
    }
}

void RouteWidget::setReplacementAvailable(bool available) {
    replaceButton_->setEnabled(available && startButton_->isEnabled());
}

void RouteWidget::setSourceMissing(bool missing) {
    findButton_->setVisible(missing);
}

void RouteWidget::copyLink() {
    if (!viewUrl_.isEmpty()) {
        QGuiApplication::clipboard()->setText(viewUrl_);
    }
}

void RouteWidget::openLink() {
    const QUrl url(viewUrl_);
    if (!url.isEmpty() && url.isValid()) {
        QDesktopServices::openUrl(url);
    }
}

}  // namespace router::ui
