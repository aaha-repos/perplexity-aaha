// SPDX-License-Identifier: Apache-2.0
#include "transcript.h"
#include "ui.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QFontDatabase>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <algorithm>
#include <utility>

namespace {
enum Role { Prose, Question, Code, Quote, Waiting };
constexpr int CodeSpan = QTextFormat::UserProperty;
constexpr int CitationKey = QTextFormat::UserProperty + 1;
constexpr int MaxCitations = 2048;

QTextCharFormat textStyle(int size, int weight = 400, const char *tone = "ink") {
    QTextCharFormat format;
    format.setFont(ui::font(size, weight));
    format.setForeground(ui::color(tone));
    return format;
}

QTextCharFormat monospace(int size) {
    auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(size);
    QTextCharFormat format;
    format.setFont(font);
    format.setProperty(CodeSpan, true);
    format.setForeground(ui::color("ink"));
    return format;
}

// Only stand-alone numbered references in prose are eligible. This scans
// literal characters, never HTML, anchor attributes or a link destination.
struct CitationScan {
    int brackets = 0;
    int destination = 0;
    int tags = 0;
    bool comment = false;
    bool tildeFence = false;
    int ticks = 0;

    bool isMarkup(QStringView line) {
        // Be conservative with ambiguous or multi-line markup. Void tags
        // (in particular literal <img> examples) have no closing tag.
        static const QRegularExpression tag(QStringLiteral(R"(<(/?)([a-zA-Z][a-zA-Z0-9-]*)(?=[\s/>]|$)[^<>]*)"));
        static const QSet<QString> emptyTags{"area", "base", "br", "col", "embed", "hr", "img",
                                             "input", "link", "meta", "source", "track", "wbr"};
        bool markup = comment || tags || ticks || tildeFence || line.contains('<');
        if (line.trimmed().startsWith(u"~~~")) {
            tildeFence = !tildeFence;
            return true;
        }
        if (tildeFence) return true;
        if (line.contains(u"<!--")) comment = true;
        if (line.contains(u"-->")) comment = false;
        auto matches = tag.globalMatchView(line);
        while (matches.hasNext()) {
            const auto match = matches.next();
            if (!match.capturedView(1).isEmpty()) tags = qMax(0, tags - 1);
            else if (!match.capturedView().endsWith('/') && !emptyTags.contains(match.captured(2).toLower())) ++tags;
        }
        for (qsizetype i = line.indexOf('`'); i >= 0; i = line.indexOf('`', i)) {
            const auto start = i;
            while (i < line.size() && line.at(i) == '`') ++i;
            if (ticks == i - start) ticks = 0;
            else if (!ticks) ticks = i - start;
            markup = true;
        }
        return markup;
    }

