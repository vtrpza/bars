// bars — a focused rap lyric studio and phonetic rhyme editor for Omarchy.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <cstdio>

#include "backend.h"
#include "gutteritem.h"
#include "lyrictextedit.h"
#include "structureplan.h"
#include "theme.h"
#include "translator.h"
#include "ytplayer.h"

namespace {

struct BarsCli {
    Q_DECLARE_TR_FUNCTIONS(BarsCli)
};

void printOut(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
    std::fflush(stdout);
}

void printErr(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stderr);
    std::fflush(stderr);
}

int runPlanValidate(int argc, char *argv[]) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QCoreApplication app(argc, argv);

    QStringList args;
    args.reserve(argc > 2 ? argc - 2 : 0);
    for (int i = 2; i < argc; ++i)
        args.append(QString::fromLocal8Bit(argv[i]));

    bool json = false;
    QString path;
    int pathCount = 0;
    bool valid = true;
    for (const QString &arg : args) {
        if (arg == QLatin1String("--json")) {
            json = true;
        } else if (arg.startsWith(QLatin1Char('-'))) {
            valid = false;
            break;
        } else {
            ++pathCount;
            if (pathCount > 1) {
                valid = false;
                break;
            }
            path = arg;
        }
    }
    if (!valid || pathCount != 1) {
        printErr(BarsCli::tr("error: usage: bars plan-validate <path> [--json]") + QLatin1Char('\n'));
        return 2;
    }

    const StructurePlan::ParseResult result = StructurePlan::parseFile(path);
    if (result.ok) {
        if (json) {
            QJsonObject object;
            object.insert(QStringLiteral("ok"), true);
            object.insert(QStringLiteral("title"), result.plan.title);
            object.insert(QStringLiteral("bpm"),
                          result.plan.bpm > 0 ? QJsonValue(result.plan.bpm) : QJsonValue(QJsonValue::Null));
            object.insert(QStringLiteral("sections"), result.plan.sections.size());
            object.insert(QStringLiteral("youtube"), result.plan.youtube.isEmpty()
                                                          ? QJsonValue(QJsonValue::Null)
                                                          : QJsonValue(result.plan.youtube));
            printOut(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)) + QLatin1Char('\n'));
        } else {
            printOut(BarsCli::tr("OK: %1 (%2 sections)").arg(result.plan.title).arg(result.plan.sections.size())
                     + QLatin1Char('\n'));
        }
        return 0;
    }

    if (json) {
        QJsonObject object;
        object.insert(QStringLiteral("ok"), false);
        object.insert(QStringLiteral("code"), result.error.code);
        object.insert(QStringLiteral("path"), result.error.fieldPath);
        object.insert(QStringLiteral("message"), result.error.message);
        printOut(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)) + QLatin1Char('\n'));
    } else {
        printErr(BarsCli::tr("error: %1: %2").arg(path, result.error.message) + QLatin1Char('\n'));
    }
    return 1;
}

} // namespace

int main(int argc, char *argv[]) {
    // CLI dispatch happens before any QGuiApplication so these modes stay headless.
    const QString first = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    if (first == QLatin1String("plan-validate"))
        return runPlanValidate(argc, argv);
    if (first == QLatin1String("--help") || first == QLatin1String("-h")) {
        printOut(BarsCli::tr("Usage: bars [options] [file]\n"
                             "\n"
                             "Rap lyric editor with live phonetic rhyme highlighting.\n"
                             "\n"
                             "Options:\n"
                             "  -h, --help       Show this help and exit\n"
                             "  -v, --version    Show the version and exit\n"
                             "\n"
                             "Commands:\n"
                             "  plan-validate <path> [--json]   Validate a .bars.json structure plan\n"));
        return 0;
    }
    if (first == QLatin1String("--version") || first == QLatin1String("-v")) {
        printOut(QStringLiteral("bars 0.1.0\n"));
        return 0;
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("bars");
    app.setApplicationVersion("0.1.0");
    qmlRegisterType<GutterItem>("Bars", 1, 0, "GutterItem");
    registerLyricTextEditType();

    // Matches the window to bars.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("bars");
    app.setWindowIcon(QIcon::fromTheme("bars", QIcon(":/bars.svg")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Rap lyric editor with live phonetic rhyme highlighting"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("Lyrics or stencil file to open"), QStringLiteral("[file]"));
    parser.process(app);

    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend(&theme);

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty())
        backend.openPath(QFileInfo(args.constFirst()).absoluteFilePath());

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("ytPlayer", backend.player());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
