// SPDX-License-Identifier: Apache-2.0
#include "workspace.h"
#include "resources.h"
#include "transcript.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <algorithm>

namespace {
using ui::color;
using ui::icon;
using ui::font;

// One continuous optical motif in the app's own palette.
class Bloom final : public QWidget {
public:
    explicit Bloom(int size) {
        setFixedSize(size, size);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(width() / 2., height() / 2.);
        p.scale(width() / 100., height() / 100.);
        const bool small = width() < 50;
        const int petals = small ? 8 : 14;
        const bool dark = color("paper").lightness() < 128;
        for (int i = 0; i < petals; ++i) {
            p.rotate(360. / petals);
            QPainterPath shape;
            shape.moveTo(0, -15);
            shape.cubicTo(4, -17, 23, -39, 6, -44);
            shape.cubicTo(-6, -48, -20, -34, -15, -3);
            const double position = 0.5 * (1 + std::sin(6.283 * i / petals));
            QColor ink = dark ? QColor::fromRgbF(.27 + .37*position, .70 + .19*position, .72 + .07*position)
                              : QColor::fromRgbF(.015 + .04*position, .34 + .32*position, .37 + .22*position);
            p.setPen(QPen(ink, small ? 5.0 : 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(shape);
        }
    }
};

// Native controls retain their keyboard navigation and popups.
class Choice final : public QComboBox {
public:
    explicit Choice(bool expands) : expands(expands) {
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setSizePolicy(expands ? QSizePolicy::Expanding : QSizePolicy::Preferred, QSizePolicy::Fixed);
        setFont(ui::font(13, 500));
        setCursor(Qt::PointingHandCursor);
        setIconSize({16,16});
        connect(this, &QComboBox::currentIndexChanged, this, [this] {
            updateGeometry();
        });
    }
    QSize minimumSizeHint() const override { return {expands ? 80 : 64, qMax(32, fontMetrics().height()+12)}; }
    QSize sizeHint() const override {
        int w = fontMetrics().horizontalAdvance(currentText()) + 39 + (itemIcon(currentIndex()).isNull() ? 0 : 22);
        return {qBound(70, w, 215), minimumSizeHint().height()};
    }
    void showPopup() override {
        int w = width();
        for (int i = 0; i < count(); i++) w = qMax(w, fontMetrics().horizontalAdvance(itemText(i)) + 55);
        view()->setMinimumWidth(qMin(440, w));
        QComboBox::showPopup();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool highlight = underMouse() && isEnabled();
        painter.setPen(hasFocus() && isEnabled() ? QPen(color("focus")) : expands ? QPen(color("line")) : QPen(Qt::NoPen));
        painter.setBrush(highlight ? color("hover") : expands ? color("field") : Qt::transparent);
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5), 8, 8);
        int x = 8;
        const auto glyph = itemIcon(currentIndex());
        if (!glyph.isNull() && width() >= 92) {
            glyph.paint(&painter, QRect(x, (height()-16)/2, 16,16));
            x += 22;
        }
        const int textWidth = width() - x - (isEnabled() ? 26 : 7);
        painter.setPen(isEnabled() ? color("ink") : color("muted"));
        painter.drawText(QRect(x, 0, qMax(1,textWidth), height()), Qt::AlignVCenter | Qt::AlignLeft,
            fontMetrics().elidedText(currentText(), Qt::ElideRight, textWidth));
        if (isEnabled()) ui::icon("chevron-down",color("muted")).paint(&painter,QRect(width()-20,(height()-14)/2,14,14));
    }
private:
    bool expands;
};

QComboBox *combo(const char *name, const QString &accessibleName, bool stretch=false) {
    auto *c = new Choice(stretch);
    c->setObjectName(name);
    c->setAccessibleName(accessibleName);
    c->setToolTip(accessibleName);
    return c;
}

QPushButton *button(const QString &text, const char *name, const QString &symbol = {},
                    const char *role = "compact", const char *tone = "ink") {
    auto *b = new QPushButton(text);
    b->setObjectName(name);
    b->setProperty("kind", role);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    b->setFont(ui::font(14, 500));
    if (!symbol.isEmpty()) b->setIcon(icon(symbol, color(tone)));
    b->setIconSize({18,18});
    b->setMinimumHeight(qMax(34, b->fontMetrics().height()+12));
    if (text.isEmpty()) b->setFixedSize(34,34);
    return b;
}

QPushButton *tool(const char *name, const QString &description, const QString &symbol) {
    auto *item = button({},name,symbol,"icon","muted");
    item->setAccessibleName(description);
    item->setToolTip(description);
    return item;
}

QLabel *label(const QString &text, const char *name = "", const char *role = "muted", int size=13, int weight=400) {
    auto *l = new QLabel;
    l->setObjectName(name);
    l->setProperty("kind",role);
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setWordWrap(true);
    l->setFont(ui::font(size,weight));
    return l;
}

QWidget *line() {
    auto *w = label({}, "divider");
    w->setFixedHeight(1);
    return w;
}

QString summary(const QJsonValue &value) {
    return value.isDouble() ? QLocale().toString(value.toDouble(), 'g', 8) : QStringLiteral("—");
}

QStringList droppedFiles(const QMimeData *mime) {
    QStringList paths;
    for (const auto &url : mime->urls()) {
        if (!url.isLocalFile() || !url.host().isEmpty()) return {};
        paths.append(url.toLocalFile());
    }
    return paths;
}
constexpr int maxPrompt = 32000;
}

Workspace::Workspace(QWidget *parent) : QWidget(parent) {
    setObjectName("computerWorkspace");
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(ui::css());
    setAcceptDrops(true);
    const QDir config(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    preferences = new QSettings(config.filePath("layout.ini"),QSettings::IniFormat,this);
    autoSources = preferences->value("autoSources",true).toBool();
    expandSteps = preferences->value("expandSteps",false).toBool();
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    auto *rail = new QScrollArea;
    rail->setObjectName("sidebar");
    rail->setFrameShape(QFrame::NoFrame);
    rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rail->setWidgetResizable(true);
    rail->setWidget(buildLibrary());
    rail->setFixedWidth(rail->widget()->maximumWidth());
    rail->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Ignored);
    library = rail;
    root->addWidget(library);

    auto *main = new QVBoxLayout;
    main->setSpacing(0);
    main->addWidget(buildHeader());
    account.progress = new QProgressBar;
    account.progress->setRange(0,0);
    account.progress->setTextVisible(false);
    main->addWidget(account.progress);
    splitter = new QSplitter(Qt::Horizontal);
    splitter->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(1);
    splitter->addWidget(buildConversation());
    resources = new Resources;
    resources->setMinimumWidth(225);
    resources->setMaximumWidth(415);
    splitter->addWidget(resources);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({765,290});
    resources->hide();
    main->addWidget(splitter, 1);
    root->addLayout(main,1);

    connect(historyButton, &QPushButton::clicked, this, [this] { openLibrary(false); });
    connect(projectsButton, &QPushButton::clicked, this, [this] { openLibrary(true); });
    connect(newChat, &QPushButton::clicked, this, &Workspace::newConversation);
    connect(refreshUsage, &QPushButton::clicked, this, [this] { begin({{"op","usage"}}); });
    connect(resources, &Resources::saveRequested, this, [this](const QString &id, const QString &path) {
        begin({{"op","save"}, {"id",id}, {"path",path}});
    });
    connect(resources, &Resources::closeRequested, this, [this] { resourceButton->setChecked(false); });
    connect(transcript,&Transcript::citationRequested,resources,&Resources::confirmCitation);
    connect(resourceButton, &QPushButton::toggled, this, [this](bool show) {
        if (show && width() < 1070) sidebar(false);
        resources->setVisible(show);
        ui::style(artifacts,show ? "selected" : "nav");
    });
    connect(artifacts,&QPushButton::clicked,resourceButton,&QPushButton::toggle);
    auto *toggle = new QShortcut(QKeySequence("Ctrl+B"), this);
    toggle->setContext(Qt::WidgetWithChildrenShortcut);
    connect(toggle, &QShortcut::activated, this, [this]{ sidebar(library->isHidden()); });
    auto *find = new QShortcut(QKeySequence("Ctrl+K"), this);
    find->setContext(Qt::WidgetWithChildrenShortcut);
    connect(find, &QShortcut::activated, this, [this] { if (historyButton->isEnabled()) openLibrary(false); });
    clearAccount();
    const auto scale = preferences->value("textSize",100).toInt();
    if (scale == 90 || scale == 115 || scale == 130) zoom((scale-100)/100.);
}

