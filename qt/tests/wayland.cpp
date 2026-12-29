// SPDX-License-Identifier: Apache-2.0
// Opt-in local fixture. Nothing here is linked into the RPM's executable.
#include "shell.h"
#include "policy.h"
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QWebEngineNavigationRequest>
#include <QWebEngineProfileBuilder>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineView>
#include <cstdio>
#include <memory>

namespace {
class Offline final : public QWebEngineUrlRequestInterceptor {
    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        const QString scheme = info.requestUrl().scheme();
        if (scheme != "data" && scheme != "blob") info.block(true);
    }
};

// Inline content, with the normal site origin only to exercise origin checks.
// No remote resources, API access, or real site/session data.
const char fixture[] = R"HTML(<!doctype html>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'">
<style>body{margin:0}body>*{display:block;box-sizing:border-box;width:360px;height:50px}</style>
<input autofocus id="query" aria-label="Question">
<a href="https://citations.example.org/source">Open citation</a>
<input type="file" id="picker">
<div id="zone">Drop file</div>
<a id="save" download="result.txt">Save text</a>
<a href="https://citations.example.org/new" target="_blank">New tab citation</a>
<div id="output"></div>
<script>
const input = document.getElementById('query');
let n = 0;
input.onkeydown = event => {
  if (event.key !== 'Enter') return;
  event.preventDefault();
  const text = input.value;
  input.value = '';
  output.textContent = ++n + ' ' + text;
  document.title = output.textContent;
  setTimeout(() => {
    output.textContent += ' done';
    document.title = output.textContent;
  }, 350);
};
async function receive(kind, files) {
  document.title = kind + ' ' + await files[0].text();
}
picker.onchange = () => receive('picked', picker.files);
zone.ondragover = e => e.preventDefault();
zone.ondrop = e => { e.preventDefault(); receive('dropped', e.dataTransfer.files); };
save.href = URL.createObjectURL(new Blob(['fixture answer'], {type:'text/plain'}));
const state = localStorage.fixture === 'test' ? 'restored' : 'fresh';
requestAnimationFrame(() => requestAnimationFrame(() => document.title = state));
localStorage.fixture = 'test';
</script>)HTML";

bool check(bool result, const char *what) {
    fprintf(stdout, "%s  %s\n", result ? "PASS" : "FAIL", what);
    fflush(stdout);
    return result;
}

