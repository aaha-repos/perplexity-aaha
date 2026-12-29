// SPDX-License-Identifier: Apache-2.0
// Exercise the widget and its actual process boundary, without the vendor CLI.
#include "engineering.h"
#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QSettings>
#include <QStandardPaths>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <cstdio>

namespace {
constexpr auto approval = "https://www.perplexity.ai/api/oauth2/authorize?state=demo#cli_intent=test-only";

// File barriers make the approval and partial-answer states observable without
// relying on the relative timing of the Python and Qt event loops.
const char broker[] = R"PY(
import json, pathlib, select, sys, time
root = pathlib.Path(__file__).parent

def emit(kind, **data):
    print(json.dumps(dict(type=kind, **data)), flush=True)

def wait_for(name):
    until = time.monotonic() + 10
    while not (root / name).exists():
        if time.monotonic() > until:
            raise SystemExit('fixture timed out')
        time.sleep(0.01)

(root / 'started').touch()
if (root / 'rejected').exists():
    emit('approval', url='https://www.perplexity.ai/api/oauth2/authorize?state=demo#cli_intent=test-only',
         code='ABCD-EFGH')
    emit('catalog', models=[dict(id='private', label='Temporary account', efforts=['high','low'])])
    emit('usage', weekly=36, credits=5723)
    if json.loads(sys.stdin.readline()) == {'op':'close'}:
        emit('closed', clean=True)
    raise SystemExit
if (root / 'closed').exists():
    emit('approval', url='https://www.perplexity.ai.example.org/api/oauth2/authorize?state=demo#cli_intent=test-only',
         code='ABCD-EFGH')
    if json.loads(sys.stdin.readline()) == {'op':'close'}:
        (root / 'rejected').touch()
    raise SystemExit
emit('status', text='Preparing fixture')
emit('approval', url='https://www.perplexity.ai/api/oauth2/authorize?state=demo#cli_intent=test-only',
     code='ABCD-EFGH')
wait_for('approved')
emit('catalog', models=[
    dict(id='light', label='Light', efforts=[], defaultEffort=''),
    dict(id='deep', label='Reasoner', efforts=['low', 'medium'], defaultEffort='medium')])
emit('usage', weekly=81, credits=732, session=0, covered='Included')
emit('ready')
wait_for('typed')
if not select.select([sys.stdin], [], [], 0.05)[0]:
    (root / 'idle').touch()

def expect(op, **fields):
    if json.loads(sys.stdin.readline()) != dict(op=op, **fields):
        emit('fatal', text='Fixture expected ' + op)
        raise SystemExit

def answer(text, chat=None, **resources):
    emit('answer', text=text)
    emit('resources', **resources)
    emit('usage', weekly=73, credits=732, session=19, covered='Included')
    emit('done', chat=chat)

source = dict(title='Reference paper', url='https://papers.example.org/study', number=1)
asset = dict(id='asset-1', name='result.csv')
expect('ask', prompt='Check <i>notes</i>', new=True, model='light', effort='',
       saved=False, project='', files=[])
emit('activity', id='step-1', title='Web search', state='running')
emit('answer', text='First part')
wait_for('finish')
emit('activity', id='step-1', title='Web search', state='done')
answer('First part <b>literal</b> & [link](https://example.org/)', sources=[source], files=[asset])
expect('usage')
emit('usage', weekly=68, credits=639, session=19, covered='Included')
expect('ask', prompt='Explain again', new=False, files=[])
answer('Follow-up response', sources=[], files=[])
expect('save', id='asset-1', path=str(root / 'result.csv'))
(root / 'result.csv').write_text('answer,42')
emit('downloaded')

projects = [dict(id='p1', title='Earlier work')]
chat = dict(id='c1', title='Prior thread', project='p1', model='deep', effort='medium')
expect('history')
emit('history', projects=projects, chats=[chat])
expect('createProject', title='New project')
projects.append(dict(id='p2', title='New project'))
emit('history', projects=projects, chats=[chat], created='p2')
expect('history')
emit('history', projects=projects[:1], chats=[chat])
expect('history')
emit('history', projects=projects, chats=[chat])
expect('ask', prompt='Fresh question', new=True, model='deep', effort='low',
       saved=True, project='p2', files=[str(root / 'notes.txt')])
answer('New chat response', chat=dict(id='c2', title='New thread', project='p2'), sources=[], files=[])
expect('ask', prompt='Keep this draft', new=False, files=[])
emit('error', text='Fixture failure')

expect('history')
emit('history', projects=projects, chats=[chat])
expect('open', id='c1')
emit('opened', **chat, messages=[dict(role='user', text='Original question'),
                                dict(role='assistant', text='Older <b>answer</b>')],
     sources=[source], files=[asset])
expect('ask', prompt='Continue thread', new=False, files=[])
answer('Resumed thread response', sources=[], files=[])
expect('ask', prompt='Needs clarification', new=True, model='light', effort='',
       saved=False, project='', files=[])
emit('error', text='A question from the service', started=True)
expect('ask', prompt='Clarification', new=False, files=[])
answer('Thanks', sources=[], files=[])
expect('close')
(root / 'closed').touch()
emit('closed', clean=True)
)PY";