QWidget *Workspace::buildHeader() {
    auto *panel = new QWidget;
    auto *top = new QHBoxLayout(panel);
    top->setContentsMargins(20,15,20,9);
    top->setSpacing(10);
    showNav = tool("showSidebarButton",tr("Show sidebar (Ctrl+B)"),"panel-left");
    connect(showNav,&QPushButton::clicked,this,[this]{sidebar(true);});
    top->addWidget(showNav);
    showNav->hide();
    auto *modes = new QFrame;
    modes->setObjectName("modeSwitch");
    auto *m = new QHBoxLayout(modes);
    m->setContentsMargins(3,3,3,3);
    m->setSpacing(2);
    auto *computer = button(tr("Computer"),"computerButton","computer","toggle","accent");
    auto *search = button(tr("Search"),"webButton","globe","toggle","muted");
    computer->setCheckable(true);
    computer->setChecked(true);
    computer->setAutoExclusive(true);
    computer->setToolTip(tr("Perplexity Computer via the Linux CLI (Ctrl+1)"));
    search->setToolTip(tr("Perplexity website in a separate session (Ctrl+2)"));
    for (auto *b : {computer,search}) {
        b->setMinimumHeight(30);
        b->setFont(ui::font(13,500));
        b->setIconSize({16,16});
        m->addWidget(b);
    }
    connect(computer,&QPushButton::clicked,this,&Workspace::focusPrompt);
    connect(search,&QPushButton::clicked,this,&Workspace::searchRequested);
    top->addWidget(modes);
    topic = label({},"taskTitle","muted",14,500);
    topic->setWordWrap(false);
    topic->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    topic->setAlignment(Qt::AlignCenter);
    top->addWidget(topic,1);
    resourceButton = tool("resourceButton",tr("Sources and files"),"panel-right");
    resourceButton->setCheckable(true);
    top->addWidget(resourceButton);
    account.signOut = button(tr("Sign out"),"signOutButton","logout","compact","muted");
    account.signOut->setFont(ui::font(13));
    top->addWidget(account.signOut);
    menu = new QToolButton;
    menu->setObjectName("computerMenu");
    menu->setAccessibleName(tr("Preview menu"));
    menu->setToolTip(tr("Menu and shortcuts"));
    menu->setIcon(icon("more"));
    menu->setIconSize({21,21});
    menu->setFixedSize(34,34);
    menu->setCursor(Qt::PointingHandCursor);
    menu->setFocusPolicy(Qt::StrongFocus);
    menu->setPopupMode(QToolButton::InstantPopup);
    top->addWidget(menu);
    return panel;
}

