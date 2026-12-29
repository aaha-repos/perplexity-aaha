// SPDX-License-Identifier: Apache-2.0
#include "engineering.h"
#include "workspace.h"

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
bool validApproval(const QUrl &url, const QString &code) {
    static const QRegularExpression pattern("^[A-Za-z0-9-]{4,24}$");
    static const QRegularExpression intent("^cli_intent=[a-zA-Z0-9_-]{1,64}$");
    return url.isValid() && url.scheme() == "https" && url.authority() == "www.perplexity.ai"
        && url.path() == "/api/oauth2/authorize" && !url.query().isEmpty()
        && (!url.hasFragment() || intent.match(url.fragment()).hasMatch()) && pattern.match(code).hasMatch();
}

constexpr int maxFrame = 4 * 1024 * 1024;
}

Engineering::Engineering(const QString &brokerPath, QWidget *parent)
    : QWidget(parent), broker(brokerPath) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    workspace = new Workspace;
    outer->addWidget(workspace);
    auto &controls = workspace->account;
    status = controls.status;
    code = controls.code;
    approve = controls.approve;
    signIn = controls.signIn;
    signOutButton = controls.signOut;
    progress = controls.progress;
    connect(workspace, &Workspace::searchRequested, this, &Engineering::searchRequested);
    connect(controls.usage, &QPushButton::clicked, this, [this] {
        if (!QDesktopServices::openUrl(QUrl("https://www.perplexity.ai/account/usage")))
            workspace->notify(tr("Could not open the usage page in your browser."));
    });
    connect(signIn, &QPushButton::clicked, this, &Engineering::start);
    connect(approve, &QPushButton::clicked, this, [this] {
        if (state != State::Approval || approvalUrl.isEmpty()) return;
        if (!QDesktopServices::openUrl(approvalUrl))
            workspace->notify(tr("Could not open the system browser. Check the default browser and retry."));
    });
    connect(signOutButton, &QPushButton::clicked, this, [this] {
        if (running() && QMessageBox::question(this, tr("Sign out of Engineering"),
            tr("Stop waiting and sign out? The cloud task may continue and use credits."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (!ownsAccount || mayDiscardDraft()) signOut();
    });
    connect(workspace, &Workspace::usagePageRequested, this, &Engineering::usagePageRequested);
    connect(workspace, &Workspace::message, workspace, &Workspace::notify);
    connect(workspace, &Workspace::request, this, [this](const QJsonObject &command) {
        if (state != State::Ready) return;
        const auto data = QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n';
        if (process.write(data) != data.size()) {
            fail(tr("Could not reach the CLI. Check usage before retrying."));
            return;
        }
        updateState(State::Asking, command.value("op") == "ask"
            ? tr("Waiting for Perplexity Cloud…") : tr("Updating workspace…"));
    });
    connect(workspace, &Workspace::finished, this, [this] {
        if (running()) updateState(State::Ready, {});
    });
    connect(&process, &QProcess::readyReadStandardOutput, this, &Engineering::receive);
    connect(&process, &QProcess::finished, this, [this] {
        receive();
        disconnected();
    });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            failure = tr("Could not start the Engineering helper. Check Python 3 and the preview installation.");
            disconnected();
        }
    });
    updateState(State::Idle, tr("Signed out of Engineering"));
}

Engineering::~Engineering() {
    if (process.state() == QProcess::NotRunning) return;
    signOut();
    process.disconnect(this);
    if (!process.waitForFinished(15000)) {
        process.terminate();
        if (!process.waitForFinished(3000)) process.kill();
    }
}

void Engineering::start() {
    if (state != State::Idle || process.state() != QProcess::NotRunning) return;
    if (!QFileInfo(broker).isFile()) {
        workspace->notify(tr("The Engineering helper is missing. Check the preview installation."));
        return;
    }
    failure.clear();
    closedCleanly = false;
    buffer.clear();
    updateState(State::Starting, tr("Preparing the official CLI…"));
    QProcessEnvironment environment;
    environment.insert("PATH", "/usr/bin:/bin");
    for (const auto *key : {"HOME", "USER", "LANG", "XDG_RUNTIME_DIR", "XDG_CACHE_HOME", "XDG_DATA_HOME", "DBUS_SESSION_BUS_ADDRESS"})
        if (qEnvironmentVariableIsSet(key)) environment.insert(key, qEnvironmentVariable(key));
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(QDir::tempPath());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start("/usr/bin/python3", {"-I", "-B", "-u", broker});
}

