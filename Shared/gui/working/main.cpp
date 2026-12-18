#include "CmsProtocol.h"
#include "RoleLauncherDialog.h"
#include "ManagerWindow.h"
#include "ReceiverWindow.h"
#include <QApplication>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setStyleSheet(Cms::appStyleSheet());

    RoleLauncherDialog launcher;
    if (launcher.exec() != QDialog::Accepted) {
        return 0;
    }

    ManagerWindow* manager = nullptr;
    ReceiverWindow* receiver = nullptr;

    switch (launcher.selectedRole()) {
    case StationRole::Manager:
        manager = new ManagerWindow();
        manager->setAttribute(Qt::WA_DeleteOnClose);
        manager->show();
        break;
    case StationRole::Receiver:
        receiver = new ReceiverWindow();
        receiver->setAttribute(Qt::WA_DeleteOnClose);
        receiver->show();
        break;
    case StationRole::BothForTesting:
        manager = new ManagerWindow();
        receiver = new ReceiverWindow();
        manager->setAttribute(Qt::WA_DeleteOnClose);
        receiver->setAttribute(Qt::WA_DeleteOnClose);
        manager->move(80, 90);
        receiver->move(1020, 90);
        manager->show();
        receiver->show();
        break;
    case StationRole::None:
    default:
        return 0;
    }

    return app.exec();
}