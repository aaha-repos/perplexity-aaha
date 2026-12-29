// SPDX-License-Identifier: Apache-2.0
// Local fixture only. Capture browser requests and file choices without any CLI.
#include "resources.h"
#include <QApplication>
#include <QDesktopServices>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <cstdio>

namespace {
bool check(bool result, const char *message) {
    printf("%s  %s\n", result ? "PASS" : "FAIL", message);
    fflush(stdout);
    return result;
}

bool exercise(const QTemporaryDir &folder) {
    QTextBrowser sink;
    for (const auto *scheme : {"http", "https", "file"})
        QDesktopServices::setUrlHandler(scheme, &sink, "anchorClicked");
    QSignalSpy opened(&sink, &QTextBrowser::anchorClicked);
    Resources panel;
    QSignalSpy saves(&panel, &Resources::saveRequested);
    QSignalSpy closed(&panel, &Resources::closeRequested);
    panel.resize(225, 420);
    panel.show();
    const QUrl valid("https://docs.example.org/guide?a=b&c=d");
    const auto source = [](const QString &link) {
        return QJsonObject{{"title", "<i>Guide</i> & notes"}, {"number", 7}, {"url", link}};
    };
    QJsonArray sources = {source(valid.toString()), source(valid.toString())};
    for (const auto *link : {"file:///tmp/test", "http://example.org/", "https://localhost/",
                            "https://[::1]/", "https://127.0.0.1/", "https://user@docs.example.org/",
                            "https://docs.example.org:8044/", "https://accounts.google.com/",
                            "https://docs.example.org/oauth2", "javascript:alert(1)"})
        sources.append(source(link));
    panel.addResources(sources, {QJsonObject{{"id", "asset-1"}, {"name", "../outside"}},
                                 QJsonObject{{"id", "--bad"}, {"name", "suspicious.txt"}},
                                 QJsonObject{{"id", "asset-1"}, {"name", "duplicate.txt"}}});
    QApplication::processEvents();
    auto *link = panel.findChild<QPushButton *>("sourceButton");
    auto *save = panel.findChild<QPushButton *>("downloadButton");
    auto *close = panel.findChild<QPushButton *>("closeResourcesButton");
    if (!check(panel.count() == 2 && link && save && saves.empty() && opened.empty(),
               "valid resources only, no duplicates or automatic actions")) return false;
    bool ok = check(link->accessibleName().contains("[7]") && link->accessibleName().contains("docs.example.org")
        && link->accessibleName().contains("<i>Guide</i> & notes") && !link->toolTip().contains("<i>"),
        "keyboard button exposes number, literal title and host");
    const auto badges = panel.findChildren<QLabel *>("resourceCount");
    ok &= check(badges.size() == 2 && badges[0]->text() == "1" && badges[1]->text() == "1",
                "section counts reflect usable items");
    if (!check(close && close->isVisible() && !close->accessibleName().isEmpty(),
               "named close control stays visible at 225 pixels")) return false;
    QTest::keyClick(close, Qt::Key_Space);
    ok &= check(closed.size() == 1 && panel.count() == 2, "closing requests dismissal without deleting items");
    link->setFocus();
    QTest::keyClick(link, Qt::Key_Escape);
    ok &= check(closed.size() == 2 && opened.empty(), "Escape from a citation dismisses the panel");
    ok &= check(save->accessibleName().contains("download") && !save->accessibleName().contains("outside"),
                "path-like suggestion replaced with a safe file name");

    enum Mode { CancelSource, ApproveSource, CancelSave, Existing, Fresh, Disconnect };
    auto mode = CancelSource;
    const auto dest = folder.filePath("report.csv");
    const auto old = folder.filePath("existing.txt");
    QFile existing(old);
    if (!existing.open(QIODevice::WriteOnly | QIODevice::NewOnly) || existing.write("keep") != 4)
        return false;
    existing.close();
    int prompts = 0, warnings = 0, pickers = 0;
    QTimer dialogs;
    QObject::connect(&dialogs, &QTimer::timeout, [&] {
        auto *modal = QApplication::activeModalWidget();
        if (auto *box = qobject_cast<QMessageBox *>(modal)) {
            if (box->button(QMessageBox::Open)) {
                ++prompts;
                ok &= box->textFormat() == Qt::PlainText && box->text().contains(valid.host())
                    && box->informativeText() == valid.toString(QUrl::FullyEncoded)
                    && box->defaultButton() == box->button(QMessageBox::Cancel);
                if (mode == Disconnect) panel.clear();
                box->button(mode == CancelSource ? QMessageBox::Cancel : QMessageBox::Open)->click();
            } else {
                ++warnings;
                box->reject();
            }
        } else if (auto *picker = qobject_cast<QFileDialog *>(modal)) {
            ++pickers;
            ok &= picker->acceptMode() == QFileDialog::AcceptSave;
            if (mode == CancelSave) return picker->reject();
            picker->setDirectory(folder.path());
            // An open save dialog already has its suggested name selected.
            auto *field = picker->findChild<QLineEdit *>("fileNameEdit");
            if (!field) return picker->reject();
            field->setText(QFileInfo(mode == Existing ? old : dest).fileName());
            if (mode == Disconnect) panel.clear();
            QMetaObject::invokeMethod(picker, "accept", Qt::QueuedConnection);
        }
    });
    dialogs.start(35);
    QTest::keyClick(link, Qt::Key_Return);
    ok &= check(prompts == 1 && opened.empty(), "Enter requests confirmation, cancellation stays local");
    mode = ApproveSource;
    QTest::keyClick(link, Qt::Key_Space);
    ok &= check(prompts == 2 && opened.size() == 1 && opened.first()[0].toUrl() == valid,
                "Space and explicit approval deliver the original HTTPS URL");
    const auto key = panel.citationKeys().value(7);
    mode = CancelSource;
    panel.confirmCitation(valid.toString());
    panel.setEntriesEnabled(false);
    panel.confirmCitation(key);
    panel.setEntriesEnabled(true);
    panel.confirmCitation(key);
    ok &= check(!key.isEmpty() && prompts == 3 && opened.size() == 1,
                "only an enabled, known citation key reaches the confirmation");
    mode = CancelSave;
    save->click();
    ok &= check(pickers == 1 && saves.empty(), "canceling the save picker leaves the broker idle");
    mode = Existing;
    save->click();
    ok &= check(warnings == 1 && saves.empty() && existing.open(QIODevice::ReadOnly)
                && existing.readAll() == "keep", "existing file preserved and no download forwarded");
    mode = Fresh;
    QTest::keyClick(save, Qt::Key_Return);
    ok &= check(saves.size() == 1 && saves.first()[0].toString() == "asset-1"
                && saves.first()[1].toString() == dest && !QFileInfo::exists(dest),
                "only the requested asset ID and new destination go to the broker");

    panel.addResources({source("https://sources.example.org/article")}, {});
    QApplication::processEvents();
    ok &= check(panel.count() == 3 && panel.findChildren<QPushButton *>("sourceButton").size() == 2
                && save->isVisible(), "follow-up preserves earlier sources and files");
    QJsonArray many;
    for (int i = 0; i < 300; ++i) many.append(source(QString("https://docs.example.org/%1").arg(i)));
    panel.addResources(many, {});
    ok &= check(panel.citationKeys().isEmpty(), "conflicting numbers have no inline target");
    QApplication::processEvents();
    auto *area = panel.findChild<QScrollArea *>("resourceScroll");
    ok &= check(panel.count() == 256 && area && QTest::qWaitFor([&] {
                    return area->verticalScrollBar()->maximum() > 0;
                })
                && !area->horizontalScrollBar()->isVisible(), "bounded vertical list at compact width");
    mode = Disconnect;
    link->click();
    QApplication::processEvents();
    ok &= check(opened.size() == 1, "a stale citation cannot open after its conversation closes");
    ok &= check(!panel.count() && !panel.findChild<QPushButton *>("sourceButton")
                && !panel.findChild<QPushButton *>("downloadButton"),
                "clearing a conversation removes all source and download buttons");
    panel.addResources({}, {QJsonObject{{"id", "asset-2"}, {"name", "sample.csv"}}});
    save = panel.findChild<QPushButton *>("downloadButton");
    if (!save) return false;
    save->click();
    ok &= check(!panel.count() && saves.size() == 1, "a stale file picker cannot request a download");
    panel.addResources({source(valid.toString())}, {}, 4);
    const auto previousPrompts = prompts;
    panel.confirmCitation(key);
    ok &= check(panel.citationKeys().isEmpty() && prompts == previousPrompts, "restored batches cannot reuse prior inline targets");
    panel.addResources({source("https://news.example.org/")}, {});
    QStringList labels;
    for (auto *label : panel.findChildren<QLabel *>()) labels.append(label->text());
    ok &= check(labels.contains("Saved chat") && labels.contains("Answer 5"),
                "restoring saved chats keeps the next answer number");
    for (const auto *scheme : {"http", "https", "file"}) QDesktopServices::unsetUrlHandler(scheme);
    return ok;
}
}

int main(int argc, char **argv) {
    QTemporaryDir folder;
    if (!folder.isValid()) return 2;
    for (auto key : {"HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
        qputenv(key, folder.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    return exercise(folder) ? 0 : 1;
}
