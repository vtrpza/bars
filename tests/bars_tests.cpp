#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "gutteritem.h"
#include "phonetics.h"
#include "theme.h"
#include "translator.h"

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

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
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

    void openFile(const QString &, const QString &) override {
        ++openCalls;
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

} // namespace

class BarsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        qmlRegisterType<GutterItem>("Bars", 1, 0, "GutterItem");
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
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&theme, &picker);

        const QString samplePath = dir.filePath(QStringLiteral("verse.txt"));
        QVERIFY(write(samplePath, "Piso bem pesado, vidro bem fechado\nClima tá gelado, plano já traçado\n"));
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
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Live active syllable telemetry reflects the first lyric line.
        auto *sylLabel = item(window->contentItem(), "activeSyllables");
        QVERIFY(sylLabel);
        QTRY_COMPARE(sylLabel->property("text").toString(), QString("12"));

        // Ctrl+H cycles highlight mode.
        QCOMPARE(backend.highlightMode(), 0);
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier);
        QTRY_COMPARE(backend.highlightMode(), 1);

        // Ctrl+D opens the stencil split pane.
        QVERIFY(!backend.splitStencil());
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(backend.splitStencil());

        // Ctrl+R toggles the rhyme inspector drawer.
        QVERIFY(backend.inspectorOpen());
        QTest::keyClick(window, Qt::Key_R, Qt::ControlModifier);
        QTRY_VERIFY(!backend.inspectorOpen());

        // F1 opens the shortcut overlay, Escape closes it cleanly.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(BarsTests)
#include "bars_tests.moc"