QWidget *Workspace::buildLibrary() {
    auto *panel = new QFrame;
    panel->setObjectName("navigation");
    panel->setMaximumWidth(qMax(238, QFontMetrics(ui::font(14)).horizontalAdvance("Workspace settings") + 94));
    panel->setMinimumWidth(panel->maximumWidth()-10);
    auto *box = new QVBoxLayout(panel);
    box->setContentsMargins(15,16,15,16);
    box->setSpacing(5);
    auto *brand = new QHBoxLayout;
    brand->setContentsMargins(7,0,0,0);
    brand->setSpacing(8);
    brand->addWidget(new Bloom(31));
    auto *name = label(tr("AAHA"),"wordmark","ink",19,650);
    name->setWordWrap(false);
    brand->addWidget(name,1);
    auto *hide = tool("hideSidebarButton",tr("Hide sidebar (Ctrl+B)"),"panel-left");
    connect(hide,&QPushButton::clicked,this,[this]{sidebar(false);});
    brand->addWidget(hide);
    box->addLayout(brand);
    box->addSpacing(18);
    newChat = button(tr("  New task"), "newChatButton","plus","new");
    newChat->setMinimumHeight(41);
    newChat->setToolTip(tr("Start a new task (Ctrl+N)"));
    auto *shortcut = label(tr("Ctrl+N"),"newShortcut","quiet",12);
    shortcut->setWordWrap(false);
    shortcut->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *keyLayout = new QHBoxLayout(newChat);
    keyLayout->setContentsMargins(0,0,13,0);
    keyLayout->addStretch();
    keyLayout->addWidget(shortcut);
    box->addWidget(newChat);
    box->addSpacing(5);
    projectsButton = button(tr("  Projects"),"projectsButton","folder","nav");
    historyButton = button(tr("  History"),"historyButton","history","nav");
    historyButton->setToolTip(tr("Find saved conversations (Ctrl+K)"));
    box->addWidget(projectsButton);
    box->addWidget(historyButton);
    artifacts = button(tr("  Artifacts"),"artifactsButton","layers","nav");
    artifacts->setToolTip(tr("Show this task’s generated files and sources"));
    box->insertWidget(box->indexOf(historyButton),artifacts);
    auto *settings = button(tr("  Customize"),"customizeButton","sliders","nav");
    connect(settings,&QPushButton::clicked,this,[this,settings] { customize(settings); });
    box->insertWidget(box->indexOf(historyButton),settings);
    box->addSpacing(7);
    box->addWidget(line());
    box->addSpacing(6);
    guestHint = new QWidget;
    auto *guest = new QVBoxLayout(guestHint);
    guest->setContentsMargins(11,3,11,0);
    guest->setSpacing(7);
    guest->addWidget(label(tr("Recent"),"recentTitle","muted",13,550));
    libraryHint = label(tr("Sign in to open your saved conversations."),"libraryHint","quiet",13);
    guest->addWidget(libraryHint);
    guest->addStretch(1);
    box->addWidget(guestHint,1);
    historyPane = new QWidget;
    auto *details = new QVBoxLayout(historyPane);
    details->setContentsMargins(2,0,2,0);
    details->setSpacing(6);
    auto *head = new QHBoxLayout;
    head->addWidget(label(tr("Saved tasks"),"historyTitle","muted",13,550),1);
    refreshHistory = tool("refreshHistoryButton",tr("Refresh projects and history"),"refresh");
    head->addWidget(refreshHistory);
    details->addLayout(head);
    project = combo("projectCombo",tr("Project for new saved tasks"),true);
    project->setPlaceholderText(tr("Choose a project"));
    details->addWidget(project);
    createProject = button(tr("  New project"),"createProjectButton","folder-plus","nav","muted");
    createProject->setFont(ui::font(13));
    details->addWidget(createProject);
    filterEdit = new QLineEdit;
    filterEdit->setObjectName("historyFilter");
    filterEdit->setPlaceholderText(tr("Find a saved task"));
    filterEdit->setAccessibleName(filterEdit->placeholderText());
    filterEdit->setClearButtonEnabled(true);
    filterEdit->setFont(ui::font(13));
    details->addWidget(filterEdit);
    projectStatus = label({},"projectStatus","quiet",12);
    details->addWidget(projectStatus);
    chats = new QListWidget;
    chats->setObjectName("chatList");
    chats->setAccessibleName(tr("Saved conversations created on this computer"));
    chats->setSpacing(1);
    chats->setFont(ui::font(13));
    chats->setIconSize({15,15});
    chats->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chats->setTextElideMode(Qt::ElideRight);
    details->addWidget(chats,1);
    openChat = button(tr("Open task"), "openChatButton", "message", "inline", "accent");
    details->addWidget(openChat);
    box->addWidget(historyPane,1);
    accountPane = new QWidget;
    auto *credits = new QVBoxLayout(accountPane);
    credits->setContentsMargins(5,0,0,0);
    credits->setSpacing(3);
    auto *plan = new QHBoxLayout;
    creditSummary = label({},"creditSummary","muted",12);
    creditSummary->setToolTip(tr("Your CLI receipt and regular credits exclude the separate Engineering counter."));
    plan->addWidget(creditSummary,1);
    refreshUsage = tool("refreshUsageButton",tr("Refresh plan usage"),"refresh");
    plan->addWidget(refreshUsage);
    credits->addLayout(plan);
    box->addWidget(accountPane);
    auto *usage = new QHBoxLayout;
    auto *bonus = button(tr("  Usage && credits"), "bonusButton","gauge","nav");
    bonus->setToolTip(tr("Check the Engineering bonus (Ctrl+Shift+U). Separate website sign-in may be required."));
    connect(bonus,&QPushButton::clicked,this,&Workspace::usagePageRequested);
    usage->addWidget(bonus,1);
    account.usage = tool("usageButton",tr("Open Perplexity usage in the default browser"),"external");
    usage->addWidget(account.usage);
    box->addLayout(usage);
    auto *help = button(tr("  How it works"), "howButton", "help", "nav");
    box->addWidget(help);
    connect(help,&QPushButton::clicked,this,[this] {
        QMessageBox::information(this,tr("How Computer works"),
            tr("Write a draft, then sign in to send it to Perplexity Cloud. First use downloads the official Linux CLI (about 101 MB) and may pull a Fedora image. Authorize only your account in the browser. The CLI runs in temporary rootless Podman storage, without access to workstation folders.\n\n"
               "You choose which files to send. Saved tasks and projects stay in your Perplexity account. Incognito tasks expire after one day. Existing cloud connectors may be available.\n\n"
               "Eligible tasks use your Engineering bonus first, then regular plan usage or credits. There is no bonus-only cap. Check Free usage under Usage & credits. Search has its own website sign-in and billing."));
    });
    connect(filterEdit, &QLineEdit::textChanged, this, &Workspace::renderHistory);
    connect(refreshHistory, &QPushButton::clicked, this, [this] { begin({{"op","history"}}); });
    connect(project, &QComboBox::currentIndexChanged, this, [this] {
        renderHistory();
        if (!project->currentData().toString().isEmpty() && firstTurn && active && currentOperation.isEmpty())
            privacy->setCurrentIndex(1);
        renderControls();
    });
    connect(chats, &QListWidget::currentRowChanged, this, [this] {
        openChat->setEnabled(active && currentOperation.isEmpty() && chats->currentItem());
    });
    connect(chats, &QListWidget::itemActivated, openChat, &QPushButton::click);
    connect(filterEdit,&QLineEdit::returnPressed,openChat,&QPushButton::click);
    connect(openChat, &QPushButton::clicked, this, [this] {
        const auto *item = chats->currentItem();
        if (!item) return;
        const auto id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty() && mayDiscardDraft()) begin({{"op","open"}, {"id",id}});
    });
    connect(createProject, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString title = QInputDialog::getText(this, tr("New Perplexity project"),
                tr("Project name (saved to your Perplexity account)"), QLineEdit::Normal, {}, &ok).trimmed();
        if (ok && !title.isEmpty()) begin({{"op","createProject"}, {"title",title}});
    });
    return panel;
}

