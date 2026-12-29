// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

class QWidget;

namespace ui {
QColor color(const char *key);
QIcon icon(const QString &name, QColor color = {});
QFont font(int px, int weight = 400);
QString css();
void style(QWidget *widget, const char *role);
}