    struct Match { int start; int end; int number; };
    static int reference(QStringView token) {
        if (token.isEmpty() || token.size() > 7 || token.front() == '0') return 0;
        int value = 0;
        for (auto ch : token) {
            if (ch < '0' || ch > '9') return 0;
            value = value * 10 + (ch.unicode() - '0');
        }
        return value;
    }
    QList<Match> positions(const QTextBlock &block) {
        QList<Match> result;
        if (block.userState() != Prose && block.userState() != Quote) return result;
        QString line = block.text();
        for (auto part = block.begin(); !part.atEnd(); ++part) {
            const auto fragment = part.fragment();
            if (fragment.charFormat().boolProperty(CodeSpan))
                line.replace(fragment.position() - block.position(), fragment.length(), QString(fragment.length(), ' '));
        }
        if (isMarkup(line) || line.startsWith("    ") || line.startsWith('\t')) return result;

        int start = -1;
        for (int i = 0; i < line.size(); ++i) {
            const auto ch = line.at(i);
            if (destination) {
                if (ch == '(') ++destination;
                if (ch == ')') --destination;
            } else if (ch == '[') {
                if (++brackets == 1) start = i;
            } else if (ch == ']' && brackets && --brackets == 0) {
                int next = i + 1;
                while (next < line.size() && line.at(next).isSpace()) ++next;
                const auto after = next < line.size() ? line.at(next) : QChar();
                if (after == '(') {
                    destination = 1;
                    i = next;
                    continue;
                }
                if (after == '[' && next == i + 1 && start >= 0) {
                    // Accept contiguous numeric clusters only. Do not turn
                    // Markdown reference labels or destinations into buttons.
                    int end = next;
                    QList<Match> group;
                    const auto first = reference(QStringView(line).sliced(start + 1, i - start - 1));
                    const auto before = start ? line.at(start - 1) : QChar();
                    if (first && before != '!' && before != '\\' && before != ']' && before != '/') {
                        group << Match{start, next, first};
                        while (end < line.size() && line.at(end) == '[') {
                            int close = end + 1;
                            while (close < line.size() && close - end <= 8 && line.at(close) != ']') ++close;
                            if (close >= line.size() || line.at(close) != ']') break;
                            const int n = reference(QStringView(line).sliced(end + 1, close - end - 1));
                            if (!n) break;
                            group << Match{end, close + 1, n};
                            end = close + 1;
                        }
                        int boundary = end;
                        while (boundary < line.size() && line.at(boundary).isSpace()) ++boundary;
                        if (group.size() > 1 && (boundary == line.size()
                                || !QStringLiteral("[(:").contains(line.at(boundary)))) {
                            result.append(group);
                            i = end - 1;
                            continue;
                        }
                    }
                }
                if (after == '[') {
                    start = -1;
                    brackets = 1;
                    i = next;
                    continue;
                }
                if (start < 0 || i - start < 2 || i - start > 8 || after == ':') continue;
                const auto before = start ? line.at(start - 1) : QChar();
                if (before == '!' || before == '\\' || before == ']' || before == '/') continue;
                const int number = reference(QStringView(line).sliced(start + 1, i - start - 1));
                if (number) result << Match{start, i + 1, number};
            }
        }
        return result;
    }
};

// Text is inserted literally, including any HTML tags, URLs and image syntax.
// Only delimiters for emphasis and inline code are interpreted.
void writeInline(QTextCursor &cursor, QStringView line, const QTextCharFormat &body, int codeSize) {
    static const QRegularExpression markup(QStringLiteral(R"(\*\*([^*]+)\*\*|`([^`]+)`)"));
    qsizetype start = 0;
    auto matches = markup.globalMatchView(line);
    // Bound the number of format changes on a single untrusted line.
    for (int n = 0; n < 128 && matches.hasNext(); ++n) {
        const auto match = matches.next();
        cursor.insertText(line.sliced(start, match.capturedStart() - start).toString(), body);
        if (match.hasCaptured(1)) {
            auto bold = body;
            bold.setFontWeight(QFont::DemiBold);
            cursor.insertText(match.captured(1), bold);
        } else {
            auto code = monospace(codeSize);
            code.setBackground(ui::color("panel"));
            cursor.insertText(match.captured(2), code);
        }
        start = match.capturedEnd();
    }
    cursor.insertText(line.sliced(start).toString(), body);
}
}

Transcript::Transcript(QWidget *parent) : QTextBrowser(parent) {
    setObjectName("transcript");
    setAccessibleName(tr("Computer conversation"));
    setReadOnly(true);
    setAcceptRichText(false);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    setAcceptDrops(false);
    viewport()->setMouseTracking(true);
    setUndoRedoEnabled(false);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    auto colors = palette();
    colors.setColor(QPalette::Base, ui::color("paper"));
    colors.setColor(QPalette::Text, ui::color("ink"));
    setPalette(colors);
    document()->setDocumentMargin(14);
    setFont(ui::font(16));
}

int Transcript::px(int size) const { return qRound(size * scale); }

void Transcript::appendUser(const QString &text) { append(true, text); }
void Transcript::appendAssistant(const QString &text) { append(false, text); }

void Transcript::fitQuestion(QTextCursor &cursor, qreal width) const {
    const qreal available = qMax(0., viewport()->width() - 2 * document()->documentMargin());
    const qreal bubble = qMin(width + 36, available * .79);
    QTextBlockFormat format;
    format.setLeftMargin(available - bubble + 16);
    format.setRightMargin(16);
    format.setTopMargin(cursor.position() ? 34 : 0);
    format.setBottomMargin(30);
    format.setLineHeight(125, QTextBlockFormat::ProportionalHeight);
    cursor.setBlockFormat(format);
}

