#include <QDir>
#include <QFile>
#include <QAbstractTextDocumentLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPainter>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextLayout>
#include <QtTest>
#include <algorithm>
#include <functional>

#include "backend.h"
#include "filepicker.h"
#include "gutteritem.h"
#include "lyrictextedit.h"
#include "phonetics.h"
#include "raphighlighter.h"
#include "structureplan.h"
#include "theme.h"
#include "translator.h"
#include "youtubeurl.h"
#include "ytplayer.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QTextCharFormat formatAt(QTextDocument *doc, int line, int column) {
    if (!doc)
        return {};
    const QTextBlock block = doc->findBlockByNumber(line);
    if (!block.isValid() || !block.layout())
        return {};
    const auto formats = block.layout()->formats();
    QTextCharFormat result;
    for (const QTextLayout::FormatRange &range : formats) {
        if (column >= range.start && column < range.start + range.length)
            result = range.format;
    }
    return result;
}

QList<QQuickItem *> itemsNamed(QQuickItem *from, const QString &name) {
    QList<QQuickItem *> found;
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            found.append(child);
        found.append(itemsNamed(child, name));
    }
    return found;
}

QList<QQuickItem *> songMapEntries(QQuickItem *root) {
    QList<QQuickItem *> entries = itemsNamed(root, QStringLiteral("songMapEntry"));
    std::sort(entries.begin(), entries.end(), [](QQuickItem *a, QQuickItem *b) {
        return a->property("planIndex").toInt() < b->property("planIndex").toInt();
    });
    return entries;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QString fakePlayerPath() {
    return QCoreApplication::applicationDirPath() + QStringLiteral("/fake_mpv");
}

void clearBarsTestEnv() {
    for (const char *name : {"BARS_MPV_BIN", "BARS_YTDLP_BIN", "BARS_MPV_CONNECT_TIMEOUT_MS",
                             "BARS_FAKE_MPV_ARGV_LOG", "BARS_FAKE_MPV_LOG", "BARS_FAKE_MPV_FAIL",
                             "BARS_FAKE_MPV_DURATION_MS", "BARS_FAKE_MPV_EXIT_AFTER_LOAD",
                             "BARS_FAKE_MPV_NO_SOCKET", "BARS_FAKE_MPV_STALE_EOF_ON_RELOAD",
                             "BARS_FAKE_MPV_LOAD_REPLY_FAIL", "BARS_FAKE_MPV_SPLIT_FRAMING"})
        qunsetenv(name);
}

struct FakePlayerEnv {
    FakePlayerEnv() {
        clearBarsTestEnv();
        const QByteArray fake = fakePlayerPath().toUtf8();
        qputenv("BARS_MPV_BIN", fake);
        qputenv("BARS_YTDLP_BIN", fake);
        qputenv("BARS_MPV_CONNECT_TIMEOUT_MS", "200");
    }
    ~FakePlayerEnv() { clearBarsTestEnv(); }
};

QStringList readArgvLog(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    return lines;
}

QList<QJsonArray> loggedCommands(const QString &path) {
    QList<QJsonArray> commands;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return commands;
    for (const QByteArray &line : file.readAll().split('\n')) {
        if (line.trimmed().isEmpty())
            continue;
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject())
            continue;
        const QJsonValue command = document.object().value(QStringLiteral("command"));
        if (command.isArray())
            commands.append(command.toArray());
    }
    return commands;
}

bool hasSetProperty(const QList<QJsonArray> &commands, const QString &property, const QJsonValue &value) {
    for (const QJsonArray &command : commands) {
        if (command.size() < 3 || command.at(0).toString() != QLatin1String("set_property")
            || command.at(1).toString() != property)
            continue;
        if (value.isBool() && command.at(2).toBool() == value.toBool())
            return true;
        if (value.isString() && command.at(2).toString() == value.toString())
            return true;
        if (value.isDouble() && qAbs(command.at(2).toDouble() - value.toDouble()) < 0.0005)
            return true;
    }
    return false;
}

bool hasSeek(const QList<QJsonArray> &commands, double seconds) {
    for (const QJsonArray &command : commands) {
        if (command.size() >= 3 && command.at(0).toString() == QLatin1String("seek")
            && qAbs(command.at(1).toDouble() - seconds) < 0.0005
            && command.at(2).toString() == QLatin1String("absolute+exact"))
            return true;
    }
    return false;
}

int countCommands(const QString &logPath, const QString &name) {
    int count = 0;
    for (const QJsonArray &command : loggedCommands(logPath)) {
        if (!command.isEmpty() && command.at(0).toString() == name)
            ++count;
    }
    return count;
}

QPoint itemCenter(QQuickItem *target) {
    return target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint();
}

QRectF itemSceneRect(QQuickItem *target) {
    return target->mapRectToScene(QRectF(0, 0, target->width(), target->height()));
}

// Wait for a RowLayout polish pass to give an item real geometry before
// mapping its center for a pointer click.
void waitForLaidOutItem(QQuickItem *target, QQuickItem *root) {
    QVERIFY(target);
    QTRY_VERIFY(target->isVisible() && target->width() > 0 && target->height() > 0);
    const QRectF rootRect = itemSceneRect(root);
    QTRY_VERIFY(itemSceneRect(target).left() > 0
                && rootRect.contains(itemSceneRect(target).center()));
}

void typeText(QQuickWindow *window, const QString &text) {
    for (const QChar ch : text)
        QTest::keyClick(window, ch.toLatin1());
}

bool itemTreeHasText(QQuickItem *from, const QString &text) {
    if (from->property("text").toString() == text)
        return true;
    for (QQuickItem *child : from->childItems())
        if (itemTreeHasText(child, text))
            return true;
    return false;
}

bool windowHasText(QQuickWindow *window, const QString &text) {
    if (itemTreeHasText(window->contentItem(), text))
        return true;
    for (QQuickItem *item : window->findChildren<QQuickItem *>()) {
        if (item->property("text").toString() == text)
            return true;
    }
    return false;
}

bool processHasSocket(const QString &socketPath) {
#ifdef Q_OS_LINUX
    const QByteArray needle = socketPath.toUtf8();
    const QStringList entries = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        bool numeric = false;
        entry.toLong(&numeric);
        if (!numeric)
            continue;
        QFile file(QStringLiteral("/proc/") + entry + QStringLiteral("/cmdline"));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        if (file.readAll().contains(needle))
            return true;
    }
#else
    Q_UNUSED(socketPath);
#endif
    return false;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeFilePicker : public FilePicker {
public:
    QString nextOpenPath;
    QString nextSavePath;
    int openCalls = 0;
    int saveCalls = 0;
    QString lastOpenTitle;

    void openFile(const QString &title, const QString &) override {
        ++openCalls;
        lastOpenTitle = title;
        if (!nextOpenPath.isEmpty())
            emit openChosen(nextOpenPath);
        else
            emit cancelled();
    }
    void saveFile(const QString &, const QString &, const QString &) override {
        ++saveCalls;
        if (!nextSavePath.isEmpty())
            emit saveChosen(nextSavePath);
        else
            emit cancelled();
    }
};

struct CliResult {
    bool started = false;
    int exitCode = -1;
    QString out;
    QString err;
};

CliResult runBars(const QStringList &arguments) {
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("DISPLAY"));
    env.remove(QStringLiteral("WAYLAND_DISPLAY"));
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    process.setProcessEnvironment(env);
    process.start(QCoreApplication::applicationDirPath() + QStringLiteral("/bars"), arguments);
    CliResult result;
    if (!process.waitForStarted(5000))
        return result;
    result.started = true;
    process.waitForFinished(10000);
    result.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = QString::fromUtf8(process.readAllStandardOutput());
    result.err = QString::fromUtf8(process.readAllStandardError());
    return result;
}

QByteArray canonicalPlan() {
    return QByteArrayLiteral(R"({
  "schema": "bars.structure-plan/v1",
  "title": "Fita na Moqueta",
  "bpm": 125,
  "sections": [
    { "label": "Intro", "kind": "intro", "bars": 4 },
    { "label": "Verso 1", "kind": "verse", "bars": 8, "hint": "Entrar seco no 808, sem ad-lib" },
    { "label": "Refrão", "kind": "chorus", "bars": 8 },
    { "label": "Verso 2", "kind": "verse", "bars": 8 },
    { "label": "Ponte", "kind": "bridge", "bars": 4 },
    { "label": "Outro", "kind": "outro", "bars": 2 }
  ]
})");
}

StructurePlan::Plan planWith(std::initializer_list<StructurePlan::Section> sections) {
    StructurePlan::Plan plan;
    plan.title = QStringLiteral("Teste");
    plan.sections = QVector<StructurePlan::Section>(sections);
    return plan;
}

class TextDocFixture {
public:
    TextDocFixture() : m_component(&m_engine) {
        m_component.setData("import QtQuick\nTextEdit { width: 100; height: 100 }", QUrl());
        m_edit = qobject_cast<QQuickItem *>(m_component.create());
        if (m_edit)
            m_quickDoc = m_edit->findChild<QQuickTextDocument *>();
        if (!m_quickDoc && m_edit)
            m_quickDoc = m_edit->property("textDocument").value<QQuickTextDocument *>();
    }
    ~TextDocFixture() { delete m_edit; }

    bool isValid() const { return m_quickDoc && m_quickDoc->textDocument(); }
    QQuickTextDocument *quickDocument() const { return m_quickDoc; }
    QTextDocument *document() const { return m_quickDoc ? m_quickDoc->textDocument() : nullptr; }

private:
    QQmlEngine m_engine;
    QQmlComponent m_component;
    QQuickItem *m_edit = nullptr;
    QQuickTextDocument *m_quickDoc = nullptr;
};

} // namespace

class BarsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        qmlRegisterType<GutterItem>("Bars", 1, 0, "GutterItem");
        registerLyricTextEditType();
    }

    void ptBrSyllablesAndRhymeKeys() {
        // Basic Portuguese word stress & vowel skeletons.
        const auto fechado = Phonetics::analyzeWord(QStringLiteral("fe-CH[á]-do"), 0);
        const auto calado = Phonetics::analyzeWord(QStringLiteral("caL[á]do"), 0);
        const auto extrato = Phonetics::analyzeWord(QStringLiteral("extrato"), 0);
        QCOMPARE(fechado.syllables, 3);
        QCOMPARE(fechado.rhymeKey, QStringLiteral("a-o"));
        QCOMPARE(calado.rhymeKey, QStringLiteral("a-o"));
        QCOMPARE(extrato.rhymeKey, QStringLiteral("a-o"));

        // Hiatus & silent 'u' in qu/gu.
        const auto saida = Phonetics::analyzeWord(QStringLiteral("saída"), 0);
        const auto esquina = Phonetics::analyzeWord(QStringLiteral("esquina"), 0);
        const auto cinza = Phonetics::analyzeWord(QStringLiteral("cinza"), 0);
        QCOMPARE(saida.syllables, 3);
        QCOMPARE(esquina.syllables, 3);
        QCOMPARE(saida.rhymeKey, QStringLiteral("i-a"));
        QCOMPARE(esquina.rhymeKey, QStringLiteral("i-a"));
        QCOMPARE(cinza.rhymeKey, QStringLiteral("i-a"));

        // Proparoxítona/rising glide family.
        const auto predio = Phonetics::analyzeWord(QStringLiteral("prédio"), 0);
        const auto tedio = Phonetics::analyzeWord(QStringLiteral("tédio"), 0);
        const auto serio = Phonetics::analyzeWord(QStringLiteral("sério"), 0);
        QCOMPARE(predio.rhymeKey, tedio.rhymeKey);
        QCOMPARE(tedio.rhymeKey, serio.rhymeKey);

        // Spoken line syllables strip ad-libs and apply sinalefa ("que eu").
        const int syl = Phonetics::countLineSyllables(QStringLiteral("// SEM apagar o que eu trago // (yeah, yeah)"));
        QVERIFY2(syl >= 7 && syl <= 8, qPrintable(QString("Unexpected syllables: %1").arg(syl)));
    }

    void documentAnalysisDetectsBpmKeyAndRhymeFamilies() {
        const QString sample = QStringLiteral(
            "- BPM exato : 125.0 BPM\n"
            "- Tom / Escala : Fá Menor (Fm)\n"
            "[SEÇÃO 2] REFRÃO 1\n"
            "  Grid : | X . X . | X . X . |\n"
            "  Guia : CONta fechada no carro, // nós nem passa recado\n"
            "  Guia : // NAda emprestado no braço, // tudo pago calado\n"
            "  Guia : QUEM desconfia da fita >>>\n"
            "  Guia : tenta ler minha cena, mas perdeu a saída\n");

        const auto analysis = Phonetics::analyzeDocument(sample, 120);
        QCOMPARE(analysis.detectedBpm, 125);
        QCOMPARE(analysis.detectedKey, QStringLiteral("Fm"));
        QCOMPARE(analysis.totalLyricLines, 4);
        QVERIFY(!analysis.families.isEmpty());

        bool foundAO = false;
        bool foundIA = false;
        for (const auto &fam : analysis.families) {
            if (fam.key == QStringLiteral("a-o"))
                foundAO = true;
            if (fam.key == QStringLiteral("i-a"))
                foundIA = true;
        }
        QVERIFY(foundAO);
        QVERIFY(foundIA);
    }

    void rapHighlighterUsesParityFormsHotFamilyDimmedAndSectionAccent() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        TextDocFixture fixture;
        QVERIFY(fixture.isValid());
        QTextDocument *doc = fixture.document();

        const QString text = QStringLiteral(
            "[SEÇÃO 1]\n"
            "Guia : CONta fechada no carro, // nós nem passa recado\n"
            "Guia : // NAda emprestado no braço, // tudo pago calado\n"
            "Guia : tenta ler minha cena, mas perdeu a saída\n"
            "[SEÇÃO 2]\n"
            "Guia : outra linha qualquer\n");
        doc->setPlainText(text);
        const auto analysis = Phonetics::analyzeDocument(text, 125);

        int evenLine = -1, evenColumn = -1;
        int oddLine = -1, oddColumn = -1;
        for (int li = 0; li < analysis.lines.size(); ++li) {
            const auto &la = analysis.lines.at(li);
            if (la.kind != Phonetics::LineKind::Lyric)
                continue;
            for (const auto &token : la.tokens) {
                if (token.colorSlot < 0 || token.length <= 0)
                    continue;
                const int column = token.start + std::min(1, token.length - 1);
                if (token.colorSlot % 2 == 0 && evenLine < 0) {
                    evenLine = li;
                    evenColumn = column;
                } else if (token.colorSlot % 2 == 1 && oddLine < 0) {
                    oddLine = li;
                    oddColumn = column;
                }
            }
        }
        QVERIFY2(evenLine >= 0, "expected an even rhyme family token");
        QVERIFY2(oddLine >= 0, "expected an odd rhyme family token");

        RapHighlighter highlighter(doc, &theme);
        highlighter.setAnalysis(analysis);
        highlighter.setCursorPosition(0, 0);

        const QTextCharFormat evenNormal = formatAt(doc, evenLine, evenColumn);
        QCOMPARE(evenNormal.underlineStyle(), QTextCharFormat::SingleUnderline);
        QVERIFY(qAbs(evenNormal.underlineColor().alphaF() - 0.55) < 0.02);
        QCOMPARE(evenNormal.background().style(), Qt::SolidPattern);
        QVERIFY(qAbs(evenNormal.background().color().alphaF() - 0.055) < 0.02);
        QCOMPARE(evenNormal.fontWeight(), static_cast<int>(QFont::Normal));
        QVERIFY(qAbs(evenNormal.foreground().color().alphaF() - 1.0) < 0.02);

        const QTextCharFormat oddNormal = formatAt(doc, oddLine, oddColumn);
        QCOMPARE(oddNormal.underlineStyle(), QTextCharFormat::DotLine);
        QVERIFY(qAbs(oddNormal.underlineColor().alphaF() - 0.55) < 0.02);
        QCOMPARE(oddNormal.background().style(), Qt::NoBrush);
        QCOMPARE(oddNormal.fontWeight(), static_cast<int>(QFont::Normal));

        // Cursor word's family is hot: wash .11 (even only) and underline .75.
        highlighter.setCursorPosition(evenLine, evenColumn);
        const QTextCharFormat evenHot = formatAt(doc, evenLine, evenColumn);
        QVERIFY(qAbs(evenHot.background().color().alphaF() - 0.11) < 0.02);
        QVERIFY(qAbs(evenHot.underlineColor().alphaF() - 0.75) < 0.02);

        highlighter.setCursorPosition(oddLine, oddColumn);
        const QTextCharFormat oddHot = formatAt(doc, oddLine, oddColumn);
        QCOMPARE(oddHot.underlineStyle(), QTextCharFormat::DotLine);
        QCOMPARE(oddHot.background().style(), Qt::NoBrush);
        QVERIFY(qAbs(oddHot.underlineColor().alphaF() - 0.75) < 0.02);

        // Dimmed stencil split uses ink72 word colour while keeping the marks.
        highlighter.setCursorPosition(0, 0);
        highlighter.setDimmed(true);
        const QTextCharFormat evenDimmed = formatAt(doc, evenLine, evenColumn);
        QVERIFY(qAbs(evenDimmed.foreground().color().alphaF() - 0.72) < 0.02);
        QVERIFY(qAbs(evenDimmed.background().color().alphaF() - 0.055) < 0.02);
        QVERIFY(qAbs(evenDimmed.underlineColor().alphaF() - 0.55) < 0.02);
        highlighter.setDimmed(false);

        // Section containing the cursor line is accent; other sections are ink72.
        highlighter.setCursorPosition(1, 0);
        const QTextCharFormat activeSection = formatAt(doc, 0, 0);
        QCOMPARE(activeSection.foreground().color(), theme.accent());
        QCOMPARE(activeSection.background().style(), Qt::NoBrush);
        QVERIFY(qAbs(activeSection.fontPointSize() - 7.9) < 0.05);
        QCOMPARE(activeSection.fontWeight(), 600);
        QVERIFY(qAbs(activeSection.fontLetterSpacing() - 118.0) < 0.5);

        const QTextCharFormat inactiveSection = formatAt(doc, 4, 0);
        QCOMPARE(inactiveSection.foreground().color().rgb(), theme.foreground().rgb());
        QVERIFY(qAbs(inactiveSection.foreground().color().alphaF() - 0.72) < 0.02);
        QCOMPARE(inactiveSection.fontWeight(), 600);
        QVERIFY(qAbs(inactiveSection.fontPointSize() - 7.9) < 0.05);
        QVERIFY(qAbs(inactiveSection.fontLetterSpacing() - 118.0) < 0.5);

        // Clean mode keeps no formats.
        highlighter.setMode(RapHighlighter::CleanMode);
        const QTextCharFormat clean = formatAt(doc, evenLine, evenColumn);
        QCOMPARE(clean.underlineStyle(), QTextCharFormat::NoUnderline);
        QCOMPARE(clean.background().style(), Qt::NoBrush);
    }

    void rapHighlighterSkipsRedundantCursorRehighlights() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        TextDocFixture fixture;
        QVERIFY(fixture.isValid());
        QTextDocument *doc = fixture.document();

        const QString text = QStringLiteral(
            "fechado saida carro\n"
            "gelado rotina vidro\n"
            "calado esquina livro\n");
        doc->setPlainText(text);
        const auto analysis = Phonetics::analyzeDocument(text, 125);

        int targetLine = -1;
        const Phonetics::WordToken *tokenA = nullptr;
        const Phonetics::WordToken *tokenB = nullptr;
        for (int li = 0; li < analysis.lines.size(); ++li) {
            const auto &la = analysis.lines.at(li);
            if (la.kind != Phonetics::LineKind::Lyric)
                continue;
            const Phonetics::WordToken *first = nullptr;
            for (const auto &tok : la.tokens) {
                if (tok.colorSlot < 0 || tok.length <= 1)
                    continue;
                if (!first) {
                    first = &tok;
                } else if (tok.colorSlot != first->colorSlot) {
                    targetLine = li;
                    tokenA = first;
                    tokenB = &tok;
                    break;
                }
            }
            if (targetLine >= 0)
                break;
        }
        QVERIFY2(targetLine >= 0, "expected one lyric line with two hot-slot families");

        RapHighlighter highlighter(doc, &theme);
        highlighter.setAnalysis(analysis);
        highlighter.setCursorPosition(targetLine, tokenA->start + 1);
        const int baseCount = highlighter.rehighlightCount();
        QVERIFY(baseCount >= 1);

        // Moving inside the same word keeps the same hot slot: no redraw.
        highlighter.setCursorPosition(targetLine, tokenA->start + tokenA->length - 1);
        QCOMPARE(highlighter.rehighlightCount(), baseCount);
        highlighter.setCursorPosition(targetLine, tokenA->start);
        QCOMPARE(highlighter.rehighlightCount(), baseCount);
        // Repeating the exact same line/column is also a no-op.
        highlighter.setCursorPosition(targetLine, tokenA->start);
        QCOMPARE(highlighter.rehighlightCount(), baseCount);
        // Moving to another word with a different hot slot redraws once.
        highlighter.setCursorPosition(targetLine, tokenB->start + 1);
        QCOMPARE(highlighter.rehighlightCount(), baseCount + 1);
        // Changing line always redraws, even at the same column.
        highlighter.setCursorPosition(targetLine == 0 ? 1 : 0, tokenB->start + 1);
        QCOMPARE(highlighter.rehighlightCount(), baseCount + 2);
    }

    void gutterDrawsSyllableCountsTickAndEmptyLines() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        TextDocFixture fixture;
        QVERIFY(fixture.isValid());
        QTextDocument *doc = fixture.document();
        doc->setPlainText(QStringLiteral("primeira linha\n\nterceira linha"));

        QVariantList metrics;
        metrics << QVariantMap{{QStringLiteral("syllables"), 12}, {QStringLiteral("density"), 2}};
        metrics << QVariantMap{{QStringLiteral("syllables"), 0}, {QStringLiteral("density"), 0}};
        metrics << QVariantMap{{QStringLiteral("syllables"), 13}, {QStringLiteral("density"), 3}};

        GutterItem gutter;
        gutter.setDocument(fixture.quickDocument());
        gutter.setThemeObject(&theme);
        gutter.setLineMetrics(metrics);
        gutter.setFontSize(19);
        gutter.setLineHeight(34);
        gutter.setTopPadding(0);
        gutter.setContentY(0);
        gutter.setCursorLine(0);
        gutter.setWidth(30);
        gutter.setHeight(220);

        auto rowRect = [&](int line, qreal *top, qreal *height) {
            const QTextBlock block = doc->findBlockByNumber(line);
            const QRectF br = doc->documentLayout()->blockBoundingRect(block);
            if (br.height() > 0.5) {
                *top = br.top();
                *height = br.height();
            } else {
                *top = line * 34.0;
                *height = 34.0;
            }
        };
        auto render = [&]() {
            QImage image(30, 220, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            gutter.paint(&painter);
            painter.end();
            return image;
        };
        auto hasInk = [](const QImage &image, int x0, int y0, int x1, int y1) {
            const int left = std::max(0, x0);
            const int top = std::max(0, y0);
            const int right = std::min(image.width(), x1);
            const int bottom = std::min(image.height(), y1);
            for (int y = top; y < bottom; ++y)
                for (int x = left; x < right; ++x)
                    if (image.pixelColor(x, y).alpha() > 0)
                        return true;
            return false;
        };

        qreal top0 = 0, height0 = 0, top1 = 0, height1 = 0, top2 = 0, height2 = 0;
        rowRect(0, &top0, &height0);
        rowRect(1, &top1, &height1);
        rowRect(2, &top2, &height2);

        // Cursor on line 0: right-aligned count on lines 0 and 2, empty line 1 blank.
        const QImage image0 = render();
        QVERIFY(hasInk(image0, 8, int(top0), 30, int(top0 + height0)));
        QVERIFY(!hasInk(image0, 0, int(top1), 30, int(top1 + height1)));
        QVERIFY(hasInk(image0, 8, int(top2), 30, int(top2 + height2)));
        // Accent tick at the outer (left) edge of the cursor block.
        QVERIFY(hasInk(image0, 0, int(top0), 2, int(top0 + height0)));

        // Cursor on the empty line: no count, but the accent tick is still drawn there.
        gutter.setCursorLine(1);
        const QImage image1 = render();
        QVERIFY(!hasInk(image1, 4, int(top1), 30, int(top1 + height1)));
        QVERIFY(hasInk(image1, 0, int(top1), 2, int(top1 + height1)));
        QVERIFY(!hasInk(image1, 0, int(top0), 2, int(top0 + height0)));

        // RTL mirrors the tick to the outer (right) edge and aligns the count to the text side.
        gutter.setCursorLine(0);
        gutter.setRightToLeft(true);
        const QImage imageRtl = render();
        QVERIFY(hasInk(imageRtl, 28, int(top0), 30, int(top0 + height0)));
        QVERIFY(hasInk(imageRtl, 4, int(top0), 20, int(top0 + height0)));
        QVERIFY(!hasInk(imageRtl, 0, int(top0), 2, int(top0 + height0)));
    }

    void backendZoomUsesNadaLyricScale() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        QCOMPARE(backend.fontSize(), 19);
        for (int i = 0; i < 40; ++i)
            backend.zoomIn();
        QCOMPARE(backend.fontSize(), 32);
        for (int i = 0; i < 40; ++i)
            backend.zoomOut();
        QCOMPARE(backend.fontSize(), 14);
        backend.resetZoom();
        QCOMPARE(backend.fontSize(), 19);
    }

    void nadaQmlLeavesLoadWithoutWarnings() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        const QStringList files{
            QStringLiteral("NadaTokens.qml"),
            QStringLiteral("NadaStatusLine.qml"),
            QStringLiteral("NadaBpmPopover.qml"),
            QStringLiteral("NadaMapPanel.qml"),
            QStringLiteral("NadaInspector.qml"),
            QStringLiteral("NadaTransportPanel.qml"),
            QStringLiteral("NadaStencilPane.qml"),
            QStringLiteral("NadaHelpOverlay.qml"),
            QStringLiteral("NadaConfirmDialog.qml"),
        };
        for (const QString &name : files) {
            QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/") + name));
            QVERIFY2(!component.isError(), qPrintable(name + ": " + component.errorString()));
            QScopedPointer<QObject> object;
            if (name == QLatin1String("NadaTransportPanel.qml")) {
                object.reset(component.createWithInitialProperties(
                    {{QStringLiteral("ytPlayer"), QVariant::fromValue(static_cast<QObject *>(backend.player()))}}));
            } else {
                object.reset(component.create());
            }
            QVERIFY2(object, qPrintable(name + ": " + component.errorString()));
            if (name == QLatin1String("NadaHelpOverlay.qml")) {
                QCOMPARE(object->objectName(), QStringLiteral("help"));
                QVariant returned;
                QMetaObject::invokeMethod(object.data(), "rows", Q_RETURN_ARG(QVariant, returned));
                const QVariantList rows = returned.toList();
                QCOMPARE(rows.size(), 26);
                QCOMPARE(rows.first().toMap().value(QStringLiteral("group")).toString(),
                         QStringLiteral("File"));
            } else if (name == QLatin1String("NadaTransportPanel.qml")) {
                QCOMPARE(object->objectName(), QStringLiteral("transportStrip"));
                auto *field = object->findChild<QObject *>(QStringLiteral("trackUrlField"));
                QVERIFY(field);
                QCOMPARE(field->property("text").toString(), url);
            }
        }
        QCoreApplication::processEvents();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaTransportPanelControlsPlayer() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/NadaTransportPanel.qml")));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        QQuickItem *strip = qobject_cast<QQuickItem *>(component.createWithInitialProperties(
            {{QStringLiteral("ytPlayer"), QVariant::fromValue(static_cast<QObject *>(backend.player()))}}));
        QVERIFY(strip);

        QQuickWindow window;
        window.resize(1100, 620);
        strip->setParentItem(window.contentItem());
        strip->setX(0);
        strip->setY(500);
        strip->setWidth(1100);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QCoreApplication::processEvents();

        auto *field = item(strip, QStringLiteral("trackUrlField"));
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), url);
        auto *playButton = item(strip, QStringLiteral("playPauseButton"));
        QVERIFY(playButton);
        QCOMPARE(playButton->property("text").toString(), QStringLiteral("Play"));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Pause"));

        auto *seekSlider = item(strip, QStringLiteral("seekSlider"));
        QVERIFY(seekSlider);
        QTRY_VERIFY(seekSlider->isEnabled());
        QVERIFY(seekSlider->width() >= 140);
        const int durationMs = backend.player()->durationMs();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        const QPoint seekPress = seekSlider->mapToScene(
            QPointF(seekSlider->width() * 0.5, seekSlider->height() / 2)).toPoint();
        const QPoint seekMove = seekSlider->mapToScene(
            QPointF(seekSlider->width() * 0.6, seekSlider->height() / 2)).toPoint();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, seekPress);
        QTRY_VERIFY(seekSlider->property("pressed").toBool());
        QTest::mouseMove(&window, seekMove);
        QTRY_VERIFY(strip->property("dragMs").toDouble() > durationMs * 0.20);
        const int dragTargetMs = qRound(strip->property("dragMs").toDouble());
        auto *positionLabel = item(strip, QStringLiteral("positionLabel"));
        QVERIFY(positionLabel);
        const int previewSeconds = dragTargetMs / 1000;
        QTRY_COMPARE(positionLabel->property("text").toString(),
                     QStringLiteral("%1:%2").arg(previewSeconds / 60)
                         .arg(previewSeconds % 60, 2, 10, QLatin1Char('0')));
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, seekMove);
        QTRY_COMPARE(backend.player()->positionMs(), std::clamp(dragTargetMs, 0, durationMs));

        auto *volumeSlider = item(strip, QStringLiteral("volumeSlider"));
        QVERIFY(volumeSlider);
        QVERIFY(volumeSlider->width() >= 70);
        const QPoint volumePress = volumeSlider->mapToScene(
            QPointF(volumeSlider->width() * 0.2, volumeSlider->height() / 2)).toPoint();
        const QPoint volumeMove = volumeSlider->mapToScene(
            QPointF(volumeSlider->width() * 0.6, volumeSlider->height() / 2)).toPoint();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, volumePress);
        QTest::mouseMove(&window, volumeMove);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, volumeMove);
        QTRY_VERIFY(backend.player()->volume() > 0 && backend.player()->volume() < 100);
        auto *loopButton = item(strip, QStringLiteral("loopButton"));
        QVERIFY(loopButton);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(loopButton));
        QTRY_VERIFY(backend.player()->loopEnabled());
        QVERIFY(loopButton->property("checked").toBool());

        const QString urlAfter = field->property("text").toString();
        QCOMPARE(urlAfter, url);
        auto *clearButton = item(strip, QStringLiteral("trackUrlClearButton"));
        QVERIFY(clearButton);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(clearButton));
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_COMPARE(backend.player()->trackUrl(), QString());

        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_VERIFY(!backend.player()->playerError().isEmpty());
        QTRY_COMPARE(qRound(strip->height()), 84);
        auto *errorLabel = item(strip, QStringLiteral("transportError"));
        QVERIFY(errorLabel);
        QVERIFY(errorLabel->isVisible());
        auto *dismiss = item(strip, QStringLiteral("transportErrorDismiss"));
        QVERIFY(dismiss);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(dismiss));
        QTRY_COMPARE(backend.player()->playerError(), QString());
        QTRY_COMPARE(qRound(strip->height()), 56);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        delete strip;
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaOverlayFocusContracts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        QQuickWindow window;
        window.resize(900, 640);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        // Confirm dialog: initial focus Save, Tab cycles, Enter/Esc signal.
        QQmlComponent dialogComponent(&engine, QUrl(QStringLiteral("qrc:/NadaConfirmDialog.qml")));
        QVERIFY2(!dialogComponent.isError(), qPrintable(dialogComponent.errorString()));
        QQuickItem *dialog = qobject_cast<QQuickItem *>(dialogComponent.create());
        QVERIFY(dialog);
        dialog->setParentItem(window.contentItem());
        auto *cancel = item(dialog, QStringLiteral("discardCancel"));
        auto *discard = item(dialog, QStringLiteral("discardDiscard"));
        auto *save = item(dialog, QStringLiteral("discardSave"));
        QVERIFY(cancel && discard && save);
        QTRY_VERIFY(save->hasActiveFocus());
        QSignalSpy accepted(dialog, SIGNAL(accepted()));
        QSignalSpy cancelled(dialog, SIGNAL(cancelled()));
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(cancel->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(discard->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_COMPARE(accepted.count(), 1);
        QTest::keyClick(&window, Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        delete dialog;

        // BPM popover: minus has focus, arrows adjust, Space toggles pulse.
        QQmlComponent popoverComponent(&engine, QUrl(QStringLiteral("qrc:/NadaBpmPopover.qml")));
        QVERIFY2(!popoverComponent.isError(), qPrintable(popoverComponent.errorString()));
        QQuickItem *popover = qobject_cast<QQuickItem *>(popoverComponent.create());
        QVERIFY(popover);
        popover->setParentItem(window.contentItem());
        auto *minus = item(popover, QStringLiteral("bpmPopoverMinus"));
        auto *pulse = item(popover, QStringLiteral("pulseToggle"));
        QVERIFY(minus && pulse);
        QTRY_VERIFY(minus->hasActiveFocus());
        QSignalSpy adjustSpy(popover, SIGNAL(adjust(int)));
        QSignalSpy pulseSpy(popover, SIGNAL(pulseToggled()));
        QTest::keyClick(&window, Qt::Key_Up);
        QTRY_COMPARE(adjustSpy.count(), 1);
        QTest::keyClick(&window, Qt::Key_Down);
        QTRY_COMPARE(adjustSpy.count(), 2);
        pulse->forceActiveFocus();
        QTRY_VERIFY(pulse->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Space);
        QTRY_COMPARE(pulseSpy.count(), 1);
        delete popover;

        // Stencil: opening does not steal focus; clicking the text focuses it; Esc closes.
        QQuickItem editor;
        editor.setParentItem(window.contentItem());
        editor.setWidth(200);
        editor.setHeight(200);
        editor.setFocus(true);
        editor.forceActiveFocus();
        QTRY_VERIFY(editor.hasActiveFocus());

        QQmlComponent stencilComponent(&engine, QUrl(QStringLiteral("qrc:/NadaStencilPane.qml")));
        QVERIFY2(!stencilComponent.isError(), qPrintable(stencilComponent.errorString()));
        QQuickItem *stencil = qobject_cast<QQuickItem *>(stencilComponent.create());
        QVERIFY(stencil);
        stencil->setParentItem(window.contentItem());
        QCoreApplication::processEvents();
        QVERIFY(editor.hasActiveFocus());
        auto *stencilEdit = item(stencil, QStringLiteral("stencilEdit"));
        QVERIFY(stencilEdit);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(stencilEdit));
        QTRY_VERIFY(stencilEdit->hasActiveFocus());
        QSignalSpy escapeSpy(stencil, SIGNAL(escapeRequested()));
        QTest::keyClick(&window, Qt::Key_Escape);
        QTRY_COMPARE(escapeSpy.count(), 1);
        delete stencil;

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaStatusLineAndMapPanelInteractions() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        QQuickWindow window;
        window.resize(820, 300);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        QQmlComponent statusComponent(&engine, QUrl(QStringLiteral("qrc:/NadaStatusLine.qml")));
        QVERIFY2(!statusComponent.isError(), qPrintable(statusComponent.errorString()));
        QQuickItem *status = qobject_cast<QQuickItem *>(statusComponent.create());
        QVERIFY(status);
        status->setParentItem(window.contentItem());
        status->setY(0);
        status->setProperty("width", 820);
        status->setProperty("fileName", "fita.txt");
        status->setProperty("dirty", true);
        status->setProperty("hasPlan", true);
        status->setProperty("sectionLabel", "Verso 1");
        status->setProperty("sectionCount", "6/8");
        status->setProperty("excessBars", 2);
        status->setProperty("lineCol", "Ln 1, Col 1");
        status->setProperty("bpmText", "92 BPM");
        status->setProperty("modeText", "Rhymes");
        status->setProperty("showMode", true);
        status->setProperty("hasTrack", true);
        status->setProperty("positionText", "1:24");
        status->setProperty("durationText", "3:07");
        status->setProperty("seekRatio", 0.45);
        status->setProperty("seekEnabled", true);
        status->setProperty("pulseRunning", true);
        status->setProperty("currentBeat", 2);
        status->setProperty("savedFlash", true);
        QCoreApplication::processEvents();

        auto *fileName = item(status, QStringLiteral("nadaFileName"));
        auto *sectionCount = item(status, QStringLiteral("nadaSectionCount"));
        auto *bpm = item(status, QStringLiteral("nadaBpmChip"));
        auto *play = item(status, QStringLiteral("nadaPlayState"));
        auto *time = item(status, QStringLiteral("nadaTime"));
        QVERIFY(fileName && sectionCount && bpm && play && time);
        waitForLaidOutItem(bpm, status);
        waitForLaidOutItem(play, status);
        waitForLaidOutItem(time, status);
        QTRY_VERIFY(!itemSceneRect(bpm).intersects(itemSceneRect(play))
                    && !itemSceneRect(bpm).intersects(itemSceneRect(time))
                    && !itemSceneRect(play).intersects(itemSceneRect(time)));
        QVERIFY(fileName->property("text").toString().startsWith(QStringLiteral("fita.txt")));
        QVERIFY(fileName->property("text").toString().contains(QStringLiteral("●")));
        QCOMPARE(sectionCount->property("text").toString(), QStringLiteral("6/8 bars +2"));
        QVERIFY(time->property("text").toString().contains(QStringLiteral("1:24")));
        QVERIFY(time->property("text").toString().contains(QStringLiteral("3:07")));

        QSignalSpy seekPressed(status, SIGNAL(seekPressed(double)));
        QSignalSpy seekMoved(status, SIGNAL(seekMoved(double)));
        QSignalSpy seekReleased(status, SIGNAL(seekReleased(double)));
        QVERIFY(seekPressed.isValid() && seekMoved.isValid() && seekReleased.isValid());
        const QPoint pressPoint(205, 6);
        const QPoint movePoint(615, 6);
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, pressPoint);
        QTRY_COMPARE(seekPressed.count(), 1);
        QVERIFY(qAbs(seekPressed.first().first().toDouble() - 0.25) < 0.02);
        QTest::mouseMove(&window, movePoint);
        QTRY_VERIFY(seekMoved.count() >= 1);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, movePoint);
        QTRY_COMPARE(seekReleased.count(), 1);
        QVERIFY(qAbs(seekReleased.first().first().toDouble() - 0.75) < 0.02);

        QSignalSpy bpmSpy(status, SIGNAL(bpmClicked()));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(bpm));
        QTRY_COMPARE(bpmSpy.count(), 1);

        QSignalSpy playSpy(status, SIGNAL(playClicked()));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(play));
        QTRY_COMPARE(playSpy.count(), 1);

        QSignalSpy timeSpy(status, SIGNAL(timeClicked()));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(time));
        QTRY_COMPARE(timeSpy.count(), 1);

        status->setProperty("planErrorText", "bad plan");
        QTRY_VERIFY(item(status, QStringLiteral("errorText"))->isVisible());
        QVERIFY(item(status, QStringLiteral("errorText"))->property("text").toString().contains("bad plan"));
        QVERIFY(!item(status, QStringLiteral("nadaSection"))->isVisible());
        auto *errorDismiss = item(status, QStringLiteral("errorDismissButton"));
        QVERIFY(errorDismiss);
        waitForLaidOutItem(errorDismiss, status);
        QSignalSpy clearPlanSpy(status, SIGNAL(clearPlanError()));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(errorDismiss));
        QTRY_COMPARE(clearPlanSpy.count(), 1);
        status->setProperty("planErrorText", "");

        status->setProperty("playerErrorText", "broken");
        QTRY_VERIFY(item(status, QStringLiteral("nadaTransportError"))->isVisible());
        QVERIFY(!time->isVisible());
        auto *transportErrorDismiss = item(status, QStringLiteral("nadaTransportErrorDismiss"));
        QVERIFY(transportErrorDismiss);
        waitForLaidOutItem(transportErrorDismiss, status);
        QSignalSpy clearPlayerSpy(status, SIGNAL(clearPlayerError()));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(transportErrorDismiss));
        QTRY_COMPARE(clearPlayerSpy.count(), 1);
        status->setProperty("playerErrorText", "");
        delete status;

        // Map panel: active focus, arrow navigation, activation and tab order.
        QVariantList sections;
        sections << QVariantMap{{"label", "Intro"}, {"targetBars", 2}, {"filledBars", 2},
                                {"state", "complete"}, {"active", true}}
                 << QVariantMap{{"label", "Verso"}, {"targetBars", 4}, {"filledBars", 1},
                                {"state", "in_progress"}, {"active", false}};
        QQmlComponent mapComponent(&engine, QUrl(QStringLiteral("qrc:/NadaMapPanel.qml")));
        QVERIFY2(!mapComponent.isError(), qPrintable(mapComponent.errorString()));
        QQuickItem *map = qobject_cast<QQuickItem *>(mapComponent.create());
        QVERIFY(map);
        map->setParentItem(window.contentItem());
        map->setY(100);
        map->setProperty("width", 820);
        map->setProperty("model", sections);
        map->setProperty("activeIndex", 0);
        map->setProperty("hasPlan", true);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(map, "focusActive");
        QList<QQuickItem *> entries = songMapEntries(map);
        QTRY_VERIFY(entries.size() == 2);
        QTRY_VERIFY(entries.at(0)->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Right);
        QTRY_VERIFY(entries.at(1)->hasActiveFocus());
        QSignalSpy activated(map, SIGNAL(sectionActivated(int)));
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_COMPARE(activated.count(), 1);
        QCOMPARE(activated.first().first().toInt(), 1);
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(item(map, QStringLiteral("loadPlanButton"))->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(item(map, QStringLiteral("clearPlanButton"))->hasActiveFocus());
        delete map;

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaInspectorInteractions() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        QQuickWindow window;
        window.resize(820, 560);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        QVariantList families;
        QVariantMap familyEven;
        familyEven.insert("key", "a-o");
        familyEven.insert("display", "Á-O");
        familyEven.insert("count", 6);
        familyEven.insert("words", QStringList{"fechado", "gelado"});
        familyEven.insert("colorSlot", 0);
        QVariantMap familyOdd;
        familyOdd.insert("key", "i-a");
        familyOdd.insert("display", "Í-A");
        familyOdd.insert("count", 3);
        familyOdd.insert("words", QStringList{"saída", "rotina"});
        familyOdd.insert("colorSlot", 1);
        families << familyEven << familyOdd;
        QVariantList bank;
        bank << "calado" << "gelado";

        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/NadaInspector.qml")));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        QQuickItem *inspector = qobject_cast<QQuickItem *>(component.createWithInitialProperties({
            {"syllables", 12}, {"density", 2}, {"densityLabel", "Conversational"},
            {"textureLabel", "Balanced"}, {"plosives", 4}, {"liquids", 6},
            {"focusWord", "gelado"}, {"focusSyllables", 3},
            {"families", QVariant::fromValue(families)},
            {"bank", QVariant::fromValue(bank)},
            {"activeFamily", "Á-O"}
        }));
        QVERIFY(inspector);
        inspector->setParentItem(window.contentItem());
        inspector->setHeight(520);
        QCoreApplication::processEvents();

        QCOMPARE(item(inspector, "activeSyllables")->property("text").toString(), QStringLiteral("12"));
        QCOMPARE(item(inspector, "inspectorDensity")->property("text").toString(),
                 QStringLiteral("Conversational"));
        QCOMPARE(item(inspector, "inspectorFocus")->property("text").toString(),
                 QStringLiteral("Focus: gelado (3 syl)"));
        QList<QQuickItem *> chips = itemsNamed(inspector, QStringLiteral("inspectorChip"));
        QTRY_COMPARE(chips.size(), 2);
        QSignalSpy chosen(inspector, SIGNAL(wordChosen(QString)));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(chips.at(0)));
        QTRY_COMPARE(chosen.count(), 1);
        QCOMPARE(chosen.first().first().toString(), QStringLiteral("calado"));
        QSignalSpy escaped(inspector, SIGNAL(escapeRequested()));
        auto *close = item(inspector, QStringLiteral("inspectorClose"));
        QVERIFY(close);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, itemCenter(close));
        QTRY_COMPARE(escaped.count(), 1);

        delete inspector;
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void backendSavesAtomicallyAndBuildsTraceStencil() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString path = dir.filePath(QStringLiteral("bars.txt"));
        const QString content = QStringLiteral(
            "- BPM exato : 128 BPM\n"
            "[SEÇÃO 2] REFRÃO 1\n"
            "  C09 [EbMaj7 | SEM 808]\n"
            "  Guia : Piso bem pesado, vidro bem fechado\n"
            "  C36 [Fm9 | MUTE TOTAL 1:08.2]\n"
            "  Guia : Tudo no sigilo\n");
        QVERIFY(write(path, content.toUtf8()));

        QVERIFY(backend.openPath(path));
        QCOMPARE(backend.bpm(), 128);
        QCOMPARE(backend.fileName(), QStringLiteral("bars.txt"));
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.totalLyricLines(), 2);

        // Pin current file into the left stencil pane and generate clean trace skeleton.
        backend.pinCurrentAsStencil(true);
        QVERIFY(backend.splitStencil());
        QVERIFY(backend.hasStencil());
        QVERIFY(backend.loadedText().contains(QStringLiteral("[SEÇÃO 2] REFRÃO 1")));
        QVERIFY(backend.loadedText().contains(QStringLiteral("MUTE TOTAL")));

        // Save As via fake picker writes atomically with QSaveFile.
        const QString outPath = dir.filePath(QStringLiteral("traced.txt"));
        picker.nextSavePath = outPath;
        backend.requestSaveAs();
        QCOMPARE(picker.saveCalls, 1);
        QCOMPARE(backend.filePath(), outPath);
        QVERIFY(QFileInfo::exists(outPath));
        QVERIFY(!backend.dirty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString samplePath = dir.filePath(QStringLiteral("verse.txt"));
        QVERIFY(write(samplePath, "Piso bem pesado, vidro bem fechado\nClima tá gelado, plano já traçado\n"
                                  "Canta alto no refrão\nSegura o tom no refrão"));
        QVERIFY(write(samplePath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Teste de Mapa",
                          "sections":[{"label":"Verso","kind":"verse","bars":3},
                                      {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(samplePath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        QVERIFY(status->isVisible());
        QVERIFY(!item(window->contentItem(), "errorBanner"));
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(window->property("activeOverlay").toString(), QString());

        auto *hairline = item(status, "nadaPlanHairline");
        QVERIFY(hairline);
        QTRY_VERIFY(hairline->isVisible());
        auto *sectionLabel = item(status, "nadaSection");
        QVERIFY(sectionLabel);
        QTRY_VERIFY(sectionLabel->isVisible());
        QCOMPARE(sectionLabel->property("text").toString(), QStringLiteral("Verso"));

        // Ctrl+M summons the song map with one entry per section and live progress.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        auto *map = item(window->contentItem(), "nadaMapPanel");
        QVERIFY(map);
        QTRY_VERIFY(map->isVisible());
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        QList<QQuickItem *> entries = songMapEntries(window->contentItem());
        QCOMPARE(entries.at(0)->property("entryLabel").toString(), QStringLiteral("Verso"));
        QCOMPARE(entries.at(0)->property("targetBars").toInt(), 3);
        QCOMPARE(entries.at(0)->property("filledBars").toInt(), 3);
        QCOMPARE(entries.at(0)->property("stateKey").toString(), QStringLiteral("complete"));
        QCOMPARE(entries.at(0)->property("active").toBool(), true);
        QCOMPARE(item(entries.at(0), "sectionEntryCounts")->property("text").toString(),
                 QStringLiteral("3/3 bars"));
        QCOMPARE(item(entries.at(0), "sectionEntryState")->property("text").toString(),
                 QStringLiteral("Complete"));
        QCOMPARE(entries.at(1)->property("entryLabel").toString(), QStringLiteral("Refrão"));
        QCOMPARE(entries.at(1)->property("targetBars").toInt(), 2);
        QCOMPARE(entries.at(1)->property("filledBars").toInt(), 1);
        QCOMPARE(entries.at(1)->property("stateKey").toString(), QStringLiteral("in_progress"));
        QCOMPARE(entries.at(1)->property("active").toBool(), false);
        QCOMPARE(item(entries.at(1), "sectionEntryCounts")->property("text").toString(),
                 QStringLiteral("1/2 bars"));
        QCOMPARE(item(entries.at(1), "sectionEntryState")->property("text").toString(), QString());
        QVERIFY(!item(entries.at(1), "sectionEntryState")->isVisible());

        // Ctrl+M again closes the map and returns focus to the editor.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!map->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Ctrl+R summons the inspector with live active-line telemetry.
        QVERIFY(!backend.inspectorOpen());
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        auto *inspector = item(window->contentItem(), "inspectorPane");
        QVERIFY(inspector);
        QTRY_VERIFY(inspector->isVisible());
        QTRY_VERIFY(backend.inspectorOpen());
        auto *sylLabel = item(window->contentItem(), "activeSyllables");
        QVERIFY(sylLabel);
        QTRY_COMPARE(sylLabel->property("text").toString(), QString("12"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!backend.inspectorOpen());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Ctrl+P loads through the picker; a broken plan shows a translated
        // error in the bottom line and leaves text, dirty state and map intact.
        const QString brokenPath = dir.filePath(QStringLiteral("broken.bars.json"));
        QVERIFY(write(brokenPath, R"({"schema":"bars.structure-plan/v1","title":"Ruim",
            "sections":[{"label":"Verso","kind":"verse"}]})"));
        const QString textBeforeBroken = editor->property("text").toString();
        const QVariantList mapBeforeBroken = backend.songMap();
        QVERIFY(!backend.dirty());
        picker.nextOpenPath = brokenPath;
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        QTRY_VERIFY(backend.errorMessage().contains(QStringLiteral("broken.bars.json")));
        auto *errorText = item(status, "errorText");
        QVERIFY(errorText);
        QTRY_VERIFY(errorText->isVisible());
        QVERIFY(errorText->property("text").toString().contains(QStringLiteral("broken.bars.json")));
        QVERIFY(errorText->property("text").toString().contains(QStringLiteral("$.sections[0].bars")));
        QCOMPARE(editor->property("text").toString(), textBeforeBroken);
        QCOMPARE(backend.songMap(), mapBeforeBroken);
        QCOMPARE(backend.planTitle(), QStringLiteral("Teste de Mapa"));
        QVERIFY(!backend.dirty());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        auto *errorDismiss = item(status, "errorDismissButton");
        QVERIFY(errorDismiss);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(errorDismiss));
        QTRY_VERIFY(!errorText->isVisible());
        QTRY_VERIFY(backend.errorMessage().isEmpty());

        // Typing another bar refreshes the section progress live.
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("\nNova linha"))));
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY((entries = songMapEntries(window->contentItem())).size() == 2
                    && entries.at(1)->property("filledBars").toInt() == 2);
        QCOMPARE(entries.at(1)->property("stateKey").toString(), QStringLiteral("complete"));
        QCOMPARE(item(entries.at(1), "sectionEntryCounts")->property("text").toString(),
                 QStringLiteral("2/2 bars"));
        QCOMPARE(item(entries.at(1), "sectionEntryState")->property("text").toString(),
                 QStringLiteral("Complete"));

        // Clicking a section jumps the editor cursor to its first bar slot and closes the map.
        QQuickItem *refraoEntry = entries.at(1);
        const QPoint clickPoint = itemCenter(refraoEntry);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, clickPoint);
        QTRY_COMPARE(backend.activeSectionIndex(), 1);
        QCOMPARE(editor->property("cursorPosition").toInt(), backend.sectionStartPosition(1));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Ctrl+H cycles highlight mode and updates the bottom-line mode segment.
        QCOMPARE(backend.highlightMode(), 0);
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier);
        QTRY_COMPARE(backend.highlightMode(), 1);
        auto *modeSegment = item(status, "nadaModeSegment");
        QVERIFY(modeSegment);
        QTRY_VERIFY(modeSegment->isVisible());
        QCOMPARE(modeSegment->property("text").toString(), QStringLiteral("Rhymes"));

        // Ctrl+D opens the stencil pane without moving focus from the editor.
        QVERIFY(!backend.splitStencil());
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        auto *stencil = item(window->contentItem(), "stencilPane");
        QVERIFY(stencil);
        QTRY_VERIFY(stencil->isVisible());
        QTRY_VERIFY(backend.splitStencil());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!backend.splitStencil());
        QTRY_VERIFY(editor->hasActiveFocus());

        // F1 opens the shortcut overlay; Escape closes it cleanly.
        auto *help = item(window->contentItem(), "help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void songMapWindowShowsPlanAndTracksTyping() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("mapa.txt"));
        const QString lyrics = QStringLiteral("[Verso]\num dois\n[Refrão]\ntres");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        const QString planPath = lyricsPath + QStringLiteral(".bars.json");
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Mapa",
            "sections":[{"label":"Verso","kind":"verse","bars":2},
                        {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        QList<QQuickItem *> entries = songMapEntries(window->contentItem());
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        const QString beforeClear = editor->property("text").toString();
        const QString beforeClearPath = backend.filePath();

        // Clear plan returns to the empty state without touching the lyrics or closing the panel.
        auto *clearButton = item(window->contentItem(), "clearPlanButton");
        QVERIFY(clearButton);
        QVERIFY(clearButton->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(clearButton));
        QTRY_VERIFY(!backend.hasPlan());
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        auto *emptyLabel = item(window->contentItem(), "songMapEmpty");
        QVERIFY(emptyLabel);
        QTRY_VERIFY(emptyLabel->isVisible());
        QCOMPARE(editor->property("text").toString(), beforeClear);
        QCOMPARE(backend.filePath(), beforeClearPath);
        QVERIFY(QFileInfo::exists(planPath));

        // The visible load action replaces the plan through the existing picker.
        auto *loadButton = item(window->contentItem(), "loadPlanButton");
        QVERIFY(loadButton);
        picker.nextOpenPath = planPath;
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(loadButton));
        QTRY_VERIFY(backend.hasPlan());
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY((entries = songMapEntries(window->contentItem())).size() == 2);
        QVERIFY(!emptyLabel->isVisible());

        // Typing updates progress without saving or reopening.
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("\nquatro"))));
        QTRY_VERIFY((entries = songMapEntries(window->contentItem())).size() == 2
                    && entries.at(1)->property("filledBars").toInt() == 2);
        QCOMPARE(entries.at(1)->property("stateKey").toString(), QStringLiteral("complete"));
        QCOMPARE(editor->property("text").toString(), beforeClear + QStringLiteral("\nquatro"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void songMapWindowJumpsToSectionAndShowsErrors() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("jumps.txt"));
        const QString lyrics = QStringLiteral("[Verso]\nprimeira linha\n[Refrão]\nsegunda linha");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Saltos",
                          "sections":[{"label":"Verso","kind":"verse","bars":1},
                                      {"label":"Refrão","kind":"chorus","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QList<QQuickItem *> entries = songMapEntries(window->contentItem());

        // Keyboard activation on a focused section entry jumps, closes the map and focuses the editor.
        QQuickItem *refraoEntry = entries.at(1);
        refraoEntry->forceActiveFocus();
        QTRY_VERIFY(refraoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.activeSectionIndex(), 1);
        QCOMPARE(editor->property("cursorPosition").toInt(), backend.sectionStartPosition(1));
        QCOMPARE(editor->property("cursorPosition").toInt(), lyrics.indexOf(QStringLiteral("[Refrão]")));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // An invalid explicit load keeps the previous plan and the lyric text.
        const QString brokenPath = dir.filePath(QStringLiteral("quebrado.bars.json"));
        QVERIFY(write(brokenPath, R"({"schema":"bars.structure-plan/v1","title":"Quebrado",
            "sections":[{"label":"Verso","kind":"verse","bars":99}]})"));
        const QString textBefore = editor->property("text").toString();
        const QVariantList mapBefore = backend.songMap();
        picker.nextOpenPath = brokenPath;
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        QTRY_VERIFY(backend.errorMessage().contains(QStringLiteral("quebrado.bars.json")));
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *errorText = item(status, "errorText");
        QVERIFY(errorText);
        QTRY_VERIFY(errorText->isVisible());
        QVERIFY(errorText->property("text").toString().contains(QStringLiteral("$.sections[0].bars")));
        QVERIFY(!item(window->contentItem(), "errorBanner"));
        QCOMPARE(editor->property("text").toString(), textBefore);
        QCOMPARE(backend.songMap(), mapBefore);
        QCOMPARE(backend.planTitle(), QStringLiteral("Saltos"));
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void songMapRtlClickAndArrowsUsePlanSections() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("rtl.txt"));
        const QString lyrics = QStringLiteral("[Verso]\nprimeira linha\n[Refrão]\nsegunda linha");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"RTL",
                          "sections":[{"label":"Verso","kind":"verse","bars":1},
                                      {"label":"Refrão","kind":"chorus","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        const Qt::LayoutDirection previousDirection = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(Qt::RightToLeft);
        auto restoreDirection = qScopeGuard([previousDirection] {
            QGuiApplication::setLayoutDirection(previousDirection);
        });

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(window->property("rightToLeft").toBool());
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        QList<QQuickItem *> entries = songMapEntries(window->contentItem());
        QQuickItem *versoEntry = nullptr;
        QQuickItem *refraoEntry = nullptr;
        for (QQuickItem *entry : entries) {
            if (entry->property("planIndex").toInt() == 0)
                versoEntry = entry;
            else if (entry->property("planIndex").toInt() == 1)
                refraoEntry = entry;
        }
        QVERIFY(versoEntry && refraoEntry);
        QCOMPARE(refraoEntry->property("index").toInt(), 0);
        QCOMPARE(refraoEntry->property("planIndex").toInt(), 1);
        // The reversed RTL model puts the first plan section on the right.
        QVERIFY(versoEntry->mapToScene(QPointF(0, 0)).x()
                > refraoEntry->mapToScene(QPointF(0, 0)).x());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(refraoEntry));
        QTRY_COMPARE(backend.activeSectionIndex(), 1);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QCOMPARE(editor->property("cursorPosition").toInt(), backend.sectionStartPosition(1));
        QTRY_VERIFY(editor->hasActiveFocus());

        // In RTL the plan order runs right-to-left: Left advances forward
        // through the plan (pi0 -> pi1) and Right goes back (pi1 -> pi0).
        editor->setProperty("cursorPosition", 0);
        QTRY_COMPARE(backend.activeSectionIndex(), 0);
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY((entries = songMapEntries(window->contentItem())).size() == 2);
        versoEntry = nullptr;
        refraoEntry = nullptr;
        for (QQuickItem *entry : entries) {
            if (entry->property("planIndex").toInt() == 0)
                versoEntry = entry;
            else if (entry->property("planIndex").toInt() == 1)
                refraoEntry = entry;
        }
        QVERIFY(versoEntry && refraoEntry);
        QTRY_VERIFY(versoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_VERIFY(refraoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_VERIFY(versoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_VERIFY(refraoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.activeSectionIndex(), 1);
        QCOMPARE(editor->property("cursorPosition").toInt(), backend.sectionStartPosition(1));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Tab still reaches Load plan and Clear from a focused entry in RTL.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY((entries = songMapEntries(window->contentItem())).size() == 2);
        for (QQuickItem *entry : entries) {
            if (entry->property("planIndex").toInt() == 0)
                versoEntry = entry;
            else if (entry->property("planIndex").toInt() == 1)
                refraoEntry = entry;
        }
        QVERIFY(versoEntry && refraoEntry);
        // Tab walks the entry list in visual order, then Load plan and Clear.
        versoEntry->forceActiveFocus();
        QTRY_VERIFY(versoEntry->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(item(window->contentItem(), "loadPlanButton")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(item(window->contentItem(), "clearPlanButton")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaMapEntryCountsNotClippedAt1240() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("ponte.txt"));
        const QString lyrics = QStringLiteral("[Verso]\nprimeira linha\n[Refrão]\nsegunda linha\n[Ponte]");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Ponte",
                          "sections":[{"label":"Verso","kind":"verse","bars":4},
                                      {"label":"Refrão","kind":"chorus","bars":8},
                                      {"label":"Ponte","kind":"bridge","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_COMPARE(window->width(), 1240);
        QTRY_COMPARE(window->height(), 780);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 3);
        QQuickItem *ponte = nullptr;
        for (QQuickItem *entry : songMapEntries(window->contentItem())) {
            if (entry->property("entryLabel").toString() == QStringLiteral("Ponte"))
                ponte = entry;
        }
        QVERIFY(ponte);
        QTRY_VERIFY(ponte->width() >= 132.0);
        auto *counts = item(ponte, "sectionEntryCounts");
        auto *state = item(ponte, "sectionEntryState");
        auto *label = item(ponte, "sectionEntryLabel");
        QVERIFY(counts && state && label);
        QTRY_VERIFY(counts->isVisible() && counts->width() > 0);
        QCOMPARE(counts->property("text").toString(), QStringLiteral("0/1 bars"));
        QTRY_VERIFY(state->isVisible() && state->width() > 0);
        QVERIFY(!state->property("text").toString().isEmpty());

        auto sceneRect = [](QQuickItem *item) {
            return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        };
        const QRectF entryRect = sceneRect(ponte);
        for (QQuickItem *part : {counts, state}) {
            const QRectF rect = sceneRect(part);
            QVERIFY2(!part->property("truncated").toBool(),
                     qPrintable(part->objectName()));
            QVERIFY2(part->width() + 0.5 >= part->implicitWidth(),
                     qPrintable(part->objectName()));
            QVERIFY2(rect.right() <= entryRect.right() + 0.5,
                     qPrintable(part->objectName()));
            QVERIFY2(rect.bottom() <= entryRect.bottom() + 0.5,
                     qPrintable(part->objectName()));
        }
        QVERIFY2(sceneRect(label).right() <= sceneRect(counts).left() + 0.5,
                 "entry label must not overlap the counts");

        // Every visible entry keeps its counts and state inside its own rect.
        for (QQuickItem *entry : songMapEntries(window->contentItem())) {
            const QRectF er = sceneRect(entry);
            for (const QString &name : {QStringLiteral("sectionEntryCounts"),
                                        QStringLiteral("sectionEntryState"),
                                        QStringLiteral("sectionEntryExcess")}) {
                auto *part = item(entry, name);
                if (part && part->isVisible()) {
                    QVERIFY2(sceneRect(part).right() <= er.right() + 0.5,
                             qPrintable(part->objectName()));
                    QVERIFY2(!part->property("truncated").toBool(),
                             qPrintable(part->objectName()));
                }
            }
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaMapHomeEndNavigation() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("homeend.txt"));
        const QString lyrics = QStringLiteral("[Intro]\nlinha zero\n[Verso]\nlinha um\n[Refrão]\nlinha dois");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"HomeEnd",
                          "sections":[{"label":"Intro","kind":"intro","bars":2},
                                      {"label":"Verso","kind":"verse","bars":4},
                                      {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto entryForPlan = [&](int planIndex) -> QQuickItem * {
            for (QQuickItem *entry : songMapEntries(window->contentItem())) {
                if (entry->property("planIndex").toInt() == planIndex)
                    return entry;
            }
            return nullptr;
        };
        auto *first = entryForPlan(0);
        auto *middle = entryForPlan(1);
        auto *last = entryForPlan(2);
        QVERIFY(first && middle && last);

        // LTR: Home/End move to the first/last visual entries (plan 0 / plan 2).
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 3);
        QTRY_VERIFY(first->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(last->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY(first->hasActiveFocus());
        // Home/End on the Load/Clear text hits also jump into the entry list.
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(last->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(item(window->contentItem(), "loadPlanButton")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(last->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(item(window->contentItem(), "loadPlanButton")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(item(window->contentItem(), "clearPlanButton")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY(first->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // RTL: the display model is reversed, so reading-order Home is the
        // rightmost plan-0 entry and End is the leftmost plan-2 entry.
        const Qt::LayoutDirection previousDirection = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(Qt::RightToLeft);
        auto restoreDirection = qScopeGuard([previousDirection] {
            QGuiApplication::setLayoutDirection(previousDirection);
        });
        QQmlApplicationEngine rtlEngine;
        QStringList rtlWarnings;
        connect(&rtlEngine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                rtlWarnings << error.toString();
        });
        rtlEngine.rootContext()->setContextProperty("translator", &translator);
        rtlEngine.rootContext()->setContextProperty("theme", &theme);
        rtlEngine.rootContext()->setContextProperty("backend", &backend);
        rtlEngine.rootContext()->setContextProperty("ytPlayer", backend.player());
        rtlEngine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!rtlEngine.rootObjects().isEmpty());
        auto *rtlWindow = qobject_cast<QQuickWindow *>(rtlEngine.rootObjects().first());
        QVERIFY(rtlWindow);
        QVERIFY(QTest::qWaitForWindowExposed(rtlWindow));
        rtlWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(rtlWindow));
        QVERIFY(rtlWindow->property("rightToLeft").toBool());

        auto rtlEntryForPlan = [&](int planIndex) -> QQuickItem * {
            for (QQuickItem *entry : songMapEntries(rtlWindow->contentItem())) {
                if (entry->property("planIndex").toInt() == planIndex)
                    return entry;
            }
            return nullptr;
        };
        auto *rtlFirst = rtlEntryForPlan(0);
        auto *rtlLast = rtlEntryForPlan(2);
        QVERIFY(rtlFirst && rtlLast);
        QVERIFY(rtlFirst->mapToScene(QPointF(0, 0)).x()
                > rtlLast->mapToScene(QPointF(0, 0)).x());
        QTest::keyClick(rtlWindow, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(rtlWindow->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(rtlWindow->contentItem()).size() == 3);
        QTRY_VERIFY(rtlFirst->hasActiveFocus());
        QTest::keyClick(rtlWindow, Qt::Key_End);
        QTRY_VERIFY(rtlLast->hasActiveFocus());
        QTest::keyClick(rtlWindow, Qt::Key_Home);
        QTRY_VERIFY(rtlFirst->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QVERIFY2(rtlWarnings.isEmpty(), qPrintable(rtlWarnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowCtrlMFocusesSongMapAndEscapeReturnsToEditor() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("teclado.txt"));
        const QString lyrics = QStringLiteral("cabecalho\n[Verso]\nprimeira linha\n[Refrão]\nsegunda linha");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Teclado",
                          "sections":[{"label":"Verso","kind":"verse","bars":1},
                                      {"label":"Refrão","kind":"chorus","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        QList<QQuickItem *> entries = songMapEntries(window->contentItem());
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        const QString textBefore = editor->property("text").toString();
        QTRY_VERIFY(!backend.dirty());

        // With no active section, Ctrl+M opens the map and focuses the first entry.
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(backend.activeSectionIndex(), -1);
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(entries.at(0)->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // With an active section, Ctrl+M focuses its entry and Return activates it.
        const int end = editor->property("length").toInt();
        editor->setProperty("cursorPosition", end);
        QTRY_COMPARE(backend.activeSectionIndex(), 1);
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        entries = songMapEntries(window->contentItem());
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(entries.at(1)->hasActiveFocus());
        const int expectedStart = backend.sectionStartPosition(1);
        QVERIFY(expectedStart >= 0);
        QVERIFY(editor->property("cursorPosition").toInt() != expectedStart);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(editor->property("cursorPosition").toInt(), expectedStart);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(backend.activeSectionIndex(), 1);
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());

        // Escape also closes the map and returns focus to the editor.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        entries = songMapEntries(window->contentItem());
        QTRY_VERIFY(entries.at(1)->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowShowsStripAndControlsPlayback() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("beat.txt"));
        const QString lyrics = QStringLiteral("linha um\nlinha dois\nlinha tres");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Beat\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":3}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *strip = item(window->contentItem(), "transportStrip");
        QVERIFY(strip);
        QVERIFY(!strip->isVisible());
        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), url);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *playState = item(status, "nadaPlayState");
        auto *time = item(status, "nadaTime");
        QVERIFY(playState && time);
        QTRY_VERIFY(playState->isVisible());
        QTRY_VERIFY(time->isVisible());
        QVERIFY(time->property("text").toString().contains(QStringLiteral("--:--")));
        QTest::qWait(150);
        QVERIFY(!QFileInfo::exists(argvLog));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        const QString fileBefore = backend.filePath();
        QCOMPARE(editor->property("text").toString(), lyrics);
        QVERIFY(!backend.dirty());

        // Ctrl+L summons the transport and focuses the selected URL field.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(strip->isVisible());
        QTRY_VERIFY(field->hasActiveFocus());
        QTRY_COMPARE(field->property("selectedText").toString(), url);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        auto *playButton = item(window->contentItem(), "playPauseButton");
        QVERIFY(playButton);
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Pause"));
        auto *durationLabel = item(window->contentItem(), "durationLabel");
        QVERIFY(durationLabel);
        QTRY_COMPARE(durationLabel->property("text").toString(), QStringLiteral("3:00"));
        auto *positionLabel = item(window->contentItem(), "positionLabel");
        QVERIFY(positionLabel);
        QTRY_VERIFY_WITH_TIMEOUT(positionLabel->property("text").toString() != QStringLiteral("0:00"), 4000);
        auto *seekSlider = item(window->contentItem(), "seekSlider");
        QVERIFY(seekSlider);
        QTRY_VERIFY(seekSlider->isEnabled());

        // Reopen transport to check the live controls while playing.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(strip->isVisible());
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(playButton->property("text").toString(), QStringLiteral("Pause"));
        QCOMPARE(durationLabel->property("text").toString(), QStringLiteral("3:00"));
        QTRY_VERIFY(positionLabel->property("text").toString() != QStringLiteral("0:00"));
        QTRY_VERIFY(seekSlider->isEnabled());
        QCOMPARE(editor->property("text").toString(), lyrics);
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), fileBefore);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowSeekDragReleaseAndLoop() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString logPath = dir.filePath(QStringLiteral("ipc.log"));
        qputenv("BARS_FAKE_MPV_LOG", logPath.toUtf8());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("drag.txt"));
        QVERIFY(write(lyricsPath, "linha unica\n"));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Drag\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":1}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        auto *strip = item(window->contentItem(), "transportStrip");
        QVERIFY(strip);
        QTRY_VERIFY(strip->isVisible());
        auto *playButton = item(window->contentItem(), "playPauseButton");
        QVERIFY(playButton);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);

        auto *seekSlider = item(window->contentItem(), "seekSlider");
        QVERIFY(seekSlider);
        QTRY_VERIFY(seekSlider->isEnabled());
        const int durationMs = backend.player()->durationMs();
        QCOMPARE(countCommands(logPath, QStringLiteral("seek")), 0);
        // Pause before dragging so the fake stops ticking and the post-release
        // position assertion has no timing window.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        QTRY_VERIFY(hasSetProperty(loggedCommands(logPath), QStringLiteral("pause"), QJsonValue(true)));
        const QPoint pressPoint =
            seekSlider->mapToScene(QPointF(seekSlider->width() * 0.50, seekSlider->height() / 2)).toPoint();
        const QPoint movePoint =
            seekSlider->mapToScene(QPointF(seekSlider->width() * 0.60, seekSlider->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, pressPoint);
        QTRY_VERIFY(seekSlider->property("pressed").toBool());
        QTest::mouseMove(window, movePoint);
        QTRY_VERIFY(strip->property("dragMs").toDouble() > durationMs * 0.20);
        const int dragTargetMs = qRound(strip->property("dragMs").toDouble());
        const int previewSeconds = dragTargetMs / 1000;
        const QString previewText =
            QStringLiteral("%1:%2").arg(previewSeconds / 60).arg(previewSeconds % 60, 2, 10, QLatin1Char('0'));
        auto *positionLabel = item(window->contentItem(), "positionLabel");
        QVERIFY(positionLabel);
        QTRY_COMPARE(positionLabel->property("text").toString(), previewText);
        QTest::qWait(100);
        QCOMPARE(countCommands(logPath, QStringLiteral("seek")), 0);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, movePoint);
        QTRY_COMPARE(countCommands(logPath, QStringLiteral("seek")), 1);
        const int expectedMs = std::clamp(dragTargetMs, 0, durationMs);
        QVERIFY(hasSeek(loggedCommands(logPath), expectedMs / 1000.0));
        QCOMPARE(backend.player()->positionMs(), expectedMs);
        // The slider value binding stays declarative after the drag.
        const int otherMs = expectedMs > durationMs / 2 ? 1000 : 20000;
        backend.player()->seekToMs(otherMs);
        QTRY_COMPARE(backend.player()->positionMs(), otherMs);
        QTRY_VERIFY(qAbs(seekSlider->property("value").toDouble() - otherMs) <= 1);

        auto *loopButton = item(window->contentItem(), "loopButton");
        QVERIFY(loopButton);
        QVERIFY(loopButton->isVisible());
        const QString stateBeforeLoop = backend.player()->playbackState();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(loopButton));
        QTRY_VERIFY(backend.player()->loopEnabled());
        QTRY_VERIFY(loopButton->property("checked").toBool());
        QCOMPARE(backend.player()->playbackState(), stateBeforeLoop);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(loopButton));
        QTRY_VERIFY(!backend.player()->loopEnabled());
        QTRY_VERIFY(!loopButton->property("checked").toBool());
        QCOMPARE(backend.player()->playbackState(), stateBeforeLoop);

        auto *volumeSlider = item(window->contentItem(), "volumeSlider");
        QVERIFY(volumeSlider);
        QVERIFY(volumeSlider->isVisible());
        QVERIFY(volumeSlider->width() >= 70);
        const QPoint volumePress =
            volumeSlider->mapToScene(QPointF(volumeSlider->width() * 0.20, volumeSlider->height() / 2)).toPoint();
        const QPoint volumeMove =
            volumeSlider->mapToScene(QPointF(volumeSlider->width() * 0.60, volumeSlider->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, volumePress);
        QTest::mouseMove(window, volumeMove);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, volumeMove);
        QTRY_VERIFY(backend.player()->volume() > 0 && backend.player()->volume() < 100);
        QTRY_VERIFY(hasSetProperty(loggedCommands(logPath), QStringLiteral("volume"),
                                  QJsonValue(backend.player()->volume())));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowShowsPlayerErrors() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("errors.txt"));
        const QString lyrics = QStringLiteral("linha um\nlinha dois");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Errors\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":2}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        auto *errorLabel = item(window->contentItem(), "transportError");
        QVERIFY(errorLabel);
        auto *dismiss = item(window->contentItem(), "transportErrorDismiss");
        QVERIFY(dismiss);
        auto *statusError = item(status, "nadaTransportError");
        QVERIFY(statusError);
        QTRY_VERIFY(!backend.dirty());
        const QString textBefore = editor->property("text").toString();
        const QString pathBefore = backend.filePath();

        // (a) Invalid URL typed into the field and submitted with Enter.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(field->hasActiveFocus());
        QTRY_VERIFY(!field->property("selectedText").toString().isEmpty());
        typeText(window, QStringLiteral("notayoutubelink"));
        QCOMPARE(field->property("text").toString(), QStringLiteral("notayoutubelink"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playerError(), QStringLiteral("A YouTube link is required."));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(statusError->isVisible());
        QVERIFY(statusError->property("text").toString().contains(QStringLiteral("A YouTube link is required.")));
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), pathBefore);
        QTRY_VERIFY(editor->hasActiveFocus());
        // Reopen transport: the panel also shows the dismissible error row.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(errorLabel->isVisible());
        QCOMPARE(errorLabel->property("text").toString(), QStringLiteral("A YouTube link is required."));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(dismiss));
        QTRY_VERIFY(!errorLabel->isVisible());
        QCOMPARE(backend.player()->playerError(), QString());
        QTRY_VERIFY(!statusError->isVisible());
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());

        // (b) Missing mpv tool: valid URL is refused, the error names mpv.
        const QString missingTool = dir.filePath(QStringLiteral("missing-mpv"));
        qputenv("BARS_MPV_BIN", missingTool.toUtf8());
        const QString validUrl = QStringLiteral("https://youtu.be/abcdefghijk");
        field->forceActiveFocus();
        QTRY_VERIFY(field->hasActiveFocus());
        field->setProperty("text", validUrl);
        QCOMPARE(field->property("text").toString(), validUrl);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playerError(), QStringLiteral("Playback unavailable: missing mpv."));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(statusError->isVisible());
        QCOMPARE(statusError->property("text").toString(),
                 QStringLiteral("! Playback unavailable: missing mpv."));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(item(status, "nadaTransportErrorDismiss")));
        QTRY_VERIFY(!statusError->isVisible());
        QCOMPARE(backend.player()->playerError(), QString());

        // The editor remains usable after playback errors.
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("\nsegue o jogo"))));
        QTRY_VERIFY(editor->property("text").toString().endsWith(QStringLiteral("segue o jogo")));
        QVERIFY(backend.dirty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowClearActionPlaceholderAndErrorClearing() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("clear.txt"));
        const QString lyrics = QStringLiteral("linha um\nlinha dois");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));
        QCOMPARE(backend.player()->trackUrl(), QString());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        auto *clearButton = item(window->contentItem(), "trackUrlClearButton");
        QVERIFY(clearButton);
        auto *errorLabel = item(window->contentItem(), "transportError");
        QVERIFY(errorLabel);

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(field->isVisible());
        QCOMPARE(field->property("placeholderText").toString(), QString());
        auto *placeholder = item(window->contentItem(), "trackUrlPlaceholder");
        QVERIFY(placeholder);
        QTRY_VERIFY(placeholder->isVisible());
        QCOMPARE(placeholder->property("text").toString(), QStringLiteral("Paste a YouTube link"));
        QTRY_VERIFY(placeholder->width() > 0 && placeholder->height() > 0);
        {
            const QPointF fieldPos = field->mapToScene(QPointF(0, 0));
            const QPointF phPos = placeholder->mapToScene(QPointF(0, 0));
            QVERIFY(phPos.x() >= fieldPos.x() - 0.5);
            QVERIFY(phPos.y() >= fieldPos.y() - 0.5);
            QVERIFY(phPos.y() + placeholder->height() <= fieldPos.y() + field->height() + 0.5);
            QVERIFY(phPos.x() + placeholder->width() <= fieldPos.x() + field->width() + 0.5);
        }
        QVERIFY(!clearButton->isVisible());
        QVERIFY(!errorLabel->isVisible());
        auto clearButtonInsideField = [&]() {
            if (!clearButton->isVisible())
                return false;
            const QPointF clearPos = clearButton->mapToScene(QPointF(0, 0));
            const QPointF fieldPos = field->mapToScene(QPointF(0, 0));
            return clearPos.x() >= fieldPos.x()
                   && clearPos.x() + clearButton->width() <= fieldPos.x() + field->width() + 0.5
                   && clearPos.y() >= fieldPos.y()
                   && clearPos.y() + clearButton->height() <= fieldPos.y() + field->height() + 0.5;
        };

        QTRY_VERIFY(!backend.dirty());
        const QString textBefore = editor->property("text").toString();
        const QString pathBefore = backend.filePath();

        // Invalid text submitted with no track surfaces in the bottom line;
        // the clear action in the panel clears the stale error.
        QTRY_VERIFY(field->hasActiveFocus());
        typeText(window, QStringLiteral("notayoutubelink"));
        QCOMPARE(field->property("text").toString(), QStringLiteral("notayoutubelink"));
        QTRY_VERIFY(!placeholder->isVisible());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playerError(), QStringLiteral("A YouTube link is required."));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(item(status, "nadaTransportError")->isVisible());
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(errorLabel->isVisible());
        QTRY_VERIFY(clearButtonInsideField());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(clearButton));
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_VERIFY(!errorLabel->isVisible());
        QCOMPARE(backend.player()->playerError(), QString());
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);
        QTRY_VERIFY(!clearButton->isVisible());
        QTRY_VERIFY(placeholder->isVisible());
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), pathBefore);

        // Valid playback then clear action: stops, resets position/duration and clears trackUrl.
        const QString validUrl = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        field->forceActiveFocus();
        QTRY_VERIFY(field->hasActiveFocus());
        field->setProperty("text", validUrl);
        QCOMPARE(field->property("text").toString(), validUrl);
        QTRY_VERIFY(!placeholder->isVisible());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);
        QCOMPARE(backend.player()->trackUrl(), validUrl);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(clearButtonInsideField());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(clearButton));
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);
        QCOMPARE(backend.player()->playerError(), QString());
        QVERIFY(!errorLabel->isVisible());
        QCOMPARE(editor->property("text").toString(), textBefore);
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), pathBefore);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaTransportSlidersHomeEnd() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "180000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("sliders.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(backend.player()->playUrl(url));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);
        const int duration = backend.player()->durationMs();
        backend.player()->togglePause();
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        auto *seekSlider = item(window->contentItem(), "seekSlider");
        auto *volumeSlider = item(window->contentItem(), "volumeSlider");
        QVERIFY(seekSlider && volumeSlider);
        QTRY_VERIFY(seekSlider->isEnabled());

        backend.player()->seekToMs(10000);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(backend.player()->positionMs() - 10000) <= 50, 3000);
        QTRY_VERIFY(qAbs(seekSlider->property("value").toDouble() - 10000.0) <= 1.0);
        seekSlider->forceActiveFocus();
        QTRY_VERIFY(seekSlider->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(backend.player()->positionMs() - 11000) <= 150, 3000);
        QTRY_VERIFY(qAbs(seekSlider->property("value").toDouble() - 11000.0) <= 150.0);
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(backend.player()->positionMs() - duration) <= 150, 3000);
        QVERIFY(qAbs(seekSlider->property("value").toDouble()
                     - seekSlider->property("to").toDouble()) <= 1.0);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY_WITH_TIMEOUT(backend.player()->positionMs() == 0, 3000);
        QVERIFY(qAbs(seekSlider->property("value").toDouble()) <= 1.0);
        QVERIFY(seekSlider->isEnabled());

        backend.player()->setVolumePercent(100);
        QTRY_COMPARE(backend.player()->volume(), 100);
        QTRY_VERIFY(qAbs(volumeSlider->property("value").toDouble() - 100.0) <= 1.0);
        volumeSlider->forceActiveFocus();
        QTRY_VERIFY(volumeSlider->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(backend.player()->volume(), 95);
        QTRY_VERIFY(qAbs(volumeSlider->property("value").toDouble() - 95.0) <= 1.0);
        QTest::keyClick(window, Qt::Key_End);
        QTRY_COMPARE(backend.player()->volume(), 100);
        QTRY_VERIFY(qAbs(volumeSlider->property("value").toDouble() - 100.0) <= 1.0);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(backend.player()->volume(), 0);
        QVERIFY(qAbs(volumeSlider->property("value").toDouble()) <= 1.0);

        // Escape from a focused slider still closes the transport.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(item(window->contentItem(), "editor")->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaTransportLayoutFits() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("layout.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        auto *strip = item(window->contentItem(), "transportStrip");
        QVERIFY(strip);
        auto *field = item(strip, "trackUrlField");
        auto *play = item(strip, "playPauseButton");
        auto *seek = item(strip, "seekSlider");
        auto *positionLabel = item(strip, "positionLabel");
        auto *durationLabel = item(strip, "durationLabel");
        auto *loop = item(strip, "loopButton");
        auto *volumeLabel = item(strip, "volumeLabel");
        auto *volume = item(strip, "volumeSlider");
        auto *errorRow = item(strip, "transportErrorRow");
        auto *errorText = item(strip, "transportError");
        auto *errorDismiss = item(strip, "transportErrorDismiss");
        QQuickItem *timeBox = positionLabel ? positionLabel->parentItem()->parentItem() : nullptr;
        QQuickItem *hint = nullptr;
        {
            std::function<QQuickItem *(QQuickItem *)> walk = [&](QQuickItem *node) -> QQuickItem * {
                if (node->property("font").isValid()
                        && node->property("text").toString() == QStringLiteral("Esc closes"))
                    return node;
                for (QQuickItem *child : node->childItems()) {
                    if (QQuickItem *found = walk(child))
                        return found;
                }
                return nullptr;
            };
            hint = walk(strip);
        }
        QVERIFY(field && play && seek && positionLabel && durationLabel && loop
                && volumeLabel && volume && timeBox && hint && errorRow && errorText && errorDismiss);

        auto sceneRect = [](QQuickItem *item) {
            return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        };
        auto checkBounds = [&](const QString &when, qreal expectedHeight) {
            QTRY_COMPARE(qRound(strip->height()), qRound(expectedHeight));
            const QRectF panel = sceneRect(strip);
            QList<QQuickItem *> controls{field, play, seek, timeBox, loop,
                                         volumeLabel, volume, errorText, errorDismiss};
            for (QQuickItem *control : controls) {
                if (!control->isVisible())
                    continue;
                const QRectF rect = sceneRect(control);
                QVERIFY2(rect.left() >= panel.left() - 1.0, qPrintable(when));
                QVERIFY2(rect.right() <= panel.right() + 1.0, qPrintable(when));
                QVERIFY2(rect.top() >= panel.top() - 1.0, qPrintable(when));
                QVERIFY2(rect.bottom() <= panel.bottom() + 1.0, qPrintable(when));
                QVERIFY2(rect.width() > 0 && rect.height() > 0, qPrintable(when));
            }
            QList<QQuickItem *> rowControls{field, play, seek, timeBox, loop, volumeLabel, volume};
            for (int i = 0; i < rowControls.size(); ++i) {
                if (!rowControls.at(i)->isVisible())
                    continue;
                for (int j = i + 1; j < rowControls.size(); ++j) {
                    if (!rowControls.at(j)->isVisible())
                        continue;
                    QVERIFY2(!sceneRect(rowControls.at(i)).intersects(sceneRect(rowControls.at(j))),
                             qPrintable(QStringLiteral("%1: overlap %2/%3")
                                            .arg(when, rowControls.at(i)->objectName(),
                                                 rowControls.at(j)->objectName())));
                }
            }
            QVERIFY2(timeBox->width() >= timeBox->implicitWidth() - 0.5, qPrintable(when));
            const QRectF hintRect = sceneRect(hint);
            QVERIFY2(qAbs(hintRect.right() - (panel.right() - 20)) <= 2.5, qPrintable(when));
        };

        checkBounds(QStringLiteral("1240 wide"), 56);
        QVERIFY(!strip->property("compact").toBool());

        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_VERIFY(!backend.player()->playerError().isEmpty());
        checkBounds(QStringLiteral("1240 wide error"), 84);
        backend.player()->clearError();
        QTRY_COMPARE(qRound(strip->height()), 56);

        window->resize(760, 500);
        QTRY_COMPARE(window->width(), 760);
        QTRY_COMPARE(window->height(), 500);
        QTRY_VERIFY(strip->property("compact").toBool());
        checkBounds(QStringLiteral("760 compact"), 90);
        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_VERIFY(!backend.player()->playerError().isEmpty());
        checkBounds(QStringLiteral("760 compact error"), 118);
        backend.player()->clearError();
        QTRY_COMPARE(qRound(strip->height()), 90);

        // The wide/compact boundary is exactly width < 980.
        window->resize(980, 600);
        QTRY_COMPARE(window->width(), 980);
        QTRY_VERIFY(!strip->property("compact").toBool());
        checkBounds(QStringLiteral("980 wide"), 56);
        window->resize(979, 600);
        QTRY_COMPARE(window->width(), 979);
        QTRY_VERIFY(strip->property("compact").toBool());
        checkBounds(QStringLiteral("979 compact"), 90);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowShortcutsFocusUrlAndTogglePlayback() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("shortcuts.txt"));
        const QString lyrics = QStringLiteral("linha um\nlinha dois");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Keys\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":2}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        auto *playButton = item(window->contentItem(), "playPauseButton");
        QVERIFY(playButton);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(field->hasActiveFocus());
        QTRY_COMPARE(field->property("selectedText").toString(), url);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), url);
        QCOMPARE(editor->property("text").toString(), lyrics);

        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Pause"));
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Play"));

        auto *help = item(window->contentItem(), "help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Ctrl+L")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Open the transport and focus the track URL field")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Ctrl+Shift+Space")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Play or pause the track")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Ctrl+B")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Open BPM controls")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Esc")));
        QTRY_VERIFY(windowHasText(window, QStringLiteral("Close panels and return to the editor")));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transportWindowLoadsWithoutQmlWarnings() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("warnings.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Clean\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":2}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), url);
        auto *playButton = item(window->contentItem(), "playPauseButton");
        QVERIFY(playButton);
        auto *errorLabel = item(window->contentItem(), "transportError");
        QVERIFY(errorLabel);
        auto *dismiss = item(window->contentItem(), "transportErrorDismiss");
        QVERIFY(dismiss);

        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Pause"));
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        QTRY_COMPARE(playButton->property("text").toString(), QStringLiteral("Play"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playButton));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(item(window->contentItem(), "editor")->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(field->hasActiveFocus());
        typeText(window, QStringLiteral("notayoutubelink"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.player()->playerError(), QStringLiteral("A YouTube link is required."));
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *statusError = item(status, "nadaTransportError");
        QTRY_VERIFY(statusError->isVisible());
        QCOMPARE(statusError->property("text").toString(), QStringLiteral("! A YouTube link is required."));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(item(status, "nadaTransportErrorDismiss")));
        QTRY_VERIFY(!statusError->isVisible());
        QTest::qWait(150);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaBottomLineStateMatrix() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("matrix.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString planPath = dir.filePath(QStringLiteral("matrix.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Matrix",
            "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        const QString brokenPlan = dir.filePath(QStringLiteral("broken-matrix.bars.json"));
        QVERIFY(write(brokenPlan, R"({"schema":"bars.structure-plan/v1","title":"Broken",
            "sections":[{"label":"Verso","kind":"verse"}]})"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *fileName = item(status, "nadaFileName");
        auto *hairline = item(status, "nadaPlanHairline");
        auto *sectionLabel = item(status, "nadaSection");
        auto *sectionCount = item(status, "nadaSectionCount");
        auto *lnCol = item(status, "nadaLnCol");
        auto *bpm = item(status, "nadaBpmChip");
        auto *pulseDots = item(status, "nadaPulseDots");
        auto *modeSegment = item(status, "nadaModeSegment");
        auto *playState = item(status, "nadaPlayState");
        auto *time = item(status, "nadaTime");
        auto *transportError = item(status, "nadaTransportError");
        auto *errorText = item(status, "errorText");
        auto *errorDismiss = item(status, "errorDismissButton");
        auto *savedFlash = item(status, "nadaSavedFlash");
        QVERIFY(fileName && hairline && sectionLabel && sectionCount && lnCol && bpm && pulseDots
                && modeSegment && playState && time && transportError && errorText && errorDismiss
                && savedFlash);

        // Row: no plan, no track.
        QVERIFY(fileName->property("text").toString().startsWith(QStringLiteral("matrix.txt")));
        QVERIFY(!hairline->isVisible());
        QVERIFY(!playState->isVisible());
        QVERIFY(!time->isVisible());
        QTRY_VERIFY(lnCol->isVisible());
        QVERIFY(lnCol->property("text").toString().startsWith(QStringLiteral("Ln 1, Col 1")));
        QTRY_VERIFY(bpm->isVisible());
        QVERIFY(bpm->property("text").toString().endsWith(QStringLiteral("BPM")));
        QVERIFY(!pulseDots->isVisible());
        QVERIFY(!modeSegment->isVisible());

        // Row: plan, no track. Plan load never moves focus or opens a surface.
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        QVERIFY(backend.loadPlan(planPath));
        QTRY_VERIFY(hairline->isVisible());
        QVERIFY(sectionLabel->isVisible());
        QVERIFY(sectionCount->isVisible());
        const QVariantMap row = backend.songMap().value(0).toMap();
        QCOMPARE(sectionLabel->property("text").toString(), QStringLiteral("Verso"));
        QVERIFY(sectionCount->property("text").toString().contains(
            QStringLiteral("%1/%2 bars").arg(row.value("filledBars").toInt())
                .arg(row.value("targetBars").toInt())));
        QVERIFY(!playState->isVisible());
        QVERIFY(!time->isVisible());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Row: track idle. Loading a URL never autoplays and never opens a panel.
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);
        QTRY_VERIFY(playState->isVisible());
        QTRY_VERIFY(time->isVisible());
        QCOMPARE(time->property("text").toString(), QStringLiteral("0:00 / --:--"));
        QVERIFY(!status->property("seekEnabled").toBool());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Row: playing and paused via the bottom-line play glyph.
        QTest::qWait(80);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playState));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);
        QTRY_VERIFY(status->property("seekEnabled").toBool());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(playState));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        QCOMPARE(window->property("activeOverlay").toString(), QString());

        // Row: transport error replaces time and clears from the bottom line.
        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_COMPARE(backend.player()->playerError(), QStringLiteral("A YouTube link is required."));
        QTRY_VERIFY(transportError->isVisible());
        QVERIFY(!time->isVisible());
        QCOMPARE(transportError->property("text").toString(),
                 QStringLiteral("! A YouTube link is required."));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          itemCenter(item(status, "nadaTransportErrorDismiss")));
        QTRY_VERIFY(!transportError->isVisible());
        QTRY_VERIFY(time->isVisible());
        QCOMPARE(backend.player()->playerError(), QString());

        // Row: plan/document error replaces section and count in the left group.
        QVERIFY(!backend.loadPlan(brokenPlan));
        QTRY_VERIFY(errorText->isVisible());
        QVERIFY(errorText->property("text").toString().contains(QStringLiteral("$.sections[0].bars")));
        QVERIFY(!sectionLabel->isVisible());
        QVERIFY(!sectionCount->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(errorDismiss));
        QTRY_VERIFY(!errorText->isVisible());
        QTRY_VERIFY(sectionLabel->isVisible());
        QTRY_VERIFY(sectionCount->isVisible());

        // Row: mode != Auto and pulse running.
        backend.cycleHighlightMode();
        QTRY_VERIFY(modeSegment->isVisible());
        QCOMPARE(modeSegment->property("text").toString(), QStringLiteral("Rhymes"));
        backend.cycleHighlightMode();
        QCOMPARE(modeSegment->property("text").toString(), QStringLiteral("Clean"));
        backend.setHighlightMode(0);
        QTRY_VERIFY(!modeSegment->isVisible());
        backend.toggleMetronome();
        QTRY_VERIFY(pulseDots->isVisible());
        backend.toggleMetronome();
        QTRY_VERIFY(!pulseDots->isVisible());

        // Row: saved flash clears the dirty dot and fades away.
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("nova"))));
        QTRY_VERIFY(backend.dirty());
        QTRY_VERIFY(fileName->property("text").toString().contains(QStringLiteral("●")));
        QVERIFY(backend.save());
        QTRY_VERIFY(savedFlash->isVisible());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTRY_VERIFY_WITH_TIMEOUT(!savedFlash->isVisible(), 4000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaOverlayOpenCloseOneAtATimeAndEscOrder() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("overlays.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Overlays",
                          "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *map = item(window->contentItem(), "nadaMapPanel");
        auto *inspector = item(window->contentItem(), "inspectorPane");
        auto *transport = item(window->contentItem(), "transportStrip");
        auto *stencil = item(window->contentItem(), "stencilPane");
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        auto *help = item(window->contentItem(), "help");
        auto *dialog = item(window->contentItem(), "discardDialog");
        QVERIFY(editor && map && inspector && transport && stencil && popover && help && dialog);
        QVERIFY(!map->isVisible() && !inspector->isVisible() && !transport->isVisible()
                && !stencil->isVisible() && !popover->isVisible() && !help->isVisible()
                && !dialog->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        auto onlyVisible = [&](QQuickItem *expected) {
            return map->isVisible() == (expected == map)
                   && inspector->isVisible() == (expected == inspector)
                   && transport->isVisible() == (expected == transport)
                   && stencil->isVisible() == (expected == stencil)
                   && popover->isVisible() == (expected == popover)
                   && help->isVisible() == (expected == help)
                   && dialog->isVisible() == (expected == dialog);
        };

        // Map opens with the active section focused, then switching panels closes it.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(map->isVisible() && onlyVisible(map));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 1);
        QTRY_VERIFY(songMapEntries(window->contentItem()).at(0)->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        QTRY_VERIFY(inspector->isVisible() && onlyVisible(inspector));
        QTRY_VERIFY(backend.inspectorOpen());
        QVERIFY(!backend.splitStencil());

        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        QTRY_VERIFY(stencil->isVisible() && onlyVisible(stencil));
        QTRY_VERIFY(backend.splitStencil());
        QVERIFY(!backend.inspectorOpen());
        QTRY_VERIFY(editor->hasActiveFocus());
        // Escape on the editor closes the stencil and lands in the editor.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!stencil->isVisible());
        QTRY_VERIFY(!backend.splitStencil());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Transport toggles with Ctrl+L and focuses the URL field.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(transport->isVisible() && onlyVisible(transport));
        auto *field = item(window->contentItem(), "trackUrlField");
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Summoning BPM from transport closes transport; Escape closes BPM.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(popover->isVisible() && onlyVisible(popover));
        QTRY_VERIFY(item(popover, "bpmPopoverMinus")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!popover->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Help closes a summoned overlay and is modal/exclusive itself.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible() && onlyVisible(help));
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible() && onlyVisible(help));
        // Modal help makes global shortcuts inert until help itself closes.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_VERIFY(help->isVisible());
        QVERIFY(!map->isVisible() && onlyVisible(help));
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Ctrl+R from the map switches to inspector; Ctrl+M from inspector switches back.
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(map->isVisible() && onlyVisible(map));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // A click in the editor closes map and BPM, but not stencil/inspector.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        QTRY_VERIFY(stencil->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        QTRY_VERIFY(inspector->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // Modal dialog: Esc order and exclusivity, initial focus Save.
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("sujo"))));
        QTRY_VERIFY(backend.dirty());
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible() && onlyVisible(dialog));
        QTRY_VERIFY(item(dialog, "discardSave")->hasActiveFocus());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(window->property("pendingAction").toString(), QString());
        QVERIFY(backend.dirty());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaHelpAndDialogAreModal() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("modal.txt"));
        const QString original = QStringLiteral("linha um\nlinha dois\n");
        QVERIFY(write(lyricsPath, original.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *map = item(window->contentItem(), "nadaMapPanel");
        auto *inspector = item(window->contentItem(), "inspectorPane");
        auto *transport = item(window->contentItem(), "transportStrip");
        auto *stencil = item(window->contentItem(), "stencilPane");
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        auto *help = item(window->contentItem(), "help");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *scrim = item(window->contentItem(), "modalScrim");
        QVERIFY(editor && map && inspector && transport && stencil && popover && help && dialog && scrim);
        QTRY_VERIFY(editor->hasActiveFocus());
        const QString before = editor->property("text").toString();
        QVERIFY(!scrim->isVisible());
        QVERIFY(!help->isVisible() && !dialog->isVisible());

        auto noOverlayVisible = [&]() {
            return !map->isVisible() && !inspector->isVisible() && !transport->isVisible()
                   && !stencil->isVisible() && !popover->isVisible();
        };
        auto clickCorners = [&]() {
            const QList<QPoint> corners{
                QPoint(2, 2), QPoint(window->width() - 3, 2),
                QPoint(2, window->height() - 3), QPoint(window->width() - 3, window->height() - 3)
            };
            for (const QPoint &point : corners)
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        };

        // Help: the scrim blocks clicks and typing from reaching the editor.
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QTRY_VERIFY(scrim->isVisible());
        QVERIFY(scrim->mapToScene(QPointF(0, 0)).x() <= 1.0);
        QVERIFY(scrim->mapToScene(QPointF(0, 0)).y() <= 1.0);
        QVERIFY(qAbs(scrim->width() - window->width()) <= 1.0);
        QVERIFY(qAbs(scrim->height() - window->height()) <= 1.0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        typeText(window, QStringLiteral("z"));
        QCOMPARE(editor->property("text").toString(), before);
        QVERIFY(help->isVisible());
        QVERIFY(!editor->hasActiveFocus());
        clickCorners();
        typeText(window, QStringLiteral("q"));
        QCOMPARE(editor->property("text").toString(), before);
        QVERIFY(help->isVisible());
        QVERIFY(!editor->hasActiveFocus());

        // Help suppresses every global shortcut; F1 / Ctrl+? still close it.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTest::qWait(40);
        QVERIFY(help->isVisible());
        QVERIFY(noOverlayVisible());
        QVERIFY(!dialog->isVisible());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QVERIFY(!backend.metronomeRunning());
        QVERIFY(!window->property("wordWrap").toBool());
        QCOMPARE(backend.fontSize(), 19);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(!scrim->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Question, Qt::ControlModifier);
        QTRY_VERIFY(help->isVisible());
        QTest::keyClick(window, Qt::Key_Question, Qt::ControlModifier);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Dirty guard dialog: same click/shortcut isolation.
        editor->forceActiveFocus();
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("sujo"))));
        QTRY_VERIFY(backend.dirty());
        const QString dirtyText = editor->property("text").toString();
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(scrim->isVisible());
        QTRY_VERIFY(item(dialog, "discardSave")->hasActiveFocus());
        QCOMPARE(window->property("pendingAction").toString(), QStringLiteral("new"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(editor));
        typeText(window, QStringLiteral("xy"));
        QCOMPARE(editor->property("text").toString(), dirtyText);
        QVERIFY(dialog->isVisible());
        QVERIFY(!editor->hasActiveFocus());
        clickCorners();
        typeText(window, QStringLiteral("xy"));
        QCOMPARE(editor->property("text").toString(), dirtyText);
        QVERIFY(dialog->isVisible());
        QVERIFY(!editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Space, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_F1);
        QTest::keyClick(window, Qt::Key_Question, Qt::ControlModifier);
        QTest::qWait(40);
        QVERIFY(dialog->isVisible());
        QVERIFY(noOverlayVisible());
        QVERIFY(!help->isVisible());
        QCOMPARE(window->property("activeOverlay").toString(), QString());
        QCOMPARE(window->property("pendingAction").toString(), QStringLiteral("new"));
        QCOMPARE(backend.fontSize(), 19);
        QVERIFY(!backend.metronomeRunning());
        QVERIFY(!window->property("wordWrap").toBool());
        QCOMPARE(editor->property("text").toString(), dirtyText);

        // Esc always closes the frontmost layer, regardless of focus.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!scrim->isVisible());
        QCOMPARE(window->property("pendingAction").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QVERIFY(backend.dirty());
        QCOMPARE(editor->property("text").toString(), dirtyText);

        // Direct win.handleEscape() while the dialog is open cancels it too.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(item(dialog, "discardSave")->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(window, "handleEscape"));
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(window->property("pendingAction").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        QVERIFY(backend.dirty());

        // Esc from the editor while the dialog is open also reaches the dialog.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(window->property("pendingAction").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Help, BPM and map each close on Esc and return focus to the editor.
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!popover->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!map->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaTypeScaleMatchesSpec() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("scale.txt"));
        const QString lyrics = QStringLiteral(
            "Piso bem pesado, vidro bem fechado\n"
            "Clima tá gelado, plano já traçado\n"
            "Canta alto no refrão\n"
            "Segura o tom no refrão\n");
        QVERIFY(write(lyricsPath, lyrics.toUtf8()));
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Scale\","
                                     "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                     "\"kind\":\"verse\",\"bars\":2}]}").arg(url).toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto findAll = [](QQuickItem *from, const QString &name) { return itemsNamed(from, name); };
        auto hasFont = [](QQuickItem *obj) {
            return obj && obj->property("font").isValid();
        };
        auto findWhere = [&](QQuickItem *root, const std::function<bool(QQuickItem *)> &pred) {
            std::function<QQuickItem *(QQuickItem *)> walk = [&](QQuickItem *node) -> QQuickItem * {
                if (pred(node))
                    return node;
                for (QQuickItem *child : node->childItems()) {
                    if (QQuickItem *found = walk(child))
                        return found;
                }
                return nullptr;
            };
            return root ? walk(root) : nullptr;
        };
        auto byText = [&](QQuickItem *root, const QString &text) {
            return findWhere(root, [&](QQuickItem *o) {
                return hasFont(o) && o->property("text").toString() == text;
            });
        };
        auto byTextStarts = [&](QQuickItem *root, const QString &prefix) {
            return findWhere(root, [&](QQuickItem *o) {
                return hasFont(o) && o->property("text").toString().startsWith(prefix);
            });
        };
        auto expectPx = [&](QQuickItem *obj, int expected, const char *role) {
            QVERIFY2(obj, role);
            QVERIFY2(hasFont(obj), role);
            const int actual = obj->property("font").value<QFont>().pixelSize();
            QVERIFY2(actual == expected,
                     qPrintable(QStringLiteral("%1: expected %2 got %3")
                                    .arg(QString::fromLatin1(role)).arg(expected).arg(actual)));
        };

        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        expectPx(item(status, "nadaFileName"), 10, "nadaFileName");
        expectPx(item(status, "nadaSection"), 11, "nadaSection");
        expectPx(item(status, "nadaLnCol"), 10, "nadaLnCol");
        expectPx(item(status, "nadaSavedFlash"), 10, "nadaSavedFlash");
        expectPx(item(status, "errorText"), 11, "errorText");
        expectPx(item(status, "nadaModeSegment"), 10, "nadaModeSegment");
        auto *bpmLabel = findWhere(item(status, "nadaBpmChip"), [&](QQuickItem *o) {
            return hasFont(o) && o->property("text").toString().endsWith(QStringLiteral("BPM"));
        });
        expectPx(bpmLabel, 10, "bpmLabel");
        auto *countRoot = item(status, "nadaSectionCount");
        QVERIFY(countRoot);
        int countLabelsChecked = 0;
        std::function<void(QQuickItem *)> checkCounts = [&](QQuickItem *node) {
            if (hasFont(node)) {
                expectPx(node, 10, "nadaSectionCount label");
                ++countLabelsChecked;
            }
            for (QQuickItem *child : node->childItems())
                checkCounts(child);
        };
        checkCounts(countRoot);
        QVERIFY(countLabelsChecked >= 1);
        auto *timeRoot = item(status, "nadaTime");
        QVERIFY(timeRoot);
        int timeLabelsChecked = 0;
        std::function<void(QQuickItem *)> checkTime = [&](QQuickItem *node) {
            if (hasFont(node)) {
                expectPx(node, 10, "nadaTime label");
                ++timeLabelsChecked;
            }
            for (QQuickItem *child : node->childItems())
                checkTime(child);
        };
        checkTime(timeRoot);
        QVERIFY(timeLabelsChecked >= 3);

        // Map panel + entries.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        auto *map = item(window->contentItem(), "nadaMapPanel");
        QVERIFY(map);
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 1);
        QQuickItem *entry = songMapEntries(window->contentItem()).at(0);
        expectPx(item(map, "songMapHeading"), 9, "songMapHeading");
        expectPx(item(map, "loadPlanButton"), 11, "loadPlanButton");
        expectPx(item(map, "clearPlanButton"), 11, "clearPlanButton");
        expectPx(item(map, "songMapEmpty"), 12, "songMapEmpty");
        expectPx(byText(map, QStringLiteral("Ctrl+M closes")), 10, "map hint");
        expectPx(item(entry, "sectionEntryLabel"), 12, "sectionEntryLabel");
        expectPx(item(entry, "sectionEntryCounts"), 9, "sectionEntryCounts");
        expectPx(item(entry, "sectionEntryExcess"), 9, "sectionEntryExcess");
        expectPx(item(entry, "sectionEntryState"), 9, "sectionEntryState");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // Inspector labels, chip and footer.
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        auto *inspector = item(window->contentItem(), "inspectorPane");
        QVERIFY(inspector);
        QTRY_VERIFY(itemsNamed(inspector, QStringLiteral("inspectorChip")).size() >= 1);
        expectPx(byText(inspector, QStringLiteral("Inspector")), 9, "inspector micro");
        expectPx(byText(inspector, QStringLiteral("ACTIVE BAR")), 9, "ACTIVE BAR micro");
        expectPx(byText(inspector, QStringLiteral("RHYME FAMILIES")), 9, "RHYME FAMILIES micro");
        expectPx(byTextStarts(inspector, QStringLiteral("PHONETIC BANK")), 9, "PHONETIC BANK micro");
        expectPx(item(inspector, "activeSyllables"), 28, "activeSyllables");
        expectPx(findWhere(inspector, [&](QQuickItem *o) {
                     const QString t = o->property("text").toString();
                     return hasFont(o) && (t.endsWith(QStringLiteral("syllables"))
                                           || t.endsWith(QStringLiteral("syllable")));
                 }), 12, "in-unit syllables");
        expectPx(item(inspector, "inspectorDensity"), 11, "inspectorDensity");
        expectPx(byText(inspector, QStringLiteral("Sparse")), 9, "Sparse caption");
        expectPx(byText(inspector, QStringLiteral("Over bar")), 9, "Over bar caption");
        expectPx(item(inspector, "inspectorTexture"), 11, "inspectorTexture");
        expectPx(byTextStarts(inspector, QStringLiteral("P:")), 10, "P/G mono");
        expectPx(item(inspector, "inspectorFocus"), 11, "inspectorFocus");
        expectPx(byTextStarts(inspector, QStringLiteral("Type two lines")), 11, "families empty");
        auto *families = item(inspector, "inspectorFamilies");
        QVERIFY(families);
        QTRY_VERIFY(byTextStarts(families, QStringLiteral("[")));
        expectPx(byTextStarts(families, QStringLiteral("[")), 11, "family key");
        expectPx(findWhere(families, [&](QQuickItem *o) {
                     const QString t = o->property("text").toString();
                     bool ok = false;
                     return hasFont(o) && !t.isEmpty() && t.toInt(&ok) && ok;
                 }), 10, "family count");
        expectPx(findWhere(families, [&](QQuickItem *o) {
                     return hasFont(o) && o->property("text").toString().contains(QStringLiteral(" · "));
                 }), 11, "family words");
        auto *chip = itemsNamed(inspector, QStringLiteral("inspectorChip")).first();
        expectPx(findWhere(chip, [&](QQuickItem *o) { return hasFont(o); }), 11, "chip label");
        expectPx(byTextStarts(inspector, QStringLiteral("Ctrl+R closes")), 10, "inspector footer");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // Transport.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        auto *transport = item(window->contentItem(), "transportStrip");
        QVERIFY(transport);
        expectPx(item(transport, "trackUrlField"), 11, "trackUrlField");
        expectPx(findWhere(item(transport, "playPauseButton"), [&](QQuickItem *o) { return hasFont(o); }),
                11, "play label");
        expectPx(item(transport, "positionLabel"), 10, "positionLabel");
        expectPx(item(transport, "durationLabel"), 10, "durationLabel");
        expectPx(byText(transport, QStringLiteral("/")), 10, "time slash");
        expectPx(findWhere(item(transport, "loopButton"), [&](QQuickItem *o) { return hasFont(o); }),
                11, "loop label");
        expectPx(item(transport, "volumeLabel"), 9, "volumeLabel");
        expectPx(byText(transport, QStringLiteral("Esc closes")), 10, "transport hint");
        expectPx(item(transport, "transportError"), 11, "transportError");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // BPM popover.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        QVERIFY(popover);
        expectPx(item(popover, "bpmPopoverValue"), 12, "bpmPopoverValue");
        expectPx(findWhere(item(popover, "pulseToggle"), [&](QQuickItem *o) { return hasFont(o); }),
                11, "pulse label");
        expectPx(findWhere(item(popover, "tapTempoButton"), [&](QQuickItem *o) { return hasFont(o); }),
                11, "tap label");
        expectPx(item(popover, "bpmHighlightLabel"), 9, "bpmHighlightLabel");
        expectPx(findWhere(item(popover, "highlightModeButton"), [&](QQuickItem *o) { return hasFont(o); }),
                11, "mode full label");
        expectPx(byText(popover, QStringLiteral("Ctrl+Space")), 10, "popover Ctrl+Space");
        expectPx(byText(popover, QStringLiteral("Ctrl+T")), 10, "popover Ctrl+T");
        expectPx(byText(popover, QStringLiteral("Ctrl+H")), 10, "popover Ctrl+H");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // Stencil.
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        auto *stencil = item(window->contentItem(), "stencilPane");
        QVERIFY(stencil);
        expectPx(byTextStarts(stencil, QStringLiteral("STENCIL ·")), 9, "stencil heading");
        expectPx(byText(stencil, QStringLiteral("Ctrl+D closes")), 10, "stencil footer");
        expectPx(item(stencil, "stencilEdit"), 12, "stencil body");
        expectPx(item(stencil, "stencilEmpty"), 11, "stencil empty");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());

        // Help.
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(item(window->contentItem(), "help")->isVisible());
        auto *help = item(window->contentItem(), "help");
        expectPx(byText(help, QStringLiteral("Shortcuts")), 9, "help micro");
        for (const QString &group : {QStringLiteral("File"), QStringLiteral("Editing"),
                                     QStringLiteral("Structure"), QStringLiteral("Playback"),
                                     QStringLiteral("Rhythm"), QStringLiteral("Panes")})
            expectPx(byText(help, group), 9, "help group");
        expectPx(byText(help, QStringLiteral("Ctrl+O / Ctrl+S")), 11, "help key");
        expectPx(byText(help, QStringLiteral("Open / Save file")), 11, "help action");
        expectPx(byText(help, QStringLiteral("Esc closes")), 10, "help hint");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());

        // Dialog.
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        editor->forceActiveFocus();
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("escala"))));
        QTRY_VERIFY(backend.dirty());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(item(window->contentItem(), "discardDialog")->isVisible());
        auto *dialog = item(window->contentItem(), "discardDialog");
        expectPx(byText(dialog, QStringLiteral("Unsaved changes")), 9, "dialog micro");
        expectPx(byText(dialog, QStringLiteral("Save your changes before continuing?")),
                12, "dialog question");
        expectPx(byText(dialog, QStringLiteral("Cancel")), 11, "dialog cancel");
        expectPx(byText(dialog, QStringLiteral("Discard")), 11, "dialog discard");
        expectPx(byText(dialog, QStringLiteral("Save")), 11, "dialog save");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!item(window->contentItem(), "discardDialog")->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaStencilEditLineHeightAndScroll() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        QStringList lines;
        for (int i = 0; i < 40; ++i)
            lines << QStringLiteral("linha %1 do decalque").arg(i);
        const QString lyricsPath = dir.filePath(QStringLiteral("stencil.txt"));
        QVERIFY(write(lyricsPath, lines.join(QLatin1Char('\n')).toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        auto *stencil = item(window->contentItem(), "stencilPane");
        auto *stencilEdit = item(window->contentItem(), "stencilEdit");
        QVERIFY(stencil && stencilEdit);
        QTRY_VERIFY(stencilEdit->isVisible());
        QCOMPARE(stencilEdit->property("lineHeight").toInt(), 26);
        QCOMPARE(stencilEdit->property("lineHeightMode").toInt(), 1);
        const int px = stencilEdit->property("font").value<QFont>().pixelSize();
        QCOMPARE(px, 12);
        QQuickItem *flick = stencilEdit->parentItem();
        while (flick && !flick->property("contentY").isValid())
            flick = flick->parentItem();
        QVERIFY(flick);
        QCOMPARE(flick->property("contentY").toDouble(), 0.0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(stencilEdit));
        QTRY_VERIFY(stencilEdit->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(qAbs(flick->property("contentY").toDouble() - 26.0) <= 1.0);
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(qAbs(flick->property("contentY").toDouble() - 52.0) <= 1.0);
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_VERIFY(qAbs(flick->property("contentY").toDouble() - 26.0) <= 1.0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaConfirmDialogEnterSpaceSemantics() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("confirm.txt"));
        const QString original = QStringLiteral("base\n");
        QVERIFY(write(lyricsPath, original.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *save = item(dialog, "discardSave");
        auto *discard = item(dialog, "discardDiscard");
        auto *cancel = item(dialog, "discardCancel");
        QVERIFY(editor && dialog && save && discard && cancel);
        auto fileText = [&]() {
            QFile file(lyricsPath);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        auto makeDirty = [&](const QString &addition) {
            editor->forceActiveFocus();
            const int end = editor->property("length").toInt();
            QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                              Q_ARG(QString, addition)));
            QTRY_VERIFY(backend.dirty());
        };

        // Return on a focused button always means Save, regardless of which hit is focused.
        makeDirty(QStringLiteral("X"));
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(cancel->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(discard->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QString());
        QCOMPARE(editor->property("text").toString(), QString());
        QVERIFY(fileText().contains(QStringLiteral("X")));
        QTRY_VERIFY(editor->hasActiveFocus());

        // Space activates the focused hit: Discard throws edits away without saving.
        QVERIFY(write(lyricsPath, original.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));
        QTRY_COMPARE(editor->property("text").toString(), original);
        makeDirty(QStringLiteral("Y"));
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(discard->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QString());
        QCOMPARE(editor->property("text").toString(), QString());
        QCOMPARE(fileText(), original);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Space on Cancel cancels: dirty state and file stay untouched.
        QVERIFY(backend.openPath(lyricsPath));
        QTRY_COMPARE(editor->property("text").toString(), original);
        makeDirty(QStringLiteral("Z"));
        const QString dirtyText = editor->property("text").toString();
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(cancel->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(!dialog->isVisible());
        QVERIFY(backend.dirty());
        QCOMPARE(editor->property("text").toString(), dirtyText);
        QCOMPARE(backend.filePath(), QFileInfo(lyricsPath).absoluteFilePath());
        QCOMPARE(fileText(), original);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Escape cancels too.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QVERIFY(backend.dirty());
        QCOMPARE(editor->property("text").toString(), dirtyText);
        QCOMPARE(fileText(), original);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaBpmHighlightLabelUppercase() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyricsPath = dir.filePath(QStringLiteral("bpmcaps.txt"));
        QVERIFY(write(lyricsPath, "linha um\n"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        QVERIFY(popover);
        auto *label = item(popover, "bpmHighlightLabel");
        QVERIFY(label);
        const QFont font = label->property("font").value<QFont>();
        QCOMPARE(font.capitalization(), QFont::AllUppercase);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaMapClearMovesFocusToLoad() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("clearfocus.txt"));
        QVERIFY(write(lyricsPath, "[Verso]\nlinha um\nlinha dois\n"));
        const QString planPath = lyricsPath + QStringLiteral(".bars.json");
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"ClearFocus",
            "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects()[0]);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 1);
        auto *map = item(window->contentItem(), "nadaMapPanel");
        auto *clear = item(window->contentItem(), "clearPlanButton");
        auto *load = item(window->contentItem(), "loadPlanButton");
        auto *empty = item(window->contentItem(), "songMapEmpty");
        QVERIFY(map && clear && load && empty);
        auto *editor = item(window->contentItem(), "editor");
        const QString textBefore = editor->property("text").toString();

        // Keyboard activation: entry -> Load -> Clear, then Enter clears and
        // moves focus from the now-hidden Clear hit to the visible Load hit.
        QTRY_VERIFY(songMapEntries(window->contentItem()).at(0)->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(load->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(clear->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!backend.hasPlan());
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(map->isVisible());
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(!clear->isVisible());
        QTRY_VERIFY(load->isVisible() && load->hasActiveFocus());
        QVERIFY(!clear->hasActiveFocus());
        QCOMPARE(editor->property("text").toString(), textBefore);

        // Click activation also leaves focus on Load plan while the map stays open.
        QVERIFY(backend.loadPlan(planPath));
        QTRY_VERIFY(!empty->isVisible());
        QTRY_VERIFY((clear = item(window->contentItem(), "clearPlanButton")) != nullptr);
        QTRY_VERIFY(clear->isVisible());
        waitForLaidOutItem(clear, map);
        QTest::qWait(80);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(clear));
        QTRY_VERIFY(!backend.hasPlan());
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        QTRY_VERIFY(item(window->contentItem(), "songMapEmpty")->isVisible());
        QTRY_VERIFY(load->hasActiveFocus());
        auto *currentClear = item(window->contentItem(), "clearPlanButton");
        QVERIFY(!currentClear || !currentClear->isVisible());
        QVERIFY(!currentClear || !currentClear->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaInspectorInitialTabStartsOnChips() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("inspectortab.txt"));
        QVERIFY(write(lyricsPath, "Piso bem pesado, vidro bem fechado\nClima tá gelado, plano já traçado\n"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects()[0]);
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        auto *editor = item(window->contentItem(), "editor");
        auto *inspector = item(window->contentItem(), "inspectorPane");
        auto *close = item(inspector, "inspectorClose");
        QVERIFY(editor && inspector && close);
        QTRY_VERIFY(inspector->hasActiveFocus());
        QTRY_VERIFY(itemsNamed(inspector, QStringLiteral("inspectorChip")).size() >= 2);
        const QList<QQuickItem *> chips = itemsNamed(inspector, QStringLiteral("inspectorChip"));

        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(window->activeFocusItem() == chips.at(0));
        for (int i = 1; i < chips.size(); ++i) {
            QTest::keyClick(window, Qt::Key_Tab);
            QTRY_VERIFY(window->activeFocusItem() == chips.at(i));
        }
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(window->activeFocusItem() == close);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(window->activeFocusItem() == chips.at(0));
        QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(window->activeFocusItem() == close);

        // Chip activation still inserts the word and returns focus to the editor.
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(window->activeFocusItem() == chips.at(0));
        const QString word = chips.at(0)->property("word").toString();
        const QString before = editor->property("text").toString();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(window->activeFocusItem() == editor);
        QVERIFY(editor->property("text").toString().contains(word));
        QVERIFY(editor->property("text").toString() != before);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaPlanBpmUpdatesChipAndOpenPopoverLive() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyricsPath = dir.filePath(QStringLiteral("live.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString planPath = dir.filePath(QStringLiteral("live.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Live","bpm":92,"sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        const QString badPath = dir.filePath(QStringLiteral("bad.bars.json"));
        QVERIFY(write(badPath, R"({"schema":"bars.structure-plan/v1","title":"Bad","bpm":300,"sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        QFile planFileBefore(planPath);
        QVERIFY(planFileBefore.open(QIODevice::ReadOnly));
        const QByteArray planBytesBefore = planFileBefore.readAll();
        planFileBefore.close();

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *status = item(window->contentItem(), "nadaStatusLine");
        auto *editor = item(window->contentItem(), "editor");
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        QVERIFY(status && editor && popover);
        auto *chip = item(status, "nadaBpmChip");
        auto *minus = item(popover, "bpmPopoverMinus");
        auto *value = item(popover, "bpmPopoverValue");
        QVERIFY(chip && minus && value);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(minus->hasActiveFocus());
        QTRY_COMPARE(value->property("text").toString(), QStringLiteral("125 BPM"));
        QVERIFY(chip->property("text").toString().endsWith(QStringLiteral("125 BPM")));

        QVERIFY(backend.loadPlan(planPath));
        QTRY_COMPARE(backend.bpm(), 92);
        QTRY_COMPARE(value->property("text").toString(), QStringLiteral("92 BPM"));
        QTRY_VERIFY(chip->property("text").toString().endsWith(QStringLiteral("92 BPM")));
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(minus->hasActiveFocus());
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QFileInfo(lyricsPath).absoluteFilePath());

        // Invalid load while popover is open leaves BPM, popover and focus untouched.
        QVERIFY(!backend.loadPlan(badPath));
        QTRY_VERIFY(backend.errorMessage().contains(QStringLiteral("$.bpm")));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(minus->hasActiveFocus());
        QCOMPARE(value->property("text").toString(), QStringLiteral("92 BPM"));
        QVERIFY(!backend.dirty());

        QFile planFile(planPath);
        QVERIFY(planFile.open(QIODevice::ReadOnly));
        QCOMPARE(planFile.readAll(), planBytesBefore);
        planFile.close();

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowCtrlBAndBpmPopover() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("bpm.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        auto *minus = item(popover, "bpmPopoverMinus");
        auto *plus = item(popover, "bpmPopoverPlus");
        auto *value = item(popover, "bpmPopoverValue");
        auto *pulse = item(popover, "pulseToggle");
        auto *dots = item(popover, "nadaPopoverDots");
        auto *tap = item(popover, "tapTempoButton");
        auto *mode = item(popover, "highlightModeButton");
        QVERIFY(editor && popover && minus && plus && value && pulse && dots && tap && mode);
        QVERIFY(!popover->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(popover->isVisible());
        QTRY_VERIFY(minus->hasActiveFocus());
        const int startBpm = backend.bpm();
        QCOMPARE(value->property("text").toString(), QStringLiteral("%1 BPM").arg(startBpm));
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_COMPARE(backend.bpm(), startBpm + 1);
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_COMPARE(backend.bpm(), startBpm);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(plus));
        QTRY_COMPARE(backend.bpm(), startBpm + 1);
        QTRY_COMPARE(value->property("text").toString(), QStringLiteral("%1 BPM").arg(startBpm + 1));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(minus));
        QTRY_COMPARE(backend.bpm(), startBpm);
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));

        QVERIFY(!backend.metronomeRunning());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(pulse));
        QTRY_VERIFY(backend.metronomeRunning());
        QVERIFY(dots->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(pulse));
        QTRY_VERIFY(!backend.metronomeRunning());

        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(tap));
        QCOMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));

        QCOMPARE(backend.highlightMode(), 0);
        QTRY_COMPARE(mode->property("text").toString(), QStringLiteral("Auto: Stencil + Rhymes"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(mode));
        QTRY_COMPARE(backend.highlightMode(), 1);
        QTRY_COMPARE(mode->property("text").toString(), QStringLiteral("Rhymes only"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(mode));
        QTRY_COMPARE(backend.highlightMode(), 2);
        QTRY_COMPARE(mode->property("text").toString(), QStringLiteral("Clean notepad"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(mode));
        QTRY_COMPARE(backend.highlightMode(), 0);

        // Ctrl+B closes the popover and returns focus to the editor.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!popover->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Clicking the BPM chip also opens and closes the popover.
        auto *status = item(window->contentItem(), "nadaStatusLine");
        auto *chip = item(status, "nadaBpmChip");
        QVERIFY(status && chip);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(chip));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(popover->isVisible());
        QTRY_VERIFY(minus->hasActiveFocus());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(chip));
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void focusInvariantsEventChangesNeverOpenPanelOrMoveFocus() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("invariants.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString planPath = dir.filePath(QStringLiteral("invariants.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Invariants",
            "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        const QString badPlan = dir.filePath(QStringLiteral("bad-invariants.bars.json"));
        QVERIFY(write(badPlan, R"({"schema":"bars.structure-plan/v1","title":"Bad",
            "sections":[{"label":"Verso","kind":"verse"}]})"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());

        auto checkQuiescent = [&](const char *when) {
            QVERIFY2(window->property("activeOverlay").toString().isEmpty(), when);
            QVERIFY2(!window->property("helpOpen").toBool(), when);
            QVERIFY2(!window->property("dialogOpen").toBool(), when);
            QVERIFY2(window->activeFocusItem() == editor, when);
        };
        auto checkDocumentUntouched = [&](const QString &text, bool dirty, const QString &path, int cursor,
                                          const char *when) {
            QCOMPARE(editor->property("text").toString(), text);
            QCOMPARE(backend.dirty(), dirty);
            QCOMPARE(backend.filePath(), path);
            QCOMPARE(editor->property("cursorPosition").toInt(), cursor);
            checkQuiescent(when);
        };

        const QString textBefore = editor->property("text").toString();
        const QString pathBefore = backend.filePath();
        const int cursorBefore = editor->property("cursorPosition").toInt();
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "start");

        // Plan load / clear / invalid events.
        QVERIFY(backend.loadPlan(planPath));
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "plan load");
        backend.clearPlan();
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "plan clear");
        QVERIFY(!backend.loadPlan(badPlan));
        QTRY_VERIFY(backend.errorMessage().contains(QStringLiteral("bad-invariants.bars.json")));
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "plan invalid");
        backend.clearError();
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "error clear");

        // Playback / position / errors / volume / loop events.
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "track url");
        QVERIFY(backend.player()->playUrl(url));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->positionMs() > 0);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "playing");
        backend.player()->togglePause();
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "paused");
        backend.player()->seekToMs(5000);
        backend.player()->setVolumePercent(40);
        backend.player()->setLoopEnabled(true);
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "seek volume loop");
        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_VERIFY(!backend.player()->playerError().isEmpty());
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "player error");
        QTRY_VERIFY(item(status, "nadaTransportError")->isVisible());
        backend.player()->clearError();
        QTRY_VERIFY(backend.player()->playerError().isEmpty());
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "player error clear");

        // BPM / tap / pulse events.
        backend.adjustBpm(7);
        backend.tapTempo();
        backend.toggleMetronome();
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "bpm tap pulse");
        backend.toggleMetronome();
        backend.setBpm(125);
        QTest::qWait(60);
        checkDocumentUntouched(textBefore, false, pathBefore, cursorBefore, "pulse off");

        // Save event / saved flash.
        editor->forceActiveFocus();
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("editado"))));
        QTRY_VERIFY(backend.dirty());
        const QString savedText = editor->property("text").toString();
        const int savedCursor = editor->property("cursorPosition").toInt();
        QVERIFY(backend.save());
        QTRY_VERIFY(window->property("savedFlash").toBool());
        checkDocumentUntouched(savedText, false, pathBefore, savedCursor, "save flash");
        QTRY_VERIFY_WITH_TIMEOUT(!window->property("savedFlash").toBool(), 4000);
        checkDocumentUntouched(savedText, false, pathBefore, savedCursor, "saved flash done");

        // Language change event.
        QVERIFY(write(dir.path() + QStringLiteral("/language"), "pt-BR\n"));
        QTRY_COMPARE(translator.language(), QStringLiteral("pt-BR"));
        QTest::qWait(80);
        checkDocumentUntouched(savedText, false, pathBefore, savedCursor, "language change");

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaEditorTypographyZoomAndGutterAlignment() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("type.txt"));
        QVERIFY(write(lyricsPath, "[Verso]\nprimeira linha\nsegunda linha\n"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *gutter = item(window->contentItem(), "gutter");
        QVERIFY(editor && gutter);
        auto textDocument = [&]() -> QTextDocument * {
            auto *quick = editor->property("textDocument").value<QQuickTextDocument *>();
            return quick ? quick->textDocument() : nullptr;
        };
        QVERIFY(textDocument());
        auto lineTops = [&]() {
            QList<qreal> tops;
            QTextDocument *doc = textDocument();
            for (QTextBlock block = doc->begin(); block.isValid(); block = block.next())
                tops << doc->documentLayout()->blockBoundingRect(block).top();
            return tops;
        };
        auto spacingMatches = [&](qreal expected) {
            const QList<qreal> tops = lineTops();
            if (tops.size() < 2)
                return false;
            for (int i = 1; i < tops.size(); ++i)
                if (qAbs((tops.at(i) - tops.at(i - 1)) - expected) > 1.0)
                    return false;
            return true;
        };
        QTRY_VERIFY(spacingMatches(34.0));
        QCOMPARE(gutter->property("lineHeight").toInt(), 34);

        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_COMPARE(backend.fontSize(), 20);
        QTRY_VERIFY(spacingMatches(36.0));
        QTRY_COMPARE(gutter->property("lineHeight").toInt(), 36);

        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        QTRY_COMPARE(backend.fontSize(), 19);
        QTRY_VERIFY(spacingMatches(34.0));
        QTRY_COMPARE(gutter->property("lineHeight").toInt(), 34);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaWrappedLineHeightAndUndoAfterZoom() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        QStringList words;
        for (int i = 0; i < 120; ++i)
            words << QStringLiteral("palavra%1").arg(i);
        const QString paragraph = words.join(QLatin1Char(' '));
        const QString lyricsPath = dir.filePath(QStringLiteral("wrap.txt"));
        QVERIFY(write(lyricsPath, paragraph.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->hasActiveFocus());
        auto document = [&]() -> QTextDocument * {
            auto *quick = editor->property("textDocument").value<QQuickTextDocument *>();
            return quick ? quick->textDocument() : nullptr;
        };
        QVERIFY(document());
        auto visualLineCount = [&]() {
            int count = 0;
            for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
                if (block.layout())
                    count += block.layout()->lineCount();
            }
            return count;
        };
        auto layoutLineGapMatches = [&](qreal expected) {
            for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
                if (!block.layout())
                    continue;
                for (int i = 1; i < block.layout()->lineCount(); ++i) {
                    if (qAbs((block.layout()->lineAt(i).y()
                              - block.layout()->lineAt(i - 1).y()) - expected) > 0.1)
                        return false;
                }
            }
            return true;
        };
        auto lineAtRect = [&](int index, QRectF *rect) {
            QRectF value;
            if (!QMetaObject::invokeMethod(editor, "lineAt", Q_RETURN_ARG(QRectF, value),
                                           Q_ARG(int, index)))
                return false;
            *rect = value;
            return true;
        };
        auto allLineHeightsMatch = [&](qreal expected) {
            const int count = visualLineCount();
            if (count < 8)
                return false;
            for (int i = 0; i < count; ++i) {
                QRectF rect;
                if (!lineAtRect(i, &rect))
                    return false;
                if (qAbs(rect.height() - expected) > 0.1)
                    return false;
            }
            return true;
        };
        auto allBottomMarginsZero = [&]() {
            for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
                if (qAbs(block.blockFormat().bottomMargin()) > 0.01)
                    return false;
            }
            return true;
        };
        auto cursorRectHeight = [&]() {
            return editor->property("cursorRectangle").toRectF().height();
        };

        // Wrapped paragraph: every visual line takes the fixed lyric line height.
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTRY_VERIFY(window->property("wordWrap").toBool());
        QTRY_VERIFY(editor->property("lineCount").toInt() >= 8);
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_COMPARE(backend.fontSize(), 20);
        QTRY_VERIFY(visualLineCount() >= 8);
        QTRY_VERIFY(layoutLineGapMatches(36.0));
        QTRY_VERIFY(allLineHeightsMatch(36.0));
        QTRY_VERIFY(qAbs(cursorRectHeight() - 36.0) <= 1.0);
        QVERIFY(allBottomMarginsZero());

        backend.resetZoom();
        QTRY_COMPARE(backend.fontSize(), 19);
        QTRY_VERIFY(layoutLineGapMatches(34.0));
        QTRY_VERIFY(allLineHeightsMatch(34.0));
        QTRY_VERIFY(qAbs(cursorRectHeight() - 34.0) <= 1.0);
        QVERIFY(allBottomMarginsZero());

        for (int i = 0; i < 13; ++i)
            backend.zoomIn();
        QTRY_COMPARE(backend.fontSize(), 32);
        QTRY_VERIFY(layoutLineGapMatches(57.0));
        QTRY_VERIFY(allLineHeightsMatch(57.0));
        for (int i = 0; i < 18; ++i)
            backend.zoomOut();
        QTRY_COMPARE(backend.fontSize(), 14);
        QTRY_VERIFY(layoutLineGapMatches(25.0));
        QTRY_VERIFY(allLineHeightsMatch(25.0));
        QVERIFY(allBottomMarginsZero());

        // Unwrapping recomputes the single visual line and the editor width.
        backend.resetZoom();
        for (int i = 0; i < 1; ++i)
            backend.zoomIn();
        QTRY_COMPARE(backend.fontSize(), 20);
        const qreal wrappedWidth = editor->width();
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTRY_VERIFY(!window->property("wordWrap").toBool());
        QTRY_COMPARE(editor->property("lineCount").toInt(), 1);
        QTRY_COMPARE(visualLineCount(), 1);
        QTRY_VERIFY(editor->width() > wrappedWidth);
        QVERIFY(allBottomMarginsZero());
        QTRY_VERIFY(qAbs(cursorRectHeight() - 36.0) <= 1.0);

        // Fresh load pushes no undo command; typed edits undo cleanly after zoom.
        const QString helloPath = dir.filePath(QStringLiteral("hello.txt"));
        QVERIFY(write(helloPath, "hello"));
        backend.resetZoom();
        QVERIFY(backend.openPath(helloPath));
        QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("hello"));
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        QTRY_COMPARE(editor->property("canUndo").toBool(), false);
        QVERIFY(QMetaObject::invokeMethod(editor, "undo"));
        QCOMPARE(editor->property("text").toString(), QStringLiteral("hello"));
        QCOMPARE(editor->property("cursorPosition").toInt(), 0);

        editor->setProperty("cursorPosition", 5);
        typeText(window, QStringLiteral("ABC"));
        QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("helloABC"));
        backend.zoomIn();
        QTRY_COMPARE(backend.fontSize(), 20);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(QMetaObject::invokeMethod(editor, "undo"));
            QCoreApplication::processEvents();
        }
        QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("hello"));
        QVERIFY(allBottomMarginsZero());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaStatusLineSeparatorOrderAndHitTargets() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("order.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Order",
                          "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString brokenPath = dir.filePath(QStringLiteral("quebrado.txt"));
        QVERIFY(write(brokenPath, R"({"schema":"bars.structure-plan/v1","title":"Bad",
            "sections":[{"label":"Verso","kind":"verse"}]})"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QCOMPARE(window->objectName(), QStringLiteral("win"));
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        auto *hairline = item(status, "nadaPlanHairline");
        auto *fileName = item(status, "nadaFileName");
        auto *section = item(status, "nadaSection");
        auto *count = item(status, "nadaSectionCount");
        auto *errorText = item(status, "errorText");
        auto *errorDismiss = item(status, "errorDismissButton");
        auto *mode = item(status, "nadaModeSegment");
        QVERIFY(hairline && fileName && section && count && errorText && errorDismiss && mode);
        QTRY_VERIFY(hairline->isVisible());
        QTRY_VERIFY(section->isVisible());
        QTRY_VERIFY(count->isVisible());
        auto leftRow = hairline->parentItem();
        QVERIFY(leftRow);
        auto dots = [&]() {
            QList<QQuickItem *> found;
            for (QQuickItem *child : leftRow->childItems()) {
                if (child->isVisible()
                        && qAbs(child->width() - 2.0) <= 0.5
                        && qAbs(child->height() - 2.0) <= 0.5
                        && child->metaObject()->className() == QByteArray("QQuickRectangle"))
                    found.append(child);
            }
            std::sort(found.begin(), found.end(), [](QQuickItem *a, QQuickItem *b) {
                return a->mapToScene(QPointF(0, 0)).x() < b->mapToScene(QPointF(0, 0)).x();
            });
            return found;
        };
        auto sceneX = [](QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).x(); };
        auto sceneRight = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width(), 0)).x();
        };

        // Plan state: hairline · dot · file · dot · section · dot · count.
        QList<QQuickItem *> planDots = dots();
        QCOMPARE(planDots.size(), 3);
        QVERIFY(sceneX(hairline) < sceneX(planDots.at(0)));
        QVERIFY(sceneX(planDots.at(0)) < sceneX(fileName));
        QVERIFY(sceneX(fileName) < sceneX(planDots.at(1)));
        QVERIFY(sceneX(planDots.at(1)) < sceneX(section));
        QVERIFY(sceneX(section) < sceneX(planDots.at(2)));
        QVERIFY(sceneX(planDots.at(2)) < sceneX(count));
        QVERIFY(!errorText->isVisible() && !errorDismiss->isVisible());

        // Error state with a plan loaded: file · dot · error · dismiss.
        QVERIFY(!backend.loadPlan(brokenPath));
        QTRY_VERIFY(errorText->isVisible());
        QTRY_VERIFY(!hairline->isVisible());
        QVERIFY(!section->isVisible() && !count->isVisible());
        QTRY_COMPARE(dots().size(), 1);
        QTRY_VERIFY(errorDismiss->width() >= 22.0 && errorDismiss->height() >= 22.0);
        QTRY_VERIFY(errorText->width() > 0);
        QList<QQuickItem *> errorDots = dots();
        QCOMPARE(errorDots.size(), 1);
        QVERIFY(sceneX(fileName) < sceneX(errorDots.at(0)));
        QVERIFY(sceneX(errorDots.at(0)) < sceneX(errorText));
        QVERIFY(errorDismiss->isVisible());
        QVERIFY(errorDismiss->mapToScene(QPointF(0, 0)).x()
                + errorDismiss->width() <= window->width() + 1.0);
        bool foundDismissArea = false;
        for (QQuickItem *child : errorDismiss->childItems()) {
            if (child->metaObject()->className() == QByteArray("QQuickMouseArea")) {
                foundDismissArea = true;
                QVERIFY(child->width() >= 22.0 && child->height() >= 22.0);
            }
        }
        QVERIFY(foundDismissArea);
        backend.clearError();
        QTRY_VERIFY(!errorText->isVisible());

        // Error state without a plan: file · dot · error · dismiss.
        backend.clearPlan();
        QTRY_VERIFY(!hairline->isVisible());
        QTRY_VERIFY(!section->isVisible());
        QVERIFY(!backend.loadPlan(brokenPath));
        QTRY_VERIFY(errorText->isVisible());
        QVERIFY(!hairline->isVisible());
        QTRY_COMPARE(dots().size(), 1);
        QList<QQuickItem *> noPlanErrorDots = dots();
        QCOMPARE(noPlanErrorDots.size(), 1);
        QVERIFY(sceneX(fileName) < sceneX(noPlanErrorDots.at(0)));
        QVERIFY(sceneX(noPlanErrorDots.at(0)) < sceneX(errorText));
        QVERIFY(errorDismiss->width() >= 22.0 && errorDismiss->height() >= 22.0);
        backend.clearError();
        QTRY_VERIFY(!errorText->isVisible());

        // No plan, no error: only the file, with no separator dots.
        QVERIFY(!backend.hasPlan());
        QTRY_VERIFY(!errorText->isVisible());
        QCOMPARE(dots().size(), 0);

        // Section and mode text hits have at least a 22x22 hit area, at 1240 and 760.
        QVERIFY(backend.loadPlan(lyricsPath + QStringLiteral(".bars.json")));
        QTRY_VERIFY(section->isVisible());
        backend.setHighlightMode(1);
        QTRY_VERIFY(mode->isVisible());
        auto checkTargets = [&](const char *when) {
            for (QQuickItem *target : {section, mode}) {
                QTRY_VERIFY2(target->width() >= 22.0 && target->height() >= 22.0, when);
                bool foundArea = false;
                for (QQuickItem *child : target->childItems()) {
                    if (child->metaObject()->className() == QByteArray("QQuickMouseArea")) {
                        foundArea = true;
                        QVERIFY2(child->width() >= 22.0 && child->height() >= 22.0, when);
                    }
                }
                QVERIFY2(foundArea, when);
            }
            const QPointF statusPos = status->mapToScene(QPointF(0, 0));
            QVERIFY2(statusPos.x() >= -1.0
                     && statusPos.x() + status->width() <= window->width() + 1.0, when);
        };
        checkTargets("1240");
        window->resize(760, 500);
        QTRY_COMPARE(window->width(), 760);
        QTRY_COMPARE(window->height(), 500);
        QTRY_VERIFY(status->width() <= 761.0);
        checkTargets("760");
        for (QQuickItem *part : {fileName, section, mode, count}) {
            const QPointF pos = part->mapToScene(QPointF(0, 0));
            QVERIFY2(pos.x() >= -1.0 && sceneRight(part) <= window->width() + 1.0,
                     qPrintable(part->objectName()));
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaNarrow760x500PlanErrorHasNoQmlWarnings() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("narrowerror.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString badPath = dir.filePath(QStringLiteral("plano-invalido-com-nome-comprido.bars.json"));
        QVERIFY(write(badPath, R"({"schema":"bars.structure-plan/v1","title":"Bad",
            "sections":[{"label":"Verso","kind":"verse"}]})"));
        const QString goodPath = dir.filePath(QStringLiteral("bom.bars.json"));
        QVERIFY(write(goodPath, R"({"schema":"bars.structure-plan/v1","title":"Bom",
            "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(760, 500);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTRY_COMPARE(window->width(), 760);
        QTRY_COMPARE(window->height(), 500);

        auto *status = item(window->contentItem(), "nadaStatusLine");
        auto *fileName = item(status, "nadaFileName");
        auto *errorText = item(status, "errorText");
        auto *errorDismiss = item(status, "errorDismissButton");
        auto *lnCol = item(status, "nadaLnCol");
        auto *bpm = item(status, "nadaBpmChip");
        QVERIFY(status && fileName && errorText && errorDismiss && lnCol && bpm);

        QVERIFY(!backend.loadPlan(badPath));
        QTRY_VERIFY(errorText->isVisible());
        QTest::qWait(200);
        QCoreApplication::processEvents();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QVERIFY(errorText->width() <= 200.5);
        QVERIFY(errorText->property("truncated").toBool());
        for (QQuickItem *part : {fileName, errorText, errorDismiss, lnCol, bpm}) {
            const QPointF pos = part->mapToScene(QPointF(0, 0));
            QVERIFY2(pos.x() >= -1.0, qPrintable(part->objectName()));
            QVERIFY2(pos.x() + part->width() <= window->width() + 1.0,
                     qPrintable(part->objectName()));
        }
        backend.clearError();
        QTRY_VERIFY(!errorText->isVisible());
        QVERIFY(backend.loadPlan(goodPath));
        QTRY_VERIFY(item(status, "nadaSection")->isVisible());
        QTest::qWait(150);
        QCoreApplication::processEvents();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));

        QCoreApplication::removeTranslator(&translator);
    }

    void nadaMotionTokensAndSavedFlashFade() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("motion.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());

        QQmlComponent tokensComponent(&engine, QUrl(QStringLiteral("qrc:/NadaTokens.qml")));
        QVERIFY2(!tokensComponent.isError(), qPrintable(tokensComponent.errorString()));
        QScopedPointer<QObject> tokens(tokensComponent.create());
        QVERIFY(tokens);
        QCOMPARE(tokens->property("panelInMs").toInt(), 120);
        QCOMPARE(tokens->property("panelOutMs").toInt(), 90);
        QCOMPARE(tokens->property("panelShift").toInt(), 4);
        QCOMPARE(tokens->property("hoverMs").toInt(), 90);
        QCOMPARE(tokens->property("savedHoldMs").toInt(), 1700);
        QCOMPARE(tokens->property("savedFadeMs").toInt(), 250);
        QCOMPARE(tokens->property("tapPulseMs").toInt(), 60);

        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *status = item(window->contentItem(), "nadaStatusLine");
        auto *saved = item(status, "nadaSavedFlash");
        auto *savedDot = item(status, "nadaSavedSeparator");
        QVERIFY(editor && status && saved && savedDot);
        editor->forceActiveFocus();
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("flash"))));
        QTRY_VERIFY(backend.dirty());

        QElapsedTimer clock;
        clock.start();
        QVERIFY(backend.save());
        QTRY_VERIFY(window->property("savedFlash").toBool());
        QTRY_VERIFY(saved->isVisible());
        clock.restart();
        QTest::qWait(1400);
        QVERIFY(clock.elapsed() >= 1350);
        QVERIFY(saved->isVisible());
        QVERIFY(qAbs(saved->opacity() - 1.0) <= 0.05);
        QVERIFY(qAbs(savedDot->opacity() - 1.0) <= 0.05);

        while (clock.elapsed() < 1810)
            QTest::qWait(10);
        QVERIFY(saved->isVisible());
        QVERIFY2(saved->opacity() > 0.05 && saved->opacity() < 0.95,
                 qPrintable(QStringLiteral("opacity %1 at %2ms")
                                .arg(saved->opacity()).arg(clock.elapsed())));
        QVERIFY(qAbs(savedDot->opacity() - saved->opacity()) <= 0.05);

        while (clock.elapsed() < 2450)
            QTest::qWait(20);
        QTRY_VERIFY_WITH_TIMEOUT(!saved->isVisible() || saved->opacity() <= 0.05, 600);
        QCOMPARE(window->property("savedFlash").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaRtlSeekMappingMirrors() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "180000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("rtlseek.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        backend.player()->setTrackUrl(url);

        const Qt::LayoutDirection previousDirection = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(Qt::RightToLeft);
        auto restoreDirection = qScopeGuard([previousDirection] {
            QGuiApplication::setLayoutDirection(previousDirection);
        });

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(window->property("rightToLeft").toBool());

        QVERIFY(backend.player()->playUrl(url));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);
        const int duration = backend.player()->durationMs();
        QCOMPARE(duration, 180000);
        backend.player()->togglePause();
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("paused"));

        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(status);
        QTRY_VERIFY(status->property("seekEnabled").toBool());
        const QPointF origin = status->mapToScene(QPointF(0, 0));
        const qreal width = status->width();
        const QPoint clickPoint(qRound(origin.x() + width * 0.25), qRound(origin.y() + 6));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, clickPoint);
        QTRY_VERIFY_WITH_TIMEOUT(
            qAbs(backend.player()->positionMs() - qRound(duration * 0.75)) <= 500,
            3000);

        // Dragging mirrors too: 25% -> 75% maps 75% -> 25% of the track.
        const QPoint dragStart(qRound(origin.x() + width * 0.25), qRound(origin.y() + 6));
        const QPoint dragMove(qRound(origin.x() + width * 0.75), qRound(origin.y() + 6));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragStart);
        QTRY_VERIFY(qAbs(status->property("pressedSeekRatio").toDouble() - 0.75) <= 0.03);
        QTest::mouseMove(window, dragMove);
        QTRY_VERIFY(qAbs(status->property("pressedSeekRatio").toDouble() - 0.25) <= 0.03);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragMove);
        QTRY_VERIFY_WITH_TIMEOUT(
            qAbs(backend.player()->positionMs() - qRound(duration * 0.25)) <= 500,
            3000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaRtlMirroring() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("espelho.txt"));
        QVERIFY(write(lyricsPath, "[Verso]\nprimeira linha\n[Refrão]\nsegunda linha\n"));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Espelho",
                          "sections":[{"label":"Verso","kind":"verse","bars":4},
                                      {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));

        const Qt::LayoutDirection previousDirection = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(Qt::RightToLeft);
        auto restoreDirection = qScopeGuard([previousDirection] {
            QGuiApplication::setLayoutDirection(previousDirection);
        });

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(window->property("rightToLeft").toBool());

        auto *editor = item(window->contentItem(), "editor");
        auto *gutter = item(window->contentItem(), "gutter");
        auto *status = item(window->contentItem(), "nadaStatusLine");
        auto *inspector = item(window->contentItem(), "inspectorPane");
        auto *stencil = item(window->contentItem(), "stencilPane");
        auto *transport = item(window->contentItem(), "transportStrip");
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        QVERIFY(editor && gutter && status && inspector && stencil && transport && popover);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Gutter sits to the right of the text, with the RTL tick edge honoured.
        QVERIFY(gutter->mapToScene(QPointF(0, 0)).x()
                > editor->mapToScene(QPointF(0, 0)).x());
        QVERIFY(gutter->property("rightToLeft").toBool());
        // In an RTL layout direction Qt treats AlignRight as trailing (left), so
        // the editor must use the absolute right alignment to hug the gutter.
        QCOMPARE(editor->property("horizontalAlignment").toInt(),
                 int(Qt::AlignRight | Qt::AlignAbsolute));

        // Bottom-line groups mirror while the text/number segments stay readable
        // and the active plan hairline segment fills from the right.
        auto *fileName = item(status, "nadaFileName");
        auto *lnCol = item(status, "nadaLnCol");
        auto *time = item(status, "nadaTime");
        QVERIFY(fileName && lnCol && time);
        QVERIFY(fileName->mapToScene(QPointF(0, 0)).x() > lnCol->mapToScene(QPointF(0, 0)).x());
        QVERIFY(lnCol->property("text").toString().startsWith(QStringLiteral("Ln 1, Col 1")));
        {
            auto *hair = item(status, "nadaPlanHairline");
            QVERIFY(hair);
            QQuickItem *row = nullptr;
            for (QQuickItem *child : hair->childItems()) {
                if (child->metaObject()->className() == QByteArray("QQuickRow"))
                    row = child;
            }
            QVERIFY(row);
            QQuickItem *activeSegment = nullptr;
            QQuickItem *activeFill = nullptr;
            for (QQuickItem *segment : row->childItems()) {
                if (segment->metaObject()->className() == QByteArray("QQuickRepeater"))
                    continue;
                for (QQuickItem *fill : segment->childItems()) {
                    if (fill->isVisible()) {
                        activeSegment = segment;
                        activeFill = fill;
                    }
                }
            }
            QVERIFY(activeSegment && activeFill);
            const qreal segmentRight = activeSegment->mapToScene(
                QPointF(activeSegment->width(), 0)).x();
            const qreal fillRight = activeFill->mapToScene(
                QPointF(activeFill->width(), 0)).x();
            QVERIFY2(qAbs(segmentRight - fillRight) <= 0.5,
                     qPrintable(QStringLiteral("segment %1 fill %2").arg(segmentRight).arg(fillRight)));
        }
        backend.player()->setTrackUrl(QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));
        QTRY_VERIFY(time->isVisible());
        QVERIFY(time->property("text").toString().startsWith(QStringLiteral("0:00 / --:--")));

        // Inspector moves to the left; stencil moves to the right.
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        QTRY_VERIFY(inspector->isVisible());
        QVERIFY(inspector->mapToScene(QPointF(0, 0)).x() <= 1.0);
        QVERIFY(inspector->width() >= 319.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        QTRY_VERIFY(stencil->isVisible());
        QVERIFY(stencil->mapToScene(QPointF(stencil->width(), 0)).x() >= window->width() - 1.0);
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Transport controls mirror their left-to-right order.
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        QTRY_VERIFY(transport->isVisible());
        auto *field = item(transport, "trackUrlField");
        auto *play = item(transport, "playPauseButton");
        QVERIFY(field && play);
        QVERIFY(field->mapToScene(QPointF(0, 0)).x() > play->mapToScene(QPointF(0, 0)).x());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // BPM popover hugs the mirrored side.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        QTRY_VERIFY(popover->isVisible());
        QVERIFY(qAbs(popover->mapToScene(QPointF(0, 0)).x() - 20.0) <= 1.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Help keys stay LTR-ordered.
        auto *help = item(window->contentItem(), "help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->isVisible());
        QVERIFY(windowHasText(window, QStringLiteral("Ctrl+L")));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void nadaNarrow760x500Layout() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString lyricsPath = dir.filePath(QStringLiteral("small.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        const QString planJson = QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Small\","
                                                "\"youtube\":\"%1\",\"sections\":[{\"label\":\"Verso\","
                                                "\"kind\":\"verse\",\"bars\":1},{\"label\":\"Refrão\","
                                                "\"kind\":\"chorus\",\"bars\":2}]}").arg(url);
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(760, 500);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTRY_COMPARE(window->width(), 760);
        QTRY_COMPARE(window->height(), 500);
        QTRY_VERIFY(window->property("narrow").toBool());
        QTRY_VERIFY(window->property("shortWin").toBool());
        QCOMPARE(window->property("marginX").toInt(), 36);
        QCOMPARE(window->property("gutterGap").toInt(), 14);
        QCOMPARE(window->property("topAir").toInt(), 40);
        QCOMPARE(window->property("rightAir").toInt(), 40);

        auto *editor = item(window->contentItem(), "editor");
        auto *gutter = item(window->contentItem(), "gutter");
        auto *status = item(window->contentItem(), "nadaStatusLine");
        QVERIFY(editor && gutter && status);
        QTRY_VERIFY(editor->hasActiveFocus());
        // Text x = 36 + 30 + 14 = 80; topAir 40.
        QVERIFY(qAbs(editor->mapToScene(QPointF(0, 0)).x() - 80.0) <= 1.0);
        QVERIFY(qAbs(editor->mapToScene(QPointF(0, 0)).y() - 40.0) <= 1.0);
        QVERIFY(qAbs(gutter->width() - 30.0) <= 0.5);
        QVERIFY(editor->width() >= 600.0);

        // Bottom line keeps every segment on a 760 px window.
        auto *fileName = item(status, "nadaFileName");
        auto *hairline = item(status, "nadaPlanHairline");
        auto *lnCol = item(status, "nadaLnCol");
        auto *bpm = item(status, "nadaBpmChip");
        auto *playState = item(status, "nadaPlayState");
        auto *time = item(status, "nadaTime");
        QVERIFY(fileName && hairline && lnCol && bpm && playState && time);
        QTRY_VERIFY(hairline->isVisible());
        QVERIFY(playState->isVisible());
        QVERIFY(time->isVisible());
        QTRY_VERIFY(bpm->isVisible());
        QTRY_VERIFY(lnCol->isVisible());
        for (QQuickItem *part : {fileName, hairline, lnCol, bpm, playState, time}) {
            const QPointF pos = part->mapToScene(QPointF(0, 0));
            QVERIFY2(pos.x() >= -1.0, qPrintable(part->objectName()));
            QVERIFY2(pos.x() + part->width() <= window->width() + 1.0, qPrintable(part->objectName()));
        }
        QVERIFY(fileName->width() <= 121.0);

        const QPointF editorPos = editor->mapToScene(QPointF(0, 0));
        const qreal editorWidth = editor->width();
        auto editorUnchanged = [&]() {
            return qAbs(editor->mapToScene(QPointF(0, 0)).x() - editorPos.x()) <= 0.5
                   && qAbs(editor->mapToScene(QPointF(0, 0)).y() - editorPos.y()) <= 0.5
                   && qAbs(editor->width() - editorWidth) <= 0.5;
        };

        // Song map panel at 760x500.
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("map"));
        auto *map = item(window->contentItem(), "nadaMapPanel");
        QVERIFY(map && map->isVisible());
        QCOMPARE(qRound(map->width()), 760);
        QCOMPARE(qRound(map->height()), 72);
        QTRY_VERIFY(songMapEntries(window->contentItem()).size() == 2);
        for (QQuickItem *entry : songMapEntries(window->contentItem()))
            QVERIFY(entry->width() >= 132.0);
        QVERIFY(editorUnchanged());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Inspector 320 wide overlays the right side without reflowing text.
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("inspector"));
        auto *inspector = item(window->contentItem(), "inspectorPane");
        QVERIFY(inspector && inspector->isVisible());
        QCOMPARE(qRound(inspector->width()), 320);
        QCOMPARE(qRound(inspector->height()), 470);
        QCOMPARE(qRound(inspector->mapToScene(QPointF(0, 0)).x()), 440);
        QCOMPARE(window->property("overlayInset").toInt(), 320);
        QVERIFY(editorUnchanged());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(window->property("overlayInset").toInt(), 0);

        // Stencil 320 wide overlays the left side without moving the text.
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        auto *stencil = item(window->contentItem(), "stencilPane");
        QVERIFY(stencil && stencil->isVisible());
        QCOMPARE(qRound(stencil->width()), 320);
        QCOMPARE(qRound(stencil->height()), 470);
        QCOMPARE(qRound(stencil->mapToScene(QPointF(0, 0)).x()), 0);
        QVERIFY(editorUnchanged());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Transport compacts to two rows (90, or 118 with an error).
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("transport"));
        auto *transport = item(window->contentItem(), "transportStrip");
        QVERIFY(transport && transport->isVisible());
        QTRY_VERIFY(transport->property("compact").toBool());
        QTRY_COMPARE(qRound(transport->height()), 90);
        QCOMPARE(qRound(transport->width()), 760);
        QTRY_COMPARE(qRound(transport->mapToScene(QPointF(0, 0)).y()), 380);
        for (const QString &name : {QStringLiteral("trackUrlField"), QStringLiteral("playPauseButton"),
                                    QStringLiteral("seekSlider"), QStringLiteral("loopButton"),
                                    QStringLiteral("volumeSlider")}) {
            auto *control = item(transport, name);
            QVERIFY2(control && control->isVisible(), qPrintable(name));
            const QPointF pos = control->mapToScene(QPointF(0, 0));
            QVERIFY2(pos.x() >= -1.0, qPrintable(name));
            QVERIFY2(pos.x() + control->width() <= window->width() + 1.0, qPrintable(name));
        }
        QVERIFY(!backend.player()->playUrl(QStringLiteral("not a link")));
        QTRY_COMPARE(qRound(transport->height()), 118);
        QTRY_COMPARE(qRound(transport->mapToScene(QPointF(0, 0)).y()), 352);
        backend.player()->clearError();
        QTRY_COMPARE(qRound(transport->height()), 90);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // BPM popover fits with a 20 px edge inset.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("bpm"));
        auto *popover = item(window->contentItem(), "nadaBpmPopover");
        QVERIFY(popover && popover->isVisible());
        QCOMPARE(qRound(popover->width()), 248);
        const qreal popoverX = popover->mapToScene(QPointF(0, 0)).x();
        QVERIFY(popoverX >= 19.5 && popoverX <= 492.5);
        QVERIFY(popoverX + popover->width() <= 740.5);
        QVERIFY(popover->mapToScene(QPointF(0, 0)).y() >= 0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Help fits and its body scrolls.
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(item(window->contentItem(), "help")->isVisible());
        auto *help = item(window->contentItem(), "help");
        QVERIFY(help->width() <= 640.5);
        const QPointF helpPos = help->mapToScene(QPointF(0, 0));
        QVERIFY(helpPos.x() >= -1.0 && helpPos.y() >= -1.0);
        QVERIFY(helpPos.x() + help->width() <= window->width() + 1.0);
        QVERIFY(helpPos.y() + help->height() <= window->height() + 1.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Dialog fits at 760x500.
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("sujo"))));
        QTRY_VERIFY(backend.dirty());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        auto *dialog = item(window->contentItem(), "discardDialog");
        QTRY_VERIFY(dialog->isVisible());
        QCOMPARE(qRound(dialog->width()), 380);
        const QPointF dialogPos = dialog->mapToScene(QPointF(0, 0));
        QVERIFY(dialogPos.x() >= -1.0 && dialogPos.y() >= -1.0);
        QVERIFY(dialogPos.x() + dialog->width() <= window->width() + 1.0);
        QVERIFY(dialogPos.y() + dialog->height() <= window->height() + 1.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowDirtyGuardDialogAndTrace() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("guard.txt"));
        const QString original = QStringLiteral("Piso bem pesado\nC09 [EbMaj7]\n");
        QVERIFY(write(lyricsPath, original.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *save = item(dialog, "discardSave");
        auto *discard = item(dialog, "discardDiscard");
        auto *cancel = item(dialog, "discardCancel");
        QVERIFY(editor && dialog && save && discard && cancel);
        QTRY_VERIFY(editor->hasActiveFocus());

        editor->forceActiveFocus();
        const int end = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                          Q_ARG(QString, QStringLiteral("Nova linha"))));
        QTRY_VERIFY(backend.dirty());
        const QString dirtyText = editor->property("text").toString();
        QVERIFY(dirtyText.endsWith(QStringLiteral("Nova linha")));
        QString fileText;
        {
            QFile file(lyricsPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            fileText = QString::fromUtf8(file.readAll());
        }
        QCOMPARE(fileText, original);

        // Esc cancels the dirty guard and keeps the document untouched.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QCOMPARE(window->property("pendingAction").toString(), QStringLiteral("new"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(window->property("pendingAction").toString(), QString());
        QVERIFY(backend.dirty());
        QCOMPARE(editor->property("text").toString(), dirtyText);
        QTRY_VERIFY(editor->hasActiveFocus());

        // Discarding a dirty New clears the document without saving.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(discard));
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QString());
        QCOMPARE(editor->property("text").toString(), QString());
        QTRY_VERIFY(editor->hasActiveFocus());
        {
            QFile file(lyricsPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(file.readAll()), original);
        }

        // Save in the dirty guard writes atomically, then runs the pending Open.
        QVERIFY(backend.openPath(lyricsPath));
        QTRY_COMPARE(editor->property("text").toString(), original);
        editor->forceActiveFocus();
        const int end2 = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end2),
                                          Q_ARG(QString, QStringLiteral("\nmudou"))));
        QTRY_VERIFY(backend.dirty());
        const QString expectedSaved = editor->property("text").toString();
        const QString otherPath = dir.filePath(QStringLiteral("other.txt"));
        QVERIFY(write(otherPath, "outra letra\n"));
        picker.nextOpenPath = otherPath;
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(save));
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!backend.dirty());
        QTRY_COMPARE(backend.filePath(), QFileInfo(otherPath).absoluteFilePath());
        QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("outra letra\n"));
        QTRY_VERIFY(editor->hasActiveFocus());
        {
            QFile file(lyricsPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(file.readAll()), expectedSaved);
        }

        // Ctrl+Shift+D with a dirty document saves, pins the stencil, writes the
        // trace sheet and opens the stencil pane.
        QVERIFY(backend.openPath(lyricsPath));
        QTRY_COMPARE(editor->property("text").toString(), expectedSaved);
        editor->forceActiveFocus();
        const int end3 = editor->property("length").toInt();
        QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end3),
                                          Q_ARG(QString, QStringLiteral("\nfinal"))));
        QTRY_VERIFY(backend.dirty());
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTRY_VERIFY(save->hasActiveFocus());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(save));
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(backend.splitStencil());
        QTRY_VERIFY(backend.hasStencil());
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        auto *stencil = item(window->contentItem(), "stencilPane");
        QVERIFY(stencil && stencil->isVisible());
        QVERIFY(editor->property("text").toString().contains(QStringLiteral("C09 :")));
        QVERIFY(!backend.dirty());
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("activeOverlay").toString(), QString());
        QTRY_VERIFY(!backend.splitStencil());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowDiscardOnCloseQuitsCleanly() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const bool previousQuitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        auto cleanup = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            QGuiApplication::setQuitOnLastWindowClosed(previousQuitOnLastWindowClosed);
        });
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("close-discard.txt"));
        const QString saved = QStringLiteral("linha salva\nverso dois\n");
        QVERIFY(write(lyricsPath, saved.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *discard = item(dialog, "discardDiscard");
        QVERIFY(editor && dialog && discard);
        auto makeDirty = [&](const QString &addition) {
            editor->forceActiveFocus();
            const int end = editor->property("length").toInt();
            QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                              Q_ARG(QString, addition)));
            QTRY_VERIFY(backend.dirty());
        };
        auto fileBytes = [&]() {
            QFile file(lyricsPath);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        makeDirty(QStringLiteral("linha descartada\n"));
        QVERIFY(editor->property("text").toString() != saved);
        window->close();
        QTRY_VERIFY(dialog->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(discard));
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_VERIFY(!backend.dirty());
        QTRY_COMPARE(editor->property("text").toString(), saved);
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(fileBytes(), saved.toUtf8());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowDiscardOnCtrlQQuits() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const bool previousQuitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        auto cleanup = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            QGuiApplication::setQuitOnLastWindowClosed(previousQuitOnLastWindowClosed);
        });
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("ctrlq-discard.txt"));
        const QString saved = QStringLiteral("linha salva\nverso dois\n");
        QVERIFY(write(lyricsPath, saved.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *discard = item(dialog, "discardDiscard");
        QVERIFY(editor && dialog && discard);
        auto makeDirty = [&](const QString &addition) {
            editor->forceActiveFocus();
            const int end = editor->property("length").toInt();
            QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                              Q_ARG(QString, addition)));
            QTRY_VERIFY(backend.dirty());
        };
        auto fileBytes = [&]() {
            QFile file(lyricsPath);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        makeDirty(QStringLiteral("linha descartada\n"));
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QObject::disconnect(&engine, &QQmlEngine::quit, nullptr, nullptr);
        QSignalSpy quitSpy(&engine, &QQmlEngine::quit);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(discard));
        QTRY_VERIFY(!dialog->isVisible());
        QTRY_COMPARE(quitSpy.count(), 1);
        QVERIFY(!backend.dirty());
        QTRY_COMPARE(editor->property("text").toString(), saved);
        QCOMPARE(fileBytes(), saved.toUtf8());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowDiscardOnCtrlOReopensPickerWithSavedText() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        auto cleanup = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("ctrlO-discard.txt"));
        const QString saved = QStringLiteral("linha salva\nverso dois\n");
        QVERIFY(write(lyricsPath, saved.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *discard = item(dialog, "discardDiscard");
        QVERIFY(editor && dialog && discard);
        auto makeDirty = [&](const QString &addition) {
            editor->forceActiveFocus();
            const int end = editor->property("length").toInt();
            QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                              Q_ARG(QString, addition)));
            QTRY_VERIFY(backend.dirty());
        };
        auto fileBytes = [&]() {
            QFile file(lyricsPath);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        makeDirty(QStringLiteral("linha descartada\n"));
        const int opensBefore = picker.openCalls;
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(discard));
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(picker.openCalls, opensBefore + 1);
        QVERIFY(!backend.dirty());
        QTRY_COMPARE(editor->property("text").toString(), saved);
        QCOMPARE(fileBytes(), saved.toUtf8());

        const QString otherPath = dir.filePath(QStringLiteral("other-open.txt"));
        const QString otherContent = QStringLiteral("outra letra\nsegunda linha\n");
        QVERIFY(write(otherPath, otherContent.toUtf8()));
        picker.nextOpenPath = otherPath;
        backend.requestOpen();
        QTRY_COMPARE(editor->property("text").toString(), otherContent);
        QCOMPARE(backend.filePath(), QFileInfo(otherPath).absoluteFilePath());
        QVERIFY(!backend.dirty());
        QCOMPARE(fileBytes(), saved.toUtf8());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowDiscardOnCtrlShiftDPinsSavedText() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        auto cleanup = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("trace-discard.txt"));
        const QString savedOriginal = QStringLiteral("Piso bem pesado\nC09 [EbMaj7]\n");
        QVERIFY(write(lyricsPath, savedOriginal.toUtf8()));
        QVERIFY(backend.openPath(lyricsPath));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *editor = item(window->contentItem(), "editor");
        auto *dialog = item(window->contentItem(), "discardDialog");
        auto *discard = item(dialog, "discardDiscard");
        QVERIFY(editor && dialog && discard);
        auto makeDirty = [&](const QString &addition) {
            editor->forceActiveFocus();
            const int end = editor->property("length").toInt();
            QVERIFY(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, end),
                                              Q_ARG(QString, addition)));
            QTRY_VERIFY(backend.dirty());
        };
        auto fileBytes = [&]() {
            QFile file(lyricsPath);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        makeDirty(QStringLiteral("C10 [Am]\nlinha descartada\n"));
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(dialog->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, itemCenter(discard));
        QTRY_VERIFY(!dialog->isVisible());
        QCOMPARE(backend.stencilText(), savedOriginal);
        const QString expectedSkeleton = Backend::buildTraceTemplate(savedOriginal);
        QTRY_COMPARE(editor->property("text").toString(), expectedSkeleton);
        QVERIFY(backend.filePath().isEmpty());
        QTRY_COMPARE(window->property("activeOverlay").toString(), QStringLiteral("stencil"));
        QVERIFY(!backend.dirty());
        QCOMPARE(fileBytes(), savedOriginal.toUtf8());
        QVERIFY(!backend.stencilText().contains(QStringLiteral("linha descartada")));
        QVERIFY(!editor->property("text").toString().contains(QStringLiteral("C10")));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void structurePlanParsesCanonicalExample() {
        const auto result = StructurePlan::parseJson(canonicalPlan());
        QVERIFY2(result.ok, qPrintable(result.error.code + ": " + result.error.message));
        QVERIFY(result.error.code.isEmpty());
        QVERIFY(result.error.fieldPath.isEmpty());
        QVERIFY(result.error.message.isEmpty());
        QCOMPARE(result.plan.title, QStringLiteral("Fita na Moqueta"));
        QCOMPARE(result.plan.bpm, 125);
        QCOMPARE(result.plan.sections.size(), 6);
        QCOMPARE(result.plan.sections.at(0).label, QStringLiteral("Intro"));
        QCOMPARE(result.plan.sections.at(0).kind, StructurePlan::Kind::Intro);
        QCOMPARE(result.plan.sections.at(0).bars, 4);
        QCOMPARE(result.plan.sections.at(0).hint, QString());
        QCOMPARE(result.plan.sections.at(1).kind, StructurePlan::Kind::Verse);
        QCOMPARE(result.plan.sections.at(1).hint, QStringLiteral("Entrar seco no 808, sem ad-lib"));
        QCOMPARE(result.plan.sections.at(2).kind, StructurePlan::Kind::Chorus);
        QCOMPARE(result.plan.sections.at(4).kind, StructurePlan::Kind::Bridge);
        QCOMPARE(result.plan.sections.at(5).kind, StructurePlan::Kind::Outro);

        // Absent bpm is stored as 0 and 0 bars is accepted as the divider.
        const auto noBpm = StructurePlan::parseJson(
            R"({"schema":"bars.structure-plan/v1","title":"Sem BPM","sections":[{"label":"Divisor","kind":"interlude","bars":0}]})");
        QVERIFY2(noBpm.ok, qPrintable(noBpm.error.message));
        QCOMPARE(noBpm.plan.bpm, 0);
        QCOMPARE(noBpm.plan.sections.at(0).kind, StructurePlan::Kind::Interlude);
        QCOMPARE(noBpm.plan.sections.at(0).bars, 0);
        QCOMPARE(noBpm.plan.sections.at(0).hint, QString());

        // Integer-valued doubles are integers; 8.0 is accepted.
        const auto integralDouble = StructurePlan::parseJson(
            R"({"schema":"bars.structure-plan/v1","title":"Double","bpm":120.0,"sections":[{"label":"A","kind":"verse","bars":8.0}]})");
        QVERIFY2(integralDouble.ok, qPrintable(integralDouble.error.message));
        QCOMPARE(integralDouble.plan.bpm, 120);
        QCOMPARE(integralDouble.plan.sections.at(0).bars, 8);

        // Kind name helpers round-trip every allowed kind.
        for (const char *name : {"intro", "verse", "chorus", "bridge", "interlude", "outro"}) {
            StructurePlan::Kind kind;
            QVERIFY(StructurePlan::kindFromName(QString::fromLatin1(name), &kind));
            QCOMPARE(StructurePlan::kindName(kind), QString::fromLatin1(name));
        }
        StructurePlan::Kind unused;
        QVERIFY(!StructurePlan::kindFromName(QStringLiteral("refrao"), &unused));
    }

    void structurePlanReportsMissingAndUnknownFields() {
        auto expectError = [](const QByteArray &json, const QString &code, const QString &path, const QString &message) {
            const auto result = StructurePlan::parseJson(json);
            QVERIFY2(!result.ok, "Expected parse failure");
            QCOMPARE(result.error.code, code);
            QCOMPARE(result.error.fieldPath, path);
            QCOMPARE(result.error.message, message);
        };

        expectError(R"({"title":"T","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "missing_field", "$.schema", "$.schema: required field is missing");
        expectError(R"({"schema":"bars.structure-plan/v1","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "missing_field", "$.title", "$.title: required field is missing");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T"})",
                    "missing_field", "$.sections", "$.sections: required field is missing");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","kind":"verse"}]})",
                    "missing_field", "$.sections[0].bars", "$.sections[0].bars: required field is missing");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"kind":"verse","bars":2}]})",
                    "missing_field", "$.sections[0].label", "$.sections[0].label: required field is missing");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","bars":2}]})",
                    "missing_field", "$.sections[0].kind", "$.sections[0].kind: required field is missing");

        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","z":1,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "unknown_field", "$.z", "$.z: unknown field");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","kind":"verse","bars":2,"color":"#fff"}]})",
                    "unknown_field", "$.sections[0].color", "$.sections[0].color: unknown field");
        // Unknown keys win over missing required fields, and keys are reported alphabetically.
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"z":1,"label":"A"}]})",
                    "unknown_field", "$.sections[0].z", "$.sections[0].z: unknown field");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","kind":"verse","bars":2,"zeta":1,"alpha":2}]})",
                    "unknown_field", "$.sections[0].alpha", "$.sections[0].alpha: unknown field");
    }

    void structurePlanRejectsInvalidTypesAndValues() {
        auto expectError = [](const QByteArray &json, const QString &code, const QString &path, const QString &message) {
            const auto result = StructurePlan::parseJson(json);
            QVERIFY2(!result.ok, "Expected parse failure");
            QCOMPARE(result.error.code, code);
            QCOMPARE(result.error.fieldPath, path);
            QCOMPARE(result.error.message, message);
        };
        const QByteArray head = R"({"schema":"bars.structure-plan/v1","title":"T","sections":[)";
        const QByteArray tail = R"(]})";

        expectError("[]", "invalid_type", "$", "$: must be an object");
        expectError(R"({"schema":"bars.structure-plan/v2","title":"T","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_value", "$.schema",
                    "$.schema: unsupported schema, expected bars.structure-plan/v1");
        expectError(R"({"schema":7,"title":"T","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_type", "$.schema", "$.schema: must be a string");
        expectError(R"({"schema":"bars.structure-plan/v1","title":7,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_type", "$.title", "$.title: must be a string");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":{}})",
                    "invalid_type", "$.sections", "$.sections: must be an array");
        expectError(head + "\"x\"" + tail, "invalid_type", "$.sections[0]", "$.sections[0]: must be an object");
        expectError(head + R"({"label":"A","kind":"refrao","bars":2})" + tail,
                    "invalid_value", "$.sections[0].kind",
                    "$.sections[0].kind: must be one of: intro, verse, chorus, bridge, interlude, outro");
        expectError(head + R"({"label":"A","kind":3,"bars":2})" + tail,
                    "invalid_type", "$.sections[0].kind", "$.sections[0].kind: must be a string");
        expectError(head + R"({"label":"A","kind":"verse","bars":"8"})" + tail,
                    "invalid_type", "$.sections[0].bars", "$.sections[0].bars: must be an integer");
        expectError(head + R"({"label":"A","kind":"verse","bars":8.5})" + tail,
                    "invalid_type", "$.sections[0].bars", "$.sections[0].bars: must be an integer");
        expectError(head + R"({"label":"A","kind":"verse","bars":2,"hint":5})" + tail,
                    "invalid_type", "$.sections[0].hint", "$.sections[0].hint: must be a string");
        expectError(head + R"({"label":"   ","kind":"verse","bars":2})" + tail,
                    "empty_value", "$.sections[0].label", "$.sections[0].label: must not be blank");
        expectError(head + R"({"label":"","kind":"verse","bars":2})" + tail,
                    "empty_value", "$.sections[0].label", "$.sections[0].label: must not be blank");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"   ","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "empty_value", "$.title", "$.title: must not be blank");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":"120","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_type", "$.bpm", "$.bpm: must be an integer");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":120.5,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_type", "$.bpm", "$.bpm: must be an integer");
    }

    void structurePlanEnforcesCountsAndRanges() {
        auto expectError = [](const QByteArray &json, const QString &code, const QString &path, const QString &message) {
            const auto result = StructurePlan::parseJson(json);
            QVERIFY2(!result.ok, "Expected parse failure");
            QCOMPARE(result.error.code, code);
            QCOMPARE(result.error.fieldPath, path);
            QCOMPARE(result.error.message, message);
        };
        const QString longLabel(81, QChar('a'));
        const QString longTitle(121, QChar('a'));
        const QString longHint(201, QChar('a'));

        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[]})",
                    "out_of_range", "$.sections", "$.sections: must have between 1 and 32 sections");
        QByteArray tooMany = R"({"schema":"bars.structure-plan/v1","title":"T","sections":[)";
        for (int i = 0; i < 33; ++i) {
            if (i) tooMany += ',';
            tooMany += R"({"label":"A","kind":"verse","bars":1})";
        }
        tooMany += "]}";
        expectError(tooMany, "out_of_range", "$.sections", "$.sections: must have between 1 and 32 sections");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":300,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "out_of_range", "$.bpm", "$.bpm: must be between 60 and 220");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":59,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "out_of_range", "$.bpm", "$.bpm: must be between 60 and 220");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","kind":"verse","bars":65}]})",
                    "out_of_range", "$.sections[0].bars", "$.sections[0].bars: must be between 0 and 64");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","sections":[{"label":"A","kind":"verse","bars":-1}]})",
                    "out_of_range", "$.sections[0].bars", "$.sections[0].bars: must be between 0 and 64");
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"sections\":[{\"label\":\"" +
                        longLabel.toUtf8() + "\",\"kind\":\"verse\",\"bars\":2}]}",
                    "out_of_range", "$.sections[0].label", "$.sections[0].label: must be at most 80 characters");
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"" + longTitle.toUtf8() +
                        "\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}",
                    "out_of_range", "$.title", "$.title: must be at most 120 characters");
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2,\"hint\":\"" +
                        longHint.toUtf8() + "\"}]}",
                    "out_of_range", "$.sections[0].hint", "$.sections[0].hint: must be at most 200 characters");

        // Boundary values are accepted.
        const QString maxLabel(80, QChar('a'));
        const QString maxTitle(120, QChar('a'));
        const QString maxHint(200, QChar('a'));
        QByteArray boundary = "{\"schema\":\"bars.structure-plan/v1\",\"title\":\"" + maxTitle.toUtf8()
                              + "\",\"bpm\":220,\"sections\":[";
        for (int i = 0; i < 32; ++i) {
            if (i) boundary += ',';
            boundary += "{\"label\":\"" + maxLabel.toUtf8() + "\",\"kind\":\"verse\",\"bars\":64,\"hint\":\""
                        + maxHint.toUtf8() + "\"}";
        }
        boundary += "]}";
        const auto ok = StructurePlan::parseJson(boundary);
        QVERIFY2(ok.ok, qPrintable(ok.error.message));
        QCOMPARE(ok.plan.sections.size(), 32);
        const auto minBpm = StructurePlan::parseJson(
            R"({"schema":"bars.structure-plan/v1","title":"T","bpm":60,"sections":[{"label":"A","kind":"verse","bars":0}]})");
        QVERIFY(minBpm.ok);
    }

    void structurePlanReportsMalformedJsonAndFiles() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        auto expectError = [](const QByteArray &json, const QString &code, const QString &path, const QString &message) {
            const auto result = StructurePlan::parseJson(json);
            QVERIFY2(!result.ok, "Expected parse failure");
            QCOMPARE(result.error.code, code);
            QCOMPARE(result.error.fieldPath, path);
            QCOMPARE(result.error.message, message);
        };
        expectError("{", "invalid_json", "$", "invalid JSON at line 1, column 2");
        expectError("{\n  \"schema\": \n", "invalid_json", "$",
                    QStringLiteral("invalid JSON at line 3, column 1"));

        const QString missing = dir.filePath(QStringLiteral("nope.bars.json"));
        const auto missingResult = StructurePlan::parseFile(missing);
        QVERIFY(!missingResult.ok);
        QCOMPARE(missingResult.error.code, QStringLiteral("file_not_found"));
        QCOMPARE(missingResult.error.fieldPath, QStringLiteral("$"));
        QCOMPARE(missingResult.error.message, QStringLiteral("plan file not found"));

        const QString canonicalPath = dir.filePath(QStringLiteral("ok.bars.json"));
        QVERIFY(write(canonicalPath, canonicalPlan()));
        const auto fileResult = StructurePlan::parseFile(canonicalPath);
        QVERIFY2(fileResult.ok, qPrintable(fileResult.error.message));
        QCOMPARE(fileResult.plan.title, QStringLiteral("Fita na Moqueta"));

        const QString unreadablePath = dir.filePath(QStringLiteral("dir.bars.json"));
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("dir.bars.json")));
        const auto unreadableResult = StructurePlan::parseFile(unreadablePath);
        QVERIFY(!unreadableResult.ok);
        QCOMPARE(unreadableResult.error.code, QStringLiteral("file_unreadable"));
        QCOMPARE(unreadableResult.error.fieldPath, QStringLiteral("$"));
        QCOMPARE(unreadableResult.error.message, QStringLiteral("plan file cannot be read"));

        const QString bigPath = dir.filePath(QStringLiteral("big.bars.json"));
        QByteArray big(StructurePlan::kMaxFileBytes + 1, ' ');
        QVERIFY(write(bigPath, big));
        const auto bigResult = StructurePlan::parseFile(bigPath);
        QVERIFY(!bigResult.ok);
        QCOMPARE(bigResult.error.code, QStringLiteral("file_too_large"));
        QCOMPARE(bigResult.error.fieldPath, QStringLiteral("$"));
        QCOMPARE(bigResult.error.message, QStringLiteral("plan file exceeds 64 KiB"));
    }

    void structurePlanMapsMarkerModeSections() {
        const auto plan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Verso"), StructurePlan::Kind::Verse, 2, QString()},
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 2, QString()},
        });
        const QString text = QStringLiteral(
            "[Intro]\n"
            "a letra abre\n"
            "\n"
            "fecha a entrada\n"
            "[Verso]\n"
            "rima um\n"
            "[Refrão]\n"
            "canta um\n"
            "canta dois\n"
            "canta três");
        const auto progress = StructurePlan::computeProgress(plan, text, 2);
        QCOMPARE(progress.sections.size(), 3);
        const auto &intro = progress.sections.at(0);
        QCOMPARE(intro.filledBars, 2);
        QCOMPARE(intro.excessBars, 0);
        QCOMPARE(intro.state, QStringLiteral("complete"));
        QCOMPARE(intro.startLine, 0);
        QCOMPARE(intro.endLine, 3);
        const auto &verso = progress.sections.at(1);
        QCOMPARE(verso.filledBars, 1);
        QCOMPARE(verso.excessBars, 0);
        QCOMPARE(verso.state, QStringLiteral("in_progress"));
        QCOMPARE(verso.startLine, 4);
        QCOMPARE(verso.endLine, 5);
        const auto &refrao = progress.sections.at(2);
        QCOMPARE(refrao.filledBars, 2);
        QCOMPARE(refrao.excessBars, 1);
        QCOMPARE(refrao.state, QStringLiteral("complete"));
        QCOMPARE(refrao.startLine, 6);
        QCOMPARE(refrao.endLine, 9);
        QCOMPARE(progress.activeSection, 0);
        QCOMPARE(StructurePlan::computeProgress(plan, text, 9).activeSection, 2);
        QCOMPARE(StructurePlan::computeProgress(plan, text, 0).activeSection, 0);
        QCOMPARE(StructurePlan::computeProgress(plan, text, 4).activeSection, 1);
        QCOMPARE(StructurePlan::computeProgress(plan, text, 10).activeSection, -1);
    }

    void structurePlanMarkerMatchingToleratesCaseAccentsWhitespace() {
        const auto plan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Verso"), StructurePlan::Kind::Verse, 2, QString()},
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 2, QString()},
        });
        const QString text = QStringLiteral(
            "[ intro ]\n"
            "linha\n"
            "[Ponte]\n"
            "nada\n"
            "[REFRAO]\n"
            "um\n"
            "dois\n"
            "tres");
        const auto progress = StructurePlan::computeProgress(plan, text, 3);
        QCOMPARE(progress.sections.at(0).filledBars, 1);
        QCOMPARE(progress.sections.at(0).state, QStringLiteral("in_progress"));
        QCOMPARE(progress.sections.at(0).startLine, 0);
        QCOMPARE(progress.sections.at(0).endLine, 1);
        QCOMPARE(progress.sections.at(1).startLine, -1);
        QCOMPARE(progress.sections.at(1).endLine, -1);
        QCOMPARE(progress.sections.at(1).filledBars, 0);
        QCOMPARE(progress.sections.at(1).excessBars, 0);
        QCOMPARE(progress.sections.at(1).state, QStringLiteral("empty"));
        QCOMPARE(progress.sections.at(2).filledBars, 2);
        QCOMPARE(progress.sections.at(2).excessBars, 1);
        QCOMPARE(progress.sections.at(2).state, QStringLiteral("complete"));
        QCOMPARE(progress.sections.at(2).startLine, 4);
        QCOMPARE(progress.sections.at(2).endLine, 7);
        QCOMPARE(progress.activeSection, -1);
        QCOMPARE(StructurePlan::computeProgress(plan, text, 2).activeSection, -1);

        // Duplicate labels bind in plan order; a third marker stays unmatched.
        const auto dupPlan = planWith({
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 1, QString()},
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 1, QString()},
        });
        const QString dupText = QStringLiteral(
            "[Refrão]\n"
            "um\n"
            "[refrao]\n"
            "dois\n"
            "[REFRÃO]\n"
            "tres");
        const auto dup = StructurePlan::computeProgress(dupPlan, dupText, 4);
        QCOMPARE(dup.sections.at(0).startLine, 0);
        QCOMPARE(dup.sections.at(0).endLine, 1);
        QCOMPARE(dup.sections.at(0).filledBars, 1);
        QCOMPARE(dup.sections.at(1).startLine, 2);
        QCOMPARE(dup.sections.at(1).endLine, 3);
        QCOMPARE(dup.sections.at(1).filledBars, 1);
        QCOMPARE(dup.activeSection, -1);
        QCOMPARE(StructurePlan::computeProgress(dupPlan, dupText, 3).activeSection, 1);
    }

    void structurePlanFallsBackToPositionalMapping() {
        const auto plan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Verso"), StructurePlan::Kind::Verse, 2, QString()},
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 2, QString()},
        });
        const QString eight = QStringLiteral("a\nb\nc\nd\ne\nf\ng\nh");
        const auto p8 = StructurePlan::computeProgress(plan, eight, 0);
        QCOMPARE(p8.sections.at(0).startLine, 0);
        QCOMPARE(p8.sections.at(0).endLine, 1);
        QCOMPARE(p8.sections.at(0).filledBars, 2);
        QCOMPARE(p8.sections.at(0).state, QStringLiteral("complete"));
        QCOMPARE(p8.sections.at(1).startLine, 2);
        QCOMPARE(p8.sections.at(1).endLine, 3);
        QCOMPARE(p8.sections.at(1).filledBars, 2);
        QCOMPARE(p8.sections.at(2).startLine, 4);
        QCOMPARE(p8.sections.at(2).endLine, 7);
        QCOMPARE(p8.sections.at(2).filledBars, 2);
        QCOMPARE(p8.sections.at(2).excessBars, 2);
        QCOMPARE(p8.sections.at(2).state, QStringLiteral("complete"));
        QCOMPARE(StructurePlan::computeProgress(plan, eight, 6).activeSection, 2);

        const QString three = QStringLiteral("a\nb\nc");
        const auto p3 = StructurePlan::computeProgress(plan, three, 2);
        QCOMPARE(p3.sections.at(0).filledBars, 2);
        QCOMPARE(p3.sections.at(0).state, QStringLiteral("complete"));
        QCOMPARE(p3.sections.at(1).startLine, 2);
        QCOMPARE(p3.sections.at(1).endLine, 2);
        QCOMPARE(p3.sections.at(1).filledBars, 1);
        QCOMPARE(p3.sections.at(1).state, QStringLiteral("in_progress"));
        QCOMPARE(p3.sections.at(2).startLine, -1);
        QCOMPARE(p3.sections.at(2).endLine, -1);
        QCOMPARE(p3.sections.at(2).filledBars, 0);
        QCOMPARE(p3.sections.at(2).excessBars, 0);
        QCOMPARE(p3.sections.at(2).state, QStringLiteral("empty"));
        QCOMPARE(p3.activeSection, 1);

        // Blank and unmatched-marker lines occupy positional slots but do not fill them.
        const QString gappy = QStringLiteral("a\n\n[Ponte]\nc\nd\ne");
        const auto pg = StructurePlan::computeProgress(plan, gappy, 0);
        QCOMPARE(pg.sections.at(0).startLine, 0);
        QCOMPARE(pg.sections.at(0).endLine, 1);
        QCOMPARE(pg.sections.at(0).filledBars, 1);
        QCOMPARE(pg.sections.at(0).state, QStringLiteral("in_progress"));
        QCOMPARE(pg.sections.at(1).startLine, 2);
        QCOMPARE(pg.sections.at(1).endLine, 3);
        QCOMPARE(pg.sections.at(1).filledBars, 1);
        QCOMPARE(pg.sections.at(1).endLine, 3);
        QCOMPARE(pg.sections.at(2).startLine, 4);
        QCOMPARE(pg.sections.at(2).endLine, 5);
        QCOMPARE(pg.sections.at(2).filledBars, 2);
    }

    void structurePlanCountsFilledExcessAndStates() {
        const auto plan = planWith({
            {QStringLiteral("Vaia"), StructurePlan::Kind::Intro, 2, QStringLiteral("nota")},
            {QStringLiteral("Divisor"), StructurePlan::Kind::Interlude, 0, QString()},
            {QStringLiteral("Fim"), StructurePlan::Kind::Outro, 2, QString()},
        });

        // Marker mode 0-bar divider is neutral: content lines count nowhere.
        const QString marked = QStringLiteral(
            "[Vaia]\n"
            "um\n"
            "dois\n"
            "[Divisor]\n"
            "   \n"
            "linha\n"
            "outra\n"
            "[Fim]\n"
            "um");
        const auto pm = StructurePlan::computeProgress(plan, marked, 0);
        QCOMPARE(pm.sections.at(0).filledBars, 2);
        QCOMPARE(pm.sections.at(0).excessBars, 0);
        QCOMPARE(pm.sections.at(0).state, QStringLiteral("complete"));
        QCOMPARE(pm.sections.at(0).hint, QStringLiteral("nota"));
        QCOMPARE(pm.sections.at(1).targetBars, 0);
        QCOMPARE(pm.sections.at(1).filledBars, 0);
        QCOMPARE(pm.sections.at(1).excessBars, 0);
        QCOMPARE(pm.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(pm.sections.at(1).startLine, 3);
        QCOMPARE(pm.sections.at(1).endLine, 6);
        QCOMPARE(pm.sections.at(2).filledBars, 1);
        QCOMPARE(pm.sections.at(2).state, QStringLiteral("in_progress"));

        // Empty document: map still exists, every section empty.
        const auto emptyPlan = planWith({
            {QStringLiteral("A"), StructurePlan::Kind::Verse, 2, QString()},
        });
        const auto pe = StructurePlan::computeProgress(emptyPlan, QString(), 0);
        QCOMPARE(pe.sections.size(), 1);
        QCOMPARE(pe.sections.at(0).filledBars, 0);
        QCOMPARE(pe.sections.at(0).excessBars, 0);
        QCOMPARE(pe.sections.at(0).state, QStringLiteral("empty"));

        // Positional 0-bar non-last section owns nothing but stays a no_bars divider.
        const QString positional = QStringLiteral("um\ndois\ntres");
        const auto pp = StructurePlan::computeProgress(plan, positional, 0);
        QCOMPARE(pp.sections.at(0).filledBars, 2);
        QCOMPARE(pp.sections.at(1).startLine, -1);
        QCOMPARE(pp.sections.at(1).endLine, -1);
        QCOMPARE(pp.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(pp.sections.at(1).filledBars, 0);
        QCOMPARE(pp.sections.at(1).excessBars, 0);
        QCOMPARE(pp.sections.at(2).startLine, 2);
        QCOMPARE(pp.sections.at(2).filledBars, 1);
        QCOMPARE(pp.sections.at(2).state, QStringLiteral("in_progress"));
        QCOMPARE(StructurePlan::computeProgress(plan, positional, 2).activeSection, 2);
    }

    void structurePlanCountsLengthsInCodePoints() {
        const QString mic = QStringLiteral("🎤");
        const QString title65 = mic.repeated(65);
        const QString title120 = mic.repeated(120);
        const QString title121 = mic.repeated(121);
        const QString label80 = mic.repeated(80);
        const QString label81 = mic.repeated(81);
        const QString hint200 = mic.repeated(200);
        const QString hint201 = mic.repeated(201);

        const auto makePlan = [](const QString &title, const QString &label, const QString &hint) {
            return (QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"") + title
                    + QStringLiteral("\",\"sections\":[{\"label\":\"") + label
                    + QStringLiteral("\",\"kind\":\"verse\",\"bars\":2,\"hint\":\"") + hint
                    + QStringLiteral("\"}]}"))
                .toUtf8();
        };

        const auto title65Plan = StructurePlan::parseJson(makePlan(title65, label80, hint200));
        QVERIFY2(title65Plan.ok, qPrintable(title65Plan.error.message));
        QCOMPARE(title65Plan.plan.title, title65);
        QCOMPARE(title65Plan.plan.sections.at(0).label, label80);
        QCOMPARE(title65Plan.plan.sections.at(0).hint, hint200);

        const auto title120Plan = StructurePlan::parseJson(makePlan(title120, label80, hint200));
        QVERIFY2(title120Plan.ok, qPrintable(title120Plan.error.message));

        const auto badTitle = StructurePlan::parseJson(makePlan(title121, label80, hint200));
        QVERIFY(!badTitle.ok);
        QCOMPARE(badTitle.error.code, QStringLiteral("out_of_range"));
        QCOMPARE(badTitle.error.fieldPath, QStringLiteral("$.title"));
        QCOMPARE(badTitle.error.message, QStringLiteral("$.title: must be at most 120 characters"));

        const auto badLabel = StructurePlan::parseJson(makePlan(title65, label81, hint200));
        QVERIFY(!badLabel.ok);
        QCOMPARE(badLabel.error.code, QStringLiteral("out_of_range"));
        QCOMPARE(badLabel.error.fieldPath, QStringLiteral("$.sections[0].label"));
        QCOMPARE(badLabel.error.message, QStringLiteral("$.sections[0].label: must be at most 80 characters"));

        const auto badHint = StructurePlan::parseJson(makePlan(title65, label80, hint201));
        QVERIFY(!badHint.ok);
        QCOMPARE(badHint.error.code, QStringLiteral("out_of_range"));
        QCOMPARE(badHint.error.fieldPath, QStringLiteral("$.sections[0].hint"));
        QCOMPARE(badHint.error.message, QStringLiteral("$.sections[0].hint: must be at most 200 characters"));
    }

    void structurePlanMarkerAcceptsUnicodeWhitespace() {
        const auto plan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
        });
        const QString text = QStringLiteral("\u00A0[Intro]\u00A0\nlinha");
        const auto progress = StructurePlan::computeProgress(plan, text, 0);
        QCOMPARE(progress.sections.size(), 1);
        QCOMPARE(progress.sections.at(0).startLine, 0);
        QCOMPARE(progress.sections.at(0).endLine, 1);
        QCOMPARE(progress.sections.at(0).filledBars, 1);
        QCOMPARE(progress.sections.at(0).excessBars, 0);
        QCOMPARE(progress.sections.at(0).state, QStringLiteral("in_progress"));
        QCOMPARE(progress.activeSection, 0);
    }

    void structurePlanZeroBarDividersAndCrlfEdges() {
        // A 0-bar marker divider with content lines reports neutral 0/0.
        const auto dividerPlan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Divisor"), StructurePlan::Kind::Interlude, 0, QString()},
            {QStringLiteral("Verso"), StructurePlan::Kind::Verse, 2, QString()},
        });
        const QString dividerText = QStringLiteral(
            "[Intro]\n"
            "um\n"
            "dois\n"
            "[Divisor]\n"
            "linha um\n"
            "linha dois\n"
            "[Verso]\n"
            "tres");
        const auto divider = StructurePlan::computeProgress(dividerPlan, dividerText, 4);
        QCOMPARE(divider.sections.at(1).startLine, 3);
        QCOMPARE(divider.sections.at(1).endLine, 5);
        QCOMPARE(divider.sections.at(1).targetBars, 0);
        QCOMPARE(divider.sections.at(1).filledBars, 0);
        QCOMPARE(divider.sections.at(1).excessBars, 0);
        QCOMPARE(divider.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(divider.activeSection, 1);

        // Positional non-last 0-bar section owns no lines (-1/-1) and stays no_bars.
        const QString fourLines = QStringLiteral("um\ndois\ntres\nquatro");
        const auto positional = StructurePlan::computeProgress(dividerPlan, fourLines, 2);
        QCOMPARE(positional.sections.at(0).startLine, 0);
        QCOMPARE(positional.sections.at(0).endLine, 1);
        QCOMPARE(positional.sections.at(0).filledBars, 2);
        QCOMPARE(positional.sections.at(1).startLine, -1);
        QCOMPARE(positional.sections.at(1).endLine, -1);
        QCOMPARE(positional.sections.at(1).filledBars, 0);
        QCOMPARE(positional.sections.at(1).excessBars, 0);
        QCOMPARE(positional.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(positional.sections.at(2).startLine, 2);
        QCOMPARE(positional.sections.at(2).endLine, 3);
        QCOMPARE(positional.sections.at(2).filledBars, 2);
        QCOMPARE(positional.sections.at(2).state, QStringLiteral("complete"));
        QCOMPARE(positional.activeSection, 2);

        // Last positional 0-bar section owns the tail but still counts nothing.
        const auto lastZeroPlan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Fim"), StructurePlan::Kind::Outro, 0, QString()},
        });
        const auto lastZero = StructurePlan::computeProgress(lastZeroPlan, fourLines, 2);
        QCOMPARE(lastZero.sections.at(0).startLine, 0);
        QCOMPARE(lastZero.sections.at(0).endLine, 1);
        QCOMPARE(lastZero.sections.at(0).filledBars, 2);
        QCOMPARE(lastZero.sections.at(1).startLine, 2);
        QCOMPARE(lastZero.sections.at(1).endLine, 3);
        QCOMPARE(lastZero.sections.at(1).filledBars, 0);
        QCOMPARE(lastZero.sections.at(1).excessBars, 0);
        QCOMPARE(lastZero.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(lastZero.activeSection, 1);

        // A 0-bar section past the document end is unmapped but remains no_bars.
        const auto pastEndPlan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Fim"), StructurePlan::Kind::Outro, 0, QString()},
        });
        const auto pastEnd = StructurePlan::computeProgress(pastEndPlan, QStringLiteral("um\ndois"), 0);
        QCOMPARE(pastEnd.sections.at(1).startLine, -1);
        QCOMPARE(pastEnd.sections.at(1).endLine, -1);
        QCOMPARE(pastEnd.sections.at(1).filledBars, 0);
        QCOMPARE(pastEnd.sections.at(1).excessBars, 0);
        QCOMPARE(pastEnd.sections.at(1).state, QStringLiteral("no_bars"));

        const auto nonLastPastEnd = StructurePlan::computeProgress(dividerPlan, QStringLiteral("um"), 0);
        QCOMPARE(nonLastPastEnd.sections.at(1).startLine, -1);
        QCOMPARE(nonLastPastEnd.sections.at(1).endLine, -1);
        QCOMPARE(nonLastPastEnd.sections.at(1).state, QStringLiteral("no_bars"));
        QCOMPARE(nonLastPastEnd.sections.at(2).startLine, -1);
        QCOMPARE(nonLastPastEnd.sections.at(2).endLine, -1);
        QCOMPARE(nonLastPastEnd.sections.at(2).state, QStringLiteral("empty"));

        // CRLF marker lines still bind sections and never fill.
        const auto crlfMarkerPlan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Refrão"), StructurePlan::Kind::Chorus, 2, QString()},
        });
        const QString crlfMarkers = QStringLiteral("[Intro]\r\num\r\ndois\r\n[Refrão]\r\ntres");
        const auto crlfMarker = StructurePlan::computeProgress(crlfMarkerPlan, crlfMarkers, 4);
        QCOMPARE(crlfMarker.sections.at(0).startLine, 0);
        QCOMPARE(crlfMarker.sections.at(0).endLine, 2);
        QCOMPARE(crlfMarker.sections.at(0).filledBars, 2);
        QCOMPARE(crlfMarker.sections.at(0).state, QStringLiteral("complete"));
        QCOMPARE(crlfMarker.sections.at(1).startLine, 3);
        QCOMPARE(crlfMarker.sections.at(1).endLine, 4);
        QCOMPARE(crlfMarker.sections.at(1).filledBars, 1);
        QCOMPARE(crlfMarker.sections.at(1).state, QStringLiteral("in_progress"));
        QCOMPARE(crlfMarker.activeSection, 1);

        // CRLF positional lines count as content and keep their line numbers.
        const auto crlfPositionalPlan = planWith({
            {QStringLiteral("Intro"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("Verso"), StructurePlan::Kind::Verse, 2, QString()},
        });
        const QString crlfPositionalText = QStringLiteral("a\r\nb\r\nc\r\nd");
        const auto crlfPositional = StructurePlan::computeProgress(crlfPositionalPlan, crlfPositionalText, 3);
        QCOMPARE(crlfPositional.sections.at(0).startLine, 0);
        QCOMPARE(crlfPositional.sections.at(0).endLine, 1);
        QCOMPARE(crlfPositional.sections.at(0).filledBars, 2);
        QCOMPARE(crlfPositional.sections.at(0).excessBars, 0);
        QCOMPARE(crlfPositional.sections.at(1).startLine, 2);
        QCOMPARE(crlfPositional.sections.at(1).endLine, 3);
        QCOMPARE(crlfPositional.sections.at(1).filledBars, 2);
        QCOMPARE(crlfPositional.sections.at(1).excessBars, 0);
        QCOMPARE(crlfPositional.activeSection, 1);
    }

    void structurePlanComputesActiveSectionFromCursor() {
        const auto plan = planWith({
            {QStringLiteral("A"), StructurePlan::Kind::Intro, 2, QString()},
            {QStringLiteral("B"), StructurePlan::Kind::Verse, 2, QString()},
        });
        const QString marked = QStringLiteral(
            "antes\n"
            "[A]\n"
            "um\n"
            "\n"
            "dois\n"
            "[B]\n"
            "tres");
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 0).activeSection, -1);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 1).activeSection, 0);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 3).activeSection, 0);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 4).activeSection, 0);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 5).activeSection, 1);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 6).activeSection, 1);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, 7).activeSection, -1);
        QCOMPARE(StructurePlan::computeProgress(plan, marked, -5).activeSection, -1);

        const QString positional = QStringLiteral("a\nb\n\nc");
        const auto pos = StructurePlan::computeProgress(plan, positional, 0);
        QCOMPARE(pos.sections.at(0).startLine, 0);
        QCOMPARE(pos.sections.at(0).endLine, 1);
        QCOMPARE(pos.sections.at(1).startLine, 2);
        QCOMPARE(pos.sections.at(1).endLine, 3);
        QCOMPARE(StructurePlan::computeProgress(plan, positional, 2).activeSection, 1);
        QCOMPARE(StructurePlan::computeProgress(plan, positional, 3).activeSection, 1);
    }

    void backendLoadsPlanAndRecomputesSongMapOnEdits() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("letra.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\nlinha tres\nlinha quatro\n"));
        QVERIFY(backend.openPath(lyricsPath));

        const QString planPath = dir.filePath(QStringLiteral("plano.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Plano","bpm":128,
            "sections":[{"label":"Verso","kind":"verse","bars":2,"hint":"seco"},
                        {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QSignalSpy planSpy(&backend, &Backend::planChanged);
        QSignalSpy mapSpy(&backend, &Backend::songMapChanged);
        QVERIFY(backend.loadPlan(planPath));
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planPath(), QFileInfo(planPath).absoluteFilePath());
        QCOMPARE(backend.planTitle(), QStringLiteral("Plano"));
        QCOMPARE(planSpy.count(), 1);
        QVERIFY(mapSpy.count() >= 1);

        QVariantList map = backend.songMap();
        QCOMPARE(map.size(), 2);
        QVariantMap first = map.at(0).toMap();
        const QStringList expectedKeys = {
            QStringLiteral("active"), QStringLiteral("endLine"), QStringLiteral("excessBars"),
            QStringLiteral("filledBars"), QStringLiteral("hint"), QStringLiteral("kind"),
            QStringLiteral("label"), QStringLiteral("startLine"), QStringLiteral("state"),
            QStringLiteral("targetBars")};
        QCOMPARE(first.keys(), expectedKeys);
        QCOMPARE(first.value("label").toString(), QStringLiteral("Verso"));
        QCOMPARE(first.value("kind").toString(), QStringLiteral("verse"));
        QCOMPARE(first.value("hint").toString(), QStringLiteral("seco"));
        QCOMPARE(first.value("targetBars").toInt(), 2);
        QCOMPARE(first.value("filledBars").toInt(), 2);
        QCOMPARE(first.value("excessBars").toInt(), 0);
        QCOMPARE(first.value("state").toString(), QStringLiteral("complete"));
        QCOMPARE(first.value("startLine").toInt(), 0);
        QCOMPARE(first.value("endLine").toInt(), 1);
        QCOMPARE(first.value("active").toBool(), true);
        QCOMPARE(backend.activeSectionIndex(), 0);
        QCOMPARE(map.at(1).toMap().value("state").toString(), QStringLiteral("complete"));

        TextDocFixture textFixture;
        QVERIFY2(textFixture.isValid(), "Could not create a QML TextEdit document");
        QTextDocument *textDoc = textFixture.document();
        textDoc->setPlainText(QStringLiteral("linha um\nlinha dois\nlinha tres\nlinha quatro"));
        backend.attachDocument(textFixture.quickDocument());
        QTRY_COMPARE(backend.songMap().at(0).toMap().value("state").toString(), QStringLiteral("complete"));

        textDoc->setPlainText(QStringLiteral("linha um\nlinha dois\nlinha tres"));
        backend.onDocumentEdited();
        QTRY_COMPARE(backend.songMap().at(1).toMap().value("filledBars").toInt(), 1);
        QCOMPARE(backend.songMap().at(1).toMap().value("state").toString(), QStringLiteral("in_progress"));

        // Clearing a line moves the slot back to unfilled.
        textDoc->setPlainText(QStringLiteral("linha um\n\nlinha tres"));
        backend.onDocumentEdited();
        QTRY_COMPARE(backend.songMap().at(0).toMap().value("filledBars").toInt(), 1);
        QCOMPARE(backend.songMap().at(0).toMap().value("state").toString(), QStringLiteral("in_progress"));
        QCOMPARE(backend.songMap().at(1).toMap().value("filledBars").toInt(), 1);
    }

    void backendDiscoversSidecarOnOpenAndClearsOnDocumentChange() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("musica.txt"));
        QVERIFY(write(lyricsPath, "[Verso]\nlinha um\n[Refrão]\nrefrao um\n"));
        const QString sidecarPath = lyricsPath + QStringLiteral(".bars.json");
        QVERIFY(write(sidecarPath, R"({"schema":"bars.structure-plan/v1","title":"Sidecar",
            "sections":[{"label":"Verso","kind":"verse","bars":2},
                        {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planPath(), sidecarPath);
        QCOMPARE(backend.planTitle(), QStringLiteral("Sidecar"));
        QCOMPARE(backend.songMap().size(), 2);
        QCOMPARE(backend.songMap().at(0).toMap().value("filledBars").toInt(), 1);
        QCOMPARE(backend.songMap().at(1).toMap().value("filledBars").toInt(), 1);
        QVERIFY(backend.errorMessage().isEmpty());

        // Opening another lyric file with no sidecar clears the plan silently.
        const QString otherPath = dir.filePath(QStringLiteral("outra.txt"));
        QVERIFY(write(otherPath, "sem plano\n"));
        QVERIFY(backend.openPath(otherPath));
        QVERIFY(!backend.hasPlan());
        QCOMPARE(backend.planPath(), QString());
        QCOMPARE(backend.planTitle(), QString());
        QVERIFY(backend.songMap().isEmpty());
        QCOMPARE(backend.activeSectionIndex(), -1);
        QVERIFY(backend.errorMessage().isEmpty());

        // A new document also clears any loaded plan.
        QVERIFY(backend.openPath(lyricsPath));
        QVERIFY(backend.hasPlan());
        backend.newDocument();
        QVERIFY(!backend.hasPlan());
        QCOMPARE(backend.planPath(), QString());
        QVERIFY(backend.songMap().isEmpty());
        QCOMPARE(backend.filePath(), QString());
    }

    void backendExplicitLoadTakesPrecedenceAndClearHidesPlan() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("musica.txt"));
        QVERIFY(write(lyricsPath, "[Um]\num\n"));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Do Lado","sections":[{"label":"Um","kind":"verse","bars":2}]})"));
        const QString explicitPath = dir.filePath(QStringLiteral("outro.bars.json"));
        QVERIFY(write(explicitPath, R"({"schema":"bars.structure-plan/v1","title":"Explícito","sections":[{"label":"Um","kind":"verse","bars":1},{"label":"Dois","kind":"chorus","bars":4}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        QCOMPARE(backend.planTitle(), QStringLiteral("Do Lado"));

        // Picker load routes to loadPlan and replaces the sidecar plan without touching the file path.
        picker.nextOpenPath = explicitPath;
        backend.requestLoadPlan();
        QCOMPARE(picker.openCalls, 1);
        QCOMPARE(picker.lastOpenTitle, QStringLiteral("Open structure plan"));
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planTitle(), QStringLiteral("Explícito"));
        QCOMPARE(backend.planPath(), QFileInfo(explicitPath).absoluteFilePath());
        QCOMPARE(backend.filePath(), QFileInfo(lyricsPath).absoluteFilePath());
        QCOMPARE(backend.songMap().size(), 2);

        // The picker flag resets: a later open goes back to opening lyrics.
        const QString otherLyrics = dir.filePath(QStringLiteral("outra.txt"));
        QVERIFY(write(otherLyrics, "outra\n"));
        picker.nextOpenPath = otherLyrics;
        backend.requestOpen();
        QCOMPARE(picker.openCalls, 2);
        QCOMPARE(backend.filePath(), QFileInfo(otherLyrics).absoluteFilePath());

        // Explicit load replaces the active plan again, then clearPlan hides it without deleting files.
        QVERIFY(backend.loadPlan(explicitPath));
        QCOMPARE(backend.planTitle(), QStringLiteral("Explícito"));
        backend.clearPlan();
        QVERIFY(!backend.hasPlan());
        QCOMPARE(backend.planPath(), QString());
        QCOMPARE(backend.planTitle(), QString());
        QVERIFY(backend.songMap().isEmpty());
        QCOMPARE(backend.activeSectionIndex(), -1);
        QVERIFY(QFileInfo::exists(explicitPath));
        QVERIFY(QFileInfo::exists(lyricsPath + QStringLiteral(".bars.json")));
    }

    void backendKeepsPreviousPlanOnInvalidLoad() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("letra.txt"));
        QVERIFY(write(lyricsPath, "um\ndois\ntres\nquatro\n"));
        const QString goodPath = dir.filePath(QStringLiteral("bom.bars.json"));
        QVERIFY(write(goodPath, R"({"schema":"bars.structure-plan/v1","title":"Bom","sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        const QString badPath = dir.filePath(QStringLiteral("ruim.bars.json"));
        QVERIFY(write(badPath, R"({"schema":"bars.structure-plan/v1","title":"Ruim","sections":[{"label":"Verso","kind":"verse"}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        QVERIFY(backend.loadPlan(goodPath));
        const QVariantList beforeMap = backend.songMap();

        QVERIFY(!backend.loadPlan(badPath));
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planPath(), QFileInfo(goodPath).absoluteFilePath());
        QCOMPARE(backend.planTitle(), QStringLiteral("Bom"));
        QCOMPARE(backend.songMap(), beforeMap);
        QVERIFY(backend.errorMessage().contains(QStringLiteral("ruim.bars.json")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.sections[0].bars")));

        // Invalid sidecar on open leaves the lyrics loaded, empty plan and an error.
        const QString brokenLyrics = dir.filePath(QStringLiteral("quebrada.txt"));
        QVERIFY(write(brokenLyrics, "linha nova\n"));
        QVERIFY(write(brokenLyrics + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"X","sections":[{"label":"A","kind":"verse","bars":99}]})"));
        QVERIFY(backend.openPath(brokenLyrics));
        QCOMPARE(backend.filePath(), QFileInfo(brokenLyrics).absoluteFilePath());
        QCOMPARE(backend.loadedText(), QStringLiteral("linha nova\n"));
        QVERIFY(!backend.hasPlan());
        QVERIFY(backend.songMap().isEmpty());
        QVERIFY(backend.errorMessage().contains(QStringLiteral("quebrada.txt.bars.json"))
                || backend.errorMessage().contains(QStringLiteral("quebrada.txt")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.sections[0].bars")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("between 0 and 64")));
    }

    void backendPlanDoesNotTouchDocumentOrDirtyState() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString lyricsPath = dir.filePath(QStringLiteral("letra.txt"));
        QVERIFY(write(lyricsPath, "base\n"));
        QVERIFY(backend.openPath(lyricsPath));
        TextDocFixture textFixture;
        QVERIFY2(textFixture.isValid(), "Could not create a QML TextEdit document");
        QTextDocument *textDoc = textFixture.document();
        textDoc->setPlainText(QStringLiteral("base\neditada\n"));
        backend.attachDocument(textFixture.quickDocument());
        backend.onDocumentEdited();
        QVERIFY(backend.dirty());
        const QString fileBefore = backend.filePath();
        const bool metronomeBefore = backend.metronomeRunning();
        const QString loadedBefore = backend.loadedText();

        const QString planPath = dir.filePath(QStringLiteral("plano.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Plano","bpm":200,
            "sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        const QString badPath = dir.filePath(QStringLiteral("bad.bars.json"));
        QVERIFY(write(badPath, "{"));

        QSignalSpy dirtySpy(&backend, &Backend::dirtyChanged);
        QSignalSpy fileSpy(&backend, &Backend::fileChanged);
        QSignalSpy reloadSpy(&backend, &Backend::documentReloaded);
        QVERIFY(backend.loadPlan(planPath));
        QVERIFY(backend.loadPlan(badPath) == false);
        QVERIFY(backend.loadPlan(planPath));
        backend.clearPlan();
        backend.requestLoadPlan();
        QCOMPARE(backend.dirty(), true);
        QCOMPARE(backend.filePath(), fileBefore);
        QCOMPARE(backend.bpm(), 200);
        QCOMPARE(backend.metronomeRunning(), metronomeBefore);
        QCOMPARE(backend.loadedText(), loadedBefore);
        QCOMPARE(textDoc->toPlainText(), QStringLiteral("base\neditada\n"));
        QCOMPARE(dirtySpy.count(), 0);
        QCOMPARE(fileSpy.count(), 0);
        QCOMPARE(reloadSpy.count(), 0);
    }

    void backendDiscardChangesRestoresSavedDocument() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString saved = QStringLiteral("linha salva\nverso dois\n");
        const QString lyricsPath = dir.filePath(QStringLiteral("discard.txt"));
        QVERIFY(write(lyricsPath, saved.toUtf8()));
        const QString planPath = dir.filePath(QStringLiteral("discard.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Plano Descarte","bpm":108,
            "sections":[{"label":"Verso","kind":"verse","bars":2},
                        {"label":"Refrão","kind":"chorus","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        QVERIFY(backend.loadPlan(planPath));
        const QString trackUrl = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        backend.player()->setTrackUrl(trackUrl);
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planPath(), QFileInfo(planPath).absoluteFilePath());
        QCOMPARE(backend.planTitle(), QStringLiteral("Plano Descarte"));
        QCOMPARE(backend.player()->trackUrl(), trackUrl);

        TextDocFixture textFixture;
        QVERIFY2(textFixture.isValid(), "Could not create a QML TextEdit document");
        QTextDocument *textDoc = textFixture.document();
        textDoc->setPlainText(saved);
        backend.attachDocument(textFixture.quickDocument());
        QVERIFY(!backend.dirty());

        const QString dirtyText = saved + QStringLiteral("linha nova\n");
        textDoc->setPlainText(dirtyText);
        backend.onDocumentEdited();
        QVERIFY(backend.dirty());
        backend.updateCursorPosition(dirtyText.size());
        QVERIFY(backend.cursorLine() != 0 || backend.cursorColumn() != 0);

        int reloadCount = 0;
        connect(&backend, &Backend::documentReloaded, &backend, [&] {
            ++reloadCount;
            textDoc->setPlainText(backend.loadedText());
            backend.onDocumentEdited();
        });
        QSignalSpy dirtySpy(&backend, &Backend::dirtyChanged);
        QSignalSpy reloadSpy(&backend, &Backend::documentReloaded);
        QSignalSpy trackSpy(backend.player(), &YtPlayer::trackUrlChanged);
        QSignalSpy stateSpy(backend.player(), &YtPlayer::playbackStateChanged);

        const QString filePathBefore = backend.filePath();
        const bool hasPlanBefore = backend.hasPlan();
        const QString planPathBefore = backend.planPath();
        const QString planTitleBefore = backend.planTitle();
        const QString trackBefore = backend.player()->trackUrl();
        const QString playbackBefore = backend.player()->playbackState();
        const int positionBefore = backend.player()->positionMs();
        const int durationBefore = backend.player()->durationMs();
        const int volumeBefore = backend.player()->volume();
        const bool loopBefore = backend.player()->loopEnabled();

        QVERIFY(QMetaObject::invokeMethod(&backend, "discardChanges"));
        QVERIFY(!backend.dirty());
        QCOMPARE(dirtySpy.count(), 1);
        QCOMPARE(reloadSpy.count(), 1);
        QCOMPARE(reloadCount, 1);
        QCOMPARE(backend.loadedText(), saved);
        QCOMPARE(textDoc->toPlainText(), saved);
        QCOMPARE(backend.cursorLine(), 0);
        QCOMPARE(backend.cursorColumn(), 0);
        QCOMPARE(backend.filePath(), filePathBefore);
        QCOMPARE(backend.hasPlan(), hasPlanBefore);
        QCOMPARE(backend.planPath(), planPathBefore);
        QCOMPARE(backend.planTitle(), planTitleBefore);
        QCOMPARE(backend.player()->trackUrl(), trackBefore);
        QCOMPARE(backend.player()->playbackState(), playbackBefore);
        QCOMPARE(backend.player()->positionMs(), positionBefore);
        QCOMPARE(backend.player()->durationMs(), durationBefore);
        QCOMPARE(backend.player()->volume(), volumeBefore);
        QCOMPARE(backend.player()->loopEnabled(), loopBefore);
        QCOMPARE(trackSpy.count(), 0);
        QCOMPARE(stateSpy.count(), 0);
        {
            QFile onDisk(lyricsPath);
            QVERIFY(onDisk.open(QIODevice::ReadOnly));
            QCOMPARE(onDisk.readAll(), saved.toUtf8());
        }

        // Clean discard reloads without reporting a dirty transition.
        const int dirtyCountAfterDiscard = dirtySpy.count();
        QVERIFY(QMetaObject::invokeMethod(&backend, "discardChanges"));
        QVERIFY(!backend.dirty());
        QCOMPARE(dirtySpy.count(), dirtyCountAfterDiscard);
        QCOMPARE(reloadSpy.count(), 2);
        QCOMPARE(reloadCount, 2);
        QCOMPARE(backend.loadedText(), saved);
        QCOMPARE(textDoc->toPlainText(), saved);
        QCOMPARE(backend.cursorLine(), 0);
        QCOMPARE(backend.cursorColumn(), 0);
        QCOMPARE(backend.filePath(), filePathBefore);
        QCOMPARE(backend.hasPlan(), hasPlanBefore);
        QCOMPARE(backend.planPath(), planPathBefore);
        QCOMPARE(backend.planTitle(), planTitleBefore);
        QCOMPARE(backend.player()->trackUrl(), trackBefore);
        QCOMPARE(backend.player()->playbackState(), playbackBefore);
        QCOMPARE(backend.player()->positionMs(), positionBefore);
        QCOMPARE(backend.player()->durationMs(), durationBefore);
        QCOMPARE(backend.player()->volume(), volumeBefore);
        QCOMPARE(backend.player()->loopEnabled(), loopBefore);
        QCOMPARE(trackSpy.count(), 0);
        QCOMPARE(stateSpy.count(), 0);

        // Untitled discard clears the draft back to an empty document.
        backend.newDocument();
        textDoc->setPlainText(QStringLiteral("rascunho"));
        backend.onDocumentEdited();
        QVERIFY(backend.dirty());
        QVERIFY(QMetaObject::invokeMethod(&backend, "discardChanges"));
        QVERIFY(!backend.dirty());
        QVERIFY(textDoc->toPlainText().isEmpty());
        QVERIFY(backend.loadedText().isEmpty());
        QVERIFY(backend.filePath().isEmpty());
    }

    void backendOpenSidecarWithBpmSetsEditorBpm() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        QCOMPARE(backend.bpm(), 125);

        // Sidecar bpm wins over the lyric's inline 128 BPM header on open.
        const QString lyricsA = dir.filePath(QStringLiteral("a.txt"));
        QVERIFY(write(lyricsA, "- BPM exato : 128 BPM\n[Verso]\nlinha um\n"));
        QVERIFY(write(lyricsA + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"A","bpm":92,"sections":[{"label":"Verso","kind":"verse","bars":2}]})"));
        QSignalSpy bpmSpy(&backend, &Backend::bpmChanged);
        QVERIFY(backend.openPath(lyricsA));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(bpmSpy.count(), 1);
        QVERIFY(!backend.dirty());

        // Boundaries 60 and 220 are applied exactly.
        const QString lyricsMin = dir.filePath(QStringLiteral("min.txt"));
        QVERIFY(write(lyricsMin, "linha\n"));
        QVERIFY(write(lyricsMin + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Min","bpm":60,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsMin));
        QCOMPARE(backend.bpm(), 60);
        const QString lyricsMax = dir.filePath(QStringLiteral("max.txt"));
        QVERIFY(write(lyricsMax, "linha\n"));
        QVERIFY(write(lyricsMax + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Max","bpm":220,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.openPath(lyricsMax));
        QCOMPARE(backend.bpm(), 220);

        // Adopting a plan whose bpm equals the current bpm emits no signal.
        QSignalSpy sameSpy(&backend, &Backend::bpmChanged);
        QVERIFY(backend.openPath(lyricsMax));
        QCOMPARE(backend.bpm(), 220);
        QCOMPARE(sameSpy.count(), 0);
    }

    void backendOpenSidecarWithoutBpmKeepsBpmAndHeaderRule() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        backend.setBpm(100);
        const char *noBpmPlan = R"({"schema":"bars.structure-plan/v1","title":"SemBpm","sections":[{"label":"A","kind":"verse","bars":1}]})";

        // Valid sidecar without bpm leaves the current BPM alone.
        const QString bare = dir.filePath(QStringLiteral("bare.txt"));
        QVERIFY(write(bare, "linha um\n"));
        QVERIFY(write(bare + QStringLiteral(".bars.json"), noBpmPlan));
        QSignalSpy spy(&backend, &Backend::bpmChanged);
        QVERIFY(backend.openPath(bare));
        QCOMPARE(backend.bpm(), 100);
        QCOMPARE(spy.count(), 0);

        // Carve-out: the lyric's own inline BPM header still applies when the plan has no bpm.
        const QString header = dir.filePath(QStringLiteral("header.txt"));
        QVERIFY(write(header, "- BPM exato : 128 BPM\nlinha\n"));
        QVERIFY(write(header + QStringLiteral(".bars.json"), noBpmPlan));
        QVERIFY(backend.openPath(header));
        QCOMPARE(backend.bpm(), 128);

        // No sidecar: previous BPM carries over.
        const QString plain = dir.filePath(QStringLiteral("plain.txt"));
        QVERIFY(write(plain, "so letra\n"));
        QVERIFY(backend.openPath(plain));
        QCOMPARE(backend.bpm(), 128);

        // Invalid sidecar: not adopted; inline header still applies.
        const QString badHeader = dir.filePath(QStringLiteral("badheader.txt"));
        QVERIFY(write(badHeader, "- BPM exato : 140 BPM\nlinha\n"));
        QVERIFY(write(badHeader + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Bad","bpm":300,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.openPath(badHeader));
        QCOMPARE(backend.bpm(), 140);
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.bpm")));
        QVERIFY(!backend.hasPlan());

        // Invalid sidecar without a header leaves BPM untouched.
        const QString badBare = dir.filePath(QStringLiteral("badbare.txt"));
        QVERIFY(write(badBare, "linha\n"));
        QVERIFY(write(badBare + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Bad","bpm":59,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.openPath(badBare));
        QCOMPARE(backend.bpm(), 140);
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.bpm")));
    }

    void backendPlanBpmOverridesInlineHeaderForDensity() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyric = QStringLiteral(
            "- BPM exato : 128 BPM\n"
            "[Verso 1]\n"
            "um dois três quatro cinco seis sete oito nove dez\n");
        const QString plan92 = R"({"schema":"bars.structure-plan/v1","title":"P92","bpm":92,"sections":[{"label":"Verso 1","kind":"verse","bars":2}]})";
        const QString planNoBpm = R"({"schema":"bars.structure-plan/v1","title":"PN","sections":[{"label":"Verso 1","kind":"verse","bars":2}]})";
        const int syllables = Phonetics::analyzeDocument(lyric, 125).lines.at(2).syllables;
        QVERIFY(syllables > 0);
        const int expected92 = static_cast<int>(Phonetics::densityForSyllables(syllables, 92));
        const int expected128 = static_cast<int>(Phonetics::densityForSyllables(syllables, 128));
        QVERIFY2(expected92 != expected128, "fixture line must discriminate 92 vs 128 density");
        auto densityAt = [&](Backend &b, int line) {
            const QVariantList metrics = b.lineMetrics();
            return line < metrics.size() ? metrics.at(line).toMap().value(QStringLiteral("density")).toInt() : -1;
        };

        // Sidecar bpm 92 wins over the inline 128 header for gutter density too.
        const QString sidecar92 = dir.filePath(QStringLiteral("sidecar92.txt"));
        QVERIFY(write(sidecar92, lyric.toUtf8()));
        QVERIFY(write(sidecar92 + QStringLiteral(".bars.json"), plan92.toUtf8()));
        QVERIFY(backend.openPath(sidecar92));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(densityAt(backend, 2), expected92);

        // Explicit loadPlan with bpm 92 while a header-128 lyric is open sets density to 92.
        const QString headerOnly = dir.filePath(QStringLiteral("headeronly.txt"));
        QVERIFY(write(headerOnly, lyric.toUtf8()));
        QVERIFY(backend.openPath(headerOnly));
        QCOMPARE(backend.bpm(), 128);
        QCOMPARE(densityAt(backend, 2), expected128);
        const QString planFile = dir.filePath(QStringLiteral("plan92.bars.json"));
        QVERIFY(write(planFile, plan92.toUtf8()));
        QVERIFY(backend.loadPlan(planFile));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(densityAt(backend, 2), expected92);

        // Existing inline header rule stays intact when the plan carries no bpm or is invalid.
        const QString noBpm = dir.filePath(QStringLiteral("nobpm.txt"));
        QVERIFY(write(noBpm, lyric.toUtf8()));
        QVERIFY(write(noBpm + QStringLiteral(".bars.json"), planNoBpm.toUtf8()));
        QVERIFY(backend.openPath(noBpm));
        QCOMPARE(backend.bpm(), 128);
        QCOMPARE(densityAt(backend, 2), expected128);

        const QString invalid = dir.filePath(QStringLiteral("invalid.txt"));
        QVERIFY(write(invalid, lyric.toUtf8()));
        QVERIFY(write(invalid + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"Bad","bpm":300,"sections":[{"label":"Verso 1","kind":"verse","bars":2}]})"));
        QVERIFY(backend.openPath(invalid));
        QCOMPARE(backend.bpm(), 128);
        QCOMPARE(densityAt(backend, 2), expected128);
    }

    void nadaGutterDensityUsesAdoptedPlanBpmOverInlineHeader() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyric = QStringLiteral(
            "- BPM exato : 128 BPM\n"
            "[Verso 1]\n"
            "um dois três quatro cinco seis sete oito nove dez\n");
        const QString headerPath = dir.filePath(QStringLiteral("header.txt"));
        QVERIFY(write(headerPath, lyric.toUtf8()));
        const QString planPath = dir.filePath(QStringLiteral("plan92.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"P92","bpm":92,"sections":[{"label":"Verso 1","kind":"verse","bars":2}]})"));
        const int syllables = Phonetics::analyzeDocument(lyric, 125).lines.at(2).syllables;
        const int expected92 = static_cast<int>(Phonetics::densityForSyllables(syllables, 92));
        const int expected128 = static_cast<int>(Phonetics::densityForSyllables(syllables, 128));
        QVERIFY2(expected92 != expected128, "fixture line must discriminate 92 vs 128 density");
        QVERIFY(backend.openPath(headerPath));
        QCOMPARE(backend.bpm(), 128);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ytPlayer", backend.player());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *gutter = item(window->contentItem(), "gutter");
        QVERIFY(gutter);
        auto gutterDensity = [&](int line) {
            const QVariantList metrics = gutter->property("lineMetrics").toList();
            return line < metrics.size() ? metrics.at(line).toMap().value(QStringLiteral("density")).toInt() : -1;
        };
        QTRY_COMPARE(gutterDensity(2), expected128);

        // Adopting a plan bpm while the header-128 lyric is open recomputes the QML gutter.
        QVERIFY(backend.loadPlan(planPath));
        QCOMPARE(backend.bpm(), 92);
        QTRY_COMPARE(gutterDensity(2), expected92);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void backendExplicitLoadPlanAppliesBpm() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyrics = dir.filePath(QStringLiteral("letra.txt"));
        QVERIFY(write(lyrics, "linha\n"));
        QVERIFY(backend.openPath(lyrics));
        QCOMPARE(backend.bpm(), 125);

        const QString plan92 = dir.filePath(QStringLiteral("p92.bars.json"));
        QVERIFY(write(plan92, R"({"schema":"bars.structure-plan/v1","title":"P92","bpm":92,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        const QString planNoBpm = dir.filePath(QStringLiteral("pnobpm.bars.json"));
        QVERIFY(write(planNoBpm, R"({"schema":"bars.structure-plan/v1","title":"PN","sections":[{"label":"A","kind":"verse","bars":1}]})"));
        const QString planBad = dir.filePath(QStringLiteral("pbad.bars.json"));
        QVERIFY(write(planBad, R"({"schema":"bars.structure-plan/v1","title":"PBad","bpm":221,"sections":[{"label":"A","kind":"verse","bars":1}]})"));

        QSignalSpy spy(&backend, &Backend::bpmChanged);
        QVERIFY(backend.loadPlan(plan92));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(spy.count(), 1);

        // Plan without bpm leaves BPM unchanged (never resets to 125).
        QVERIFY(backend.loadPlan(planNoBpm));
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(spy.count(), 1);

        // Manual override sticks through a plan without bpm...
        backend.setBpm(150);
        QCOMPARE(backend.bpm(), 150);
        QVERIFY(backend.loadPlan(planNoBpm));
        QCOMPARE(backend.bpm(), 150);

        // ...and loading the same unchanged plan with bpm re-applies its bpm.
        QVERIFY(backend.loadPlan(plan92));
        QCOMPARE(backend.bpm(), 92);
        backend.setBpm(100);
        QCOMPARE(backend.bpm(), 100);
        QVERIFY(backend.loadPlan(plan92));
        QCOMPARE(backend.bpm(), 92);

        // Invalid explicit load leaves BPM and the previous plan untouched.
        QVERIFY(!backend.loadPlan(planBad));
        QCOMPARE(backend.bpm(), 92);
        QVERIFY(backend.hasPlan());
        QCOMPARE(backend.planPath(), QFileInfo(plan92).absoluteFilePath());
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.bpm")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("between 60 and 220")));
        QVERIFY(!backend.dirty());
    }

    void backendPlanBpmClearNewAndFailuresLeaveBpm() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyrics = dir.filePath(QStringLiteral("song.txt"));
        QVERIFY(write(lyrics, "linha\n"));
        QVERIFY(write(lyrics + QStringLiteral(".bars.json"),
                      R"({"schema":"bars.structure-plan/v1","title":"S","bpm":92,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.openPath(lyrics));
        QCOMPARE(backend.bpm(), 92);

        QVERIFY(!backend.metronomeRunning());
        backend.toggleMetronome();
        QVERIFY(backend.metronomeRunning());
        const int intervalAt92 = backend.metronomeIntervalMs();
        QCOMPARE(intervalAt92, qRound(60000.0 / 92));

        // clearPlan leaves BPM and a running pulse at the same interval.
        backend.clearPlan();
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(backend.metronomeRunning(), true);
        QCOMPARE(backend.metronomeIntervalMs(), intervalAt92);
        QVERIFY(!backend.hasPlan());

        // newDocument never resets BPM to 125 and leaves the pulse alone.
        backend.newDocument();
        QCOMPARE(backend.bpm(), 92);
        QCOMPARE(backend.metronomeRunning(), true);
        QCOMPARE(backend.metronomeIntervalMs(), intervalAt92);

        // Explicit load applies bpm and retimes the running pulse.
        const QString plan140 = dir.filePath(QStringLiteral("p140.bars.json"));
        QVERIFY(write(plan140, R"({"schema":"bars.structure-plan/v1","title":"P","bpm":140,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.loadPlan(plan140));
        QCOMPARE(backend.bpm(), 140);
        QCOMPARE(backend.metronomeRunning(), true);
        QCOMPARE(backend.metronomeIntervalMs(), qRound(60000.0 / 140));

        // Failed openPath leaves BPM and pulse untouched.
        QVERIFY(!backend.openPath(dir.filePath(QStringLiteral("missing.txt"))));
        QCOMPARE(backend.bpm(), 140);
        QCOMPARE(backend.metronomeRunning(), true);
        QCOMPARE(backend.metronomeIntervalMs(), qRound(60000.0 / 140));

        // Opening another lyric with no sidecar carries the current BPM over.
        const QString other = dir.filePath(QStringLiteral("other.txt"));
        QVERIFY(write(other, "outra\n"));
        QVERIFY(backend.openPath(other));
        QCOMPARE(backend.bpm(), 140);
        QCOMPARE(backend.metronomeRunning(), true);
        backend.toggleMetronome();
        QVERIFY(!backend.metronomeRunning());
    }

    void backendPlanBpmRetimesRunningMetronomeWithoutResettingBeat() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString lyrics = dir.filePath(QStringLiteral("tick.txt"));
        QVERIFY(write(lyrics, "linha\n"));
        QVERIFY(backend.openPath(lyrics));
        QCOMPARE(backend.bpm(), 125);
        QVERIFY(!backend.metronomeRunning());

        // Stopped pulse stays stopped on adoption; next start uses new BPM.
        const QString plan200 = dir.filePath(QStringLiteral("p200.bars.json"));
        QVERIFY(write(plan200, R"({"schema":"bars.structure-plan/v1","title":"P","bpm":200,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.loadPlan(plan200));
        QCOMPARE(backend.bpm(), 200);
        QVERIFY(!backend.metronomeRunning());
        backend.toggleMetronome();
        QVERIFY(backend.metronomeRunning());
        QCOMPARE(backend.metronomeIntervalMs(), qRound(60000.0 / 200));

        // Running pulse retimes without stopping or resetting the beat count.
        QTRY_VERIFY(backend.currentBeat() != 0);
        const int beatBefore = backend.currentBeat();
        const QString plan92 = dir.filePath(QStringLiteral("p92.bars.json"));
        QVERIFY(write(plan92, R"({"schema":"bars.structure-plan/v1","title":"P","bpm":92,"sections":[{"label":"A","kind":"verse","bars":1}]})"));
        QVERIFY(backend.loadPlan(plan92));
        QCOMPARE(backend.bpm(), 92);
        QVERIFY(backend.metronomeRunning());
        QCOMPARE(backend.currentBeat(), beatBefore);
        QCOMPARE(backend.metronomeIntervalMs(), qRound(60000.0 / 92));
        QTRY_VERIFY(backend.currentBeat() != beatBefore);
        backend.toggleMetronome();
        QVERIFY(!backend.metronomeRunning());
    }

    void backendSectionStartPositionAndActiveTracking() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString content = QStringLiteral("cabecalho\n[Verso]\nlinha um\nlinha dois\n[Refrão]\nlinha tres");
        const QString lyricsPath = dir.filePath(QStringLiteral("mapa.txt"));
        QVERIFY(write(lyricsPath, content.toUtf8()));
        const QString planPath = dir.filePath(QStringLiteral("mapa.bars.json"));
        QVERIFY(write(planPath, R"({"schema":"bars.structure-plan/v1","title":"Mapa",
            "sections":[{"label":"Verso","kind":"verse","bars":2},
                        {"label":"Refrão","kind":"chorus","bars":2},
                        {"label":"Ponte","kind":"bridge","bars":2}]})"));
        QVERIFY(backend.openPath(lyricsPath));
        QVERIFY(backend.loadPlan(planPath));

        // Without an attached document, positions are raw-text offsets.
        QCOMPARE(backend.sectionStartPosition(0), content.indexOf(QStringLiteral("[Verso]")));
        QCOMPARE(backend.sectionStartPosition(1), content.indexOf(QStringLiteral("[Refrão]")));
        QCOMPARE(backend.sectionStartPosition(2), -1);
        QCOMPARE(backend.sectionStartPosition(-1), -1);
        QCOMPARE(backend.sectionStartPosition(99), -1);

        TextDocFixture textFixture;
        QVERIFY2(textFixture.isValid(), "Could not create a QML TextEdit document");
        textFixture.document()->setPlainText(content);
        backend.attachDocument(textFixture.quickDocument());
        QCOMPARE(backend.sectionStartPosition(0), content.indexOf(QStringLiteral("[Verso]")));
        QCOMPARE(backend.sectionStartPosition(1), content.indexOf(QStringLiteral("[Refrão]")));

        QSignalSpy mapSpy(&backend, &Backend::songMapChanged);
        QCOMPARE(backend.activeSectionIndex(), -1);
        backend.updateCursorPosition(content.indexOf(QStringLiteral("[Verso]")));
        QCOMPARE(backend.activeSectionIndex(), 0);
        QCOMPARE(backend.songMap().at(0).toMap().value("active").toBool(), true);
        backend.updateCursorPosition(content.indexOf(QStringLiteral("linha dois")));
        QCOMPARE(backend.activeSectionIndex(), 0);
        backend.updateCursorPosition(content.indexOf(QStringLiteral("[Refrão]")));
        QCOMPARE(backend.activeSectionIndex(), 1);
        QCOMPARE(backend.songMap().at(0).toMap().value("active").toBool(), false);
        QCOMPARE(backend.songMap().at(1).toMap().value("active").toBool(), true);
        QVERIFY(mapSpy.count() >= 2);
        backend.updateCursorPosition(content.indexOf(QStringLiteral("linha tres")));
        QCOMPARE(backend.activeSectionIndex(), 1);
        // A line mapped to no section has no active section.
        backend.updateCursorPosition(0);
        QCOMPARE(backend.activeSectionIndex(), -1);
        QCOMPARE(backend.songMap().at(1).toMap().value("active").toBool(), false);
    }

    void cliPlanValidateAcceptsValidPlan() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString okPath = dir.filePath(QStringLiteral("ok.bars.json"));
        QVERIFY(write(okPath, canonicalPlan()));

        const auto plain = runBars({QStringLiteral("plan-validate"), okPath});
        QVERIFY2(plain.started, "bars binary did not start");
        QCOMPARE(plain.exitCode, 0);
        QCOMPARE(plain.out, QStringLiteral("OK: Fita na Moqueta (6 sections)\n"));
        QCOMPARE(plain.err, QString());

        for (const QStringList &args : {QStringList{"plan-validate", okPath, "--json"},
                                        QStringList{"plan-validate", "--json", okPath}}) {
            const auto json = runBars(args);
            QVERIFY(json.started);
            QCOMPARE(json.exitCode, 0);
            QCOMPARE(json.err, QString());
            QCOMPARE(json.out.count('\n'), 1);
            QJsonParseError err{};
            const QJsonObject obj = QJsonDocument::fromJson(json.out.toUtf8(), &err).object();
            QCOMPARE(err.error, QJsonParseError::NoError);
            QCOMPARE(obj.value("ok").toBool(), true);
            QCOMPARE(obj.value("title").toString(), QStringLiteral("Fita na Moqueta"));
            QCOMPARE(obj.value("bpm").toInt(), 125);
            QCOMPARE(obj.value("sections").toInt(), 6);
            QVERIFY(obj.value("youtube").isNull());
        }

        const QString noBpmPath = dir.filePath(QStringLiteral("nobpm.bars.json"));
        QVERIFY(write(noBpmPath, R"({"schema":"bars.structure-plan/v1","title":"Sem BPM","sections":[{"label":"A","kind":"verse","bars":2}]})"));
        const auto noBpm = runBars({QStringLiteral("plan-validate"), noBpmPath, QStringLiteral("--json")});
        QCOMPARE(noBpm.exitCode, 0);
        const QJsonObject noBpmObj = QJsonDocument::fromJson(noBpm.out.toUtf8()).object();
        QVERIFY(noBpmObj.value("bpm").isNull());
        QCOMPARE(noBpmObj.value("sections").toInt(), 1);
        QVERIFY(noBpmObj.value("youtube").isNull());
    }

    void cliPlanValidateRejectsInvalidPlan() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString badPath = dir.filePath(QStringLiteral("bad.bars.json"));
        QVERIFY(write(badPath, R"({"schema":"bars.structure-plan/v1","title":"Ruim","sections":[{"label":"Verso","kind":"verse"}]})"));

        const auto plain = runBars({QStringLiteral("plan-validate"), badPath});
        QVERIFY(plain.started);
        QCOMPARE(plain.exitCode, 1);
        QCOMPARE(plain.out, QString());
        QCOMPARE(plain.err, QStringLiteral("error: %1: $.sections[0].bars: required field is missing\n").arg(badPath));

        const auto json = runBars({QStringLiteral("plan-validate"), QStringLiteral("--json"), badPath});
        QVERIFY(json.started);
        QCOMPARE(json.exitCode, 1);
        QCOMPARE(json.err, QString());
        QCOMPARE(json.out.count('\n'), 1);
        const QJsonObject obj = QJsonDocument::fromJson(json.out.toUtf8()).object();
        QCOMPARE(obj.value("ok").toBool(), false);
        QCOMPARE(obj.value("code").toString(), QStringLiteral("missing_field"));
        QCOMPARE(obj.value("path").toString(), QStringLiteral("$.sections[0].bars"));
        QCOMPARE(obj.value("message").toString(), QStringLiteral("$.sections[0].bars: required field is missing"));

        const QString missingPath = dir.filePath(QStringLiteral("missing.bars.json"));
        const auto missing = runBars({QStringLiteral("plan-validate"), missingPath, QStringLiteral("--json")});
        QCOMPARE(missing.exitCode, 1);
        QCOMPARE(missing.err, QString());
        const QJsonObject missingObj = QJsonDocument::fromJson(missing.out.toUtf8()).object();
        QCOMPARE(missingObj.value("code").toString(), QStringLiteral("file_not_found"));
        QCOMPARE(missingObj.value("path").toString(), QStringLiteral("$"));
        QCOMPARE(missingObj.value("message").toString(), QStringLiteral("plan file not found"));

        const QString malformedPath = dir.filePath(QStringLiteral("malformed.bars.json"));
        QVERIFY(write(malformedPath, "{"));
        const auto malformed = runBars({QStringLiteral("plan-validate"), malformedPath, QStringLiteral("--json")});
        QCOMPARE(malformed.exitCode, 1);
        const QJsonObject malformedObj = QJsonDocument::fromJson(malformed.out.toUtf8()).object();
        QCOMPARE(malformedObj.value("code").toString(), QStringLiteral("invalid_json"));
        QCOMPARE(malformedObj.value("path").toString(), QStringLiteral("$"));
        QCOMPARE(malformedObj.value("message").toString(), QStringLiteral("invalid JSON at line 1, column 2"));
    }

    void cliPlanValidateUsageErrorsExitTwo() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString okPath = dir.filePath(QStringLiteral("ok.bars.json"));
        QVERIFY(write(okPath, canonicalPlan()));
        const QString usage = QStringLiteral("error: usage: bars plan-validate <path> [--json]\n");

        const QList<QStringList> badInvocations = {
            {"plan-validate"},
            {"plan-validate", "--json"},
            {"plan-validate", okPath, okPath},
            {"plan-validate", okPath, "--unknown"},
            {"plan-validate", "--unknown", okPath},
            {"plan-validate", "--json", okPath, "--json", okPath},
        };
        for (const QStringList &args : badInvocations) {
            const auto result = runBars(args);
            QVERIFY2(result.started, qPrintable(args.join(' ')));
            QCOMPARE(result.exitCode, 2);
            QCOMPARE(result.out, QString());
            QCOMPARE(result.err, usage);
        }
    }

    void cliHelpAndVersionWorkHeadless() {
        const auto help = runBars({QStringLiteral("--help")});
        QVERIFY(help.started);
        QCOMPARE(help.exitCode, 0);
        QCOMPARE(help.err, QString());
        QVERIFY(help.out.contains(QStringLiteral("plan-validate")));
        QVERIFY(help.out.contains(QStringLiteral("Usage:")));
        QVERIFY(help.out.contains(QStringLiteral("--version")));

        const auto shortHelp = runBars({QStringLiteral("-h"), QStringLiteral("ignored")});
        QCOMPARE(shortHelp.exitCode, 0);
        QCOMPARE(shortHelp.err, QString());
        QVERIFY(shortHelp.out.contains(QStringLiteral("plan-validate")));

        for (const QStringList &args : {QStringList{"--version"}, QStringList{"-v"},
                                        QStringList{"--version", "ignored"}}) {
            const auto version = runBars(args);
            QVERIFY(version.started);
            QCOMPARE(version.exitCode, 0);
            QCOMPARE(version.out, QStringLiteral("bars 0.1.0\n"));
            QCOMPARE(version.err, QString());
        }
    }

    void youtubeUrlAcceptsCanonicalShapes() {
        const QStringList accepted = {
            QStringLiteral("https://youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://m.youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://music.youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/watch/?v=dQw4w9WgXcQ"),
            QStringLiteral("https://www.youtube.com/shorts/dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/shorts/dQw4w9WgXcQ/"),
            QStringLiteral("https://music.youtube.com/embed/dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/live/dQw4w9WgXcQ"),
            QStringLiteral("https://youtu.be/dQw4w9WgXcQ"),
            QStringLiteral("http://www.youtu.be/dQw4w9WgXcQ/"),
            QStringLiteral("https://youtube-nocookie.com/embed/dQw4w9WgXcQ"),
            QStringLiteral("https://www.youtube-nocookie.com/embed/dQw4w9WgXcQ/"),
            QStringLiteral("HTTP://YouTube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/watch?v=ab_c-D12345"),
        };
        for (const QString &url : accepted) {
            const YouTubeUrl::Result result = YouTubeUrl::validate(url);
            QVERIFY2(result.ok, qPrintable(url));
            QCOMPARE(result.url, url);
        }
    }

    void youtubeUrlPreservesQueryAndTrims() {
        const QString expected =
            QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL123&t=42s&si=abc#ref");
        const YouTubeUrl::Result trimmed = YouTubeUrl::validate(QStringLiteral("  ") + expected + QStringLiteral("  "));
        QVERIFY(trimmed.ok);
        QCOMPARE(trimmed.url, expected);
        QVERIFY(trimmed.url.contains(QStringLiteral("list=PL123")));
        QVERIFY(trimmed.url.contains(QStringLiteral("#ref")));

        const QString paramFirst = QStringLiteral("https://youtube.com/watch?list=PL123&v=dQw4w9WgXcQ&t=42s");
        const YouTubeUrl::Result ordered = YouTubeUrl::validate(paramFirst);
        QVERIFY(ordered.ok);
        QCOMPARE(ordered.url, paramFirst);

        const QString shortLink = QStringLiteral("http://youtu.be/dQw4w9WgXcQ?t=3#frag");
        const YouTubeUrl::Result shortResult = YouTubeUrl::validate(QStringLiteral("  ") + shortLink + QStringLiteral(" "));
        QVERIFY(shortResult.ok);
        QCOMPARE(shortResult.url, shortLink);

        // The first "v" item is authoritative and must be a valid id.
        const YouTubeUrl::Result duplicate = YouTubeUrl::validate(
            QStringLiteral("https://youtube.com/watch?v=bad&v=dQw4w9WgXcQ"));
        QVERIFY(!duplicate.ok);
        QVERIFY(duplicate.url.isEmpty());
    }

    void youtubeUrlRejectsNonYouTubeAndBadIds() {
        const QStringList rejected = {
            QString(),
            QStringLiteral("   "),
            QStringLiteral("ftp://youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://example.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://evil.youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://sub.youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com.evil.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/watch?v=short"),
            QStringLiteral("https://youtube.com/watch?v=dQw4w9WgXcQ!"),
            QStringLiteral("https://youtube.com/watch?v=dQw4w9WgXcQ12"),
            QStringLiteral("https://youtube.com/watch?list=PL123"),
            QStringLiteral("https://youtube.com/watch/"),
            QStringLiteral("https://youtube.com/channel/dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com/shorts/dQw4w9WgXcQ/extra"),
            QStringLiteral("https://youtube.com/shorts/short"),
            QStringLiteral("https://youtube.com/embed/dQw4w9WgXcQ/extra"),
            QStringLiteral("https://youtu.be/dQw4w9WgXcQ/extra"),
            QStringLiteral("https://youtu.be/short"),
            QStringLiteral("https://youtu.be/"),
            QStringLiteral("https://youtube.com/"),
            QStringLiteral("https://youtube-nocookie.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://www.youtube-nocookie.com/shorts/dQw4w9WgXcQ"),
            QStringLiteral("https://user@youtube.com/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com:443/watch?v=dQw4w9WgXcQ"),
            QStringLiteral("https://youtube.com:8080/watch?v=dQw4w9WgXcQ"),
        };
        for (const QString &url : rejected) {
            const YouTubeUrl::Result result = YouTubeUrl::validate(url);
            QVERIFY2(!result.ok, qPrintable(url));
            QVERIFY(result.url.isEmpty());
        }
    }

    void youtubeUrlEnforcesLengthCap() {
        const QString base = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&x=");
        const int baseChars = static_cast<int>(base.toUcs4().size());
        const QString maxAscii = base + QString(YouTubeUrl::kMaxUrlChars - baseChars, QLatin1Char('a'));
        QCOMPARE(static_cast<int>(maxAscii.toUcs4().size()), 2048);

        const YouTubeUrl::Result exactOk = YouTubeUrl::validate(maxAscii);
        QVERIFY(exactOk.ok);
        QCOMPARE(exactOk.url, maxAscii);
        QCOMPARE(static_cast<int>(exactOk.url.toUcs4().size()), 2048);

        // The cap applies to the raw string before trimming, matching JSON Schema maxLength.
        const YouTubeUrl::Result paddedTooLong =
            YouTubeUrl::validate(QStringLiteral("   ") + maxAscii + QStringLiteral("  "));
        QVERIFY(!paddedTooLong.ok);
        QVERIFY(paddedTooLong.url.isEmpty());

        const YouTubeUrl::Result paddedShort = YouTubeUrl::validate(
            QStringLiteral("  https://youtu.be/dQw4w9WgXcQ  "));
        QVERIFY(paddedShort.ok);
        QCOMPARE(paddedShort.url, QStringLiteral("https://youtu.be/dQw4w9WgXcQ"));

        const YouTubeUrl::Result tooLong = YouTubeUrl::validate(maxAscii + QLatin1Char('a'));
        QVERIFY(!tooLong.ok);
        QVERIFY(tooLong.url.isEmpty());

        const QString mic = QStringLiteral("🎤");
        const QString maxMulti = base + mic.repeated(YouTubeUrl::kMaxUrlChars - baseChars);
        QCOMPARE(static_cast<int>(maxMulti.toUcs4().size()), 2048);
        QVERIFY(maxMulti.toUtf8().size() > 2048);
        const YouTubeUrl::Result multiOk = YouTubeUrl::validate(maxMulti);
        QVERIFY(multiOk.ok);
        QCOMPARE(multiOk.url, maxMulti);

        const YouTubeUrl::Result multiTooLong = YouTubeUrl::validate(
            base + mic.repeated(YouTubeUrl::kMaxUrlChars - baseChars + 1));
        QVERIFY(!multiTooLong.ok);
    }

    void ytPlayerSpawnsFakePlayerWithLockedArgv() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
        const QStringList argv = readArgvLog(argvLog);
        QCOMPARE(argv.size(), 14);
        const QString fake = QFileInfo(fakePlayerPath()).absoluteFilePath();
        QCOMPARE(argv.at(0), fake);
        QCOMPARE(argv.at(1), QStringLiteral("--no-config"));
        QCOMPARE(argv.at(2), QStringLiteral("--no-video"));
        QCOMPARE(argv.at(3), QStringLiteral("--no-terminal"));
        QCOMPARE(argv.at(4), QStringLiteral("--msg-level=all=warn"));
        QCOMPARE(argv.at(5), QStringLiteral("--idle=yes"));
        QCOMPARE(argv.at(6), QStringLiteral("--force-window=no"));
        QCOMPARE(argv.at(7), QStringLiteral("--audio-display=no"));
        QCOMPARE(argv.at(8), QStringLiteral("--ytdl-format=bestaudio"));
        QCOMPARE(argv.at(9), QStringLiteral("--script-opts=ytdl_hook-ytdl_path=") + fake);
        QVERIFY(argv.at(10).startsWith(QStringLiteral("--input-ipc-server=")));
        const QString socketPath = argv.at(10).mid(QStringLiteral("--input-ipc-server=").size());
        QVERIFY(QRegularExpression(QStringLiteral("/bars-mpv-\\d+-\\d+\\.sock$")).match(socketPath).hasMatch());
        QVERIFY(socketPath.toUtf8().size() <= 100);
        QVERIFY(QFileInfo::exists(socketPath));
        QCOMPARE(argv.at(11), QStringLiteral("--volume=100"));
        QCOMPARE(argv.at(12), QStringLiteral("--loop-file=no"));
        QCOMPARE(argv.at(13), QStringLiteral("--pause=no"));
    }

    void ytPlayerStreamsStateAndPositionFromIpcEvents() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "5000");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QCOMPARE(player.trackUrl(), QString());
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.volume(), 100);
        QCOMPARE(player.loopEnabled(), false);
        QCOMPARE(player.playerError(), QString());

        QVERIFY(player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.playerError(), QString());

        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 5000);
        QTRY_VERIFY(player.positionMs() >= 200);
        const int firstPosition = player.positionMs();
        QTRY_VERIFY_WITH_TIMEOUT(player.positionMs() > firstPosition, 3000);
    }

    void ytPlayerPauseSeekVolumeLoopCommands() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "10000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString logPath = dir.filePath(QStringLiteral("ipc.log"));
        qputenv("BARS_FAKE_MPV_LOG", logPath.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 10000);
        auto log = [&]() { return loggedCommands(logPath); };

        player.togglePause();
        QCOMPARE(player.playbackState(), QStringLiteral("paused"));
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("pause"), QJsonValue(true)));
        QTest::qWait(100);
        const int frozen = player.positionMs();
        QTest::qWait(250);
        QCOMPARE(player.positionMs(), frozen);
        player.togglePause();
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("pause"), QJsonValue(false)));
        QTRY_VERIFY(player.positionMs() > frozen);

        QSignalSpy volumeSpy(&player, &YtPlayer::volumeChanged);
        player.setVolumePercent(37);
        QCOMPARE(player.volume(), 37);
        QCOMPARE(volumeSpy.count(), 1);
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("volume"), QJsonValue(37)));
        QTest::qWait(150);
        QCOMPARE(volumeSpy.count(), 1);
        player.setVolumePercent(150);
        QCOMPARE(player.volume(), 100);
        QCOMPARE(volumeSpy.count(), 2);
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("volume"), QJsonValue(100)));
        player.setVolumePercent(-5);
        QCOMPARE(player.volume(), 0);
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("volume"), QJsonValue(0)));

        QSignalSpy stateSpy(&player, &YtPlayer::playbackStateChanged);
        player.setLoopEnabled(true);
        QCOMPARE(player.loopEnabled(), true);
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("loop-file"), QJsonValue(QStringLiteral("inf"))));
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(stateSpy.count(), 0);
        player.setLoopEnabled(false);
        QCOMPARE(player.loopEnabled(), false);
        QTRY_VERIFY(hasSetProperty(log(), QStringLiteral("loop-file"), QJsonValue(QStringLiteral("no"))));
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(stateSpy.count(), 0);

        player.seekToMs(1200);
        QCOMPARE(player.positionMs(), 1200);
        QTRY_VERIFY(hasSeek(log(), 1.2));
        player.seekToMs(-50);
        QCOMPARE(player.positionMs(), 0);
        QTRY_VERIFY(hasSeek(log(), 0.0));
        player.seekToMs(player.durationMs() + 5000);
        QCOMPARE(player.positionMs(), 10000);
        QCOMPARE(player.positionMs(), player.durationMs());
        QTRY_VERIFY(hasSeek(log(), 10.0));
    }

    void ytPlayerHandlesTrackEndWithLoopOffAndOn() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "300");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 300);
        QTRY_COMPARE_WITH_TIMEOUT(player.playbackState(), QStringLiteral("idle"), 3000);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), 300);
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.playerError(), QString());

        player.setLoopEnabled(true);
        QCOMPARE(player.loopEnabled(), true);
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 300);
        QTest::qWait(800);
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.loopEnabled(), true);
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerCancelsLoadingOnToggleAndRestartsOnSameUrl() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "5000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        player.togglePause();
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.playerError(), QString());
        QCOMPARE(player.trackUrl(), url);
        QTest::qWait(300);
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
        QCOMPARE(readArgvLog(argvLog).size(), 14);

        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(player.durationMs() > 0);

        QVERIFY(player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        QCOMPARE(player.positionMs(), 0);
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTest::qWait(150);
        QCOMPARE(readArgvLog(argvLog).size(), 14);
    }

    void ytPlayerReportsLoadErrorAndRetries() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_FAIL", "1");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("The track could not be played."));
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.trackUrl(), url);

        qunsetenv("BARS_FAKE_MPV_FAIL");
        player.togglePause();
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.playerError(), QString());
        QCOMPARE(player.trackUrl(), url);
    }

    void ytPlayerReportsMidPlayProcessExit() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_EXIT_AFTER_LOAD", "1");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("The track could not be played."));
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.trackUrl(), url);

        qunsetenv("BARS_FAKE_MPV_EXIT_AFTER_LOAD");
        player.togglePause();
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerReportsMissingToolsWithoutSpawning() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString missing = dir.filePath(QStringLiteral("missing-tool"));
        const QString fake = fakePlayerPath();
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        qputenv("BARS_MPV_BIN", missing.toUtf8());
        qputenv("BARS_YTDLP_BIN", fake.toUtf8());
        QVERIFY(!player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("Playback unavailable: missing mpv."));
        QCOMPARE(player.trackUrl(), url);
        QVERIFY(!QFileInfo::exists(argvLog));

        qputenv("BARS_MPV_BIN", fake.toUtf8());
        qputenv("BARS_YTDLP_BIN", missing.toUtf8());
        QVERIFY(!player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("Playback unavailable: missing yt-dlp."));
        QVERIFY(!QFileInfo::exists(argvLog));

        qputenv("BARS_MPV_BIN", missing.toUtf8());
        QVERIFY(!player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("Playback unavailable: missing mpv, yt-dlp."));
        QTest::qWait(100);
        QVERIFY(!QFileInfo::exists(argvLog));
    }

    void ytPlayerReportsHandshakeTimeout() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_NO_SOCKET", "1");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("Could not start the audio player."));
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);

        QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
        QString socketPath;
        for (const QString &arg : readArgvLog(argvLog)) {
            if (arg.startsWith(QStringLiteral("--input-ipc-server=")))
                socketPath = arg.mid(QStringLiteral("--input-ipc-server=").size());
        }
        QVERIFY(!socketPath.isEmpty());
        QTRY_VERIFY(!processHasSocket(socketPath));
    }

    void ytPlayerStopsProcessAndRemovesSocketOnDestroy() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        QString socketPath;
        {
            YtPlayer player;
            QVERIFY(player.playUrl(url));
            QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
            QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
            for (const QString &arg : readArgvLog(argvLog)) {
                if (arg.startsWith(QStringLiteral("--input-ipc-server=")))
                    socketPath = arg.mid(QStringLiteral("--input-ipc-server=").size());
            }
            QVERIFY(!socketPath.isEmpty());
            QTRY_VERIFY(QFileInfo::exists(socketPath));
            QVERIFY(processHasSocket(socketPath));
        }
        QTRY_VERIFY(!QFileInfo::exists(socketPath));
        QTRY_VERIFY(!processHasSocket(socketPath));
    }

    void ytPlayerIgnoresInvalidSubmitAndSeek() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "5000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(!player.playUrl(QString()));
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QCOMPARE(player.playerError(), QStringLiteral("A YouTube link is required."));
        QCOMPARE(player.trackUrl(), QString());
        player.seekToMs(500);
        QCOMPARE(player.positionMs(), 0);

        QVERIFY(!player.playUrl(QStringLiteral("https://example.com/watch?v=dQw4w9WgXcQ")));
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QCOMPARE(player.playerError(), QStringLiteral("A YouTube link is required."));
        QCOMPARE(player.trackUrl(), QString());
        QTest::qWait(100);
        QVERIFY(!QFileInfo::exists(argvLog));

        QVERIFY(player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        player.seekToMs(1000);
        QCOMPARE(player.positionMs(), 0);
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(player.durationMs() > 0);
        QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
        const int spawnLines = readArgvLog(argvLog).size();

        QVERIFY(!player.playUrl(QStringLiteral("https://example.com/watch?v=dQw4w9WgXcQ")));
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.playerError(), QStringLiteral("A YouTube link is required."));
        QTest::qWait(150);
        QCOMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(readArgvLog(argvLog).size(), spawnLines);

        QVERIFY(!player.playUrl(QString()));
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        QCOMPARE(player.trackUrl(), QString());
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.playerError(), QString());
        player.seekToMs(500);
        QCOMPARE(player.positionMs(), 0);
    }

    void ytPlayerPreservesDurationAfterEofUnavailableEvent() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "300");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 300);
        QSignalSpy durationSpy(&player, &YtPlayer::durationChanged);
        QTRY_COMPARE_WITH_TIMEOUT(player.playbackState(), QStringLiteral("idle"), 3000);
        // Let the trailing duration-unavailable property-change arrive and be handled.
        QTest::qWait(150);
        QCOMPARE(player.durationMs(), 300);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.playbackState(), QStringLiteral("idle"));
        for (const QList<QVariant> &arguments : durationSpy)
            QVERIFY2(arguments.at(0).toInt() >= 0, "duration was reset to -1 at EOF");
    }

    void ytPlayerReplacingPausedTrackResumesPlaying() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "10000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString logPath = dir.filePath(QStringLiteral("ipc.log"));
        qputenv("BARS_FAKE_MPV_LOG", logPath.toUtf8());
        const QString urlA = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        const QString urlB = QStringLiteral("https://youtu.be/abcdefghijk");

        YtPlayer player;
        QVERIFY(player.playUrl(urlA));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 10000);
        player.togglePause();
        QCOMPARE(player.playbackState(), QStringLiteral("paused"));
        QTRY_VERIFY(hasSetProperty(loggedCommands(logPath), QStringLiteral("pause"), QJsonValue(true)));

        QVERIFY(player.playUrl(urlB));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        QCOMPARE(player.trackUrl(), urlB);
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(countCommands(logPath, QStringLiteral("loadfile")), 2);
        int loadfiles = 0;
        bool pauseFalseAfterSecondLoad = false;
        for (const QJsonArray &command : loggedCommands(logPath)) {
            if (!command.isEmpty() && command.at(0).toString() == QLatin1String("loadfile")) {
                ++loadfiles;
            } else if (loadfiles >= 2 && command.size() >= 3
                       && command.at(0).toString() == QLatin1String("set_property")
                       && command.at(1).toString() == QLatin1String("pause")
                       && command.at(2).isBool() && !command.at(2).toBool()) {
                pauseFalseAfterSecondLoad = true;
            }
        }
        QVERIFY(pauseFalseAfterSecondLoad);
        // The fake's pause property persists across loadfile; only an explicit
        // pause=false lets the new track advance.
        QTRY_VERIFY_WITH_TIMEOUT(player.positionMs() > 0, 2000);
        QCOMPARE(player.trackUrl(), urlB);
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerMissingToolsStopsExistingPlayer() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "10000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(readArgvLog(argvLog).size() >= 14);
        QString socketPath;
        for (const QString &arg : readArgvLog(argvLog)) {
            if (arg.startsWith(QStringLiteral("--input-ipc-server=")))
                socketPath = arg.mid(QStringLiteral("--input-ipc-server=").size());
        }
        QVERIFY(!socketPath.isEmpty());
        QVERIFY(processHasSocket(socketPath));

        const QString missing = dir.filePath(QStringLiteral("missing-ytdlp"));
        qputenv("BARS_YTDLP_BIN", missing.toUtf8());
        QVERIFY(!player.playUrl(url));
        QCOMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("Playback unavailable: missing yt-dlp."));
        QCOMPARE(player.trackUrl(), url);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QTRY_VERIFY(!processHasSocket(socketPath));
        QTRY_VERIFY(!QFileInfo::exists(socketPath));

        qputenv("BARS_YTDLP_BIN", fakePlayerPath().toUtf8());
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerIgnoresStaleEofWhileReplacingTrack() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "5000");
        qputenv("BARS_FAKE_MPV_STALE_EOF_ON_RELOAD", "1");
        const QString urlA = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        const QString urlB = QStringLiteral("https://youtu.be/abcdefghijk");

        YtPlayer player;
        QVERIFY(player.playUrl(urlA));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 5000);

        QVERIFY(player.playUrl(urlB));
        QCOMPARE(player.playbackState(), QStringLiteral("loading"));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QTRY_COMPARE(player.durationMs(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(player.positionMs() > 0, 2000);
        QCOMPARE(player.trackUrl(), urlB);
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerReportsLoadfileReplyError() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_LOAD_REPLY_FAIL", "1");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE(player.playbackState(), QStringLiteral("error"));
        QCOMPARE(player.playerError(), QStringLiteral("The track could not be played."));
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.durationMs(), -1);
        QCOMPARE(player.trackUrl(), url);

        qunsetenv("BARS_FAKE_MPV_LOAD_REPLY_FAIL");
        player.togglePause();
        QTRY_COMPARE(player.playbackState(), QStringLiteral("playing"));
        QCOMPARE(player.playerError(), QString());
    }

    void ytPlayerHandlesPartialAndMultipleJsonLinesPerRead() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "4000");
        qputenv("BARS_FAKE_MPV_SPLIT_FRAMING", "1");
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        YtPlayer player;
        QVERIFY(player.playUrl(url));
        QTRY_COMPARE_WITH_TIMEOUT(player.playbackState(), QStringLiteral("playing"), 2000);
        QTRY_COMPARE(player.durationMs(), 4000);
        QTRY_VERIFY_WITH_TIMEOUT(player.positionMs() > 0, 2000);
        QCOMPARE(player.playerError(), QString());
    }

    void fakeMpvMatchesRealMpvEofDurationAndPausePersistence() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "300");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("fake-ipc.sock"));

        QProcess fake;
        fake.start(fakePlayerPath(), {QStringLiteral("--input-ipc-server=") + socketPath});
        QVERIFY(fake.waitForStarted(1000));
        auto cleanup = qScopeGuard([&] {
            fake.kill();
            fake.waitForFinished(1000);
        });

        QLocalSocket client;
        for (int attempt = 0; attempt < 100 && client.state() != QLocalSocket::ConnectedState; ++attempt) {
            client.connectToServer(socketPath);
            if (client.waitForConnected(50))
                break;
            QTest::qWait(20);
        }
        QCOMPARE(client.state(), QLocalSocket::ConnectedState);

        auto send = [&](const QByteArray &line) {
            client.write(line + '\n');
            client.flush();
            client.waitForBytesWritten(200);
        };
        QByteArray buffer;
        QList<QJsonObject> events;
        auto drain = [&]() {
            buffer.append(client.readAll());
            int newline = buffer.indexOf('\n');
            while (newline >= 0) {
                QByteArray line = buffer.left(newline);
                buffer.remove(0, newline + 1);
                if (line.endsWith('\r'))
                    line.chop(1);
                const QJsonDocument document = QJsonDocument::fromJson(line);
                if (document.isObject())
                    events.append(document.object());
                newline = buffer.indexOf('\n');
            }
        };
        auto commandLine = [](const QJsonArray &command, int requestId) {
            QJsonObject object;
            object.insert(QStringLiteral("command"), command);
            object.insert(QStringLiteral("request_id"), requestId);
            return QJsonDocument(object).toJson(QJsonDocument::Compact);
        };

        send(commandLine(QJsonArray{QStringLiteral("loadfile"),
                                    QStringLiteral("https://youtu.be/dQw4w9WgXcQ"),
                                    QStringLiteral("replace")}, 1));
        auto sawEofThenUnavailableDuration = [&]() {
            drain();
            bool sawEof = false;
            for (const QJsonObject &object : events) {
                const QString event = object.value(QStringLiteral("event")).toString();
                if (event == QLatin1String("end-file")
                    && object.value(QStringLiteral("reason")).toString() == QLatin1String("eof")) {
                    sawEof = true;
                } else if (sawEof && event == QLatin1String("property-change")
                           && object.value(QStringLiteral("id")).toInt() == 2
                           && object.value(QStringLiteral("name")).toString() == QLatin1String("duration")
                           && !object.contains(QStringLiteral("data"))) {
                    return true;
                }
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawEofThenUnavailableDuration(), 3000);

        const int beforePause = events.size();
        send(commandLine(QJsonArray{QStringLiteral("set_property"), QStringLiteral("pause"), true}, 2));
        auto sawPause = [&](int from, bool value) {
            drain();
            for (int i = from; i < events.size(); ++i) {
                const QJsonObject &object = events.at(i);
                if (object.value(QStringLiteral("event")).toString() == QLatin1String("property-change")
                    && object.value(QStringLiteral("id")).toInt() == 3
                    && object.value(QStringLiteral("data")).isBool()
                    && object.value(QStringLiteral("data")).toBool() == value)
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawPause(beforePause, true), 1000);

        const int beforeReload = events.size();
        send(commandLine(QJsonArray{QStringLiteral("loadfile"),
                                    QStringLiteral("https://youtu.be/abcdefghijk"),
                                    QStringLiteral("replace")}, 3));
        auto sawFileLoaded = [&]() {
            drain();
            for (int i = beforeReload; i < events.size(); ++i) {
                if (events.at(i).value(QStringLiteral("event")).toString() == QLatin1String("file-loaded"))
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawFileLoaded(), 1000);
        QTest::qWait(350);
        drain();
        bool pauseEventAfterReload = false;
        bool advancedAfterReload = false;
        for (int i = beforeReload; i < events.size(); ++i) {
            const QJsonObject &object = events.at(i);
            if (object.value(QStringLiteral("event")).toString() != QLatin1String("property-change"))
                continue;
            const int id = object.value(QStringLiteral("id")).toInt();
            if (id == 3 && object.value(QStringLiteral("name")).toString() == QLatin1String("pause"))
                pauseEventAfterReload = true;
            if (id == 1 && object.value(QStringLiteral("data")).toDouble() > 0.0)
                advancedAfterReload = true;
        }
        QVERIFY2(!pauseEventAfterReload, "fake emitted a pause event across loadfile");
        QVERIFY2(!advancedAfterReload, "fake advanced time-pos while paused across loadfile");

        const int beforeUnpause = events.size();
        send(commandLine(QJsonArray{QStringLiteral("set_property"), QStringLiteral("pause"), false}, 4));
        QTRY_VERIFY_WITH_TIMEOUT(sawPause(beforeUnpause, false), 1000);
        auto sawPositionAdvance = [&]() {
            drain();
            for (int i = beforeUnpause; i < events.size(); ++i) {
                const QJsonObject &object = events.at(i);
                if (object.value(QStringLiteral("event")).toString() == QLatin1String("property-change")
                    && object.value(QStringLiteral("id")).toInt() == 1
                    && object.value(QStringLiteral("data")).toDouble() > 0.0)
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawPositionAdvance(), 2000);
    }

    void structurePlanParsesYoutubeField() {
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL123&t=42s#ref");
        const QByteArray withYoutube =
            QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"  %1  \","
                           "\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}")
                .arg(url)
                .toUtf8();
        const auto parsed = StructurePlan::parseJson(withYoutube);
        QVERIFY2(parsed.ok, qPrintable(parsed.error.message));
        QCOMPARE(parsed.plan.youtube, url);
        QVERIFY(parsed.plan.youtube.contains(QStringLiteral("list=PL123")));
        QVERIFY(parsed.plan.youtube.endsWith(QStringLiteral("#ref")));

        const auto absent = StructurePlan::parseJson(canonicalPlan());
        QVERIFY2(absent.ok, qPrintable(absent.error.message));
        QCOMPARE(absent.plan.youtube, QString());

        const auto shortLink = StructurePlan::parseJson(
            "{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"https://youtu.be/dQw4w9WgXcQ\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}");
        QVERIFY2(shortLink.ok, qPrintable(shortLink.error.message));
        QCOMPARE(shortLink.plan.youtube, QStringLiteral("https://youtu.be/dQw4w9WgXcQ"));
        QCOMPARE(StructurePlan::kMaxYoutubeChars, YouTubeUrl::kMaxUrlChars);
    }

    void structurePlanRejectsInvalidYoutubeField() {
        auto expectError = [](const QByteArray &json, const QString &code, const QString &path, const QString &message) {
            const auto result = StructurePlan::parseJson(json);
            QVERIFY2(!result.ok, "Expected parse failure");
            QCOMPARE(result.error.code, code);
            QCOMPARE(result.error.fieldPath, path);
            QCOMPARE(result.error.message, message);
        };

        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","youtube":7,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_type", "$.youtube", "$.youtube: must be a string");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","youtube":"   ","sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "invalid_value", "$.youtube", "$.youtube: must be a YouTube URL");
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"https://example.com/x\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}",
                    "invalid_value", "$.youtube", "$.youtube: must be a YouTube URL");
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"https://youtu.be/short\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}",
                    "invalid_value", "$.youtube", "$.youtube: must be a YouTube URL");

        const QString longYoutube(2049, QChar('a'));
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"" + longYoutube.toUtf8()
                        + "\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}",
                    "out_of_range", "$.youtube", "$.youtube: must be at most 2048 characters");

        const QString capBase = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&x=");
        const QString maxRaw = capBase + QString(YouTubeUrl::kMaxUrlChars - capBase.size(), QLatin1Char('a'));
        QCOMPARE(static_cast<int>(maxRaw.toUcs4().size()), 2048);
        expectError("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"T\",\"youtube\":\"  " + maxRaw.toUtf8()
                        + "  \",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}",
                    "out_of_range", "$.youtube", "$.youtube: must be at most 2048 characters");

        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":300,"youtube":7,"sections":{}})",
                    "out_of_range", "$.bpm", "$.bpm: must be between 60 and 220");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"   ","youtube":7,"sections":[{"label":"A","kind":"verse","bars":2}]})",
                    "empty_value", "$.title", "$.title: must not be blank");
        expectError(R"({"schema":"bars.structure-plan/v1","title":"T","bpm":120,"youtube":7,"sections":{}})",
                    "invalid_type", "$.youtube", "$.youtube: must be a string");
    }

    void cliPlanValidateReportsYoutubeField() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString url = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL123");
        const QString withYoutubePath = dir.filePath(QStringLiteral("yt.bars.json"));
        const QByteArray withYoutube =
            QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Yt\",\"youtube\":\"  %1  \","
                           "\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}")
                .arg(url)
                .toUtf8();
        QVERIFY(write(withYoutubePath, withYoutube));
        const auto json = runBars({QStringLiteral("plan-validate"), withYoutubePath, QStringLiteral("--json")});
        QVERIFY(json.started);
        QCOMPARE(json.exitCode, 0);
        QCOMPARE(json.err, QString());
        const QJsonObject jsonObj = QJsonDocument::fromJson(json.out.toUtf8()).object();
        QCOMPARE(jsonObj.value("youtube").toString(), url);
        QVERIFY(!jsonObj.value("youtube").isNull());

        const QString noYoutubePath = dir.filePath(QStringLiteral("plain.bars.json"));
        QVERIFY(write(noYoutubePath, canonicalPlan()));
        const auto noYoutube = runBars({QStringLiteral("plan-validate"), noYoutubePath, QStringLiteral("--json")});
        QCOMPARE(noYoutube.exitCode, 0);
        const QJsonObject noYoutubeObj = QJsonDocument::fromJson(noYoutube.out.toUtf8()).object();
        QVERIFY(noYoutubeObj.value("youtube").isNull());

        const QString badPath = dir.filePath(QStringLiteral("bad-yt.bars.json"));
        QVERIFY(write(badPath, "{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Ruim\",\"youtube\":\"https://example.com/x\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}"));
        const auto badJson = runBars({QStringLiteral("plan-validate"), badPath, QStringLiteral("--json")});
        QVERIFY(badJson.started);
        QCOMPARE(badJson.exitCode, 1);
        QCOMPARE(badJson.err, QString());
        QCOMPARE(badJson.out.count('\n'), 1);
        const QJsonObject badObj = QJsonDocument::fromJson(badJson.out.toUtf8()).object();
        QCOMPARE(badObj.value("ok").toBool(), false);
        QCOMPARE(badObj.value("code").toString(), QStringLiteral("invalid_value"));
        QCOMPARE(badObj.value("path").toString(), QStringLiteral("$.youtube"));
        QCOMPARE(badObj.value("message").toString(), QStringLiteral("$.youtube: must be a YouTube URL"));

        const auto badPlain = runBars({QStringLiteral("plan-validate"), badPath});
        QCOMPARE(badPlain.exitCode, 1);
        QCOMPARE(badPlain.out, QString());
        QCOMPARE(badPlain.err, QStringLiteral("error: %1: $.youtube: must be a YouTube URL\n").arg(badPath));
    }

    void backendPlanLoadFillsTrackUrlWithoutAutoplay() {
        FakePlayerEnv env;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        QVERIFY(backend.player());
        QCOMPARE(backend.player()->trackUrl(), QString());

        auto planJson = [](const QString &youtube) {
            const QString extra = youtube.isEmpty()
                                      ? QString()
                                      : QStringLiteral(",\"youtube\":\"%1\"").arg(youtube);
            return QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Song\"%1,"
                                  "\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}")
                .arg(extra)
                .toUtf8();
        };
        const QString url1 = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        const QString url2 = QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk");

        const QString lyricsPath = dir.filePath(QStringLiteral("song.txt"));
        QVERIFY(write(lyricsPath, "letra\n"));
        QVERIFY(write(lyricsPath + QStringLiteral(".bars.json"), planJson(url1)));
        QVERIFY(backend.openPath(lyricsPath));
        QCOMPARE(backend.player()->trackUrl(), url1);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QTest::qWait(150);
        QVERIFY(!QFileInfo::exists(argvLog));

        const QString plan2 = dir.filePath(QStringLiteral("plan2.bars.json"));
        QVERIFY(write(plan2, planJson(url2)));
        QVERIFY(backend.loadPlan(plan2));
        QCOMPARE(backend.player()->trackUrl(), url2);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QVERIFY(!QFileInfo::exists(argvLog));

        const QString plan3 = dir.filePath(QStringLiteral("plan3.bars.json"));
        QVERIFY(write(plan3, planJson(QString())));
        QVERIFY(backend.loadPlan(plan3));
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QVERIFY(!QFileInfo::exists(argvLog));

        const QString planA = dir.filePath(QStringLiteral("a.bars.json"));
        QVERIFY(write(planA, planJson(url1)));
        QVERIFY(backend.loadPlan(planA));
        QCOMPARE(backend.player()->trackUrl(), url1);
        QSignalSpy planSpy(&backend, &Backend::planChanged);
        const QString planB = dir.filePath(QStringLiteral("b.bars.json"));
        QVERIFY(write(planB, planJson(url2)));
        QVERIFY(backend.loadPlan(planB));
        QCOMPARE(planSpy.count(), 1);
        QCOMPARE(backend.player()->trackUrl(), url2);
        QVERIFY(!QFileInfo::exists(argvLog));
    }

    void backendPlanEventsSetOrClearTrackUrlAndStopPlayback() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "600000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString argvLog = dir.filePath(QStringLiteral("argv.log"));
        qputenv("BARS_FAKE_MPV_ARGV_LOG", argvLog.toUtf8());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        auto planJson = [](const QString &youtube) {
            const QString extra = youtube.isEmpty()
                                      ? QString()
                                      : QStringLiteral(",\"youtube\":\"%1\"").arg(youtube);
            return QStringLiteral("{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Song\"%1,"
                                  "\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}")
                .arg(extra)
                .toUtf8();
        };
        const QString urlA = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");
        const QString urlB = QStringLiteral("https://youtu.be/abcdefghijk");
        const QString urlC = QStringLiteral("https://youtu.be/ABCDEFGHIJK");
        const QString urlD = QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        const QString urlE = QStringLiteral("https://www.youtube.com/live/abcdefghijk");

        const QString planPath = dir.filePath(QStringLiteral("plan.bars.json"));
        QVERIFY(write(planPath, planJson(urlA)));
        QVERIFY(backend.loadPlan(planPath));
        QCOMPARE(backend.player()->trackUrl(), urlA);
        QVERIFY(backend.player()->playUrl(urlA));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        backend.clearPlan();
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);
        QCOMPARE(backend.player()->playerError(), QString());

        const QString lyricsB = dir.filePath(QStringLiteral("b.txt"));
        QVERIFY(write(lyricsB, "b\n"));
        QVERIFY(write(lyricsB + QStringLiteral(".bars.json"), planJson(urlB)));
        QVERIFY(backend.openPath(lyricsB));
        QCOMPARE(backend.player()->trackUrl(), urlB);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));

        QVERIFY(backend.player()->playUrl(urlB));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        const QString lyricsC = dir.filePath(QStringLiteral("c.txt"));
        QVERIFY(write(lyricsC, "c\n"));
        QVERIFY(write(lyricsC + QStringLiteral(".bars.json"), planJson(urlC)));
        QVERIFY(backend.openPath(lyricsC));
        QCOMPARE(backend.player()->trackUrl(), urlC);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);
        QCOMPARE(backend.player()->playerError(), QString());

        QVERIFY(backend.player()->playUrl(urlC));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        const QString lyricsMissing = dir.filePath(QStringLiteral("missing.txt"));
        QVERIFY(write(lyricsMissing, "sem plano\n"));
        QVERIFY(backend.openPath(lyricsMissing));
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);

        // Invalid sidecar: URL field and playback stay unchanged, plan clears with error naming $.youtube.
        QVERIFY(backend.player()->playUrl(urlD));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        const QString lyricsBadSidecar = dir.filePath(QStringLiteral("bads.txt"));
        QVERIFY(write(lyricsBadSidecar, "bads\n"));
        QVERIFY(write(lyricsBadSidecar + QStringLiteral(".bars.json"),
                      "{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Bad\",\"youtube\":\"https://example.com/x\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}"));
        const int spawnBeforeBadSidecar = readArgvLog(argvLog).size();
        QVERIFY(backend.openPath(lyricsBadSidecar));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.youtube")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.youtube: must be a YouTube URL")));
        QVERIFY(!backend.hasPlan());
        QCOMPARE(backend.player()->trackUrl(), urlD);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QCOMPARE(readArgvLog(argvLog).size(), spawnBeforeBadSidecar);

        // Failed loadPlan leaves URL field and playback unchanged; error names $.youtube.
        const QString badPlan = dir.filePath(QStringLiteral("bad-plan.bars.json"));
        QVERIFY(write(badPlan, "{\"schema\":\"bars.structure-plan/v1\",\"title\":\"Bad\",\"youtube\":\"https://example.com/x\",\"sections\":[{\"label\":\"A\",\"kind\":\"verse\",\"bars\":2}]}"));
        QVERIFY(!backend.loadPlan(badPlan));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.youtube")));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("$.youtube: must be a YouTube URL")));
        QCOMPARE(backend.player()->trackUrl(), urlD);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QCOMPARE(readArgvLog(argvLog).size(), spawnBeforeBadSidecar);

        backend.newDocument();
        QCOMPARE(backend.player()->trackUrl(), QString());
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("idle"));
        QCOMPARE(backend.player()->positionMs(), 0);
        QCOMPARE(backend.player()->durationMs(), -1);

        // Failed openPath leaves URL field and playback unchanged.
        QVERIFY(backend.player()->playUrl(urlE));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        const int spawnBeforeFailedOpen = readArgvLog(argvLog).size();
        QVERIFY(!backend.openPath(dir.filePath(QStringLiteral("does-not-exist.txt"))));
        QCOMPARE(backend.player()->trackUrl(), urlE);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QCOMPARE(readArgvLog(argvLog).size(), spawnBeforeFailedOpen);
    }

    void backendSaveAndEditNeverTouchPlayer() {
        FakePlayerEnv env;
        qputenv("BARS_FAKE_MPV_DURATION_MS", "600000");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);
        const QString url = QStringLiteral("https://youtu.be/dQw4w9WgXcQ");

        const QString lyricsPath = dir.filePath(QStringLiteral("letra.txt"));
        QVERIFY(write(lyricsPath, "linha um\nlinha dois\n"));
        QVERIFY(backend.openPath(lyricsPath));
        backend.player()->setTrackUrl(url);
        QVERIFY(backend.player()->playUrl(url));
        QTRY_COMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QTRY_VERIFY(backend.player()->durationMs() > 0);

        QSignalSpy trackSpy(backend.player(), &YtPlayer::trackUrlChanged);
        QSignalSpy stateSpy(backend.player(), &YtPlayer::playbackStateChanged);
        QSignalSpy errorSpy(backend.player(), &YtPlayer::playerErrorChanged);

        TextDocFixture textFixture;
        QVERIFY2(textFixture.isValid(), "Could not create a QML TextEdit document");
        QTextDocument *textDoc = textFixture.document();
        textDoc->setPlainText(QStringLiteral("linha um\nlinha dois"));
        backend.attachDocument(textFixture.quickDocument());
        QVERIFY(!backend.dirty());

        textDoc->setPlainText(QStringLiteral("linha um\nlinha dois\nlinha tres"));
        backend.onDocumentEdited();
        QVERIFY(backend.dirty());
        backend.updateCursorPosition(3);
        backend.setBpm(140);
        QVERIFY(backend.save());
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QFileInfo(lyricsPath).absoluteFilePath());
        QFile saved(lyricsPath);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(saved.readAll()), QStringLiteral("linha um\nlinha dois\nlinha tres"));

        const QString newPath = dir.filePath(QStringLiteral("outra.txt"));
        QVERIFY(backend.saveToPath(newPath));
        QVERIFY(!backend.dirty());
        QCOMPARE(backend.filePath(), QFileInfo(newPath).absoluteFilePath());
        QVERIFY(QFileInfo::exists(newPath));

        backend.updateCursorPosition(4);
        backend.toggleInspector();
        backend.toggleSplitStencil();
        textDoc->setPlainText(QStringLiteral("linha um"));
        backend.onDocumentEdited();
        QVERIFY(backend.dirty());
        backend.setBpm(150);

        QCOMPARE(backend.player()->trackUrl(), url);
        QCOMPARE(backend.player()->playbackState(), QStringLiteral("playing"));
        QCOMPARE(trackSpy.count(), 0);
        QCOMPARE(stateSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 0);
    }
};

QTEST_MAIN(BarsTests)
#include "bars_tests.moc"
