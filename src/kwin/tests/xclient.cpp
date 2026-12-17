// SPDX-License-Identifier: GPL-3.0-only

#include <QApplication>
#include <QLabel>

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    if (application.platformName() != QStringLiteral("xcb")) {
        return 1;
    }
    QLabel window(QStringLiteral("XWayland"));
    window.setWindowTitle(QStringLiteral("FastTab Test C"));
    window.setAlignment(Qt::AlignCenter);
    window.resize(240, 160);
    window.show();
    return application.exec();
}
