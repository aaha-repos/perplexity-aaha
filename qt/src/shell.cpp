// SPDX-License-Identifier: Apache-2.0
#include "shell.h"
#include "ui.h"
#include <QFrame>
#include <QTabBar>
#include <QPushButton>
#include <QHBoxLayout>
#ifndef PREVIEW_SEARCH_ONLY
#include "engineering.h"
#endif
#include "policy.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QScopedValueRollback>
#include <QWebEngineNavigationRequest>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWebEngineCertificateError>
#include <QWebEngineFileSystemAccessRequest>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineRegisterProtocolHandlerRequest>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QWebEngineWebAuthUxRequest>

namespace {
class Page final : public QWebEnginePage {
public:
    using QWebEnginePage::QWebEnginePage;
private:
    // Keep service messages, including URLs, out of the desktop journal.
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString &, int,
                                  const QString &) override {}
    QStringList chooseFiles(FileSelectionMode mode, const QStringList &,
                            const QStringList &) override {
        if (policy::navigate(url(), false) != policy::Route::Inside
            || (mode != FileSelectOpen && mode != FileSelectOpenMultiple)) return {};
        QFileDialog picker(qobject_cast<QWidget *>(parent()), tr("Attach files to Perplexity"));
        picker.setFileMode(mode == FileSelectOpen ? QFileDialog::ExistingFile : QFileDialog::ExistingFiles);
        if (picker.exec() != QDialog::Accepted) return {};
        const auto paths = picker.selectedFiles();
        for (const auto &path : paths) if (!QFileInfo(path).isFile()) return {};
        return paths;
    }
};

class View final : public QWebEngineView {
public:
    using QWebEngineView::QWebEngineView;
private:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (policy::navigate(url(), false) != policy::Route::Inside) return event->ignore();
        for (const auto &item : event->mimeData()->urls()) {
            if (!item.isLocalFile() || !QFileInfo(item.toLocalFile()).isFile()) return event->ignore();
        }
        QWebEngineView::dragEnterEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override {
        // Exclude Chromium's open, save-page, view-source and inspect actions.
        QMenu menu(this);
        for (auto id : {QWebEnginePage::Cut, QWebEnginePage::Copy, QWebEnginePage::Paste,
                        QWebEnginePage::SelectAll, QWebEnginePage::CopyLinkToClipboard})
            if (pageAction(id)->isEnabled()) menu.addAction(pageAction(id));
        menu.exec(event->globalPos());
    }
};
}

void Filter::interceptRequest(QWebEngineUrlRequestInfo &info) {
    using Info = QWebEngineUrlRequestInfo;
    auto kind = policy::Kind::Resource;
    switch (info.resourceType()) {
    case Info::ResourceTypeMainFrame:
    case Info::ResourceTypeNavigationPreloadMainFrame: kind = policy::Kind::Document; break;
    case Info::ResourceTypeSubFrame:
    case Info::ResourceTypeNavigationPreloadSubFrame: kind = policy::Kind::Frame; break;
    default: break;
    }
    if (!policy::request(info.requestUrl(), kind)) info.block(true);
}

void configureProfile(QWebEngineProfile &profile) {
    using S = QWebEngineSettings;
    auto *settings = profile.settings();
    settings->setUnknownUrlSchemePolicy(S::DisallowUnknownUrlSchemes);
    for (auto option : {S::LocalContentCanAccessFileUrls, S::LocalContentCanAccessRemoteUrls,
                        S::AllowRunningInsecureContent, S::JavascriptCanOpenWindows,
                        S::JavascriptCanAccessClipboard, S::JavascriptCanPaste, S::PluginsEnabled,
                        S::ScreenCaptureEnabled, S::DnsPrefetchEnabled, S::NavigateOnDropEnabled,
                        S::HyperlinkAuditingEnabled, S::AllowWindowActivationFromJavaScript})
        settings->setAttribute(option, false);
    settings->setAttribute(S::WebRTCPublicInterfacesOnly, true);
    settings->setAttribute(S::PlaybackRequiresUserGesture, true);
    settings->setAttribute(S::LinksIncludedInFocusChain, true);
    profile.setPushServiceEnabled(false);
}

