// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <QSet>
#include <QHash>
#include <QUrl>
#include <QWidget>

class QJsonArray;
class QScrollArea;
class QVBoxLayout;

class Resources final : public QWidget {
    Q_OBJECT
public:
    explicit Resources(QWidget *parent = nullptr);
    void addResources(const QJsonArray &sources, const QJsonArray &files, int savedAnswers = -1);
    void clear();
    void setEntriesEnabled(bool enabled);
    QHash<int,QString> citationKeys() const { return latestKeys; }
    void confirmCitation(const QString &key);
    int count() const { return entries; }

signals:
    void closeRequested();
    void saveRequested(const QString &id, const QString &path);

private:
    void openSource(QUrl url);
    void chooseDestination(QString id, const QString &name);

    QScrollArea *scroll;
    QVBoxLayout *groups;
    QSet<QString> fileIds;
    QHash<int,QString> latestKeys;
    QHash<QString,QUrl> urls;
    quint64 serial = 0;
    int entries = 0;
    int answer = 0;
};