QWidget *Workspace::buildConversation() {
    auto *panel = new QWidget;
    panel->setObjectName("conversation");
    panel->installEventFilter(this);
    auto *column = new QWidget;
    column->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    column->setMaximumWidth(810);
    auto *center = new QHBoxLayout(panel);
    center->setContentsMargins(25,0,25,12);
    center->setSpacing(0);
    center->addStretch(1);
    center->addWidget(column,999);
    center->addStretch(1);
    bodyLayout = new QVBoxLayout(column);
    bodyLayout->setContentsMargins(0,6,0,0);
    bodyLayout->setSpacing(7);
    bodyLayout->addStretch(10);
    hero = new QWidget;
    auto *intro = new QVBoxLayout(hero);
    intro->setContentsMargins(0,0,0,18);
    intro->setSpacing(18);
    auto *bloom = new Bloom(80);
    bloom->setObjectName("heroBloom");
    intro->addWidget(bloom,0,Qt::AlignHCenter);
    headline = label(tr("What can I help you with?"), "headline","ink",36,500);
    headline->setAlignment(Qt::AlignCenter);
    intro->addWidget(headline);
    bodyLayout->addWidget(hero);

    authorization = new QWidget;
    auto *auth = new QVBoxLayout(authorization);
    auth->setContentsMargins(0,0,0,10);
    auth->setSpacing(16);
    auto *directions = label(tr("Approve account access only. Check that the code matches on www.perplexity.ai."),
                             "authDirections","muted",15);
    directions->setAlignment(Qt::AlignCenter);
    auth->addWidget(directions);
    account.code = label({}, "approvalCode","teal",21,600);
    account.code->setAlignment(Qt::AlignCenter);
    auth->addWidget(account.code,0,Qt::AlignHCenter);
    account.approve = button(tr("Continue in browser"),"approveButton","external","primary","onSolid");
    account.approve->setMinimumHeight(40);
    auth->addWidget(account.approve,0,Qt::AlignHCenter);
    bodyLayout->addWidget(authorization);
    transcript = new Transcript;
    bodyLayout->addWidget(transcript,1000);

    activity = new QFrame;
    activity->setObjectName("taskActivity");
    auto *feed = new QVBoxLayout(activity);
    feed->setContentsMargins(5,2,5,2);
    feed->setSpacing(0);
    activityButton = button({}, "activityButton","list","nav","accent");
    activityButton->setMinimumWidth(10);
    activityButton->setMaximumWidth(QWIDGETSIZE_MAX);
    activityButton->setFont(ui::font(13,500));
    activityButton->setCheckable(true);
    activityButton->setToolTip(tr("Show or hide reported activity for the latest request"));
    feed->addWidget(activityButton);
    steps = new QListWidget;
    steps->setObjectName("activityList");
    steps->setAccessibleName(tr("Tools used on this turn"));
    steps->setSelectionMode(QAbstractItemView::NoSelection);
    steps->setFont(ui::font(13));
    steps->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    steps->setTextElideMode(Qt::ElideRight);
    steps->setIconSize({16,16});
    steps->hide();
    feed->addWidget(steps);
    connect(activityButton,&QPushButton::toggled,steps,&QWidget::setVisible);
    bodyLayout->addWidget(activity);

    actions = new QWidget;
    auto *row = new QHBoxLayout(actions);
    row->setSpacing(2);
    row->setContentsMargins(0,0,0,2);
    copy = button(tr("Copy answer"), "copyAnswerButton", "copy","compact","muted");
    exportButton = button(tr("Export"), "exportButton", "download","compact","muted");
    for (auto *b : {copy,exportButton}) {
        b->setFont(ui::font(13,500));
        b->setIconSize({16,16});
        row->addWidget(b);
    }
    row->addStretch(1);
    resultsLink = button(tr("Sources && files"),"resultsLink","book","inline","accent");
    resultsLink->setFont(ui::font(13,500));
    connect(resultsLink,&QPushButton::clicked,this,[this]{resourceButton->toggle();});
    row->addWidget(resultsLink);
    bodyLayout->addWidget(actions);

    composer = new QFrame;
    composer->setObjectName("draftSurface");
    auto *shadow = new QGraphicsDropShadowEffect(composer);
    shadow->setBlurRadius(19);
    shadow->setColor(QColor(21,52,48,color("paper").lightness()>128 ? 21 : 35));
    shadow->setOffset(0,4);
    composer->setGraphicsEffect(shadow);
    auto *layout = new QVBoxLayout(composer);
    layout->setContentsMargins(14,14,14,13);
    layout->setSpacing(6);
    attachments = new QListWidget;
    attachments->setObjectName("attachmentList");
    attachments->setAccessibleName(tr("Selected uploads. Activate a file to remove it."));
    attachments->setMaximumHeight(72);
    attachments->setFont(ui::font(13,500));
    attachments->setIconSize({14,14});
    attachments->setSpacing(1);
    attachments->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    attachments->setTextElideMode(Qt::ElideMiddle);
    layout->addWidget(attachments);
    prompt = new QPlainTextEdit;
    prompt->setObjectName("promptEdit");
    prompt->setAccessibleName(tr("Computer prompt"));
    prompt->setFont(ui::font(16));
    prompt->setFrameShape(QFrame::NoFrame);
    prompt->document()->setDocumentMargin(5);
    prompt->setTabChangesFocus(true);
    prompt->setAcceptDrops(false);
    prompt->installEventFilter(this);
    auto palette = prompt->palette();
    palette.setColor(QPalette::PlaceholderText, color("muted"));
    prompt->setPalette(palette);
    layout->addWidget(prompt);
    auto *tools = new QHBoxLayout;
    tools->setSpacing(3);
    attachButton = tool("attachButton",tr("Attach files to the next message"),"plus");
    attachButton->setIconSize({23,23});
    tools->addWidget(attachButton);
    model = combo("modelCombo", tr("Model or effort preset for a new task"));
    effort = combo("effortCombo", tr("Reasoning effort for this model"));
    privacy = combo("privacyCombo", tr("Conversation retention"));
    privacy->addItem(icon("eye-off",color("muted")), tr("Incognito"), false);
    privacy->addItem(icon("book",color("muted")), tr("Saved"), true);
    tools->addWidget(model);
    tools->addWidget(effort);
    tools->addStretch(1);
    tools->addWidget(privacy);
    cloud = button(tr("Perplexity Cloud"),"cloudInfo","cloud","compact","muted");
    cloud->setFont(ui::font(13));
    cloud->setToolTip(tr("Run tasks in Perplexity Cloud with the official CLI. No workstation connection."));
    connect(cloud,&QPushButton::clicked,this,[this]{ findChild<QPushButton *>("howButton")->click(); });
    tools->addWidget(cloud);
    tools->addSpacing(6);
    account.signIn = button(tr("Sign in"),"signInButton","arrow-up-right","primary","onSolid");
    account.signIn->setAccessibleName(tr("Sign in to Engineering"));
    account.signIn->setLayoutDirection(Qt::RightToLeft);
    account.signIn->setToolTip(tr("Verify the official Linux CLI (about 101 MB), then approve only your account in the browser."));
    tools->addWidget(account.signIn);
    send = button({}, "sendButton","arrow-up","send","onSolid");
    send->setFixedSize(36,36);
    send->setIconSize({20,20});
    send->setAccessibleName(tr("Send"));
    tools->addWidget(send);
    layout->addLayout(tools);
    bodyLayout->addWidget(composer);

    starters = new QWidget;
    auto *ideas = new QHBoxLayout(starters);
    ideas->setContentsMargins(0,13,0,4);
    ideas->setSpacing(9);
    ideas->addStretch(1);
    auto starter = [&](QString name, const char *id, QString symbol, QString draft, QString topic) {
        auto *option = button(name,id,symbol,"chip","accent");
        option->setIconSize({16,16});
        option->setMinimumHeight(36);
        option->setFont(ui::font(13,500));
        option->setToolTip(draft);
        connect(option,&QPushButton::clicked,this,[this,draft,topic]{
            if (!prompt->toPlainText().isEmpty() || !currentOperation.isEmpty() || connecting) return;
            prompt->setPlainText(draft);
            prompt->setFocus();
            if (!topic.isEmpty()) prompt->find(topic);
        });
        ideas->addWidget(option);
    };
    starter(tr("Research"),"researchButton","compass",
            tr("Research [topic] using current primary sources. Cite each finding and flag any uncertainty."),tr("[topic]"));
    starter(tr("Compare"),"compareButton","scale",
            tr("Compare [options] in a short report with sources, trade-offs and a recommendation. Create a downloadable report."),tr("[options]"));
    starter(tr("Analyze files"),"analyzeButton","chart",
            tr("Analyze the attached file. Summarize the main findings, check the totals and create a downloadable CSV."),{});
    starter(tr("Write code"),"codeButton","code",
            tr("Write [a function] with a short explanation, examples and tests. Return the code in this chat."),tr("[a function]"));
    ideas->addStretch(1);
    bodyLayout->addWidget(starters);
    notice = label({}, "retentionNotice", "muted",12);
    notice->setAlignment(Qt::AlignCenter);
    bodyLayout->addWidget(notice);
    bodyLayout->addStretch(13);
    account.status = label({},"engineeringStatus","teal",13,500);
    account.status->setAlignment(Qt::AlignCenter);
    account.status->setAccessibleName(tr("Computer status"));
    bodyLayout->addWidget(account.status);
    draftHint = label({}, "draftHint","quiet",12);
    draftHint->setAlignment(Qt::AlignCenter);
    bodyLayout->addWidget(draftHint);
    connect(send, &QPushButton::clicked, this, &Workspace::submit);
    connect(prompt, &QPlainTextEdit::textChanged, this, &Workspace::renderControls);
    for (auto key : {Qt::Key_Return, Qt::Key_Enter}) {
        auto *shortcut = new QShortcut(QKeySequence(Qt::CTRL | key), prompt);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,this,&Workspace::submit);
    }
    connect(model, &QComboBox::currentIndexChanged, this, &Workspace::setEfforts);
    connect(privacy,&QComboBox::currentIndexChanged,this,[this](int index) {
        if (index == 1 && firstTurn && active && currentOperation.isEmpty()) {
            sidebar(true);
            historyWanted = true;
            activeProject = true;
            if (!loaded) begin({{"op","history"}});
        } else if (index == 0 && firstTurn) project->setCurrentIndex(0);
        renderControls();
    });
    connect(copy,&QPushButton::clicked,this,[this] {
        if (!lastAnswer.isEmpty()) {
            QApplication::clipboard()->setText(lastAnswer);
            notify(tr("Answer copied."));
        }
    });
    connect(exportButton, &QPushButton::clicked, this, &Workspace::saveTranscript);
    connect(attachButton, &QPushButton::clicked, this, [this] {
        const auto generation = accountGeneration;
        const auto paths = QFileDialog::getOpenFileNames(this, tr("Add files to your next cloud message"));
        if (generation == accountGeneration) attach(paths);
    });
    connect(attachments, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int index = attachments->row(item);
        if (index >= 0 && index < selectedPaths.size()) selectedPaths.removeAt(index);
        renderAttachments();
    });
    return panel;
}