void Engineering::signOut() {
    if (state == State::Closing || state == State::Idle) return;
    updateState(State::Closing, tr("Closing the isolated session…"));
    workspace->clearAccount(!ownsAccount);
    ownsAccount = false;
    if (process.state() == QProcess::NotRunning) return disconnected();
    process.write("{\"op\":\"close\"}\n");
    process.closeWriteChannel();
}

void Engineering::fail(const QString &message) {
    failure = message;
    signOut();
}

void Engineering::disconnected() {
    const bool closed = state == State::Closing;
    buffer.clear();
    updateState(State::Idle, !failure.isEmpty() ? failure : closed
        ? (closedCleanly ? tr("Engineering session closed.")
                         : tr("Disconnected. Could not confirm sign-out and container cleanup."))
        : tr("The Engineering session ended unexpectedly. Check usage before retrying."));
    workspace->clearAccount(!ownsAccount);
    ownsAccount = false;
}

void Engineering::updateState(State next, const QString &message) {
    state = next;
    const bool chat = next == State::Ready || next == State::Asking;
    const bool authorizing = next == State::Starting || next == State::Approval;
    if (chat) ownsAccount = true;
    signIn->setVisible(next == State::Idle);
    approve->setVisible(next == State::Approval);
    code->setVisible(next == State::Approval);
    if (next != State::Approval) {
        code->clear();
        approvalUrl.clear();
    }
    progress->setVisible(next == State::Starting || next == State::Closing || running());
    signOutButton->setText(authorizing ? tr("Cancel") : tr("Sign out"));
    signOutButton->setVisible(chat || authorizing);
    workspace->setActive(chat, authorizing, next == State::Closing);
    workspace->notify(message);
}

bool Engineering::running() const { return state == State::Asking; }

bool Engineering::mayDiscardDraft() { return workspace->mayDiscardDraft(); }

void Engineering::focusInput() {
    if (state == State::Ready || running()) workspace->focusPrompt();
    else if (state == State::Approval) approve->setFocus();
    else if (state == State::Idle) workspace->focusPrompt();
    else signOutButton->setFocus();
}

void Engineering::zoom(double delta) {
    workspace->zoom(delta);
}

QToolButton *Engineering::menuButton() const { return workspace->menuButton(); }

void Engineering::newTask() { workspace->newTask(); }

bool Engineering::quoteSelection(const QString &text) {
    return (state == State::Idle || state == State::Ready) && workspace->quoteSelection(text);
}

void Engineering::receive() {
    buffer += process.readAllStandardOutput();
    while (true) {
        const auto end = buffer.indexOf('\n');
        if (end < 0 || end > maxFrame) break;
        const auto event = QJsonDocument::fromJson(buffer.left(end)).object();
        buffer.remove(0, end + 1);
        handle(event);
    }
    if (buffer.size() > maxFrame) {
        buffer.clear();
        fail(tr("The response exceeded the local display limit. Check usage before retrying."));
    }
}

void Engineering::handle(const QJsonObject &event) {
    const auto type = event.value("type").toString();
    const auto text = event.value("text").toString();
    if (type == "closed") {
        closedCleanly = event.value("clean").toBool();
        return;
    }
    if (state == State::Closing || state == State::Idle) return;
    if (type == "fatal") {
        failure = text;
        updateState(State::Closing, text);
    } else if (type == "status") {
        workspace->notify(text);
    } else if (type == "approval" && state == State::Starting) {
        const QUrl url(event.value("url").toString(), QUrl::StrictMode);
        const auto check = event.value("code").toString();
        if (!validApproval(url, check)) return fail(tr("Unexpected sign-in destination. Approval was stopped."));
        approvalUrl = url;
        code->setText(check);
        updateState(State::Approval, tr("Waiting for your approval at www.perplexity.ai…"));
        approve->setFocus();
    } else if (type == "ready" && (state == State::Starting || state == State::Approval)) {
        updateState(State::Ready, tr("Signed in to Perplexity Cloud."));
    } else if (!workspace->acceptEvent(event)) {
        fail(tr("Unexpected reply from the Engineering helper. Session stopped."));
    }
}