bool exercise(bool restart) {
    Offline offline;
    bool completed = false;
    std::unique_ptr<QWebEngineProfile> profile(QWebEngineProfileBuilder()
        .setPersistentStoragePath(QDir::home().filePath("Browser"))
        .setHttpCacheType(QWebEngineProfile::MemoryHttpCache)
        .setPersistentCookiesPolicy(QWebEngineProfile::OnlyPersistentCookies)
        .setPersistentPermissionsPolicy(QWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime)
        .createProfile("Fixture"));
    if (!profile) return false;
    configureProfile(*profile);
    profile->setUrlRequestInterceptor(&offline);
#ifndef PREVIEW_SEARCH_ONLY
    if (!restart) {
        Shell fresh(*profile);
        fresh.openEngineering();
        fresh.show();
        auto *bonus = fresh.findChild<QAbstractButton *>("bonusButton");
        auto *tabs = fresh.findChild<QTabWidget *>("workspaces");
        if (!bonus || !tabs || !fresh.view()->url().isEmpty()) return false;
        auto *balance = fresh.findChild<QWebEngineView *>("balanceView");
        if (!balance) return false;
        QSignalSpy completedLoad(balance, &QWebEngineView::loadFinished);
        bonus->click();
        const QUrl usage("https://www.perplexity.ai/account/usage");
        if (!check(QTest::qWaitFor([&] { return !completedLoad.empty(); })
                && tabs->currentIndex() == 2 && balance->page()->requestedUrl() == usage
                && fresh.view()->url().isEmpty(),
                "first bonus click targets the official usage page with network blocked")) return false;
        fresh.close();
    }
#endif
    // File bytes can appear while the shell still correctly blocks closing.
    using Download = QWebEngineDownloadRequest;
    QObject::connect(profile.get(), &QWebEngineProfile::downloadRequested, [&completed](Download *item) {
        QObject::connect(item, &Download::isFinishedChanged, [&completed, item] {
            completed = item->state() == Download::DownloadCompleted;
        });
    });
    Shell window(*profile);
    QWebEngineView *view = window.view();
    window.resize(980, 680);
    window.show();
    view->setFocus();
    // setHtml issues one data: navigation. Only the fixture is allowed here.
    QObject::connect(view->page(), &QWebEnginePage::navigationRequested, view,
        [](QWebEngineNavigationRequest &request) {
            if (request.isMainFrame() && request.url().scheme() == "data") request.accept();
        }, Qt::SingleShotConnection);
    view->setHtml(QString::fromUtf8(fixture), policy::home);
    auto title = [&](QString text) {
        return QTest::qWaitFor([&] { return view->title() == text; }, 6000);
    };
    if (restart) return check(title("restored"), "localStorage after full process restart");
    if (!check(title("fresh") && view->focusProxy(), "fresh fixture on Wayland")) return false;
    auto *notice = window.findChild<QLabel *>("webBilling");
    if (!check(notice && notice->isVisible() && notice->text().contains("Engineering bonus"),
               "native toolbar distinguishes website billing from the Computer workspace")) return false;

    auto click = [&](int y) {
        QTest::mouseClick(view->focusProxy(), Qt::LeftButton, Qt::NoModifier, QPoint(35, y));
    };
    QTest::keyClick(view->focusProxy(), Qt::Key_F6);
    if (!check(QTest::qWaitFor([] {
        auto *button = qobject_cast<QToolButton *>(QApplication::focusWidget());
        return button && button->menu() && !button->accessibleName().isEmpty();
    }), "F6 reaches a named menu button")) return false;
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_F6);
    if (!check(QTest::qWaitFor([&] { return view->hasFocus(); }), "F6 returns to the page")) return false;
    for (int n : {1, 2}) {
        const QString question = n == 1 ? "first" : "followup";
        const auto prefix = QString::number(n) + ' ' + question;
        QTest::keyClicks(view->focusProxy(), question);
        QTest::keyClick(view->focusProxy(), Qt::Key_Return);
        if (!check(title(prefix) && title(prefix + " done"), "typed question and two answer updates"))
            return false;
    }

    // Trap HTTPS locally even if the confirmation guard regresses.
    QTextBrowser sink;
    QSignalSpy opened(&sink, &QTextBrowser::anchorClicked);
    QDesktopServices::setUrlHandler("https", &sink, "anchorClicked");
    int prompts = 0;
    bool closeBlocked = false;
    const auto upload = QDir::home().filePath("input.txt");
    const auto result = QDir::home().filePath("result.txt");
    QFile file(upload);
    if (!file.open(QIODevice::WriteOnly) || file.write("sample") != 6) return false;
    file.close();
    QTimer dialogs;
    QObject::connect(&dialogs, &QTimer::timeout, [&] {
        QWidget *modal = QApplication::activeModalWidget();
        if (auto *box = qobject_cast<QMessageBox *>(modal)) {
            auto *open = box->button(QMessageBox::Open);
            if (open && box->text().contains("citations.example.org") && ++prompts >= 2)
                open->click();
            else
                box->reject();
        }
        if (auto *dialog = qobject_cast<QFileDialog *>(modal)) {
            if (dialog->acceptMode() == QFileDialog::AcceptSave)
                closeBlocked = !window.close() && window.isVisible();
            dialog->setDirectory(QDir::homePath());
            dialog->selectFile(dialog->acceptMode() == QFileDialog::AcceptOpen ? upload : result);
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        }
    });
    dialogs.start(75);
    click(75);
    if (!check(QTest::qWaitFor([&] { return prompts == 1; }) && opened.empty(),
               "cancel citation without launching a browser")) return false;
    click(75);
    if (!check(QTest::qWaitFor([&] { return !opened.empty(); }) && prompts == 2
               && opened.size() == 1 && opened.first().first().toUrl() == QUrl("https://citations.example.org/source"),
               "approved citation handed to a test-only HTTPS handler")) return false;
    click(275);
    bool ok = check(QTest::qWaitFor([&] { return opened.size() == 2; }) && prompts == 3
               && opened.last().first().toUrl() == QUrl("https://citations.example.org/new"),
               "new-window citation also requires confirmation");
    click(125);
    if (!check(title("picked sample"), "file picker reads disposable attachment")) return false;

    QMimeData mime;
    const QPointF pos(35, 175);
    mime.setUrls({QUrl::fromLocalFile(QDir::homePath())});
    QDragEnterEvent directory(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view, &directory);
    ok &= check(!directory.isAccepted(), "directory drag rejected");
    mime.setUrls({QUrl::fromLocalFile(upload)});
    QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QDragMoveEvent move(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QDropEvent drop(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view, &enter);
    QApplication::sendEvent(view, &move);
    QTest::qWait(150);
    QApplication::sendEvent(view, &drop);
    ok &= check(title("dropped sample"), "synthetic file drop delivers bytes");
    click(225);
    ok &= check(QTest::qWaitFor([&] {
        QFile saved(result);
        return completed && window.isActiveWindow() && saved.open(QIODevice::ReadOnly)
            && saved.readAll() == "fixture answer";
    }), "download writes expected bytes after save dialog");
    ok &= check(closeBlocked, "closing blocked while choosing a download destination");
    QTest::keyClick(view->focusProxy(), Qt::Key_Equal, Qt::ControlModifier);
    ok &= check(QTest::qWaitFor([&] { return view->zoomFactor() > 1; }), "keyboard zoom");
    QTest::keyClick(view->focusProxy(), Qt::Key_0, Qt::ControlModifier);
    ok &= check(QTest::qWaitFor([&] { return qFuzzyCompare(view->zoomFactor(), 1.0); }), "zoom reset");
    QDesktopServices::unsetUrlHandler("https");
#ifdef PREVIEW_SEARCH_ONLY
    ok &= check(!window.findChild<QTabWidget *>("workspaces")
                && !window.findChild<QWebEngineView *>("balanceView")
                && !window.findChild<QAbstractButton *>("quoteSelection")
                && !window.findChild<QAbstractButton *>("returnComputer")
                && !window.findChild<QPlainTextEdit *>("promptEdit")
                && notice->toolTip().contains("Fedora RPM"),
                "Search-only build has no CLI controls and identifies the RPM option");
    for (auto *action : window.actions()) {
        for (const auto &key : action->shortcuts()) {
            if (key == QKeySequence("Ctrl+1") || key == QKeySequence("Ctrl+2")
                || key == QKeySequence("Ctrl+N") || key == QKeySequence("Ctrl+Shift+U"))
                return check(false, "Search-only build exposed a workspace shortcut");
        }
    }
    ok &= check(view->isVisible(), "Search is the only workspace");
#else
    auto *tabs = window.findChild<QTabWidget *>("workspaces");
    auto *draft = window.findChild<QPlainTextEdit *>("promptEdit");
    auto *quote = window.findChild<QAbstractButton *>("quoteSelection");
    auto *search = window.findChild<QAbstractButton *>("webButton");
    auto *back = window.findChild<QAbstractButton *>("returnComputer");
    auto *signIn = window.findChild<QAbstractButton *>("signInButton");
    if (!tabs || !draft || !quote || !search || !back || !signIn) return false;
    back->click();
    if (!check(draft->isVisible() && signIn->isVisible(), "Computer opens before sign-in")) return false;
    draft->setPlainText("Check this excerpt.");
    window.findChild<QAbstractButton *>("bonusButton")->click();
    if (!check(window.findChild<QWebEngineView *>("balanceView")->isVisible()
               && draft->toPlainText() == "Check this excerpt." && title("dropped sample"),
               "usage opens separately and preserves the Search page and Computer draft")) return false;
    window.findChild<QAbstractButton *>("returnFromUsage")->click();
    search->click();
    if (!check(view->isVisible() && title("dropped sample"), "switching modes preserves the website")) return false;
    QTest::mouseClick(view->focusProxy(), Qt::LeftButton, Qt::NoModifier, QPoint(455,175));
    view->triggerPageAction(QWebEnginePage::SelectAll);
    if (!check(QTest::qWaitFor([&]{return quote->isVisible() && view->selectedText().contains("Open citation");})
                && draft->toPlainText() == "Check this excerpt.", "selection alone never changes the Computer draft")) return false;
    quote->click();
    if (!check(draft->isVisible() && draft->toPlainText().startsWith("Check this excerpt.")
            && draft->toPlainText().contains("Open citation") && signIn->isVisible(),
            "explicit quote appends plain text and does not sign in or submit")) return false;
    draft->clear();
    QTest::keyClick(draft, Qt::Key_2, Qt::ControlModifier);
    if (!check(QTest::qWaitFor([&]{return view->isVisible();}), "Ctrl+2 returns to Search")) return false;
    QTest::keyClick(view->focusProxy(), Qt::Key_1, Qt::ControlModifier);
    if (!check(QTest::qWaitFor([&]{return draft->isVisible();}), "Ctrl+1 returns to Computer")) return false;
    search->click();
#endif
    QTest::keyClick(view->focusProxy(), Qt::Key_Q, Qt::ControlModifier);
    ok &= check(QTest::qWaitFor([&] { return !window.isVisible(); }), "Ctrl+Q after saving");
    return ok;
}
}

