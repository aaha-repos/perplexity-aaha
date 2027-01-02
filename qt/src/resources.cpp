// SPDX-License-Identifier: Apache-2.0
#include "resources.h"
#include "policy.h"
#include "ui.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QTextLayout>
#include <QStyle>
#include <QVBoxLayout>

namespace {
constexpr int maxItems = 256;

QString hostname(const QUrl &url) {
    return QString::fromLatin1(QUrl::toAce(url.host()));
}

// Paint only literal text, even when a title contains markup or mnemonics.
// Keep the full title and domain available for assistive technology.
class Entry final : public QPushButton {
public:
    Entry(QString title, QString detail, int number = -1)
        : title(std::move(title)), detail(std::move(detail)), number(number) {
        QSizePolicy sizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        sizePolicy.setHeightForWidth(true);
        setSizePolicy(sizePolicy);
        setAutoDefault(false);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        const QString prefix = number > 0 ? QString("[%1] ").arg(number) : QString();
        setAccessibleName(prefix + this->title + " — " + this->detail);
        setToolTip(Qt::convertFromPlainText(accessibleName()));
    }

    int heightForWidth(int width) const override {
        const int line = QFontMetrics(ui::font(13, 500)).height();
        if (number < 0) return 26 + 2 * line;
        const bool wraps = QFontMetrics(ui::font(13, 500)).horizontalAdvance(title) > width - 24;
        return 46 + line * (wraps ? 2 : 1);
    }
    QSize sizeHint() const override { return {270, heightForWidth(270)}; }
    QSize minimumSizeHint() const override { return {0, heightForWidth(4096)}; }

protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            if (!event->isAutoRepeat()) click();
            return;
        }
        QPushButton::keyPressEvent(event);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(0.62);
        const bool active = hasFocus() || (underMouse() && isEnabled());
        p.setBrush(ui::color(isDown() ? "pressed" : active ? "hover" : "field"));
        p.setPen(QPen(ui::color(hasFocus() ? "accent" : "line"), hasFocus() ? 2 : 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 10, 10);
        p.setPen(Qt::NoPen);
        const QRect area = rect().adjusted(12, 10, -12, -10);
        const auto action = ui::icon(number < 0 ? "download" : "arrow-up-right",
                                     ui::color(active ? "accent" : "muted"));
        const int y = number < 0 ? (height() - 16) / 2 : area.top() + 2;
        action.paint(&p, visual(QRect(area.right() - 15, y, 16, 16)));
        if (number < 0) paintFile(p, area);
        else paintSource(p, area);
    }

private:
    QRect visual(const QRect &r) const {
        return QStyle::visualRect(layoutDirection(), rect(), r);
    }

    void paintFile(QPainter &p, QRect area) const {
        const int side = width() < 220 ? 26 : 32;
        const QRect tile = visual(QRect(area.left(), (height() - side) / 2, side, side));
        p.setBrush(ui::color("tint"));
        p.drawRoundedRect(tile, 7, 7);
        ui::icon("file", ui::color("accent")).paint(&p, tile.adjusted(5, 5, -5, -5));
        area.adjust(side + 9, 0, -22, 0);
        auto top = area;
        top.setHeight(area.height() / 2);
        p.setPen(ui::color("ink"));
        p.setFont(ui::font(13, 500));
        p.drawText(visual(top), Qt::AlignLeading | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(title, Qt::ElideMiddle, area.width()));
        p.setPen(ui::color("accent"));
        p.setFont(ui::font(12));
        p.drawText(visual(top.translated(0, top.height())), Qt::AlignLeading | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(detail, Qt::ElideRight, area.width()));
    }

    void paintSource(QPainter &p, QRect area) const {
        p.setFont(ui::font(11, 600));
        const QString index = QString::number(number);
        const int size = qMax(20, p.fontMetrics().horizontalAdvance(index) + 9);
        const QRect badge = visual(QRect(area.left(), area.top(), size, 20));
        p.setBrush(ui::color("tint"));
        p.drawRoundedRect(badge, 6, 6);
        p.setPen(ui::color("accent"));
        if (number > 0) p.drawText(badge, Qt::AlignCenter, index);
        else ui::icon("globe", ui::color("accent")).paint(&p, badge.adjusted(3, 3, -3, -3));
        p.setFont(ui::font(12, 500));
        p.setPen(ui::color("muted"));
        QRect domain = area.adjusted(size + 7, 0, -20, 0);
        domain.setHeight(20);
        p.drawText(visual(domain), Qt::AlignLeading | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(detail, Qt::ElideMiddle, domain.width()));

        p.setFont(ui::font(13, 500));
        p.setPen(ui::color("ink"));
        QTextLayout words(title, p.font());
        QTextOption option(Qt::AlignLeading);
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        words.setTextOption(option);
        words.beginLayout();
        auto line = words.createLine();
        line.setLineWidth(area.width());
        words.endLayout();
        area.setTop(area.top() + 6 + badge.height());
        area.setHeight(p.fontMetrics().height());
        const int split = line.textLength();
        p.drawText(area, Qt::AlignLeading | Qt::AlignVCenter, title.left(split));
        p.drawText(area.translated(0, area.height()), Qt::AlignLeading | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(title.mid(split).trimmed(), Qt::ElideRight, area.width()));
    }

