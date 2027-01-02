// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <QProcess>
#include <QUrl>
#include <QWidget>

class QLabel;
class Workspace;
class QPushButton;
class QToolButton;
class QProgressBar;
class QJsonObject;

// No web channel, URL handler, command line input or session import.
class Engineering final : public QWidget {
    Q_OBJECT
public:
    explicit Engineering(const QString &brokerPath, QWidget *parent = nullptr);
    ~Engineering() override;
    bool running() const;
    bool mayDiscardDraft();
    void signOut();
    void focusInput();
    void zoom(double delta);
    QToolButton *menuButton() const;
    void newTask();
    bool quoteSelection(const QString &text);

signals:
    void usagePageRequested();
    void searchRequested();

private:
    enum class State { Idle, Starting, Approval, Ready, Asking, Closing };
    void start();
    void receive();
    void handle(const QJsonObject &message);
    void disconnected();
    void fail(const QString &message);
    void updateState(State next, const QString &message);
    const QString broker;
    QProcess process;
    State state = State::Idle;
    QByteArray buffer;
    QUrl approvalUrl;
    QString failure;
    bool closedCleanly = false;

    bool ownsAccount = false;
    QLabel *status;
    QLabel *code;
    QProgressBar *progress;
    QPushButton *signIn;
    QPushButton *approve;
    QPushButton *signOutButton;
    Workspace *workspace;
};
