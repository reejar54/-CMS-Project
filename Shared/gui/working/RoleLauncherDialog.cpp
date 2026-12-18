#include "RoleLauncherDialog.h"
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QFrame>

RoleLauncherDialog::RoleLauncherDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle("CMS Station — Select Role");
    setMinimumWidth(460);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    layout->setContentsMargins(20, 20, 20, 20);

    auto* title = new QLabel("CMS Station Role Launcher", this);
    title->setStyleSheet("font-size: 18px; font-weight: 700; color: #f8fafc;");

    auto* subtitle = new QLabel(
        "Choose which station interface to launch on this machine:", this);
    subtitle->setStyleSheet("color: #94a3b8;");
    subtitle->setWordWrap(true);

    auto* managerBtn = new QPushButton(
        "Manager Station (Two-Way Dispatch + Audio + Sent Log)", this);
    auto* receiverBtn = new QPushButton(
        "Worker Receiver Station (Auto-Receive + Inbox + Replay)", this);
    receiverBtn->setObjectName("secondaryBtn");

    auto* bothBtn = new QPushButton(
        "Open Both Windows (Test Manager <-> Receiver)", this);
    bothBtn->setObjectName("broadcastBtn");

    auto* cancelBtn = new QPushButton("Exit", this);
    cancelBtn->setObjectName("dangerBtn");

    layout->addWidget(title);
    layout->addWidget(subtitle);
    layout->addSpacing(6);
    layout->addWidget(managerBtn);
    layout->addWidget(receiverBtn);
    layout->addWidget(bothBtn);
    layout->addSpacing(6);
    layout->addWidget(cancelBtn);

    connect(managerBtn, &QPushButton::clicked, this, [this]() {
        role_ = StationRole::Manager;
        accept();
        });
    connect(receiverBtn, &QPushButton::clicked, this, [this]() {
        role_ = StationRole::Receiver;
        accept();
        });
    connect(bothBtn, &QPushButton::clicked, this, [this]() {
        role_ = StationRole::BothForTesting;
        accept();
        });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}