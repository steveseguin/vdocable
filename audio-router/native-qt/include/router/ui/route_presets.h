#pragma once

#include "router/app/source_info.h"
#include "router/audio/route_mixer.h"

#include <QMap>
#include <QString>

#include <optional>
#include <vector>

class QSettings;

namespace router::ui {

// Cache the protected representation across fader changes. An unreadable
// password must survive autosave without being treated as the default.
class RoutePassword {
  public:
    static RoutePassword read(QSettings &settings);
    const QString &value() const { return value_; }
    bool locked() const { return locked_; }
    bool prepare(const QString &value);
    void write(QSettings &settings) const;

  private:
    QString value_;
    QByteArray data_;
    bool locked_ = false;
};

struct SavedRoute {
    app::SourceInfo source;
    QString streamId;
    QString room;
    QString password;
    QString label;
    audio::MixSettings mix;
};

struct RouteSetup {
    QString server;
    QString salt;
    int maxViewers = 8;
    std::vector<SavedRoute> routes;
    bool missingPassword = false;
};

// Reorder a preset into the current route order without changing any mute.
// An ambiguous or partial match is never safe to apply on air.
std::optional<std::vector<audio::MixSettings>> matchingLevels(const RouteSetup &current, const RouteSetup &preset);

struct RoutePreset {
    QString name;
    RouteSetup setup;
};

class PresetLibrary {
  public:
    explicit PresetLibrary(QSettings *settings);
    const QMap<QString, RoutePreset> &entries() const { return entries_; }
    QString findName(const QString &name) const;
    bool hasUnreadable() const { return unreadable_; }
    bool persistent() const { return settings_ != nullptr; }
    bool save(const QString &name, const RouteSetup &setup, QString id = {});
    bool remove(const QString &id);

  private:
    QSettings *settings_;
    QMap<QString, RoutePreset> entries_;
    bool unreadable_ = false;
};

}  // namespace router::ui