    QString title;
    QString detail;
    int number;
};

QLabel *label(const QString &text, const char *tone, int px, int weight = 400) {
    auto *l = new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setFont(ui::font(px, weight));
    l->setStyleSheet(QString("color:%1; background:transparent;").arg(ui::color(tone).name()));
    return l;
}

QWidget *divider() {
    auto *line = new QWidget;
    line->setFixedHeight(1);
    line->setStyleSheet(QString("background:%1;").arg(ui::color("line").name()));
    return line;
}

QWidget *heading(const QString &text, int count, const QString &context) {
    auto *section = new QWidget;
    auto *row = new QHBoxLayout(section);
    row->setContentsMargins(2, 2, 2, 2);
    row->setSpacing(7);
    row->addWidget(label(text, "ink", 13, 600));
    auto *badge = label(QString::number(count), "accent", 11, 600);
    badge->setObjectName("resourceCount");
    badge->setAlignment(Qt::AlignCenter);
    badge->setFixedSize(qMax(20, badge->sizeHint().width() + 11), 18);
    badge->setStyleSheet(QString("background:%1; color:%2; border-radius:8px;")
                             .arg(ui::color("tint").name(), ui::color("accent").name()));
    row->addWidget(badge);
    row->addStretch(1);
    if (!context.isEmpty()) row->addWidget(label(context, "muted", 11));
    return section;
}

QString sourceTitle(QString title) {
    title = title.left(512).simplified();
    for (auto c : title) {
        if (!c.isPrint()) return {};
    }
    return title;
}
}

