// SPDX-License-Identifier: GPL-3.0-only

#include <QApplication>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QWidget>

namespace
{
class FilterTestWindow final : public QWidget
{
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPixmap checker(2, 2);
        checker.fill(Qt::white);
        {
            QPainter tile(&checker);
            tile.fillRect(0, 0, 1, 1, Qt::black);
            tile.fillRect(1, 1, 1, 1, Qt::black);
        }

        QPainter painter(this);
        // Keep the checker and stripes one backing-store pixel wide at any Qt scale.
        const qreal scale = devicePixelRatioF();
        painter.scale(1 / scale, 1 / scale);
        const int w = qRound(width() * scale);
        const int h = qRound(height() * scale);
        const QRect canvas(0, 0, w, h);
        const int border = qMax(1, h / 60);
        const int pattern_height = h - 2 * border;
        const int split_x = w / 2;
        const int split_y = h / 2;

        painter.fillRect(canvas, QColor(0, 220, 220));
        painter.drawTiledPixmap(QRect(border, border, split_x - border, pattern_height), checker);
        painter.fillRect(split_x, border, w - split_x - border, pattern_height, Qt::white);
        for (int x = split_x; x < w - border; x += 2) {
            painter.fillRect(x, border, 1, split_y - border, Qt::black);
        }
        for (int y = split_y; y < h - border; y += 2) {
            painter.fillRect(split_x, y, w - split_x - border, 1, Qt::black);
        }

        const int corner_width = w / 6;
        const int corner_height = h / 6;
        const struct {
            QRect rect;
            QColor background;
            QColor foreground;
            QString label;
        } corners[] = {
            {{0, 0, corner_width, corner_height},
             QColor(200, 0, 0), Qt::white, QStringLiteral("TL")},
            {{w - corner_width, 0, corner_width, corner_height},
             Qt::green, Qt::black, QStringLiteral("TR")},
            {{0, h - corner_height, corner_width, corner_height},
             Qt::blue, Qt::white, QStringLiteral("BL")},
            {{w - corner_width, h - corner_height, corner_width, corner_height},
             Qt::yellow, Qt::black, QStringLiteral("BR")},
        };
        QFont font = painter.font();
        font.setBold(true);
        font.setPixelSize(qMax(1, h / 16));
        painter.setFont(font);
        for (const auto &corner : corners) {
            painter.fillRect(corner.rect, corner.background);
            painter.setPen(corner.foreground);
            painter.drawText(corner.rect, Qt::AlignCenter, corner.label);
        }

        const QRect banner(w / 4, h * 5 / 12, w / 2, h / 6);
        painter.fillRect(banner, Qt::black);
        painter.setPen(Qt::white);
        painter.drawText(banner, Qt::AlignCenter, QStringLiteral("XWayland Filter Test"));
    }
};
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    if (application.platformName() != QStringLiteral("xcb")) {
        return 1;
    }
    if (qgetenv("FASTTAB_FILTER_TEST") == "1") {
        FilterTestWindow window;
        window.setWindowTitle(QStringLiteral("FastTab Test C"));
        window.resize(960, 600);
        window.show();
        return application.exec();
    }

    QLabel window(QStringLiteral("XWayland"));
    window.setWindowTitle(QStringLiteral("FastTab Test C"));
    window.setAlignment(Qt::AlignCenter);
    window.resize(240, 160);
    window.show();
    return application.exec();
}
