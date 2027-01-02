// SPDX-License-Identifier: Apache-2.0
#include "ui.h"

#include <QApplication>
#include <QFontInfo>
#include <QPalette>
#include <QStyle>
#include <QWidget>

namespace {
struct Tone { const char *key; const char *light; const char *dark; };
constexpr Tone colors[] = {
    {"paper", "#fdfdfb", "#1d1f1e"}, {"panel", "#f3f4f1", "#171918"},
    {"field", "#ffffff", "#252827"}, {"ink", "#242826", "#eceeea"},
    {"muted", "#616964", "#a8b2ad"}, {"faint", "#737c76", "#929f9b"},
    {"accent", "#087970", "#79d7c9"}, {"solid", "#08786f", "#84dece"},
    {"onSolid", "#ffffff", "#112c28"}, {"tint", "#deefea", "#24443f"},
    {"line", "#e0e4df", "#353b38"}, {"edge", "#d3d9d4", "#444c49"},
    {"hover", "#e9ece8", "#2f3532"}, {"pressed", "#dee4df", "#37403c"},
    {"strong", "#065f58", "#9deada"}, {"prompt", "#8a928c", "#9ba49f"},
    {"focus", "#348e86", "#65baae"}, {"alert", "#9d4c23", "#f4b687"}
};
}

QColor ui::color(const char *key) {
    const bool dark = qApp && qApp->palette().color(QPalette::Window).lightness() < 128;
    for (const auto &c : colors)
        if (qstrcmp(key, c.key) == 0) return QColor(dark ? c.dark : c.light);
    return QPalette().color(QPalette::WindowText);
}

QFont ui::font(int px, int weight) {
    QFont result = QApplication::font();
    result.setPixelSize(qRound(px * qBound(0.95, QFontInfo(result).pixelSize() / 13.0, 1.5)));
    result.setWeight(static_cast<QFont::Weight>(weight));
    result.setLetterSpacing(QFont::AbsoluteSpacing, px > 25 ? -1.15 : -0.16);
    return result;
}

void ui::style(QWidget *widget, const char *role) {
    widget->setProperty("kind", role);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

QString ui::css() {
    QString sheet = QStringLiteral(R"CSS(
#computerWorkspace, #siteStrip, QStatusBar {background: @paper; color: @ink;}
#navigation {background: @panel; border-right: 1px solid @line;}
#modeSwitch {background: @panel; border: 1px solid @line; border-radius: 11px;}
#draftSurface {background: @field; border: 1px solid @edge; border-radius: 22px;}
#draftSurface[editing="true"] {border-color: @focus;}
QLabel {border: none; background: transparent; color: @ink;}
QLabel[kind="muted"] {color: @muted;}
QLabel[kind="quiet"] {color: @faint;}
QLabel[kind="teal"] {color: @accent;}
QLabel[kind="error"] {color: @alert;}
QLabel#approvalCode {background: @tint; color: @accent; border-radius: 13px; padding: 14px 24px;}
QLabel#divider {background: @line;}
QPushButton, QToolButton {background: transparent; color: @ink; padding: 0; border: none; border-radius: 8px;}
QPushButton:hover, QToolButton:hover, QComboBox:hover {background: @hover;}
QPushButton:pressed, QToolButton:pressed, QComboBox:on {background: @pressed;}
QPushButton:disabled, QToolButton:disabled, QComboBox:disabled {color: @faint;}
QPushButton[kind="nav"], QPushButton[kind="selected"] {text-align:left; padding: 0 12px;}
QPushButton[kind="selected"] {background: @tint; color: @accent;}
QPushButton[kind="new"] {text-align:left; background: @field; padding: 0 11px; border:1px solid @edge; border-radius:10px;}
QPushButton[kind="new"]:hover {background: @hover;}
QPushButton[kind="compact"] {color:@muted; padding: 0 9px;}
QPushButton[kind="toggle"] {color:@muted; padding: 0 13px; border-radius: 8px;}
QPushButton[kind="toggle"]:checked {background: @field; color: @ink; border: 1px solid @line;}
QPushButton[kind="primary"] {background: @solid; color: @onSolid; border-radius: 17px; padding: 0 16px;}
QPushButton[kind="send"] {background: @solid; color: @onSolid; border-radius: 18px;}
QPushButton[kind="send"]:disabled {background:@hover;}
QPushButton[kind="primary"]:hover, QPushButton[kind="send"]:hover {background:@strong;}
QPushButton[kind="chip"] {color:@ink; border-radius: 18px; background:@paper; border: 1px solid @line; padding:0 15px;}
QPushButton[kind="chip"]:hover {background:@panel; border-color:@edge;}
QPushButton[kind="inline"] {color: @accent; padding:0 10px;}
QPushButton[kind="icon"]:checked {background:@tint;}
QToolButton::menu-indicator {image:none; width:0;height:0;}
QPlainTextEdit#promptEdit {color:@ink; background:transparent; border:none; padding:0; selection-background-color:@tint; selection-color:@ink;}
QComboBox {border:1px solid transparent; padding: 0 6px 0 8px; border-radius:8px; color:@muted; background:transparent;}
QComboBox#projectCombo {background: @field; border-color:@line; color:@ink;}
QComboBox::drop-down {width: 0; border:none;}
QComboBox QAbstractItemView {background:@field; color:@ink; padding: 4px; selection-background-color:@tint; selection-color:@ink; outline:0; border:1px solid @edge;}
QComboBox QAbstractItemView::item {padding:6px; min-height:24px;}
QListWidget {outline:none; border:none; background:transparent; color:@ink;}
QListWidget::item {border:none; border-radius:7px; padding:6px;}
QListWidget::item:hover {background:@hover;}
QListWidget::item:selected {background:@tint; color:@accent;}
#attachmentList::item {background:@panel; border-radius:7px; padding:4px 10px;}
#attachmentList::item:selected {background:@tint; color:@accent;}
#historyFilter {background:@field; color:@ink; border-radius:7px; border:1px solid @line; padding:5px 8px;}
#taskActivity {background:@panel; border-radius:12px;}
QSplitter::handle:horizontal {background: @line; width: 1px;}
QScrollBar:vertical {width:8px; background:transparent; margin:0;}
QScrollBar::handle:vertical {background:@edge; min-height:30px; border-radius:4px;}
QScrollBar::handle:vertical:hover {background:@faint;}
QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}
QProgressBar {color:@accent; border:0; background:@line; min-height:2px; max-height:2px;}
QProgressBar::chunk {background:@accent;}
QToolBar {background:transparent; border:0; spacing:4px;}
QToolBar QToolButton {padding:7px;}
QMenu {background:@field; color:@ink; border:1px solid @line; padding:5px; border-radius:8px;}
QMenu::item {padding:6px 26px 6px 12px; border-radius:5px;}
QMenu::item:selected {background:@tint; color:@accent;}
QMenu::separator {height:1px;background:@line;margin:5px;}
QPushButton:focus, QToolButton:focus, QComboBox:focus, #historyFilter:focus, QListWidget:focus {border:1px solid @focus;}
QDialog QPushButton {border:1px solid @edge; background:@field; padding:6px 14px;}
QDialog QPushButton:hover {background:@hover;}
QDialog QPushButton:focus {border-color:@focus;}
)CSS");
    for (const auto &c : colors)
        sheet.replace("@" + QByteArray(c.key), color(c.key).name());
    return sheet;
}