Resources::Resources(QWidget *parent) : QWidget(parent), scroll(new QScrollArea(this)) {
    setObjectName("resourcesPanel");
    setAccessibleName(tr("Sources and files"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(QString("QWidget#resourcesPanel { background:%1; border-left:1px solid %2; }")
                      .arg(ui::color("panel").name(), ui::color("line").name()));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *header = new QHBoxLayout;
    header->setContentsMargins(16, 10, 11, 10);
    header->addWidget(label(tr("Sources and files"), "ink", 14, 600), 1);
    auto *close = new QPushButton(ui::icon("x", ui::color("muted")), QString());
    close->setObjectName("closeResourcesButton");
    close->setAccessibleName(tr("Close sources and files"));
    close->setToolTip(close->accessibleName());
    close->setFixedSize(28, 28);
    close->setIconSize({16, 16});
    close->setFocusPolicy(Qt::StrongFocus);
    close->setCursor(Qt::PointingHandCursor);
    close->setStyleSheet(QString(
        "QPushButton { background:transparent; padding:0; border:1px solid transparent; border-radius:6px; }"
        "QPushButton:hover { background:%1; } QPushButton:pressed { background:%2; }"
        "QPushButton:focus { border-color:%3; }")
        .arg(ui::color("hover").name(), ui::color("pressed").name(), ui::color("accent").name()));
    connect(close, &QPushButton::clicked, this, &Resources::closeRequested);
    auto *escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &Resources::closeRequested);
    header->addWidget(close);
    layout->addLayout(header);
    layout->addWidget(divider());
    scroll->setObjectName("resourceScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    layout->addWidget(scroll, 1);
    clear();
}

void Resources::clear() {
    entries = 0;
    urls.clear();
    latestKeys.clear();
    answer = 0;
    fileIds.clear();
    auto *body = new QWidget;
    groups = new QVBoxLayout(body);
    groups->setAlignment(Qt::AlignTop);
    groups->setContentsMargins(12, 13, 12, 15);
    groups->setSpacing(12);
    auto *intro = new QWidget;
    auto *stack = new QVBoxLayout(intro);
    stack->setContentsMargins(8,28,8,8);
    stack->setSpacing(12);
    auto *symbol = new QLabel;
    symbol->setPixmap(ui::icon("layers",ui::color("accent")).pixmap(34,34));
    stack->addWidget(symbol,0,Qt::AlignHCenter);
    auto *title = label(tr("Task artifacts"), "ink", 15, 600);
    stack->addWidget(title,0,Qt::AlignHCenter);
    auto *empty = label(tr("Ask Computer to create a report or spreadsheet. Its files and cited sources will appear here."), "muted", 13);
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    stack->addWidget(empty);
    groups->addWidget(intro);
    scroll->setWidget(body);
    body->setAutoFillBackground(false);
}

void Resources::addResources(const QJsonArray &sources, const QJsonArray &files, int savedAnswers) {
    latestKeys.clear();
    answer = savedAnswers >= 0 ? savedAnswers : answer + 1;
    if (entries >= maxItems) return;
    auto *group = new QWidget;
    auto *rows = new QVBoxLayout(group);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(7);
    const int before = entries;
    static const QRegularExpression validId("^[A-Za-z0-9][A-Za-z0-9_.-]{0,199}\\z");
    for (const auto &item : files) {
        if (entries >= maxItems) break;
        const auto obj = item.toObject();
        const QString id = obj.value("id").toString();
        if (fileIds.contains(id) || !validId.match(id).hasMatch()) continue;
        fileIds.insert(id);
        QString name = policy::suggestedName(obj.value("name").toString());
        if (name.toUtf8().size() > 255) name = "download";
        auto *button = new Entry(name, tr("Save file…"));
        button->setObjectName("downloadButton");
        connect(button, &QPushButton::clicked, this, [this, id, name] { chooseDestination(id, name); });
        rows->addWidget(button);
        ++entries;
    }
    const auto context = savedAnswers >= 0 ? tr("Saved chat") : tr("Answer %1").arg(answer);
    const int fileCount = entries - before;
    if (fileCount) rows->insertWidget(0, heading(tr("Files"), fileCount, context));
    const int sourceStart = rows->count();
    QSet<QUrl> seen;
    QSet<int> numbers;
    for (const auto &item : sources) {
        if (entries >= maxItems) break;
        const auto obj = item.toObject();
        const QString raw = obj.value("url").toString();
        if (raw.size() > 8192 || raw.contains('\\')) continue;
        const QUrl url(raw, QUrl::StrictMode);
        if (policy::navigate(url, true) == policy::Route::Deny || seen.contains(url)) continue;
        seen.insert(url);
        const int number = obj.value("number").toInt();
        // A restored batch can combine several answers with independent numbering.
        // Only one unambiguous citation per number can be clickable inline.
        if (number > 0 && savedAnswers < 0) {
            if (numbers.contains(number)) {
                urls.remove(latestKeys.take(number));
            } else {
                numbers.insert(number);
                const auto key = QString::number(++serial);
                latestKeys.insert(number,key);
                urls.insert(key,url);
            }
        }
        QString title = sourceTitle(obj.value("title").toString());
        if (title.isEmpty()) title = hostname(url);
        auto *button = new Entry(title, hostname(url), qMax(0, number));
        button->setObjectName("sourceButton");
        button->setAccessibleDescription(tr("Open citation in the default browser after confirmation"));
        connect(button, &QPushButton::clicked, this, [this, url] { openSource(url); });
        rows->addWidget(button);
        ++entries;
    }
    if (!seen.isEmpty()) {
        rows->insertWidget(sourceStart, heading(tr("Sources"), seen.size(), fileCount ? QString() : context));
        if (fileCount) rows->insertSpacing(sourceStart, 6);
    }
    if (entries == before) {
        delete group;
        return;
    }
    if (before == 0) delete groups->itemAt(0)->widget();
    else groups->insertWidget(0, divider());
    if (entries == maxItems) {
        auto *limit = new QLabel(tr("Showing up to %1 entries in this chat.").arg(maxItems));
        limit->setWordWrap(true);
        groups->insertWidget(0, limit);
    }
    groups->insertWidget(0, group);
    scroll->verticalScrollBar()->setValue(0);
}

void Resources::setEntriesEnabled(bool enabled) {
    scroll->setEnabled(enabled);
}

void Resources::confirmCitation(const QString &key) {
    if (scroll->isEnabled() && urls.contains(key)) openSource(urls.value(key));
}

void Resources::openSource(QUrl url) {
    if (policy::navigate(url, true) == policy::Route::Deny) return;
    // Sign-out or a disconnected session can clear the panel during a modal dialog.
    QPointer<QWidget> conversation(scroll->widget());
    QMessageBox box(QMessageBox::Question, tr("External source"),
                    tr("Open %1 in your default browser?").arg(hostname(url)),
                    QMessageBox::Open | QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Cancel);
    const QString address = url.toString(QUrl::FullyEncoded);
    if (address.size() <= 240) box.setInformativeText(address);
    else box.setDetailedText(address);
    if (box.exec() == QMessageBox::Open && conversation && !QDesktopServices::openUrl(url))
        QMessageBox::warning(this, tr("External source"), tr("Could not open the browser."));
}

void Resources::chooseDestination(QString id, const QString &name) {
    QPointer<QWidget> conversation(scroll->widget());
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    const auto path = QFileDialog::getSaveFileName(this, tr("Save generated file under a new name"),
        folder.filePath(name), {}, nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty() || !conversation || !fileIds.contains(id)) return;
    const QFileInfo file(path);
    if (!file.isAbsolute() || file.exists() || file.isSymLink() || !file.dir().exists()) {
        QMessageBox::warning(this, tr("Choose a different file"), tr("Select a new file name in an existing folder."));
        return;
    }
    emit saveRequested(id, path);
}