int main(int argc, char **argv) {
    if (qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX")
        || qEnvironmentVariableIsSet("QTWEBENGINE_CHROMIUM_FLAGS")
        || qEnvironmentVariableIsSet("QTWEBENGINEPROCESS_PATH")
        || qEnvironmentVariableIsSet("QTWEBENGINE_REMOTE_DEBUGGING")) return 2;
    if (argc == 1) {
        QCoreApplication app(argc, argv);
        QTemporaryDir dir;
        if (!dir.isValid()) return 2;
        auto env = QProcessEnvironment::systemEnvironment();
        for (auto key : {"HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME"})
            env.insert(key, dir.path());
        env.insert("QT_QPA_PLATFORM", "wayland");
        for (auto phase : {"fresh", "restart"}) {
            QProcess child;
            child.setProcessEnvironment(env);
            child.setWorkingDirectory(dir.path());
            child.setProcessChannelMode(QProcess::ForwardedChannels);
            child.start(app.applicationFilePath(), {phase});
            if (!child.waitForFinished(45000) || child.exitStatus() != QProcess::NormalExit
                || child.exitCode() != 0) return 1;
        }
        return 0;
    }
    if (argc != 2 || QDir::homePath() != QDir::currentPath()
        || qEnvironmentVariable("XDG_DATA_HOME") != QDir::homePath()) return 2;
    const QByteArray phase(argv[1]);
    if (phase != "fresh" && phase != "restart") return 2;
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    return app.platformName() == "wayland" && exercise(phase == "restart") ? 0 : 1;
}