Shell::Shell(QWebEngineProfile &profile) {
    setWindowTitle(tr("AAHA Search Preview"));
    resize(1260, 830);
    auto *page = new Page(&profile, this);
    web = new View(page, this);
    web->setAccessibleName(tr("Perplexity website"));
    auto *search = new QWidget;
#ifdef PREVIEW_SEARCH_ONLY
    setCentralWidget(search);
#else
    tabs = new QTabWidget(this);
    tabs->setObjectName("workspaces");
    tabs->setDocumentMode(true);
    const QString broker = QDir(QCoreApplication::applicationDirPath())
                               .absoluteFilePath("../libexec/perplexity-aaha-qt-preview/broker.py");
    engineering = new Engineering(QDir::cleanPath(broker), tabs);
    tabs->addTab(engineering, QIcon::fromTheme("applications-development"), tr("&Computer"));
    tabs->addTab(search, QIcon::fromTheme("edit-find"), tr("&Search"));
    auto *usage = new QWidget;
    tabs->addTab(usage, tr("Usage and credits"));
    balance = new View(new Page(&profile,this), usage);
    balance->setObjectName("balanceView");
    balance->setAccessibleName(tr("Perplexity usage and credits page"));
    balance->setAcceptDrops(false);
    auto *usageBox = new QVBoxLayout(usage);
    usageBox->setSpacing(0);
    usageBox->setContentsMargins(0,0,0,0);
    auto *tools = new QFrame;
    tools->setObjectName("siteStrip");
    tools->setStyleSheet(ui::css());
    auto *usageTools = new QHBoxLayout(tools);
    usageTools->setContentsMargins(16,12,20,12);
    auto *closeUsage = new QPushButton(ui::icon("back"),tr("Computer"));
    closeUsage->setObjectName("returnFromUsage");
    closeUsage->setAccessibleName(tr("Back to Computer"));
    closeUsage->setProperty("kind","compact");
    closeUsage->setMinimumHeight(34);
    closeUsage->setCursor(Qt::PointingHandCursor);
    connect(closeUsage,&QPushButton::clicked,this,&Shell::openEngineering);
    usageTools->addWidget(closeUsage);
    auto *balanceTitle = new QLabel(tr("Usage and credits"));
    balanceTitle->setFont(ui::font(15,600));
    balanceTitle->setAlignment(Qt::AlignCenter);
    usageTools->addWidget(balanceTitle,1);
    auto *refresh = new QPushButton(ui::icon("refresh"),tr("Refresh"));
    refresh->setProperty("kind","compact");
    refresh->setMinimumHeight(34);
    refresh->setCursor(Qt::PointingHandCursor);
    refresh->setShortcut(QKeySequence::Refresh);
    connect(refresh,&QPushButton::clicked,balance,&QWebEngineView::reload);
    usageTools->addWidget(refresh);
    usageBox->addWidget(tools);
    usageBox->addWidget(balance,1);
    tabs->setCurrentWidget(search);
    tabs->tabBar()->hide();
    tabs->setStyleSheet("QTabWidget::pane { border: none; margin: 0; padding:0; }");
    setCentralWidget(tabs);
#endif
    auto *searchLayout = new QVBoxLayout(search);
    searchLayout->setContentsMargins(0, 0, 0, 0);
    searchLayout->setSpacing(0);
    auto *strip = new QFrame;
    strip->setObjectName("siteStrip");
    strip->setStyleSheet(ui::css());
    auto *navigation = new QHBoxLayout(strip);
    navigation->setContentsMargins(20,15,20,12);
    navigation->setSpacing(12);
#ifndef PREVIEW_SEARCH_ONLY
    auto *modes = new QFrame;
    modes->setObjectName("modeSwitch");
    auto *modeLayout = new QHBoxLayout(modes);
    modeLayout->setContentsMargins(3,3,3,3);
    modeLayout->setSpacing(2);
    auto *computer = new QPushButton(ui::icon("computer",ui::color("muted")),tr("Computer"));
    computer->setObjectName("returnComputer");
    auto *site = new QPushButton(ui::icon("globe",ui::color("accent")),tr("Search"));
    site->setCheckable(true);
    site->setChecked(true);
    site->setAutoExclusive(true);
    for (auto *b : {computer,site}) {
        b->setProperty("kind","toggle");
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(30);
        b->setIconSize({16,16});
        b->setFont(ui::font(13,500));
        modeLayout->addWidget(b);
    }
    connect(computer,&QPushButton::clicked,this,&Shell::openEngineering);
    connect(site,&QPushButton::clicked,this,[this] { web->setFocus(); });
    navigation->addWidget(modes);
#endif
    auto *bar = new QToolBar(tr("Navigation"), search);
    bar->setIconSize({18,18});
    navigation->addWidget(bar);
    searchLayout->addWidget(strip);
    searchLayout->addWidget(web, 1);
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    auto action = [bar](const QIcon &icon, const QString &name, const QKeySequence &key, auto callback) {
        auto *a = bar->addAction(icon, name, callback);
        a->setShortcut(key);
        auto *button = bar->widgetForAction(a);
        button->setAccessibleName(name);
        button->setFocusPolicy(Qt::StrongFocus);
        return a;
    };
    for (auto id : {QWebEnginePage::Back, QWebEnginePage::Forward}) {
        auto *source = page->action(id);
        const bool back = id == QWebEnginePage::Back;
        auto *a = action(ui::icon(back ? "back" : "forward"),
                         back ? tr("Back") : tr("Forward"), back ? Qt::ALT | Qt::Key_Left : Qt::ALT | Qt::Key_Right,
                         [source] { source->trigger(); });
        a->setEnabled(source->isEnabled());
        connect(source, &QAction::changed, a, [source, a] { a->setEnabled(source->isEnabled()); });
    }
    action(ui::icon("refresh"), tr("Reload"), QKeySequence::Refresh,
           [this] { web->reload(); })->setShortcuts({QKeySequence("Ctrl+R"), QKeySequence("F5")});
    action(ui::icon("home"), tr("Home"), Qt::ALT | Qt::Key_Home,
           [this] { web->load(policy::home); });
    auto *origin = new QLabel(tr("Web session"));
    origin->setObjectName("webOrigin");
    origin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    origin->setFont(ui::font(13));
    origin->setProperty("kind","muted");
    origin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    origin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    navigation->addWidget(origin,1);
    auto *billing = new QLabel(tr("Engineering bonus unavailable on the web"));
    billing->setObjectName("webBilling");
#ifdef PREVIEW_SEARCH_ONLY
    billing->setToolTip(tr("This edition uses web billing. The Fedora RPM provides the native Computer workspace for eligible Engineering tasks."));
#else
    billing->setToolTip(tr("For eligible tasks, choose Computer in the desktop toolbar. The website’s own Computer button uses web billing."));
#endif
    billing->setFont(ui::font(12,500));
    billing->setProperty("kind","muted");
    billing->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    billing->setWordWrap(true);
    navigation->addWidget(billing);
#ifndef PREVIEW_SEARCH_ONLY
    auto *quote = new QPushButton(ui::icon("plus",ui::color("accent")),tr("Add to Computer"));
    quote->setObjectName("quoteSelection");
    quote->setProperty("kind","inline");
    quote->setFont(ui::font(13,500));
    quote->setCursor(Qt::PointingHandCursor);
    quote->setToolTip(tr("Append the selected text to your draft without sending it"));
    quote->setMinimumHeight(34);
    quote->hide();
    navigation->addWidget(quote);
    // Only a deliberate click in native chrome can copy selected search text.
    // Never fetch cookies, page HTML, the clipboard or the underlying URL.
    auto canQuote = [this] {
        const auto url = web->url();
        const auto path = url.path();
        return policy::navigate(url, false) == policy::Route::Inside
            && (path == "/" || path.startsWith("/search/")) && web->hasSelection();
    };
    connect(page,&QWebEnginePage::selectionChanged,this,[quote,canQuote] {
        quote->setVisible(canQuote());
    });
    connect(page,&QWebEnginePage::urlChanged,this,[quote] { quote->hide(); });
    connect(quote,&QPushButton::clicked,this,[this,canQuote] {
        if (!canQuote()) return;
        if (engineering->quoteSelection(web->selectedText())) openEngineering();
        else statusBar()->showMessage(tr("Finish the active request or select less text for the draft."),7000);
    });
#endif
    connect(web, &QWebEngineView::urlChanged, this, [origin](const QUrl &url) {
        if (policy::navigate(url, false) == policy::Route::Inside)
            origin->setText(url.host());
    });
    auto *menuButton = new QToolButton;
    menuButton->setText(tr("Preview menu"));
    menuButton->setAccessibleName(menuButton->text());
    menuButton->setIcon(ui::icon("more"));
    menuButton->setIconSize({21,21});
    menuButton->setFixedSize(34,34);
    menuButton->setCursor(Qt::PointingHandCursor);
    menuButton->setPopupMode(QToolButton::InstantPopup);
    menuButton->setFocusPolicy(Qt::StrongFocus);
    auto *menu = new QMenu(menuButton);
    menuButton->setMenu(menu);
    navigation->addWidget(menuButton);
#ifndef PREVIEW_SEARCH_ONLY
    engineering->menuButton()->setMenu(menu);
    connect(engineering, &Engineering::searchRequested, this, [this,search]{ tabs->setCurrentWidget(search); });
    auto openUsage = [this, usage] {
        tabs->setCurrentWidget(usage);
        balance->load(QUrl("https://www.perplexity.ai/account/usage"));
        statusBar()->showMessage(tr("Free usage shows the Engineering bonus. Sign in here with the same account if needed."), 20000);
    };
    connect(engineering,&Engineering::usagePageRequested,this,openUsage);
    connect(tabs, &QTabWidget::currentChanged, this, [this,usage] {
        if (tabs->currentWidget() == engineering) {
            engineering->focusInput();
            statusBar()->hide();
        } else if (tabs->currentWidget() == usage) {
            statusBar()->show();
            balance->setFocus();
        } else {
            statusBar()->show();
            if (web->url().isEmpty() && web->page()->requestedUrl().isEmpty()
                    && !web->page()->isLoading()) web->load(policy::home);
            web->setFocus();
        }
    });
#endif
    auto command = [this, menu](const QString &name, QList<QKeySequence> keys, auto fn) {
        auto *a = menu->addAction(name, fn);
        a->setShortcuts(keys);
        addAction(a);
    };
    auto zoom = [this](double delta) {
#ifdef PREVIEW_SEARCH_ONLY
        auto *current = web;
#else
        if (tabs->currentWidget() == engineering) return engineering->zoom(delta);
        auto *current = balance->isVisible() ? balance : web;
#endif
        current->setZoomFactor(delta == 0 ? 1.0 : qBound(0.5, current->zoomFactor() + delta, 3.0));
        statusBar()->showMessage(tr("Zoom %1%").arg(qRound(current->zoomFactor() * 100)), 1800);
    };
#ifndef PREVIEW_SEARCH_ONLY
    command(tr("New task"), {QKeySequence("Ctrl+N")}, [this] { openEngineering(); engineering->newTask(); });
    command(tr("Computer"), {QKeySequence("Ctrl+1")}, [this] { openEngineering(); });
    command(tr("Search"), {QKeySequence("Ctrl+2")}, [this, search] { tabs->setCurrentWidget(search); });
    command(tr("Usage and credits"), {QKeySequence("Ctrl+Shift+U")}, openUsage);
    menu->addSeparator();
#endif
    command(tr("Zoom in"), {QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")}, [zoom] { zoom(0.1); });
    command(tr("Zoom out"), {QKeySequence("Ctrl+-")}, [zoom] { zoom(-0.1); });
    command(tr("Reset zoom"), {QKeySequence("Ctrl+0")}, [zoom] { zoom(0); });
    auto switchSearchFocus = [this, menuButton] {
        if (web->hasFocus() || web->isAncestorOf(QApplication::focusWidget()))
            menuButton->setFocus();
        else web->setFocus();
    };
#ifdef PREVIEW_SEARCH_ONLY
    command(tr("Switch focus"), {QKeySequence("F6")}, switchSearchFocus);
#else
    command(tr("Switch focus"), {QKeySequence("F6")}, [this, switchSearchFocus, closeUsage] {
        if (tabs->currentWidget() == engineering) {
            if (engineering->menuButton()->hasFocus()) engineering->focusInput();
            else engineering->menuButton()->setFocus();
        } else if (balance->isVisible()) {
            if (closeUsage->hasFocus()) balance->setFocus();
            else closeUsage->setFocus();
        } else switchSearchFocus();
    });
#endif
    menu->addSeparator();
    command(tr("Sign-in and privacy"), {QKeySequence("F1")}, [this] {
        QMessageBox::information(this, tr("About this preview"),
            tr("AAHA Search Preview %1 is independent of Perplexity.\n\n"
#ifdef PREVIEW_SEARCH_ONLY
               "This edition uses web billing, including the website’s Computer button. "
               "The Fedora RPM provides the native Computer workspace for eligible "
               "Engineering tasks.\n\n"
#else
               "Computer uses the official Linux CLI in a temporary container. Approve your "
               "account in your browser. Cloud tasks may use your Engineering balance and then "
               "your plan. Existing cloud connectors may be accessible. Incognito sessions expire "
               "after a day. Saved chats and projects remain in your Perplexity account. Files "
               "selected in Computer are uploaded on Send. Sign out to clear the local conversation.\n\n"
#endif
               "Search loads the website in a separate profile. Use email sign-in there. Google, "
               "Apple and SSO are unsupported in this view. Perplexity receives your questions "
               "and any files you attach. Website tasks do not use the Engineering bonus.")
                .arg(PREVIEW_VERSION));
    });
    command(tr("Quit"), {QKeySequence("Ctrl+Q")}, [this] { close(); });

    securePage(web);
#ifndef PREVIEW_SEARCH_ONLY
    securePage(balance);
#endif
    connect(&profile, &QWebEngineProfile::downloadRequested, this, &Shell::save);
    statusBar()->showMessage(tr("F1 for sign-in limits and privacy   ·   F6 for navigation"), 15000);
    web->setFocus();
}

void Shell::securePage(QWebEngineView *target) {
    auto *page = target->page();
    connect(page, &QWebEnginePage::permissionRequested, this, [](QWebEnginePermission p) { p.deny(); });
    connect(page, &QWebEnginePage::fileSystemAccessRequested, this, [](QWebEngineFileSystemAccessRequest r) { r.reject(); });
    connect(page, &QWebEnginePage::registerProtocolHandlerRequested, this, [](QWebEngineRegisterProtocolHandlerRequest r) { r.reject(); });
    connect(page, &QWebEnginePage::certificateError, this, [](QWebEngineCertificateError e) { e.rejectCertificate(); });
    connect(page, &QWebEnginePage::selectClientCertificate, this, [](QWebEngineClientCertificateSelection s) { s.selectNone(); });
    connect(page, &QWebEnginePage::webAuthUxRequested, this, [](QWebEngineWebAuthUxRequest *r) { r->cancel(); });
    connect(page, &QWebEnginePage::navigationRequested, this, [this](QWebEngineNavigationRequest &req) {
        const auto dest = policy::navigate(req.url(), req.isMainFrame() && req.isUserInitiated() && !req.hasFormData()
                                               && req.navigationType() == QWebEngineNavigationRequest::LinkClickedNavigation);
        if (dest == policy::Route::Inside) return;
        req.reject();
        if (dest == policy::Route::AskBrowser) confirmLink(req.url());
        else if (req.isMainFrame()) statusBar()->showMessage(tr("Navigation blocked. Press F1 for sign-in limits."), 6000);
    });
    connect(page, &QWebEnginePage::newWindowRequested, this, [this,target](QWebEngineNewWindowRequest &req) {
        const auto url = req.requestedUrl();
        if (req.isUserInitiated()) {
            switch (policy::navigate(url, true)) {
            case policy::Route::Inside: QTimer::singleShot(0, target, [target,url] { target->load(url); }); return;
            case policy::Route::AskBrowser: confirmLink(url); return;
            case policy::Route::Deny: break;
            }
        }
        statusBar()->showMessage(tr("Pop-up blocked. Press F1 for sign-in limits."), 6000);
    });
    connect(target, &QWebEngineView::loadFinished, this, [this,target](bool ok) {
        if (!ok && !asking && target->isVisible() && target->url().isEmpty())
            statusBar()->showMessage(tr("Could not load Perplexity. Press F5 to retry."));
    });
}

#ifndef PREVIEW_SEARCH_ONLY
void Shell::openEngineering() {
    tabs->setCurrentWidget(engineering);
}
#endif

void Shell::confirmLink(const QUrl &url) {
    if (asking) return;
    asking = true;
    // Do not enter a modal event loop inside Chromium's navigation callback.
    QTimer::singleShot(0, this, [this, url] {
        QMessageBox prompt(QMessageBox::Question, tr("External link"),
                           tr("Open %1 in your default browser?").arg(QString::fromLatin1(QUrl::toAce(url.host()))),
                           QMessageBox::Open | QMessageBox::Cancel, this);
        prompt.setTextFormat(Qt::PlainText);
        prompt.setDetailedText(url.toString(QUrl::FullyEncoded));
        prompt.setDefaultButton(QMessageBox::Cancel);
        if (prompt.exec() == QMessageBox::Open && !QDesktopServices::openUrl(url))
            statusBar()->showMessage(tr("Could not open the browser."), 5000);
        asking = false;
    });
}

void Shell::save(QWebEngineDownloadRequest *request) {
    using Download = QWebEngineDownloadRequest;
    if (choosingFile || activeDownload || request->page() != web->page() || request->isSavePageDownload()
        || !policy::download(request->url())) {
        request->cancel();
        return;
    }
    QScopedValueRollback<bool> choosing(choosingFile, true);
    QPointer<Download> guard(request);
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    const QString path = QFileDialog::getSaveFileName(this, tr("Save download to a new file"),
                            folder.filePath(policy::suggestedName(request->suggestedFileName())),
                            {}, nullptr, QFileDialog::DontConfirmOverwrite);
    if (!guard || request->state() != Download::DownloadRequested) return;
    QFileInfo target(path);
    if (path.isEmpty() || target.exists() || target.isSymLink()) {
        request->cancel();
        if (!path.isEmpty()) statusBar()->showMessage(tr("Download canceled. Choose an unused file name."), 6000);
        return;
    }
    request->setDownloadDirectory(target.absolutePath());
    request->setDownloadFileName(target.fileName());
    activeDownload = request;
    connect(request, &Download::isFinishedChanged, this, [this, request] {
        if (!request->isFinished()) return;
        activeDownload.clear();
        statusBar()->showMessage(request->state() == Download::DownloadCompleted
            ? tr("Download saved.") : tr("Download stopped."), 5000);
    });
    statusBar()->showMessage(tr("Saving download…"));
    request->accept();
}

void Shell::closeEvent(QCloseEvent *event) {
    if (choosingFile) {
        event->ignore();
        return;
    }
    if (activeDownload) {
        auto answer = QMessageBox::question(this, tr("Download in progress"),
            tr("Cancel the download and quit?"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) return event->ignore();
    }
#ifndef PREVIEW_SEARCH_ONLY
    if (engineering->running() && QMessageBox::question(this, tr("Engineering task in progress"),
            tr("Sign out and quit? Your cloud task may continue and use credits."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return event->ignore();
    if (!engineering->mayDiscardDraft()) return event->ignore();
#endif
    if (activeDownload) activeDownload->cancel();
#ifndef PREVIEW_SEARCH_ONLY
    engineering->signOut();
#endif
    QMainWindow::closeEvent(event);
}
