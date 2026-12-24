#pragma once

#include "router/ui/route_presets.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;

namespace router::ui {

class PresetDialog final : public QDialog {
  public:
    enum Action { LoadRoutes = QDialog::Accepted, ApplyLevels = 2 };

    PresetDialog(PresetLibrary &library, RouteSetup current, std::vector<app::SourceInfo> sources,
                 bool running, QWidget *parent);
    const RouteSetup &selection() const { return selection_; }

  private:
    void refreshList(const QString &selected = {});
    QString selectedId() const;
    void preview();
    void save();
    void rename();
    void remove();
    bool confirm(const QString &message);
    void storageError();

    PresetLibrary &library_;
    RouteSetup current_;
    std::vector<app::SourceInfo> sources_;
    bool running_;
    RouteSetup selection_;
    QLineEdit *name_;
    QListWidget *list_;
    QScrollArea *preview_;
    QLabel *hint_;
    QPushButton *rename_;
    QPushButton *remove_;
    QPushButton *load_;
    QPushButton *levels_;
};

}  // namespace router::ui