bool check(bool ok, const char *label) {
    fprintf(stdout, "%s  %s\n", ok ? "PASS" : "FAIL", label);
    return ok;
}

bool exercise(const QTemporaryDir &dir) {
    QFile script(dir.filePath("fixture.py"));
    if (!script.open(QIODevice::WriteOnly | QIODevice::NewOnly) || script.write(broker) < 0)
        return false;
    script.close();
    auto signalBroker = [&](const QString &name) {
        QFile marker(dir.filePath(name));
        return marker.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    };

    QTextBrowser sink;
    QSignalSpy launches(&sink, &QTextBrowser::anchorClicked);
    for (const auto *scheme : {"https", "http", "file"})
        QDesktopServices::setUrlHandler(scheme, &sink, "anchorClicked");
    Engineering pane(script.fileName());
    bool canceled = false, unexpected = false;
    QString fileSelection;
    QTimer guard;
    bool draftGuard = false;
    bool discardAtSignOut = false;
    QObject::connect(&guard, &QTimer::timeout, [&] {
        QWidget *modal = QApplication::activeModalWidget();
        if (auto *input = qobject_cast<QInputDialog *>(modal)) {
            input->setTextValue("New project");
            input->accept();
        } else if (auto *file = qobject_cast<QFileDialog *>(modal)) {
            if (fileSelection.isEmpty()) {
                unexpected = true;
                file->reject();
                return;
            }
            file->setDirectory(dir.path());
            file->selectFile(dir.filePath(fileSelection));
            // A suggested file name can survive selectFile on the offscreen backend.
            if (auto *edit = file->findChild<QLineEdit *>("fileNameEdit"))
                edit->setText(fileSelection);
            fileSelection.clear();
            QMetaObject::invokeMethod(file, "accept", Qt::QueuedConnection);
        } else if (auto *box = qobject_cast<QMessageBox *>(modal)) {
            if (box->button(QMessageBox::Discard) && box->defaultButton() == box->button(QMessageBox::Cancel)) {
                draftGuard = true;
                if (discardAtSignOut) {
                    discardAtSignOut = false;
                    box->button(QMessageBox::Discard)->click();
                    return;
                }
            } else if (!canceled && pane.running() && box->defaultButton() == box->button(QMessageBox::No))
                canceled = true;
            else
                unexpected = true;
            box->reject();
        }
    });
    guard.start(50);
    pane.resize(1320, 880);
    pane.show();
    auto button = [&](const QString &name) { return pane.findChild<QAbstractButton *>(name); };
    auto *signIn = button("signInButton");
    auto *approve = button("approveButton");
    auto *send = button("sendButton");
    auto *newChat = button("newChatButton");
    auto *signOut = button("signOutButton");
    auto *copy = button("copyAnswerButton");
    auto *usage = button("usageButton");
    auto *refresh = button("refreshUsageButton");
    auto *bonus = button("bonusButton");
    auto *history = button("historyButton");
    auto *create = button("createProjectButton");
    auto *open = button("openChatButton");
    auto *attach = button("attachButton");
    auto *saveChat = button("exportButton");
    auto *model = pane.findChild<QComboBox *>("modelCombo");
    auto *effort = pane.findChild<QComboBox *>("effortCombo");
    auto *privacy = pane.findChild<QComboBox *>("privacyCombo");
    auto *project = pane.findChild<QComboBox *>("projectCombo");
    auto *chats = pane.findChild<QListWidget *>("chatList");
    auto *workspace = pane.findChild<QWidget *>("computerWorkspace");
    auto *attachments = pane.findChild<QListWidget *>("attachmentList");
    auto *balance = pane.findChild<QLabel *>("creditSummary");
    auto *prompt = pane.findChild<QPlainTextEdit *>("promptEdit");
    auto *transcript = pane.findChild<QTextBrowser *>("transcript");
    auto *status = pane.findChild<QLabel *>("engineeringStatus");
    auto *code = pane.findChild<QLabel *>("approvalCode");
    auto *compare = button("compareButton");
    auto *hideSidebar = button("hideSidebarButton");
    auto *showSidebar = button("showSidebarButton");
    auto *activity = button("activityButton");
    auto *steps = pane.findChild<QListWidget *>("activityList");
    auto *filter = pane.findChild<QLineEdit *>("historyFilter");
    if (!check(signIn && approve && send && newChat && signOut && prompt && transcript && status && code
               && copy && usage,
               "Engineering controls available")) return false;
    if (!check(refresh && bonus && history && create && open && attach && saveChat && model && effort
               && privacy && project && chats && balance && workspace && attachments,
               "Workspace controls available")) return false;
    if (!check(compare && hideSidebar && showSidebar && activity && steps && filter,
               "draft, sidebar and activity controls available")) return false;

    auto wait = [](auto predicate) { return QTest::qWaitFor(predicate, 5000); };
    auto text = [&] { return transcript->toPlainText(); };
    auto usable = [](QWidget *w) { return w->isVisible() && w->isEnabled(); };
    auto contents = [&](const QString &name) {
        QFile saved(dir.filePath(name));
        return saved.open(QIODevice::ReadOnly) ? saved.readAll() : QByteArray();
    };
    auto hasResource = [&](const QString &name) {
        for (auto *item : pane.findChildren<QAbstractButton *>(name))
            if (usable(item)) return true;
        return false;
    };
    QApplication::processEvents();
    if (!check(usable(signIn) && !usable(approve) && !usable(send) && launches.empty()
               && !QFile::exists(dir.filePath("started")), "opening the pane does not sign in")) return false;
    if (!check(usable(compare) && usable(prompt) && !prompt->isReadOnly(),
               "a signed-out visitor can start a draft")) return false;
    auto *artifacts = button("artifactsButton");
    auto *closePanel = button("closeResourcesButton");
    auto *customize = button("customizeButton");
    if (!check(artifacts && closePanel && customize && usable(artifacts) && usable(customize),
               "task materials and view preferences are available before sign-in")) return false;
    artifacts->click();
    if (!check(usable(closePanel) && !hasResource("sourceButton"),"empty artifacts view has no invented items")) return false;
    closePanel->click();
    const auto layoutFile = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/layout.ini";
    if (!check(!QFile::exists(layoutFile), "launching the preview leaves layout preferences untouched")) return false;
    for (bool enabled : {false,true}) {
        QTimer::singleShot(50, &pane, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) return;
            auto *first = menu->actions().first();
            menu->setActiveAction(first);
            QTest::mouseClick(menu,Qt::LeftButton,Qt::NoModifier,menu->actionGeometry(first).center());
            if (menu->isVisible()) menu->close();
        });
        customize->click();
        QSettings settings(layoutFile,QSettings::IniFormat);
        if (!check(settings.contains("autoSources") && settings.value("autoSources").toBool() == enabled
                   && settings.allKeys().size()==1, "Customize saves only the chosen panel behavior")) return false;
    }
    compare->click();
    if (!check(prompt->textCursor().selectedText() == "[options]", "starter selects editable options")) return false;
    QTest::keyClicks(prompt, "KDE Plasma and LXQt");
    const QString draft = prompt->toPlainText();
    QTest::keyClick(prompt, Qt::Key_Return, Qt::ControlModifier);
    if (!check(draft.contains("KDE Plasma and LXQt") && !usable(send) && !pane.running()
               && launches.isEmpty() && !QFile::exists(dir.filePath("started")),
               "Ctrl+Return before sign-in starts neither authorization nor a task")) return false;
    hideSidebar->click();
    if (!check(usable(showSidebar) && !usable(history) && !usable(hideSidebar),
               "collapsing the sidebar hides navigation and exposes the restore button")) return false;
    showSidebar->click();
    if (!check(!usable(showSidebar) && usable(history) && usable(hideSidebar) && prompt->toPlainText() == draft,
               "restoring navigation preserves the local draft")) return false;
    signIn->click();
    if (!check(wait([&] { return usable(approve) && code->text().contains("ABCD-EFGH"); })
               && !usable(send) && launches.empty(), "approval requires a separate click")) return false;
    approve->click();
    if (!check(wait([&] { return !launches.empty(); }) && launches.size() == 1
               && launches.first().first().toUrl() == QUrl(approval),
               "approval opens only the expected URL in a local test handler")) return false;
    if (!signalBroker("approved") || !check(wait([&] { return usable(prompt) && !prompt->isReadOnly()
            && !usable(approve); }), "ready for input after approval")) return false;
    if (!check(prompt->toPlainText() == draft && usable(send) && !pane.running() && text().isEmpty(),
               "approval preserves the draft without submitting it")) return false;
    prompt->clear();
    if (!check(model->count() == 2 && model->currentData() == "light" && !usable(effort)
               && privacy->currentIndex() == 0 && !usable(project) && !chats->count(),
               "new session defaults to Light and incognito without loading history")) return false;
    if (!check(usable(balance) && balance->text().contains("81") && balance->text().contains("732"),
               "sign-in displays plan usage and ordinary credits")) return false;
    auto *research = button("researchButton");
    if (!check(research && usable(research), "editable research starter available")) return false;
    research->click();
    if (!check(prompt->textCursor().selectedText() == "[topic]" && usable(send) && !pane.running(),
               "research starter drafts a prompt without sending")) return false;
    signOut->click();
    if (!check(draftGuard && usable(prompt) && !prompt->toPlainText().isEmpty(),
               "declining sign-out keeps the unsent draft")) return false;
    prompt->clear();
    QSignalSpy usagePage(&pane, &Engineering::usagePageRequested);
    bonus->click();
    if (!check(usagePage.count() == 1 && launches.size() == 1,
               "bonus details request the in-app usage page")) return false;
    prompt->setFocus();
    prompt->setPlainText("   ");
    if (!check(!usable(send), "whitespace alone cannot start a task")) return false;
    prompt->setPlainText(QString(32001, 'x'));
    if (!check(!usable(send), "oversized draft cannot start a task")) return false;
    prompt->setPlainText("Check <i>notes</i>");
    if (!signalBroker("typed") || !check(wait([&] { return QFile::exists(dir.filePath("idle")); })
               && usable(send), "typing does not send a request")) return false;
    send->click();
    if (!check(wait([&] { return text().contains("First part"); }) && !usable(send),
               "partial answer visible while sending is locked")) return false;
    if (!check(usable(activity) && activity->text().contains("Web search") && !steps->isVisible(),
               "reported tool activity starts collapsed")) return false;
    activity->click();
    if (!check(steps->isVisible() && steps->count() == 1 && steps->item(0)->text() == "Web search"
               && steps->item(0)->data(Qt::AccessibleTextRole).toString().contains("running"),
               "expanding activity exposes the running step")) return false;
    signOut->click();
    if (!check(canceled && pane.running() && !usable(copy) && !usable(newChat),
               "declining sign-out keeps the active request intact")) return false;
    if (!signalBroker("finish") || !check(wait([&] {
        return text().contains("<b>literal</b>") && text().contains("Check <i>notes</i>")
            && text().count("First part") == 1 && prompt->toPlainText().isEmpty() && usable(newChat);
    }), "stream replaces prior snapshot and markup stays literal")) return false;
    if (!check(steps->count() == 1 && steps->item(0)->data(Qt::UserRole) == "step-1"
               && steps->item(0)->data(Qt::AccessibleTextRole).toString().contains("done"),
               "completion updates the same activity without duplicating it")) return false;
    if (!check(!usable(model) && !usable(privacy) && hasResource("sourceButton")
               && hasResource("downloadButton") && balance->text().contains("73")
               && balance->text().contains("19") && balance->text().contains("Included"),
               "answer locks session options, updates usage and offers source and file actions")) return false;
    refresh->click();
    if (!check(wait([&] { return balance->text().contains("68") && balance->text().contains("639")
                             && usable(copy); }) && launches.size() == 1,
               "in-app usage refresh leaves the browser closed")) return false;
    copy->click();
    if (!check(QApplication::clipboard()->text() == "First part <b>literal</b> & [link](https://example.org/)",
               "copy includes only the completed answer")) return false;
    pane.activateWindow();
    prompt->setFocus();
    if (!check(wait([&] { return prompt->hasFocus() && pane.isActiveWindow(); }),
               "prompt focus restored after modal dialog")) return false;
    QTest::keyClicks(prompt, "Explain again");
    QTest::keyClick(prompt, Qt::Key_Return, Qt::ControlModifier);
    if (!check(wait([&] { return text().contains("Follow-up response") && usable(newChat); })
               && text().contains("First part"), "Ctrl+Return continues this chat")) return false;
    if (!check(!steps->count() && !steps->isVisible() && !activity->isVisible(),
               "a new request clears activity from the previous turn")) return false;
    if (!check(hasResource("downloadButton"), "earlier files remain available after follow-up")) return false;
    fileSelection = "result.csv";
    button("downloadButton")->click();
    if (!check(wait([&] { return contents("result.csv") == "answer,42" && usable(saveChat); }),
               "download requests the selected file and destination")) return false;
    fileSelection = "chat.md";
    saveChat->click();
    const auto exported = contents("chat.md");
    if (!check(exported.contains("First part") && exported.contains("Follow-up response")
               && exported.contains("https://papers.example.org/study") && !exported.contains("ABCD-EFGH"),
               "chat export includes both turns and sources without sign-in data")) return false;
    newChat->click();
    if (!check(!text().contains("First part") && !text().contains("Follow-up response")
               && !hasResource("downloadButton") && !hasResource("sourceButton"),
               "new chat removes prior transcript and resource actions")) return false;
    privacy->setCurrentIndex(1);
    if (!check(wait([&] { return usable(project) && project->findData("p1") >= 0 && usable(create); }),
               "saved mode explicitly loads the project list")) return false;
    create->click();
    if (!check(wait([&] { return project->currentData() == "p2" && usable(model); }) && !chats->count(),
               "created project selected and unrelated chats filtered out")) return false;
    prompt->setPlainText("Draft");
    auto *notice = pane.findChild<QLabel *>("retentionNotice");
    project->setCurrentIndex(project->findData("p1"));
    if (!check(notice && notice->text().contains("Earlier work") && usable(send),
               "changing project updates the draft destination immediately")) return false;
    project->setCurrentIndex(project->findData("p2"));
    button("refreshHistoryButton")->click();
    if (!check(wait([&] { return usable(project) && project->currentIndex() < 0; }) && !usable(send),
               "missing project requires explicit reselection")) return false;
    button("refreshHistoryButton")->click();
    if (!wait([&] { return usable(project) && project->findData("p2") > 0; })) return false;
    project->setCurrentIndex(project->findData("p2"));
    if (!check(notice->text().contains("New project") && usable(send),
               "reselecting a destination restores Send")) return false;
    model->setCurrentIndex(model->findData("deep"));
    if (!check(usable(effort) && effort->currentData() == "medium" && effort->count() == 2,
               "selected model supplies effort choices and default")) return false;
    effort->setCurrentIndex(effort->findData("low"));
    QFile input(dir.filePath("notes.txt"));
    if (!input.open(QIODevice::WriteOnly | QIODevice::NewOnly) || input.write("sample") != 6) return false;
    input.close();
    QMimeData mime;
    mime.setUrls({QUrl("https://files.example.org/remote.txt")});
    QDragEnterEvent remote(QPointF(20, 20), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(workspace, &remote);
    if (!check(!remote.isAccepted() && !attachments->count(), "remote URL cannot become a local upload")) return false;
    mime.setUrls({QUrl::fromLocalFile(input.fileName())});
    const QPointF point(20, 20);
    QDragEnterEvent moveOnly(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::ShiftModifier);
    QDropEvent moveDrop(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::ShiftModifier);
    QApplication::sendEvent(workspace, &moveOnly);
    QApplication::sendEvent(workspace, &moveDrop);
    if (!check(!moveOnly.isAccepted() && !moveDrop.isAccepted() && !attachments->count(),
               "move-only drops cannot transfer ownership of a local file")) return false;
    const auto both = Qt::CopyAction | Qt::MoveAction;
    QDragEnterEvent mixedEnter(point, both, &mime, Qt::LeftButton, Qt::ShiftModifier);
    QDragMoveEvent mixedMove(point, both, &mime, Qt::LeftButton, Qt::ShiftModifier);
    QDropEvent mixedDrop(point, both, &mime, Qt::LeftButton, Qt::ShiftModifier);
    auto copyOnly = [&](QDropEvent &event) {
        event.setDropAction(Qt::MoveAction);
        QApplication::sendEvent(workspace, &event);
        return event.isAccepted() && event.dropAction() == Qt::CopyAction;
    };
    if (!check(copyOnly(mixedEnter) && copyOnly(mixedMove) && copyOnly(mixedDrop)
               && attachments->count() == 1 && contents("notes.txt") == "sample",
               "drag entry, motion and drop negotiate copy even when move is preferred")) return false;
    attachments->setCurrentRow(0);
    QTest::keyClick(attachments, Qt::Key_Return);
    QDragEnterEvent enter(QPointF(20, 20), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QDropEvent drop(QPointF(20, 20), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(workspace, &enter);
    QApplication::sendEvent(workspace, &drop);
    if (!check(attachments->count() == 1 && usable(attachments),
               "local drag stages one attachment for review")) return false;
    attachments->setCurrentRow(0);
    QTest::keyClick(attachments, Qt::Key_Return);
    if (!check(!attachments->count(), "keyboard activation removes a staged file")) return false;
    fileSelection = "notes.txt";
    attach->click();
    if (!check(attachments->count() == 1, "file picker stages exactly one file")) return false;
    prompt->setPlainText("Fresh question");
    send->click();
    if (!check(wait([&] { return text().contains("New chat response") && usable(newChat); })
            && !attachments->count() && chats->count() == 1 && chats->item(0)->data(Qt::UserRole) == "c2",
               "fresh saved session sends selected model, effort, project and one chosen file")) return false;
    prompt->setPlainText("Keep this draft");
    send->click();
    if (!check(wait([&] { return usable(send) && prompt->toPlainText() == "Keep this draft"
            && (status->text().contains("Fixture failure") || text().contains("Fixture failure")); }),
            "follow-up omits prior attachment and preserves draft on failure")) return false;
    prompt->clear();
    newChat->click();
    if (!check(privacy->currentIndex() == 0 && model->currentData() == "light" && !usable(project),
               "new chat returns to incognito and Light")) return false;
    history->click();
    if (!check(wait([&] { return usable(chats) && chats->count() == 1
            && chats->item(0)->data(Qt::UserRole) == "c1"; }), "library lists app-created saved chat")) return false;
    if (!check(!project->isVisible() && !create->isVisible(),"history keeps project controls out of the filtered list")) return false;
    if (!check(usable(filter), "history search is available for a single saved task")) return false;
    filter->setText("missing");
    if (!check(!chats->count() && !usable(open) && usable(filter),
               "an unmatched filter leaves the search field available")) return false;
    filter->setText("PRIOR");
    if (!check(chats->count() == 1 && chats->item(0)->data(Qt::UserRole) == "c1",
               "history matches task titles regardless of case")) return false;
    filter->clear();
    chats->setCurrentRow(0);
    if (!wait([&] { return usable(open); })) return false;
    open->click();
    if (!check(wait([&] { return text().contains("Original question") && text().contains("Older <b>answer</b>")
            && hasResource("sourceButton") && hasResource("downloadButton") && usable(prompt); })
            && project->currentData() == "p1" && privacy->currentIndex() == 1
            && model->currentData() == "deep" && effort->currentData() == "medium" && !usable(model),
            "reopening restores literal transcript, source and file actions")) return false;
    prompt->setPlainText("Continue thread");
    send->click();
    if (!check(wait([&] { return text().contains("Resumed thread response") && usable(newChat); })
            && text().contains("Original question"), "follow-up continues the reopened conversation")) return false;
    newChat->click();
    prompt->setPlainText("Needs clarification");
    send->click();
    if (!check(wait([&] { return usable(newChat) && !pane.running(); }) && prompt->toPlainText().isEmpty()
               && !usable(model) && !usable(send), "started task cannot silently become a new paid request")) return false;
    prompt->setPlainText("Clarification");
    send->click();
    if (!check(wait([&] { return text().contains("Thanks") && usable(newChat); }),
               "clarification resumes the interrupted task")) return false;
    prompt->setPlainText("Unsent draft");
    prompt->selectAll();
    fileSelection = "notes.txt";
    attach->click();
    if (!check(attachments->count() == 1 && !prompt->toPlainText().isEmpty(),
               "a pending attachment and draft are present before sign-out")) return false;
    discardAtSignOut = true;
    signOut->click();
    if (!check(wait([&] { return QFile::exists(dir.filePath("closed")) && usable(signIn); })
               && launches.size() == 1 && !usable(send) && prompt->toPlainText().isEmpty()
               && !text().contains("Resumed thread response") && !code->text().contains("ABCD-EFGH")
               && !chats->count() && !balance->text().contains("732"),
               "sign-out closes broker and clears account and conversation state")) return false;
    if (!check(!discardAtSignOut && !attachments->count() && !prompt->textCursor().hasSelection()
               && filter->text().isEmpty() && !steps->count() && text().isEmpty(),
               "confirmed sign-out discards staged files, text selection, tasks and activity")) return false;
    signIn->click();
    if (!check(wait([&] { return QFile::exists(dir.filePath("rejected")) && usable(signIn); })
                 && !usable(approve) && launches.size() == 1 && !usable(send),
                 "lookalike approval domain cannot launch a browser")) return false;
    usage->click();
    if (!check(!unexpected && launches.size() == 2
                 && launches.last().first().toUrl() == QUrl("https://www.perplexity.ai/account/usage"),
                 "Usage targets the vendor balance page via the local test handler")) return false;
    prompt->setPlainText("Keep my offline draft");
    signIn->click();
    if (!check(wait([&]{ return usable(approve) && model->findData("private") >= 0
            && balance->text().contains("36"); }) && !balance->isVisible() && !model->isVisible()
            && effort->currentData().toString().isEmpty(), "before ready, account details stay hidden and unknown default effort stays unset")) return false;
    signOut->click();
    return check(wait([&]{ return signIn->isVisible() && model->findData("private") == -1; })
                 && prompt->toPlainText() == "Keep my offline draft" && !balance->text().contains("36")
                 && code->text().isEmpty() && !usable(send), "cancel clears partial account metadata and preserves the guest draft");
}
}

int main(int argc, char **argv) {
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
    for (auto key : {"HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
        qputenv(key, dir.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    return exercise(dir) ? 0 : 1;
}