void Transcript::append(bool user, const QString &text) {
    QTextCursor cursor(document());
    cursor.movePosition(QTextCursor::End);
    cursor.beginEditBlock();
    if (!messages.isEmpty()) cursor.insertBlock();
    Message &message = messages.emplaceBack(user, text, cursor.position());
    if (user) {
        const auto body = textStyle(px(16));
        const QFontMetricsF metrics(body.font());
        for (auto line : QStringView(text).split(u'\n'))
            message.width = qMax(message.width, metrics.horizontalAdvance(line.toString()));
        fitQuestion(cursor, message.width);
        cursor.block().setUserState(Question);
        QString content = text;
        content.replace("\r\n", "\n").replace('\r', '\n').replace(QChar::ParagraphSeparator, '\n');
        cursor.insertText(content.replace('\n', QChar::LineSeparator), body);
    } else {
        tail = {0, cursor.position(), false};
        answerLines(cursor, text);
    }
    cursor.endEditBlock();
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void Transcript::answerLine(QTextCursor &cursor, QStringView line, bool &inCode) {
    static const QRegularExpression heading(QStringLiteral("^(#{1,6}) +"));
    static const QRegularExpression bullet(QStringLiteral("^ *(?:[-*+]|[0-9]{1,4}[.)]) +"));
    QTextBlockFormat block;
    block.setLineHeight(142, QTextBlockFormat::ProportionalHeight);
    block.setBottomMargin(4);
    auto body = textStyle(px(16));
    int role = Prose;
    if (line.startsWith(u"```")) {
        inCode = !inCode;
        role = Code;
        line = inCode ? line.sliced(3).trimmed() : QStringView();
        body = textStyle(px(12), 600, "muted");
        block.setLineHeight(px(line.isEmpty() ? 9 : 24), QTextBlockFormat::FixedHeight);
        block.setBottomMargin(0);
    } else if (inCode) {
        role = Code;
        body = monospace(px(14));
        block.setLineHeight(135, QTextBlockFormat::ProportionalHeight);
        block.setBottomMargin(0);
    } else if (line.trimmed().isEmpty()) {
        block.setLineHeight(px(8), QTextBlockFormat::FixedHeight);
        block.setBottomMargin(0);
    } else if (auto match = heading.matchView(line); match.hasMatch()) {
        const auto level = match.capturedLength(1);
        body = textStyle(px(level == 1 ? 25 : level == 2 ? 21 : 18), 600);
        line = line.sliced(match.capturedEnd());
        block.setTopMargin(tail.offset ? 12 : 0);
        block.setBottomMargin(6);
        block.setLineHeight(124, QTextBlockFormat::ProportionalHeight);
    } else if (line.startsWith(u"> ")) {
        role = Quote;
        line = line.sliced(2);
        body.setForeground(ui::color("muted"));
    } else if (auto match = bullet.matchView(line); match.hasMatch()) {
        const auto marker = match.capturedView().trimmed();
        const int indent = px(marker.size() == 1 ? 20 : 34);
        block.setLeftMargin(indent + 4);
        block.setTextIndent(-indent);
        cursor.setBlockFormat(block);
        cursor.insertText(marker.size() == 1 ? QStringLiteral("•  ") : marker.toString() + "  ",
                          textStyle(px(16), 500, "accent"));
        line = line.sliced(match.capturedEnd());
    }
    if (role == Code || role == Quote) {
        block.setLeftMargin(16);
        block.setRightMargin(16);
    }
    cursor.setBlockFormat(block);
    cursor.setBlockCharFormat(body);
    cursor.block().setUserState(role);
    if (role == Code) cursor.insertText(line.toString(), body);
    else writeInline(cursor, line, body, px(14));
}

void Transcript::answerLines(QTextCursor &cursor, const QString &text) {
    // Cap layout work even for answers consisting mostly of newlines. Export
    // and Copy always retain the complete, unmodified provider response.
    constexpr int maxLines = 4096;
    constexpr qsizetype maxUnits = 256 * 1024;
    bool inCode = tail.inCode;
    while (true) {
        tail.position = cursor.position();
        tail.inCode = inCode;
        const auto end = text.indexOf('\n', tail.offset);
        auto line = QStringView(text).sliced(tail.offset);
        if (end >= 0) line = line.first(end - tail.offset);
        if (tail.lines >= maxLines || tail.offset + line.size() > maxUnits) {
            cursor.setBlockFormat(QTextBlockFormat());
            cursor.block().setUserState(Prose);
            if (tail.lines < maxLines && tail.offset < maxUnits) {
                auto prefix = line.first(maxUnits - tail.offset);
                if (prefix.back().isHighSurrogate()) prefix.chop(1);
                cursor.insertText(prefix.toString(), textStyle(px(16)));
                cursor.insertBlock();
            }
            cursor.insertText(tr("Display limit reached. Export the conversation for the full answer."),
                              textStyle(px(14), 500, "muted"));
            return;
        }
        if (line.endsWith(u'\r')) line.chop(1);
        answerLine(cursor, line, inCode);
        if (end < 0) break;
        cursor.insertBlock();
        tail.offset = end + 1;
        ++tail.lines;
    }
    if (text.isEmpty()) cursor.block().setUserState(Waiting);
}

void Transcript::updateAnswer(const QString &text) {
    if (messages.isEmpty() || messages.last().user) return appendAssistant(text);
    auto &last = messages.last();
    if (last.text == text) return;
    bindCitations({});
    auto *scroll = verticalScrollBar();
    const int y = scroll->value();
    const bool follow = y >= scroll->maximum() - 10;
    // The CLI sends snapshots. Preserve all completed lines while appending
    // and rebuild only the final message if a previous line was revised.
    if (!text.startsWith(QStringView(last.text).first(tail.offset)))
        tail = {0, last.position, false};
    last.text = text;
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    cursor.setPosition(tail.position);
    cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    answerLines(cursor, text);
    cursor.endEditBlock();
    scroll->setValue(follow ? scroll->maximum() : y);
}

void Transcript::bindCitations(const QHash<int, QString> &keys) {
    if (messages.isEmpty() || messages.last().user || messages.last().keys == keys) return;
    auto &last = messages.last();
    last.keys = keys;
    pressed = -1;
    viewport()->unsetCursor();
    while (!citations.isEmpty() && citations.last().cursor.selectionStart() >= last.position)
        citations.removeLast();

    // Extra selections leave text, copying, user selection and document anchors
    // untouched. Only a caller-supplied button key can enter the overlay.
    CitationScan scan;
    for (auto block = document()->findBlock(last.position);
         !keys.isEmpty() && block.isValid() && citations.size() < MaxCitations; block = block.next()) {
        for (const auto &match : scan.positions(block)) {
            if (citations.size() >= MaxCitations) break;
            const auto key = keys.value(match.number);
            if (key.isEmpty()) continue;
            ExtraSelection selection;
            selection.cursor = QTextCursor(block);
            selection.cursor.setPosition(block.position() + match.start);
            selection.cursor.setPosition(block.position() + match.end, QTextCursor::KeepAnchor);
            selection.cursor.setKeepPositionOnInsert(true);
            selection.format.setProperty(CitationKey, key);
            selection.format.setForeground(ui::color("accent"));
            selection.format.setUnderlineStyle(QTextCharFormat::SingleUnderline);
            selection.format.setUnderlineColor(ui::color("accent"));
            citations << selection;
        }
    }
    setExtraSelections(citations);
}

int Transcript::citationAt(const QPoint &point) const {
    if (!isEnabled() || citations.isEmpty() || !viewport()->rect().contains(point)) return -1;
    const auto offset = QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
    const int hit = document()->documentLayout()->hitTest(point + offset, Qt::ExactHit);
    if (hit < 0) return -1;
    const auto it = std::upper_bound(citations.cbegin(), citations.cend(), hit,
        [](int p, const ExtraSelection &selection) { return p < selection.cursor.selectionEnd(); });
    return it != citations.cend() && it->cursor.selectionStart() <= hit ? int(it - citations.cbegin()) : -1;
}

void Transcript::mousePressEvent(QMouseEvent *event) {
    pressPoint = event->pos();
    pressed = event->button() == Qt::LeftButton && !event->modifiers() && !textCursor().hasSelection()
        ? citationAt(pressPoint) : -1;
    QTextBrowser::mousePressEvent(event);
}

void Transcript::mouseMoveEvent(QMouseEvent *event) {
    QTextBrowser::mouseMoveEvent(event);
    if (textCursor().hasSelection() || (pressPoint - event->pos()).manhattanLength() >= QApplication::startDragDistance())
        pressed = -1;
    const bool hover = !event->buttons() && !textCursor().hasSelection() && citationAt(event->pos()) >= 0;
    viewport()->setCursor(hover ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void Transcript::mouseReleaseEvent(QMouseEvent *event) {
    QTextBrowser::mouseReleaseEvent(event);
    const int index = std::exchange(pressed, -1);
    if (index < 0 || event->button() != Qt::LeftButton || event->modifiers() || textCursor().hasSelection()
            || (pressPoint - event->pos()).manhattanLength() >= QApplication::startDragDistance()
            || citationAt(event->pos()) != index) return;
    const auto key = citations.at(index).format.stringProperty(CitationKey);
    emit citationRequested(key);
}

void Transcript::reset() {
    pressed = -1;
    viewport()->unsetCursor();
    citations.clear();
    setExtraSelections({});
    messages.clear();
    tail = {};
    clear();
}

QString Transcript::exportText() const {
    QStringList records;
    for (const auto &message : messages)
        records << (message.user ? tr("You") : tr("Perplexity")) + '\n' + message.text;
    return records.join("\n\n");
}

void Transcript::zoomBy(double delta) {
    const double next = delta == 0 ? 1.0 : qBound(.75, scale + delta, 2.5);
    if (qFuzzyCompare(scale, next)) return;
    auto *scroll = verticalScrollBar();
    const double ratio = scroll->maximum() ? double(scroll->value()) / scroll->maximum() : 1;
    scale = next;
    setFont(ui::font(px(16)));
    const auto saved = std::move(messages);
    reset();
    document()->setLayoutEnabled(false);
    for (const auto &message : saved) {
        append(message.user, message.text);
        if (!message.keys.isEmpty()) bindCitations(message.keys);
    }
    document()->setLayoutEnabled(true);
    scroll->setValue(qRound(ratio * scroll->maximum()));
}

void Transcript::resizeEvent(QResizeEvent *event) {
    QTextBrowser::resizeEvent(event);
    if (event->size().width() == event->oldSize().width()) return;
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (const auto &message : messages) {
        if (!message.user) continue;
        cursor.setPosition(message.position);
        fitQuestion(cursor, message.width);
    }
    cursor.endEditBlock();
}

void Transcript::paintEvent(QPaintEvent *event) {
    {
        QPainter p(viewport());
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        auto *layout = document()->documentLayout();
        const int scroll = verticalScrollBar()->value();
        const auto inset = document()->documentMargin();
        const auto width = viewport()->width() - 2 * inset;
        auto block = cursorForPosition(event->rect().topLeft() - QPoint(0, 14)).block();
        while (block.isValid()) {
            const auto rect = layout->blockBoundingRect(block).translated(0, -scroll);
            if (rect.top() > event->rect().bottom() + 14) break;
            const int role = block.userState();
            if (role == Question) {
                const qreal left = block.blockFormat().leftMargin() - 16;
                p.setBrush(ui::color("tint"));
                p.drawRoundedRect(QRectF(inset + left, rect.y() - 9, width - left, rect.height() + 18), 17, 17);
            } else if (role == Code) {
                // Include line spacing. The layout's bounding rect only covers the glyphs.
                const auto next = block.next();
                const auto prev = block.previous();
                const qreal bottom = next.isValid() ? layout->blockBoundingRect(next).top() - scroll
                                                    : rect.bottom() + 6;
                const qreal radius = 8;
                const qreal top = rect.top() - (prev.isValid() && prev.userState() == Code ? radius : 0);
                const qreal end = bottom + (next.isValid() && next.userState() == Code ? radius : 0);
                p.setBrush(ui::color("panel"));
                p.drawRoundedRect(QRectF(inset, top, width, end - top), radius, radius);
            } else if (role == Quote) {
                p.setBrush(ui::color("accent"));
                p.drawRoundedRect(QRectF(inset, rect.top(), 3, rect.height()), 1.5, 1.5);
            } else if (role == Waiting) {
                p.setBrush(ui::color("muted"));
                for (int i = 0; i < 3; ++i) p.drawEllipse(QPointF(inset + 3 + i * 10, rect.center().y()), 2.6, 2.6);
            }
            block = block.next();
        }
    }
    QTextBrowser::paintEvent(event);
}
