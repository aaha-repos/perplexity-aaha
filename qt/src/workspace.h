// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QWidget>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class Transcript;
class QLineEdit;
class QProgressBar;
class QSettings;
class QToolButton;
class QVBoxLayout;
class QFrame;
class Resources;
class QDragEnterEvent;
class QDropEvent;

class Workspace final : public QWidget {
    Q_OBJECT
public:
    explicit Workspace(QWidget *parent = nullptr);
    void clearAccount(bool preserveDraft = false);
    void setActive(bool connected, bool starting = false, bool closing = false);
    void notify(const QString &text);
    void newTask();
    bool quoteSelection(const QString &text);
    QToolButton *menuButton() const { return menu; }
    struct Account {
        QPushButton *signIn, *signOut, *approve, *usage;
        QLabel *code, *status;
        QProgressBar *progress;
    } account;
    bool hasDraft() const;
    bool mayDiscardDraft();
    void zoom(double delta);
    void focusPrompt();
    // True if the event is a documented workspace message.
    bool acceptEvent(const QJsonObject &event);

signals:
    void request(const QJsonObject &message);
    void finished();
    void message(const QString &text);
    void usagePageRequested();
    void searchRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    QWidget *buildLibrary();
    QWidget *buildConversation();
    void renderControls();
    void renderUsage();
    void renderHistory();
    void setCatalog(const QJsonArray &catalog);
    void setEfforts();
    void begin(const QJsonObject &command);
    void finish(const QString &notice);
    void setHistory(const QJsonObject &event);
    void showConversation(const QJsonObject &event);
    void newConversation();
    void resetConversation();
    bool attach(const QStringList &paths);
    void renderAttachments();
    void submit();
    QWidget *buildHeader();
    void openLibrary(bool projects);
    void resizePanels();
    void showActivity(const QJsonObject &event);
    void clearActivity();
    void updateActivitySummary();
    void sidebar(bool visible);
    void customize(QPushButton *button);
    void replaceAnswer(const QString &text);
    void addResources(const QJsonObject &event);
    void saveTranscript();

    QSplitter *splitter;
    QWidget *library;
    QWidget *starters;
    Resources *resources;
    QPushButton *historyButton;
    QPushButton *newChat;
    QPushButton *openChat;
    QPushButton *createProject;
    QPushButton *refreshUsage;
    QPushButton *refreshHistory;
    QPushButton *attachButton;
    QPushButton *exportButton;
    QPushButton *resourceButton;
    QPushButton *send;
    QPushButton *copy;
    QLabel *creditSummary;
    QLabel *projectStatus;
    QLabel *notice;
    QComboBox *project;
    QComboBox *model;
    QComboBox *effort;
    QComboBox *privacy;
    QListWidget *chats;
    QListWidget *attachments;
    QPlainTextEdit *prompt = nullptr;
    Transcript *transcript;
    QToolButton *menu;
    QLineEdit *filterEdit;
    QPushButton *artifacts, *cloud, *resultsLink, *showNav, *projectsButton, *activityButton;
    QWidget *historyPane, *accountPane, *guestHint, *hero, *composer, *actions, *authorization, *activity;
    QLabel *headline, *draftHint, *topic, *libraryHint;
    QVBoxLayout *bodyLayout;
    QListWidget *steps;
    QSettings *preferences;
    bool autoSources = true;
    bool expandSteps = false;
    bool connecting = false;
    bool closing = false;
    bool compact = false;
    bool railWanted = true;
    bool historyWanted = false;
    bool activeProject = false;
    double zoomScale = 1.0;

    QJsonArray availableModels;
    QJsonArray recent;
    QHash<QString,QString> sessionTitles;
    quint64 accountGeneration = 0;
    QJsonObject usage;
    QStringList selectedPaths;
    QString pending;
    QString lastAnswer;
    QString references;
    QString currentOperation;
    bool firstTurn = true;
    bool active = false;
    bool loaded = false;
    bool projectsUnavailable = false;
};
