#include "router/ui/route_presets.h"

#include "router/util/router_text.h"

#include <QDataStream>
#include <QIODevice>
#include <QSettings>
#include <QUuid>

#include <windows.h>
#include <dpapi.h>

namespace router::ui {
namespace {

const QString PresetGroup = QStringLiteral("routePresets");
const QByteArray PasswordPrefix = QByteArrayLiteral("VDOCable/password/1/");
constexpr quint32 PresetVersion = 1;

QByteArray protectData(QByteArray input, bool encrypt) {
    if (input.isEmpty() || input.size() > MAXDWORD) {
        return {};
    }
    DATA_BLOB in{static_cast<DWORD>(input.size()), reinterpret_cast<BYTE *>(input.data())};
    DATA_BLOB out{};
    const BOOL ok = encrypt
        ? CryptProtectData(&in, L"VDO Cable", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
        : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok) {
        return {};
    }
    QByteArray result(reinterpret_cast<const char *>(out.pbData), out.cbData);
    if (!encrypt) {
        SecureZeroMemory(out.pbData, out.cbData);
    }
    LocalFree(out.pbData);
    return result;
}

// Only deserialize payloads returned by Windows for this user. A failed read
// must never turn into a default password or an empty setup on the next save.
QByteArray encode(const RoutePreset &preset) {
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    const auto &setup = preset.setup;
    out << PresetVersion << preset.name << setup.server << setup.salt << qint32(setup.maxViewers)
        << quint32(setup.routes.size());
    for (const auto &route : setup.routes) {
        out << quint32(route.source.processId) << quint64(route.source.createdAt)
            << QString::fromStdString(route.source.executableName) << QString::fromStdString(route.source.displayName)
            << route.streamId << route.room << route.password << route.label
            << qint32(route.mix.gainDb) << quint16(route.mix.bitrateKbps) << route.mix.mono << route.mix.muted;
    }
    return out.status() == QDataStream::Ok ? protectData(bytes, true) : QByteArray{};
}

std::optional<RoutePreset> decode(const QByteArray &bytes) {
    auto plaintext = protectData(bytes, false);
    if (plaintext.isEmpty()) {
        return {};
    }
    QDataStream in(plaintext);
    in.setVersion(QDataStream::Qt_6_0);
    RoutePreset preset;
    auto &setup = preset.setup;
    quint32 version = 0, count = 0;
    qint32 limit = 0;
    in >> version;
    if (version != PresetVersion) {
        return {};
    }
    in >> preset.name >> setup.server >> setup.salt >> limit >> count;
    if (in.status() != QDataStream::Ok || preset.name.trimmed().isEmpty() || !count || limit < 1 || limit > 64) {
        return {};
    }
    setup.maxViewers = limit;
    for (quint32 i = 0; i < count; ++i) {
        SavedRoute route;
        QString executable, display;
        quint32 pid = 0;
        quint64 createdAt = 0;
        qint32 gain = 0;
        quint16 bitrate = 0;
        bool mono = false, muted = false;
        in >> pid >> createdAt >> executable >> display >> route.streamId >> route.room >> route.password
           >> route.label >> gain >> bitrate >> mono >> muted;
        if (in.status() != QDataStream::Ok) {
            return {};
        }
        route.source = {pid, executable.toStdString(), display.toStdString(), false, createdAt};
        route.mix = audio::checkedMix(gain, bitrate, mono, muted);
        setup.routes.push_back(std::move(route));
    }
    if (!in.atEnd()) {
        return {};
    }
    return preset;
}

}  // namespace

RoutePassword RoutePassword::read(QSettings &settings) {
    RoutePassword record;
    const bool legacy = settings.contains("password");
    if (!settings.contains("protectedPassword") || (legacy && !settings.value("password").toString().isEmpty())) {
        // A previous build may have written a new password since migration.
        record.value_ = settings.value("password").toString();
        return record;
    }
    record.data_ = settings.value("protectedPassword").toByteArray();
    if (legacy) {
        // An old build rewrote this slot with a blank password. The protected
        // value may belong to another route. Keep it quarantined across saves.
        record.data_.prepend("unconfirmed/");
        record.locked_ = true;
        return record;
    }
    const auto plaintext = protectData(record.data_, false);
    if (!plaintext.startsWith(PasswordPrefix) || plaintext.size() == PasswordPrefix.size()) {
        record.locked_ = true;
    } else {
        record.value_ = QString::fromUtf8(plaintext.sliced(PasswordPrefix.size()));
    }
    return record;
}

bool RoutePassword::prepare(const QString &value) {
    if (value == value_ && (value.isEmpty() || !data_.isEmpty())) {
        return true;
    }
    QByteArray protectedValue;
    if (!value.isEmpty()) {
        protectedValue = protectData(PasswordPrefix + value.toUtf8(), true);
        if (protectedValue.isEmpty()) {
            return false;
        }
    }
    value_ = value;
    data_ = std::move(protectedValue);
    locked_ = false;
    return true;
}

void RoutePassword::write(QSettings &settings) const {
    if (locked_ || !data_.isEmpty()) {
        settings.setValue("protectedPassword", data_);
    } else {
        settings.remove("protectedPassword");
    }
    if (settings.contains("password") && settings.status() == QSettings::NoError) {
        settings.remove("password");
    }
}

std::optional<std::vector<audio::MixSettings>> matchingLevels(const RouteSetup &current, const RouteSetup &preset) {
    if (current.missingPassword || preset.missingPassword ||
        current.routes.empty() || current.routes.size() != preset.routes.size() ||
        current.server != preset.server || current.salt != preset.salt) {
        return {};
    }
    std::vector<audio::MixSettings> result;
    std::vector<bool> used(preset.routes.size());
    for (const auto &route : current.routes) {
        std::optional<size_t> match;
        for (size_t i = 0; i < preset.routes.size(); ++i) {
            const auto &saved = preset.routes[i];
            if (saved.streamId != route.streamId || saved.room != route.room || saved.password != route.password ||
                saved.source.createdAt != route.source.createdAt ||
                !util::matchesAudioSource(saved.source, route.source)) {
                continue;
            }
            if (match || used[i]) {
                return {};
            }
            match = i;
        }
        if (!match) {
            return {};
        }
        used[*match] = true;
        auto mix = preset.routes[*match].mix;
        mix.muted = route.mix.muted;
        result.push_back(mix);
    }
    return result;
}

PresetLibrary::PresetLibrary(QSettings *settings) : settings_(settings) {
    if (!settings_) {
        return;
    }
    settings_->beginGroup(PresetGroup);
    for (const auto &id : settings_->childKeys()) {
        if (auto preset = decode(settings_->value(id).toByteArray())) {
            entries_.insert(id, std::move(*preset));
        } else {
            unreadable_ = true;
        }
    }
    settings_->endGroup();
}

QString PresetLibrary::findName(const QString &name) const {
    for (auto it = entries_.cbegin(); it != entries_.cend(); ++it) {
        if (it->name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            return it.key();
        }
    }
    return {};
}

bool PresetLibrary::save(const QString &name, const RouteSetup &setup, QString id) {
    const QString clean = name.trimmed();
    if (clean.isEmpty() || setup.missingPassword || setup.routes.empty() || (!id.isEmpty() && !entries_.contains(id))) {
        return false;
    }
    const QString existing = findName(clean);
    if (!existing.isEmpty() && existing != id) {
        return false;
    }
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    RoutePreset preset{clean, setup};
    if (settings_) {
        const auto data = encode(preset);
        if (data.isEmpty()) {
            return false;
        }
        // QSettings retains its first error. Keep failures in routine autosave
        // independent from explicit preset writes and retries.
        QSettings writer(settings_->fileName(), settings_->format());
        writer.setValue(PresetGroup + "/" + id, data);
        writer.sync();
        if (writer.status() != QSettings::NoError) {
            return false;
        }
    }
    entries_.insert(id, std::move(preset));
    return true;
}

bool PresetLibrary::remove(const QString &id) {
    if (!entries_.contains(id)) {
        return false;
    }
    if (settings_) {
        QSettings writer(settings_->fileName(), settings_->format());
        writer.remove(PresetGroup + "/" + id);
        writer.sync();
        if (writer.status() != QSettings::NoError) {
            return false;
        }
    }
    entries_.remove(id);
    return true;
}

}  // namespace router::ui