void Workspace::sidebar(bool visible) {
    if (visible && width() < 1070) resourceButton->setChecked(false);
    railWanted = visible;
    library->setVisible(visible);
    showNav->setVisible(!visible);
}

void Workspace::customize(QPushButton *button) {
    QMenu options(this);
    options.setAccessibleName(tr("Customize the desktop workspace"));
    auto *open = options.addAction(tr("Open sources and files automatically"));
    open->setCheckable(true);
    open->setChecked(autoSources);
    auto *expand = options.addAction(tr("Expand activity as it arrives"));
    expand->setCheckable(true);
    expand->setChecked(expandSteps);
    options.addSeparator();
    auto *size = options.addMenu(tr("Conversation text size"));
    for (int value : {90,100,115,130}) {
        auto *option = size->addAction(tr("%1%").arg(value));
        option->setData(value);
        option->setCheckable(true);
        option->setChecked(qRound(zoomScale*100) == value);
    }
    auto *chosen = options.exec(button->mapToGlobal(QPoint(button->width(),0)));
    if (!chosen) return;
    if (chosen == open) {
        autoSources = open->isChecked();
        preferences->setValue("autoSources",autoSources);
    } else if (chosen == expand) {
        expandSteps = expand->isChecked();
        preferences->setValue("expandSteps",expandSteps);
        if (steps->count()) activityButton->setChecked(expandSteps);
    } else if (chosen->data().isValid()) {
        const int value = chosen->data().toInt();
        if (value != qRound(zoomScale*100)) zoom(value/100. - zoomScale);
        preferences->setValue("textSize",value);
    }
    preferences->sync();
    if (preferences->status() != QSettings::NoError)
        notify(tr("This layout applies for now. Could not save your preferences."));
}

void Workspace::openLibrary(bool projects) {
    sidebar(true);
    if (!active) {
        findChild<QLabel *>("recentTitle")->setText(projects ? tr("Projects") : tr("History"));
        libraryHint->setText(projects ? tr("Sign in, then choose Saved to start a task in a project.")
                                      : tr("Sign in to open conversations saved from this desktop."));
        notify(projects ? tr("Sign in to see your Perplexity projects.") : tr("Sign in to see your saved tasks."));
        account.signIn->setFocus(Qt::ShortcutFocusReason);
        return;
    }
    historyWanted = true;
    activeProject = projects;
    filterEdit->clear();
    begin({{"op","history"}});
}

void Workspace::notify(const QString &text) {
    account.status->setText(text);
    const bool quiet = text.isEmpty() || text == tr("Signed out of Engineering")
        || text == tr("Signed in to Perplexity Cloud.") || text == tr("Ready for a new cloud chat.")
        || text.startsWith(tr("Answer complete.")) || text.startsWith(tr("Projects and saved chats refreshed."))
        || text == tr("Saved conversation opened.");
    account.status->setVisible(!quiet);
}

void Workspace::clearActivity() {
    steps->clear();
    activityButton->setChecked(false);
    activity->hide();
}

void Workspace::showActivity(const QJsonObject &event) {
    const auto id = event.value("id").toString();
    const auto state = event.value("state").toString();
    const auto title = event.value("title").toString().simplified().left(80);
    if (id.isEmpty() || title.isEmpty()) return;
    QListWidgetItem *item = nullptr;
    for (int i=0; i<steps->count(); ++i)
        if (steps->item(i)->data(Qt::UserRole) == id) item = steps->item(i);
    if (!item) {
        if (steps->count() >= 128) return;
        if (steps->count() == 0) activityButton->setChecked(expandSteps);
        item = new QListWidgetItem(steps);
        item->setData(Qt::UserRole,id);
    }
    const auto glyph = state == "done" ? "check" : state == "failed" ? "x" : "clock";
    item->setIcon(icon(glyph, color(state == "failed" ? "alert" : "accent")));
    item->setText(title);
    item->setData(Qt::AccessibleTextRole, title + " · " + state);
    steps->setFixedHeight(qMin(3, steps->count())*(steps->fontMetrics().height()+13) + 4);
    steps->scrollToItem(item);
    activityButton->setText(tr("  Activity (%1)   ·   %2").arg(steps->count()).arg(title));
    activityButton->setIcon(icon("list",color("accent")));
    activity->show();
}

void Workspace::updateActivitySummary() {
    if (steps->count() == 0) return;
    int completed = 0;
    for (int i=0; i<steps->count(); ++i)
        if (steps->item(i)->data(Qt::AccessibleTextRole).toString().endsWith(" · done")) ++completed;
    const bool finished = completed == steps->count();
    activityButton->setIcon(icon(finished ? "check" : "list",color("accent")));
    activityButton->setText(finished
        ? (completed == 1 ? tr("  1 step completed") : tr("  %1 steps completed").arg(completed))
        : tr("  Activity   ·   %1 steps reported").arg(steps->count()));
}
void Workspace::setCatalog(const QJsonArray &catalog) {
    const QSignalBlocker guard(model);
    availableModels = catalog;
    model->clear();
    for (const auto &value : catalog) {
        const auto row = value.toObject();
        model->addItem(row.value("label").toString(), row.value("id").toString());
    }
    if (model->count() == 0) model->addItem(tr("Light"), "light");
    model->setCurrentIndex(qMax(0, model->findData("light")));
    setEfforts();
}

void Workspace::setEfforts() {
    effort->clear();
    const int index = model->currentIndex();
    if (index >= 0 && index < availableModels.size()) {
        auto row = availableModels.at(index).toObject();
        for (const auto &level : row.value("efforts").toArray()) {
            auto name = level.toString();
            if (name.isEmpty()) continue;
            name[0] = name.at(0).toUpper();
            effort->addItem(name, level.toString());
        }
        const auto chosen = effort->findData(row.value("defaultEffort").toString());
        if (chosen < 0 && effort->count()) effort->insertItem(0, tr("Default"), "");
        effort->setCurrentIndex(qMax(0, chosen));
    }
    effort->setVisible(effort->count() > 0);
}

