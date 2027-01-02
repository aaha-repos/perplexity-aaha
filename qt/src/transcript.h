// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <QHash>
#include <QTextBrowser>

class Transcript final : public QTextBrowser {
    Q_OBJECT
public:
    explicit Transcript(QWidget *parent = nullptr);
    void appendUser(const QString &text);
    void appendAssistant(const QString &text);
    void updateAnswer(const QString &text);
    void bindCitations(const QHash<int, QString> &keys);
    void reset();
    void zoomBy(double delta);
    QString exportText() const;

signals:
    void citationRequested(const QString &key);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    QVariant loadResource(int, const QUrl &) override { return {}; }

private:
    struct Message {
        bool user;
        QString text;
        int position;
        qreal width = 0;
        QHash<int, QString> keys = {};
    };
    struct Tail {
        qsizetype offset;
        int position;
        bool inCode;
        int lines = 0;
    };
    void append(bool user, const QString &text);
    void answerLines(QTextCursor &cursor, const QString &text);
    void answerLine(QTextCursor &cursor, QStringView line, bool &inCode);
    void fitQuestion(QTextCursor &cursor, qreal width) const;
    int citationAt(const QPoint &point) const;
    int px(int size) const;

    QList<Message> messages;
    QList<ExtraSelection> citations;
    QPoint pressPoint;
    int pressed = -1;
    Tail tail{};
    double scale = 1.0;
};
