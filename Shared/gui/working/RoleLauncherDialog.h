#pragma once

#include <QDialog>

enum class StationRole {
    None,
    Manager,
    Receiver,
    BothForTesting
};

class RoleLauncherDialog : public QDialog {
    Q_OBJECT

public:
    explicit RoleLauncherDialog(QWidget* parent = nullptr);
    StationRole selectedRole() const { return role_; }

private:
    StationRole role_ = StationRole::None;
};