void Workspace::renderControls() {
    const bool available = active && currentOperation.isEmpty();
    const bool editable = !connecting && currentOperation.isEmpty();
    const bool fresh = available && firstTurn;
    const bool saved = privacy->currentIndex() == 1;
    const bool valid = prompt->document()->characterCount() - 1 <= maxPrompt;
    const bool validPrompt = valid && !prompt->toPlainText().trimmed().isEmpty();
    const bool start = firstTurn && transcript->document()->isEmpty();
    const bool block = !currentOperation.isEmpty();
    hero->setVisible(start || connecting);
    headline->setText(closing ? tr("Signing out…") : connecting ? tr("Connect your account") : tr("What can I help you with?"));
    authorization->setVisible(connecting && !closing);
    composer->setVisible(!connecting);
    starters->setVisible(start && !connecting && prompt->document()->isEmpty());
    starters->setEnabled(editable);
    transcript->setVisible(!start && !connecting);
    actions->setVisible(!start && !connecting);
    send->setVisible(active);
    model->setVisible(active);
    effort->setVisible(active && effort->count() > 0);
    privacy->setVisible(active);
    cloud->setVisible(!active);
    send->setEnabled(available && validPrompt && (!saved || !firstTurn || (loaded && project->currentIndex() >= 0)));
    send->setToolTip(valid ? tr("Send with Ctrl+Enter") : tr("Shorten the prompt to 32,000 characters"));
    prompt->setReadOnly(!editable);
    prompt->setPlaceholderText(start ? tr("Ask anything or describe a task…") : tr("Add details or ask a follow-up…"));
    int lines = qBound(2, prompt->document()->blockCount(), 6);
    prompt->setFixedHeight(qMax(start ? 65 : 50, prompt->fontMetrics().lineSpacing()*lines + 12));
    copy->setEnabled(available && !lastAnswer.isEmpty());
    exportButton->setEnabled(available && !transcript->document()->isEmpty());
    newChat->setEnabled(editable);
    model->setEnabled(fresh);
    effort->setEnabled(fresh);
    privacy->setEnabled(fresh);
    project->setVisible(activeProject);
    createProject->setVisible(activeProject && firstTurn);
    project->setEnabled(fresh && loaded && (!projectsUnavailable || project->currentIndex() < 0));
    createProject->setEnabled(fresh && loaded && !projectsUnavailable);
    historyButton->setEnabled(editable);
    projectsButton->setEnabled(editable);
    refreshHistory->setEnabled(available);
    refreshUsage->setEnabled(available);
    openChat->setEnabled(available && chats->currentItem());
    openChat->setVisible(chats->count() > 0);
    filterEdit->setEnabled(available);
    filterEdit->setVisible(chats->count() || !filterEdit->text().isEmpty());
    chats->setEnabled(available);
    historyPane->setVisible(active && historyWanted);
    const auto styleNav = [](QPushButton *b, bool selected) {
        const auto wanted = selected ? "selected" : "nav";
        if (b->property("kind").toString() != wanted) ui::style(b, wanted);
    };
    styleNav(projectsButton, active && historyWanted && activeProject);
    styleNav(historyButton, active && historyWanted && !activeProject);
    findChild<QLabel *>("historyTitle")->setText(activeProject ? tr("Project tasks") : tr("Saved tasks"));
    guestHint->setVisible(!active || !historyWanted);
    accountPane->setVisible(active);
    attachments->setEnabled(editable);
    attachButton->setEnabled(editable);
    artifacts->setEnabled(!connecting);
    resourceButton->setVisible((resources->count() > 0 || resourceButton->isChecked()) && !connecting);
    resultsLink->setVisible(resources->count() > 0);
    resources->setEntriesEnabled(!block);
    draftHint->setVisible(!connecting);
    draftHint->setText(active ? tr("Eligible tasks use the bonus first, then your plan   ·   Ctrl+Enter to send")
                             : tr("Sign in to send. First use downloads the official Linux CLI (about 101 MB)."));
    QString info;
    if (saved) {
        const auto name = project->currentData().toString().isEmpty() ? tr("No project") : project->currentText().left(80);
        info = project->currentIndex() >= 0 ? tr("Saved to Perplexity · %1").arg(name)
            : (firstTurn ? tr("Project unavailable. Choose a destination before sending.")
                         : tr("Saved to Perplexity · Project unavailable"));
    } else if (active) info = tr("Incognito · Expires after one day");
    if (!selectedPaths.isEmpty()) {
        if (!info.isEmpty()) info += tr(" · ");
        info += tr("%1 file(s) upload on Send").arg(selectedPaths.size());
    }
    if (!valid) info = tr("Shorten your prompt to 32,000 characters.");
    notice->setText(info);
    notice->setVisible(!info.isEmpty() && !connecting);
    resizePanels();
}

void Workspace::resizePanels() {
    if (!composer || !composer->parentWidget()) return;
    const int usable = composer->parentWidget()->width();
    const bool narrow = usable < 545;
    headline->setFont(ui::font(usable < 410 ? 23 : narrow ? 28 : 36,500));
    findChild<QWidget *>("heroBloom")->setVisible(height() >= 625 && (connecting || selectedPaths.isEmpty()));
    findChild<QPushButton *>("codeButton")->setVisible(!narrow);
    findChild<QPushButton *>("compareButton")->setVisible(usable >= 385);
    findChild<QPushButton *>("analyzeButton")->setVisible(usable >= 310);
    if (!library->isHidden() && !resources->isHidden() && width() < 1070) sidebar(false);
    if (narrow && !cloud->text().isEmpty()) cloud->setText({});
    if (!narrow && cloud->text().isEmpty()) cloud->setText(tr("Perplexity Cloud"));
    bodyLayout->setSpacing(height() < 620 ? 3 : 7);
}

void Workspace::setActive(bool enabled, bool starting, bool ending) {
    active = enabled;
    connecting = starting || ending;
    closing = ending;
    findChild<QLabel *>("recentTitle")->setText(tr("Recent"));
    libraryHint->setText(active ? tr("Choose History to load saved conversations.")
                                : tr("Sign in to open your saved conversations."));
    renderControls();
    if (enabled && currentOperation.isEmpty()) focusPrompt();
}

