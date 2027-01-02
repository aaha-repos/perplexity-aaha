// SPDX-License-Identifier: Apache-2.0
#include "transcript.h"
#include "ui.h"

#include <QApplication>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <cstdio>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #test); return 1; } } while (false)

int main(int argc, char **argv) {
    QTemporaryDir profile;
    CHECK(profile.isValid());
    qputenv("XDG_CONFIG_HOME", profile.path().toUtf8());
    qputenv("XDG_CACHE_HOME", profile.path().toUtf8());
    QApplication app(argc, argv);
    app.setStyleSheet(ui::css());
    Transcript transcript;
    transcript.resize(660, 380);
    transcript.show();
    app.processEvents();

    CHECK(transcript.objectName() == "transcript");
    CHECK(transcript.isReadOnly() && !transcript.acceptDrops() && !transcript.acceptRichText());
    CHECK(!transcript.openLinks() && !transcript.openExternalLinks());
    auto *doc = transcript.document();
    const QString question = "Compare <i>notes</i>\nwith **this**.";
    const QString answer = "# Findings\n\n- **Strong** evidence for `a + b`\n"
                           "<img src='file:///not-an-asset'><script>alert(42)</script>\n"
                           "![image](https://invalid.example/image) [link](javascript:alert(42))\n"
                           "```cpp\n**literal** <b>bold</b>\n```\n> End";
    transcript.appendUser(question);
    transcript.appendAssistant("");
    transcript.updateAnswer(answer);
    CHECK(transcript.exportText() == "You\n" + question + "\n\nPerplexity\n" + answer);
    CHECK(transcript.toPlainText().startsWith(question));
    CHECK(transcript.toPlainText().contains("<img src='file:///not-an-asset'><script>alert(42)</script>"));
    CHECK(transcript.toPlainText().contains("**literal** <b>bold</b>"));
    CHECK(transcript.toPlainText().contains("•  Strong evidence for a + b"));
    CHECK(doc->find("Strong").charFormat().fontWeight() >= QFont::DemiBold);
    CHECK(doc->find("Findings").charFormat().font().pixelSize() > doc->find("evidence").charFormat().font().pixelSize());
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            CHECK(!format.isAnchor() && !format.isImageFormat() && format.objectType() == QTextFormat::NoObject);
        }
    }

    // Completed paragraphs and the user's selection survive streamed snapshots.
    const int oldRevision = doc->find("Findings").block().revision();
    transcript.setTextCursor(doc->find("evidence"));
    transcript.updateAnswer(answer + " of message");
    transcript.updateAnswer(answer + " of message");
    CHECK(doc->find("Findings").block().revision() == oldRevision);
    CHECK(transcript.textCursor().selectedText() == "evidence");
    CHECK(transcript.toPlainText().count("End of message") == 1);
    transcript.updateAnswer("Revised\n```\n**unfinished");
    transcript.updateAnswer("Revised\n```\n**unfinished**\n```\n**finished**");
    CHECK(!transcript.toPlainText().contains("Findings"));
    CHECK(transcript.toPlainText().contains("**unfinished**\n\nfinished"));
    CHECK(transcript.toPlainText().startsWith(question));

    const QString longQuestion = QString(200, 'x');
    transcript.appendUser(longQuestion);
    transcript.appendAssistant("");
    auto *scroll = transcript.verticalScrollBar();
    const QString longAnswer = QString("A short line of text.\n").repeated(80);
    transcript.updateAnswer(longAnswer);
    app.processEvents();
    CHECK(scroll->maximum() > 0 && scroll->value() == scroll->maximum());
    scroll->setValue(scroll->maximum() / 2);
    const int previous = scroll->value();
    transcript.updateAnswer(longAnswer + "addendum");
    app.processEvents();
    CHECK(scroll->value() == previous);
    CHECK(transcript.horizontalScrollBar()->maximum() == 0);
    const auto userBlock = doc->find(longQuestion).block();
    const auto lines = userBlock.layout()->lineCount();
    CHECK(lines > 1);
    transcript.resize(330, 380);
    app.processEvents();
    CHECK(userBlock.layout()->lineCount() > lines && userBlock.blockFormat().leftMargin() > 16);
    CHECK(transcript.horizontalScrollBar()->maximum() == 0);
    const auto original = transcript.exportText();
    const int size = doc->find(longQuestion).charFormat().font().pixelSize();
    transcript.zoomBy(.25);
    CHECK(doc->find(longQuestion).charFormat().font().pixelSize() > size);
    CHECK(transcript.exportText() == original);
    transcript.zoomBy(0);
    CHECK(doc->find(longQuestion).charFormat().font().pixelSize() == size);
    transcript.updateAnswer("Short");
    CHECK(transcript.toPlainText().endsWith(longQuestion + "\nShort"));
    transcript.reset();
    CHECK(transcript.toPlainText().isEmpty() && transcript.exportText().isEmpty());
    CHECK(!doc->isUndoAvailable());
    transcript.appendAssistant("Fresh");
    CHECK(transcript.toPlainText() == "Fresh");

    const auto excessive = QString(5000, '\n') + "end of source";
    transcript.updateAnswer(excessive);
    CHECK(doc->blockCount() < 5000);
    CHECK(transcript.exportText().endsWith(excessive));
    transcript.updateAnswer("Replacement");
    CHECK(transcript.toPlainText() == "Replacement");

    // Only explicit bindings for the matching answer are interactive. No URL
    // or other text from the response is ever passed to the opener.
    transcript.reset();
    transcript.resize(790, 740);
    auto *view = transcript.viewport();
    const auto point = [&](const QString &snippet) {
        auto cursor = doc->find(snippet);
        cursor.setPosition(cursor.selectionEnd() - 2);
        return transcript.cursorRect(cursor).center() + QPoint(2, 0);
    };
    const auto click = [&](const QString &snippet) {
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, point(snippet));
    };
    QSignalSpy activated(&transcript, &Transcript::citationRequested);
    QSignalSpy anchors(&transcript, &QTextBrowser::anchorClicked);
    const QHash<int, QString> keys{{1, "first-button"}, {2, ""}};
    transcript.appendUser("Question [1]");
    transcript.bindCitations(keys);
    transcript.appendAssistant("Evidence [1] and unknown [3] or empty [2].\n"
                               "Inline `code [1]`\n```\nblock [1]\n```\n"
                               "![1](https://invalid.example/image) [1](javascript:foo) [title][1]\n"
                               "[label [1] text](https://invalid.example/[1]) and \\[1]\n"
                               "<a href='file:///tmp/[1]'>HTML [1]</a>\n"
                               "<section>\ninside [1]\n</section>\n"
                               "<img src='file:///tmp/[1]'>\n<a\n href='[1]'>[1]</a>\n"
                               "<!--\ncomment [1]\n-->\n"
                               "~~~python\ntildes [1]\n~~~\n    indented [1]\n"
                               "[title] [1] and [1][label] and [1]: https://invalid.example/");
    app.processEvents();
    click("Evidence [1]");
    CHECK(activated.isEmpty() && transcript.extraSelections().isEmpty());
    transcript.bindCitations(keys);
    CHECK(transcript.extraSelections().size() == 1);
    const auto overlay = transcript.extraSelections().first();
    CHECK(overlay.cursor.selectedText() == "[1]" && !overlay.format.isAnchor());
    CHECK(overlay.format.foreground().color() == ui::color("accent") && overlay.format.fontUnderline());
    for (const auto *unsafe : {"Question [1]", "unknown [3]", "empty [2]", "code [1]", "block [1]",
                               "![1]", "HTML [1]", "inside [1]", "[title][1]"}) click(unsafe);
    CHECK(activated.isEmpty() && anchors.isEmpty());
    auto hit = point("Evidence [1]");
    QTest::mouseMove(view, hit);
    CHECK(view->cursor().shape() == Qt::PointingHandCursor);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, QPoint(view->width() - 20, hit.y()));
    QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, hit);
    CHECK(activated.isEmpty());
    click("Evidence [1]");
    CHECK(activated.size() == 1 && activated.takeFirst().first().toString() == "first-button");
    transcript.setEnabled(false);
    click("Evidence [1]");
    transcript.setEnabled(true);
    transcript.setTextCursor(doc->find("Evidence"));
    click("Evidence [1]");
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, hit);
    QTest::mouseMove(view, hit + QPoint(40, 0));
    QTest::mouseMove(view, hit);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, hit);
    CHECK(activated.isEmpty());
    transcript.setTextCursor(QTextCursor(doc));
    transcript.bindCitations({});
    click("Evidence [1]");
    CHECK(activated.isEmpty() && transcript.extraSelections().isEmpty());

    // The live CLI can append a group of numbers after a Markdown link.
    // Only the number supplied with a real source gets a target.
    transcript.updateAnswer("Official guidance.[1]\n[Guide](https://example.org/guide)[3][1]");
    transcript.bindCitations({{3,"third-button"}});
    CHECK(transcript.extraSelections().size() == 1);
    CHECK(transcript.extraSelections().first().cursor.selectedText() == "[3]");
    click("[3]");
    CHECK(activated.size() == 1 && activated.takeFirst().first().toString() == "third-button");
    transcript.updateAnswer("Two sources.[1][2][3] More.[4][ref] [1][2](https://example.org/)");
    transcript.bindCitations({{1,"one"},{2,"two"},{3,"three"},{4,"four"}});
    CHECK(transcript.extraSelections().size() == 3);
    CHECK(transcript.extraSelections().last().cursor.selectedText() == "[3]");

    transcript.updateAnswer("First [1]");
    transcript.bindCitations(keys);
    transcript.appendUser("Another [1]");
    transcript.appendAssistant("Second [1]\nmore");
    transcript.bindCitations({{1, "second-button"}});
    transcript.zoomBy(.1);
    app.processEvents();
    CHECK(transcript.extraSelections().size() == 2);
    CHECK(transcript.extraSelections().first().cursor.selectedText() == "[1]");
    click("First [1]");
    click("Another [1]");
    click("Second [1]");
    CHECK(activated.size() == 2 && activated[0][0] == "first-button" && activated[1][0] == "second-button");
    activated.clear();
    transcript.updateAnswer("Second [1]\nmore text");
    click("Second [1]");
    CHECK(activated.isEmpty() && transcript.extraSelections().size() == 1);
    transcript.reset();
    transcript.appendAssistant("First [1]");
    click("First [1]");
    CHECK(activated.isEmpty() && anchors.isEmpty() && transcript.extraSelections().isEmpty());
}
