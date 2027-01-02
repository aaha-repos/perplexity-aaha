// SPDX-License-Identifier: Apache-2.0
// Original AAHA interface drawings on a 24-unit grid.
#include "ui.h"
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <initializer_list>

namespace {
struct Drawing {
    QPainterPath ink;
    QPainterPath dots;

    void line(std::initializer_list<QPointF> points) {
        auto it = points.begin();
        ink.moveTo(*it++);
        while (it != points.end()) ink.lineTo(*it++);
    }
    void dot(qreal x, qreal y, qreal radius = 1.05) {
        dots.addEllipse(QPointF(x, y), radius, radius);
    }
    void ring(qreal x, qreal y, qreal radius) {
        ink.addEllipse(QPointF(x, y), radius, radius);
    }
    void box(qreal x, qreal y, qreal w, qreal h, qreal radius = 2) {
        ink.addRoundedRect(QRectF(x, y, w, h), radius, radius);
    }

    explicit Drawing(const QString &name);
};

Drawing::Drawing(const QString &name) {
    auto &p = ink;
    if (name == "x") {
        line({{5.5, 5.5}, {18.5, 18.5}});
        line({{18.5, 5.5}, {5.5, 18.5}});
    } else if (name == "plus" || name == "minus") {
        line({{4, 12}, {20, 12}});
        if (name == "plus") line({{12, 4}, {12, 20}});
    } else if (name == "more") {
        for (int x : {5, 12, 19}) dot(x, 12, 1.5);
    } else if (name == "check") {
        line({{3.75, 12.5}, {9, 17.75}, {20, 6.75}});
    } else if (name == "file" || name == "report") {
        line({{19.5, 8}, {19.5, 19.25}});
        p.quadTo(19.5, 21.5, 17.25, 21.5);
        p.lineTo(6.75, 21.5);
        p.quadTo(4.5, 21.5, 4.5, 19.25);
        p.lineTo(4.5, 4.75);
        p.quadTo(4.5, 2.5, 6.75, 2.5);
        p.lineTo(14, 2.5);
        p.closeSubpath();
        p.moveTo(14, 2.5);
        p.lineTo(14, 6.75);
        p.quadTo(14, 8, 15.25, 8);
        p.lineTo(19.5, 8);
        if (name == "report") {
            line({{8.5, 17.5}, {8.5, 14.5}});
            line({{12, 17.5}, {12, 11}});
            line({{15.5, 17.5}, {15.5, 13}});
        }
    } else if (name == "files" || name == "copy") {
        box(7.5, 7.5, 13.5, 13.5, 2.25);
        p.moveTo(3, 16);
        p.lineTo(3, 5.25);
        p.quadTo(3, 3, 5.25, 3);
        p.lineTo(16, 3);
        if (name == "files") {
            line({{11, 12.25}, {17.5, 12.25}});
            line({{11, 16.25}, {15.25, 16.25}});
        }
    } else if (name == "folder" || name == "folder-plus") {
        p.moveTo(2.5, 6.25);
        p.quadTo(2.5, 4, 4.75, 4);
        p.lineTo(9, 4);
        p.lineTo(11.5, 6.75);
        p.lineTo(19.25, 6.75);
        p.quadTo(21.5, 6.75, 21.5, 9);
        p.lineTo(21.5, 17.75);
        p.quadTo(21.5, 20, 19.25, 20);
        p.lineTo(4.75, 20);
        p.quadTo(2.5, 20, 2.5, 17.75);
        p.closeSubpath();
        if (name == "folder-plus") {
            line({{9, 13.25}, {15, 13.25}});
            line({{12, 10.25}, {12, 16.25}});
        }
    } else if (name == "book") {
        p.moveTo(12, 6);
        p.quadTo(8.5, 3.5, 2.5, 4.5);
        p.lineTo(2.5, 18.5);
        p.quadTo(8.5, 17.5, 12, 20);
        p.quadTo(15.5, 17.5, 21.5, 18.5);
        p.lineTo(21.5, 4.5);
        p.quadTo(15.5, 3.5, 12, 6);
        p.lineTo(12, 20);
    } else if (name == "globe") {
        ring(12, 12, 9.25);
        p.addEllipse(QPointF(12, 12), 4.1, 9.25);
        line({{3, 12}, {21, 12}});
    } else if (name == "link") {
        p.moveTo(7.75, 10.25);
        p.lineTo(4.5, 13.5);
        p.cubicTo(0.5, 17.5, 6.5, 23.5, 10.5, 19.5);
        p.lineTo(13.75, 16.25);
        p.moveTo(10.25, 7.75);
        p.lineTo(13.5, 4.5);
        p.cubicTo(17.5, 0.5, 23.5, 6.5, 19.5, 10.5);
        p.lineTo(16.25, 13.75);
        line({{8.75, 15.25}, {15.25, 8.75}});
    } else if (name == "download") {
        line({{12, 3}, {12, 15}});
        line({{7, 10.5}, {12, 15.5}, {17, 10.5}});
        p.moveTo(3.5, 16.5);
        p.lineTo(3.5, 18.5);
        p.quadTo(3.5, 20.5, 5.5, 20.5);
        p.lineTo(18.5, 20.5);
        p.quadTo(20.5, 20.5, 20.5, 18.5);
        p.lineTo(20.5, 16.5);
    } else if (name == "external" || name == "arrow-up-right") {
        line({{5.5, 18.5}, {18.5, 5.5}});
        line({{7.75, 5.5}, {18.5, 5.5}, {18.5, 16.25}});
    } else if (name == "arrow-up") {
        line({{12, 20}, {12, 4}});
        line({{5, 11}, {12, 4}, {19, 11}});
    } else if (name == "refresh") {
        line({{20.5, 3.75}, {20.5, 9}, {15.25, 9}});
        p.moveTo(20.25, 8.75);
        p.cubicTo(17.5, 1.25, 7, 1.25, 3.75, 9);
        line({{3.5, 20.25}, {3.5, 15}, {8.75, 15}});
        p.moveTo(3.75, 15.25);
        p.cubicTo(6.5, 22.75, 17, 22.75, 20.25, 15);
    } else if (name == "chevron-down") {
        line({{5.5, 9}, {12, 15.5}, {18.5, 9}});
    } else if (name == "back" || name == "forward") {
        line({{4, 12}, {20, 12}});
        if (name == "back") line({{11, 5}, {4, 12}, {11, 19}});
        else line({{13, 5}, {20, 12}, {13, 19}});
    } else if (name == "panel-left" || name == "panel-right") {
        box(2.75, 4, 18.5, 16, 2.5);
        const qreal x = name == "panel-left" ? 9 : 15;
        line({{x, 4}, {x, 20}});
    } else if (name == "search") {
        ring(10.5, 10.5, 7.5);
        line({{16, 16}, {21, 21}});
    } else if (name == "computer") {
        box(2.5, 3.75, 19, 12.5, 2.25);
        line({{12, 16.25}, {12, 20.25}});
        line({{7.5, 20.25}, {16.5, 20.25}});
    } else if (name == "cloud") {
        p.moveTo(7.25, 18.75);
        p.cubicTo(1.4, 18.75, 0.35, 10.85, 5.9, 9.3);
        p.cubicTo(7.2, 2.5, 17.6, 3.15, 18.1, 10.25);
        p.cubicTo(23.2, 10.9, 22.75, 18.75, 17.25, 18.75);
        p.closeSubpath();
    } else if (name == "clock" || name == "history") {
        if (name == "clock") ring(12, 12, 9.25);
        else {
            p.arcMoveTo(QRectF(3, 3, 18, 18), 157);
            p.arcTo(QRectF(3, 3, 18, 18), 157, -312);
            line({{3, 3.75}, {3, 9}, {8.25, 9}});
        }
        line({{12, 6.75}, {12, 12.25}, {15.5, 14.5}});
    } else if (name == "message") {
        p.moveTo(3, 20.75);
        p.lineTo(3, 7);
        p.quadTo(3, 3.75, 6.25, 3.75);
        p.lineTo(17.75, 3.75);
        p.quadTo(21, 3.75, 21, 7);
        p.lineTo(21, 14);
        p.quadTo(21, 17.25, 17.75, 17.25);
        p.lineTo(8, 17.25);
        p.closeSubpath();
    } else if (name == "pencil") {
        line({{3.25, 20.75}, {4.5, 15.5}, {16.5, 3.5}});
        p.quadTo(17.5, 2.5, 18.5, 3.5);
        p.lineTo(20.5, 5.5);
        p.quadTo(21.5, 6.5, 20.5, 7.5);
        p.lineTo(8.5, 19.5);
        p.closeSubpath();
        line({{14, 6}, {18, 10}});
    } else if (name == "settings") {
        // Eight short teeth with rounded shoulders.
        QTransform turn;
        turn.translate(12, 12);
        p.moveTo(turn.map(QPointF(-1.25, -9.5)));
        for (int i = 0; i < 8; ++i) {
            p.lineTo(turn.map(QPointF(1.25, -9.5)));
            p.lineTo(turn.map(QPointF(2, -7.25)));
            p.lineTo(turn.map(QPointF(3.7, -6.55)));
            turn.rotate(45);
            p.lineTo(turn.map(QPointF(-1.25, -9.5)));
        }
        p.closeSubpath();
        ring(12, 12, 3.35);
    } else if (name == "sliders") {
        for (int i = 0; i < 3; ++i) {
            const qreal x = i == 1 ? 15.5 : 8.5;
            const qreal y = 5 + i * 7;
            line({{3, y}, {x - 2.25, y}});
            ring(x, y, 2.25);
            line({{x + 2.25, y}, {21, y}});
        }
    } else if (name == "logout") {
        p.moveTo(10, 3);
        p.lineTo(5.5, 3);
        p.quadTo(3, 3, 3, 5.5);
        p.lineTo(3, 18.5);
        p.quadTo(3, 21, 5.5, 21);
        p.lineTo(10, 21);
        line({{9, 12}, {21, 12}});
        line({{16, 7}, {21, 12}, {16, 17}});
    } else if (name == "user") {
        ring(12, 7.5, 4.25);
        p.moveTo(4, 21);
        p.cubicTo(4, 12.75, 20, 12.75, 20, 21);
    } else if (name == "lock") {
        box(4.5, 10, 15, 11, 2.25);
        p.moveTo(7.5, 10);
        p.lineTo(7.5, 7.25);
        p.cubicTo(7.5, 1.25, 16.5, 1.25, 16.5, 7.25);
        p.lineTo(16.5, 10);
        line({{12, 14.5}, {12, 16.5}});
    } else if (name == "shield") {
        line({{12, 2.25}, {20, 5.5}, {20, 10.75}});
        p.cubicTo(20, 16, 16.75, 19.5, 12, 21.75);
        p.cubicTo(7.25, 19.5, 4, 16, 4, 10.75);
        p.lineTo(4, 5.5);
        p.closeSubpath();
        line({{8.5, 11.75}, {11, 14.25}, {15.5, 9.75}});
    } else if (name == "eye-off") {
        line({{3, 3}, {21, 21}});
        p.moveTo(9.75, 5.5);
        p.cubicTo(14.75, 4, 19.75, 8, 22, 12);
        p.quadTo(21, 14, 19, 15.75);
        p.moveTo(6.25, 6.25);
        p.quadTo(3.25, 8.5, 2, 12);
        p.cubicTo(4.5, 16.5, 11, 21.5, 17.5, 17.5);
        p.moveTo(9.5, 9.5);
        p.cubicTo(6.5, 13, 11, 17.5, 14.5, 14.5);
    } else if (name == "paperclip") {
        p.moveTo(20.5, 10.25);
        p.lineTo(11, 19.75);
        p.cubicTo(6.25, 24.5, -0.5, 17.75, 4.25, 13);
        p.lineTo(13.5, 3.75);
        p.cubicTo(16.75, 0.5, 21.25, 5, 18, 8.25);
        p.lineTo(8.75, 17.5);
        p.cubicTo(7.4, 18.85, 5.55, 17, 6.9, 15.65);
        p.lineTo(15, 7.55);
    } else if (name == "chart") {
        line({{4, 3.5}, {4, 20}, {21, 20}});
        line({{9, 15.5}, {9, 11}});
        line({{14, 15.5}, {14, 5}});
        line({{19, 15.5}, {19, 8}});
    } else if (name == "code") {
        line({{7, 7}, {2.5, 12}, {7, 17}});
        line({{17, 7}, {21.5, 12}, {17, 17}});
        line({{14, 3.5}, {10, 20.5}});
    } else if (name == "layers") {
        line({{2.5, 8}, {12, 3}, {21.5, 8}, {12, 13}});
        p.closeSubpath();
        for (qreal y : {12., 16.}) line({{2.5, y}, {12, y + 5}, {21.5, y}});
    } else if (name == "sparkles") {
        p.moveTo(10, 5.5);
        p.cubicTo(11, 11, 12, 12, 17.5, 13);
        p.cubicTo(12, 14, 11, 15, 10, 20.5);
        p.cubicTo(9, 15, 8, 14, 2.5, 13);
        p.cubicTo(8, 12, 9, 11, 10, 5.5);
        p.closeSubpath();
        line({{18.5, 2.5}, {18.5, 8}});
        line({{15.75, 5.25}, {21.25, 5.25}});
    } else if (name == "compass") {
        ring(12, 12, 9.25);
        line({{16.25, 7.75}, {13.5, 13.5}, {7.75, 16.25}, {10.5, 10.5}});
        p.closeSubpath();
    } else if (name == "scale") {
        line({{12, 2.5}, {12, 21}});
        line({{7, 21}, {17, 21}});
        line({{3, 6}, {21, 6}});
        for (qreal x : {5.5, 18.5}) {
            line({{x - 3.5, 14.25}, {x, 6}, {x + 3.5, 14.25}});
            p.cubicTo(x + 2.5, 17.5, x - 2.5, 17.5, x - 3.5, 14.25);
            p.closeSubpath();
            line({{x - 3.5, 14.25}, {x + 3.5, 14.25}});
        }
    } else if (name == "help") {
        ring(12, 12, 9.25);
        p.moveTo(9.25, 9.25);
        p.cubicTo(9.75, 5.75, 15.25, 6.25, 14.75, 9.75);
        p.cubicTo(14.5, 11.5, 12, 11.5, 12, 13.75);
        dot(12, 17);
    } else if (name == "gauge") {
        p.arcMoveTo(QRectF(2.5, 5, 19, 19), -27);
        p.arcTo(QRectF(2.5, 5, 19, 19), -27, 234);
        line({{12, 14.5}, {16.5, 10}});
        dot(12, 14.5, 1.65);
    } else if (name == "list") {
        for (int y : {5, 12, 19}) {
            dot(4, y, 1.35);
            line({{8.5, qreal(y)}, {21, qreal(y)}});
        }
    } else if (name == "home") {
        line({{2.5, 10.5}, {12, 2.75}, {21.5, 10.5}});
        line({{4.75, 9}, {4.75, 20.75}, {9.5, 20.75}, {9.5, 14}, {14.5, 14},
              {14.5, 20.75}, {19.25, 20.75}, {19.25, 9}});
    } else if (name == "key") {
        p.moveTo(10, 14);
        p.cubicTo(7, 15.5, 2.75, 13.5, 2.75, 8.75);
        p.cubicTo(2.75, 0.75, 14.75, 0.75, 14.75, 8.75);
        p.quadTo(14.75, 10, 14.25, 11);
        p.lineTo(21.25, 18);
        p.lineTo(21.25, 21.25);
        p.lineTo(17.25, 21.25);
        p.lineTo(17.25, 18);
        p.lineTo(14, 18);
        p.closeSubpath();
        dot(7.25, 7.25, 1.25);
    } else if (name == "wand") {
        line({{3, 18.25}, {14.25, 7}, {17, 9.75}, {5.75, 21}});
        p.closeSubpath();
        line({{11.25, 10}, {14, 12.75}});
        line({{18.5, 2}, {18.5, 5}});
        line({{19, 14}, {21.5, 16.5}});
        line({{7.5, 2.5}, {10, 5}});
    } else { // info and fallback
        ring(12, 12, 9.25);
        dot(12, 7.5, 1.15);
        line({{12, 11}, {12, 16.75}});
    }
}

// Paint at the actual target scale, including fractional Plasma display scales.
class LineIcon final : public QIconEngine {
public:
    LineIcon(const QString &name, QColor color) : drawing(name), tint(color) {}
    QIconEngine *clone() const override { return new LineIcon(*this); }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override {
        const qreal side = qMin(rect.width(), rect.height());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.x() + (rect.width() - side) / 2, rect.y() + (rect.height() - side) / 2);
        painter->scale(side / 24, side / 24);
        // Disabled primary buttons have a neutral surface in both palettes.
        const bool disabled = mode == QIcon::Disabled;
        const auto color = disabled || !tint.isValid() ? ui::color("ink") : tint;
        if (disabled) painter->setOpacity(0.4 * painter->opacity());
        painter->strokePath(drawing.ink, QPen(color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->fillPath(drawing.dots, color);
        painter->restore();
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap result(size * scale);
        result.fill(Qt::transparent);
        {
            QPainter painter(&result);
            paint(&painter, result.rect(), mode, state);
        }
        result.setDevicePixelRatio(scale);
        return result;
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1);
    }

private:
    Drawing drawing;
    QColor tint;
};
}

QIcon ui::icon(const QString &name, QColor tint) {
    return QIcon(new LineIcon(name, tint));
}