bool Workspace::eventFilter(QObject *object, QEvent *event) {
    if (object == prompt && (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
        composer->setProperty("editing",event->type()==QEvent::FocusIn);
        composer->style()->unpolish(composer);
        composer->style()->polish(composer);
        composer->update();
    }
    if (event->type() == QEvent::Resize && object->objectName() == "conversation")
        QTimer::singleShot(0, this, &Workspace::resizePanels);
    return QWidget::eventFilter(object,event);
}

void Workspace::newTask() {
    if (!connecting && currentOperation.isEmpty()) newConversation();
}

bool Workspace::quoteSelection(const QString &text) {
    if (connecting || !currentOperation.isEmpty() || text.size() > maxPrompt || text.trimmed().isEmpty()) return false;
    QString excerpt = text.trimmed();
    excerpt.replace(QChar::ParagraphSeparator, '\n').replace(QChar::LineSeparator, '\n');
    excerpt.replace("\r\n", "\n").replace('\r', '\n');
    excerpt = (prompt->document()->isEmpty() ? "" : "\n\n") + tr("From Search") + "\n> "
        + excerpt.replace("\n", "\n> ") + "\n\n";
    if (prompt->document()->characterCount() - 1 + excerpt.size() > maxPrompt) return false;
    auto cursor = prompt->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(excerpt);
    prompt->setTextCursor(cursor);
    prompt->ensureCursorVisible();
    notify(tr("Selection added to your draft. Review the quote before sending."));
    return true;
}

void Workspace::renderUsage() {
    QStringList fields;
    if (usage.value("weekly").isDouble()) fields << tr("%1% weekly left").arg(summary(usage.value("weekly")));
    if (usage.value("credits").isDouble()) fields << tr("%1 regular credits").arg(summary(usage.value("credits")));
    if (!firstTurn && usage.value("session").isDouble()) {
        auto description = tr("Chat %1").arg(summary(usage.value("session")));
        const auto coverage = usage.value("covered").toString();
        if (!coverage.isEmpty()) description += tr(" (%1)").arg(coverage);
        fields << description;
    }
    creditSummary->setText(fields.isEmpty() ? tr("Usage unavailable") : fields.join("\n"));
}

void Workspace::begin(const QJsonObject &command) {
    if (!active || !currentOperation.isEmpty()) return;
    currentOperation = command.value("op").toString();
    renderControls();
    emit request(command);
}

void Workspace::finish(const QString &noticeText) {
    currentOperation.clear();
    renderControls();
    emit finished();
    emit message(noticeText);
    if (historyWanted && !activeProject && filterEdit->isVisible() && noticeText.contains(tr("refreshed"))) filterEdit->setFocus();
}

void Workspace::renderHistory() {
    chats->clear();
    const auto filter = activeProject ? project->currentData().toString() : QString();
    for (const auto &value : recent) {
        auto row = value.toObject();
        const auto title = sessionTitles.value(row.value("id").toString(),row.value("title").toString());
        if (!filter.isEmpty() && row.value("project").toString() != filter) continue;
        if (!title.contains(filterEdit->text(), Qt::CaseInsensitive)) continue;
        auto *item = new QListWidgetItem(icon("message", color("muted")), title, chats);
        item->setData(Qt::UserRole, row.value("id").toString());
        const auto index = project->findData(row.value("project").toString());
        item->setToolTip(Qt::convertFromPlainText(title+"\n"+(index > 0 ? project->itemText(index) : tr("No project"))));
    }
    projectStatus->setText(projectsUnavailable ? tr("Projects unavailable. Refresh to try again.")
        : chats->count() ? tr("Saved here · %1").arg(chats->count()) :
          filterEdit->text().isEmpty() ? tr("No saved tasks here yet") : tr("No matching tasks"));
    if (chats->count()) chats->setCurrentRow(0);
    openChat->setVisible(chats->count() > 0);
}

void Workspace::setHistory(const QJsonObject &event) {
    const auto created = event.value("created").toString();
    const bool needsSelection = created.isEmpty() && project->currentIndex() < 0;
    auto selected = created.isEmpty() ? project->currentData().toString() : created;
    {
        QSignalBlocker blocker(project);
        project->clear();
        project->addItem(tr("No project"), "");
        for (const auto &v : event.value("projects").toArray()) {
            const auto row = v.toObject();
            project->addItem(row.value("title").toString(), row.value("id").toString());
        }
        project->setCurrentIndex(needsSelection ? -1 : project->findData(selected));
    }
    loaded = true;
    projectsUnavailable = event.value("projectsUnavailable").toBool();
    recent = event.value("chats").toArray();
    if (!created.isEmpty()) privacy->setCurrentIndex(1);
    renderHistory();
}

void Workspace::showConversation(const QJsonObject &event) {
    resetConversation();
    firstTurn = false;
    privacy->setCurrentIndex(1);
    project->setCurrentIndex(project->findData(event.value("project").toString()));
    topic->setText(topic->fontMetrics().elidedText(event.value("title").toString(),Qt::ElideRight,220));
    const auto modelName = event.value("model").toString();
    if (model->findData(modelName) < 0) model->addItem(modelName, modelName);
    model->setCurrentIndex(model->findData(modelName));
    const auto level = event.value("effort").toString();
    if (!level.isEmpty()) {
        if (effort->findData(level) < 0) effort->addItem(level, level);
        effort->setCurrentIndex(effort->findData(level));
        effort->show();
    }
    for (const auto &v : event.value("messages").toArray()) {
        const auto row = v.toObject();
        const auto text = row.value("text").toString();
        if (row.value("role") == "user") transcript->appendUser(text);
        if (row.value("role") == "assistant") {
            transcript->appendAssistant(text);
            lastAnswer = text;
        }
    }
    addResources(event);
    renderUsage();
}

void Workspace::addResources(const QJsonObject &event) {
    const auto sources = event.value("sources").toArray();
    const auto files = event.value("files").toArray();
    int previousAnswers = -1;
    if (event.value("type") == "opened") {
        previousAnswers = 0;
        for (const auto &v : event.value("messages").toArray())
            if (v.toObject().value("role") == "assistant") ++previousAnswers;
    }
    resources->addResources(sources, files, previousAnswers);
    if (previousAnswers < 0) transcript->bindCitations(resources->citationKeys());
    for (const auto &source : sources) {
        auto row = source.toObject();
        auto url = QUrl(row.value("url").toString(), QUrl::StrictMode);
        if (url.isValid() && url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty())
            references += "\n" + row.value("title").toString().simplified() + "\n" + url.toString(QUrl::FullyEncoded) + "\n";
    }
    if (autoSources && resources->count() && (!sources.isEmpty() || !files.isEmpty()))
        resourceButton->setChecked(true);
}

void Workspace::resetConversation() {
    pending.clear();
    lastAnswer.clear();
    firstTurn = true;
    references.clear();
    transcript->reset();
    topic->clear();
    clearActivity();
    prompt->clear();
    selectedPaths.clear();
    renderAttachments();
    resources->clear();
    resourceButton->setChecked(false);
    const QSignalBlocker guard(privacy);
    privacy->setCurrentIndex(0);
    project->setCurrentIndex(0);
    setCatalog(availableModels);
    usage.remove("session");
    usage.remove("covered");
    renderUsage();
    renderControls();
}

void Workspace::clearAccount(bool preserveDraft) {
    ++accountGeneration;
    if (preserveDraft) {
        usage = {};
        setCatalog({});
        renderUsage();
        renderControls();
        return;
    }
    sessionTitles.clear();
    active = loaded = false;
    projectsUnavailable = false;
    currentOperation.clear();
    recent = {};
    usage = {};
    availableModels = {};
    chats->clear();
    project->clear();
    project->addItem(tr("No project"), "");
    historyWanted = false;
    activeProject = false;
    filterEdit->clear();
    resetConversation();
}

bool Workspace::hasDraft() const {
    return !prompt->toPlainText().trimmed().isEmpty() || !selectedPaths.isEmpty();
}

bool Workspace::mayDiscardDraft() {
    return !hasDraft() || QMessageBox::question(this, tr("Unsent message"),
        tr("Discard the current draft and selected attachments?"), QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Cancel) == QMessageBox::Discard;
}

void Workspace::newConversation() {
    if (!mayDiscardDraft()) return;
    resetConversation();
    activeProject = false;
    if (!active) setActive(false);
    filterEdit->clear();
    renderHistory();
    renderControls();
    focusPrompt();
    emit message(tr("Ready for a new cloud chat."));
}

void Workspace::focusPrompt() {
    if (!prompt->isReadOnly()) prompt->setFocus();
    else transcript->setFocus();
}

void Workspace::zoom(double delta) {
    zoomScale = delta == 0 ? 1.0 : qBound(.75, zoomScale + delta, 2.5);
    transcript->zoomBy(delta);
    prompt->setFont(ui::font(qRound(16*zoomScale)));
    renderControls();
}

void Workspace::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    const bool small = event->size().width() < 810;
    if (small != compact) {
        compact = small;
        library->setVisible(!compact && railWanted);
        showNav->setVisible(library->isHidden());
    }
    if (event->size().width() < 1070 && !library->isHidden() && !resources->isHidden()) sidebar(false);
    resizePanels();
}

void Workspace::dragEnterEvent(QDragEnterEvent *event) {
    dragMoveEvent(event);
}

void Workspace::dragMoveEvent(QDragMoveEvent *event) {
    if (!connecting && currentOperation.isEmpty() && event->possibleActions().testFlag(Qt::CopyAction)
            && !droppedFiles(event->mimeData()).isEmpty()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else event->ignore();
}

void Workspace::dropEvent(QDropEvent *event) {
    if (event->possibleActions().testFlag(Qt::CopyAction) && attach(droppedFiles(event->mimeData()))) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else event->ignore();
}

bool Workspace::attach(const QStringList &paths) {
    if (connecting || !currentOperation.isEmpty() || paths.isEmpty()) return false;
    auto chosen = selectedPaths;
    for (const auto &path : paths) if (!chosen.contains(path)) chosen << path;
    QSet<QString> names;
    qint64 total = 0;
    for (const auto &path : chosen) {
        QFileInfo info(path);
        total += info.size();
        if (!info.isAbsolute() || !info.isFile() || info.isSymbolicLink() || !info.isReadable()
            || info.size() > 50LL * 1024 * 1024 || total > 200LL * 1024 * 1024 || chosen.size() > 10) {
            emit message(tr("Choose up to 10 readable files, 50 MiB each and 200 MiB in total. No folders or links."));
            return false;
        }
        const auto name = info.fileName();
        if (names.contains(name) || info.absoluteFilePath() != info.canonicalFilePath() || name.startsWith('.') || name != name.trimmed() || name.contains('\\')
                || name.size() > 180 || name.toUtf8().size() > 255
                || std::any_of(name.begin(), name.end(), [](QChar c) { return !c.isPrint(); })) {
            emit message(tr("Choose visible files with short, distinct names."));
            return false;
        }
        names.insert(name);
    }
    selectedPaths = chosen;
    renderAttachments();
    focusPrompt();
    return true;
}

void Workspace::renderAttachments() {
    attachments->clear();
    for (const auto &path : selectedPaths) {
        auto *item = new QListWidgetItem(icon("x",color("muted")), tr("Remove · %1").arg(QFileInfo(path).fileName()), attachments);
        item->setToolTip(path.toHtmlEscaped());
    }
    attachments->setFixedHeight(qMin(2, attachments->count()) * (attachments->fontMetrics().height() + 10) + 4);
    attachments->setVisible(!selectedPaths.isEmpty());
    renderControls();
}

void Workspace::saveTranscript() {
    const auto generation = accountGeneration;
    const auto folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    auto path = QFileDialog::getSaveFileName(this, tr("Export this conversation to a new file"),
        QDir(folder).filePath("Perplexity-chat.md"), tr("Markdown (*.md);;Text (*.txt)"),
        nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty() || generation != accountGeneration || !active) return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        emit message(tr("Choose an unused, writable file name."));
        return;
    }
    const QByteArray data = (transcript->exportText() + (references.isEmpty() ? QString() : "\n\nSources\n" + references) + "\n").toUtf8();
    if (file.write(data) != data.size() || !file.flush()) {
        file.remove();
        emit message(tr("Could not finish writing the export."));
        return;
    }
    file.close();
    emit message(tr("Conversation exported."));
}

void Workspace::replaceAnswer(const QString &text) {
    transcript->updateAnswer(text);
    lastAnswer = text;
}

void Workspace::submit() {
    if (!active || !currentOperation.isEmpty() || !send->isEnabled()) return;
    pending = prompt->toPlainText().trimmed();
    QJsonObject command{{"op","ask"}, {"prompt",pending}, {"new",firstTurn},
                        {"files",QJsonArray::fromStringList(selectedPaths)}};
    if (firstTurn) {
        const bool saved = privacy->currentIndex() == 1;
        command.insert("saved", saved);
        command.insert("project", saved ? project->currentData().toString() : QString());
        command.insert("model", model->currentData().toString());
        command.insert("effort", effort->currentData().toString());
    }
    QString description = pending;
    if (firstTurn) topic->setText(topic->fontMetrics().elidedText(pending.simplified(),Qt::ElideRight,220));
    for (const auto &path : selectedPaths) description += "\n" + tr("Attached · %1").arg(QFileInfo(path).fileName());
    transcript->appendUser(description);
    transcript->appendAssistant({});
    clearActivity();
    prompt->clear();
    lastAnswer.clear();
    begin(command);
}

bool Workspace::acceptEvent(const QJsonObject &event) {
    const QString type = event.value("type").toString();
    if (currentOperation == "ask" && firstTurn && privacy->currentIndex() == 1
            && (type == "done" || (type == "error" && event.value("started").toBool()))) {
        const auto chat = event.value("chat").toObject();
        if (!chat.value("id").toString().isEmpty()) {
            sessionTitles.insert(chat.value("id").toString(),pending.simplified().left(120));
            recent.prepend(chat);
            renderHistory();
        }
    }
    if (type == "catalog" && !active) {
        setCatalog(event.value("models").toArray());
    } else if (type == "usage") {
        usage = event;
        renderUsage();
        if (currentOperation == "usage") finish(tr("Usage refreshed."));
    } else if (type == "history" && (currentOperation == "history" || currentOperation == "createProject")) {
        setHistory(event);
        if (projectsUnavailable)
            finish(event.contains("created") ? tr("Project created. Refresh to load it.") : tr("Saved chats refreshed. Projects unavailable."));
        else
            finish(event.contains("created") ? tr("Project created.") : tr("Projects and saved chats refreshed."));
    } else if (type == "opened" && currentOperation == "open") {
        showConversation(event);
        finish(tr("Saved conversation opened."));
    } else if (type == "downloaded" && currentOperation == "save") {
        finish(tr("File saved."));
    } else if (type == "resources" && currentOperation == "ask") {
        addResources(event);
    } else if (type == "activity" && currentOperation == "ask") {
        showActivity(event);
    } else if (type == "answer" && currentOperation == "ask") {
        replaceAnswer(event.value("text").toString());
        if (steps->count() == 0) emit message(tr("Receiving answer…"));
    } else if (type == "done" && currentOperation == "ask") {
        updateActivitySummary();
        firstTurn = false;
        selectedPaths.clear();
        renderAttachments();
        pending.clear();
        renderUsage();
        finish(lastAnswer.isEmpty() ? tr("No text was returned. Check usage before retrying.")
                                   : tr("Answer complete. Send a follow-up or start a new chat."));
        focusPrompt();
    } else if (type == "error" && !currentOperation.isEmpty()) {
        if (currentOperation == "ask") {
            if (event.value("started").toBool()) {
                firstTurn = false;
                selectedPaths.clear();
                renderAttachments();
                renderUsage();
            } else {
                prompt->setPlainText(pending);
            }
            pending.clear();
            updateActivitySummary();
            if (lastAnswer.isEmpty()) transcript->updateAnswer(event.value("started").toBool()
                ? tr("Task interrupted. Check its status before continuing.")
                : tr("Submission unconfirmed. Review your draft and check usage before retrying."));
        }
        finish(event.value("text").toString());
    } else {
        return false;
    }
    return true;
}
