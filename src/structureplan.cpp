#include "structureplan.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace StructurePlan {
namespace {

struct PlanTr {
    Q_DECLARE_TR_FUNCTIONS(StructurePlan)
};

ParseResult errorResult(const QString &code, const QString &fieldPath, const QString &message) {
    ParseResult result;
    result.ok = false;
    result.error.code = code;
    result.error.fieldPath = fieldPath;
    result.error.message = message;
    return result;
}

QString requiredMissing(const QString &path) {
    return PlanTr::tr("%1: required field is missing").arg(path);
}

QString unknownField(const QString &path) {
    return PlanTr::tr("%1: unknown field").arg(path);
}

QString mustBeString(const QString &path) {
    return PlanTr::tr("%1: must be a string").arg(path);
}

QString mustBeInteger(const QString &path) {
    return PlanTr::tr("%1: must be an integer").arg(path);
}

QString mustBeObject(const QString &path) {
    return PlanTr::tr("%1: must be an object").arg(path);
}

QString mustBeArray(const QString &path) {
    return PlanTr::tr("%1: must be an array").arg(path);
}

QString mustNotBeBlank(const QString &path) {
    return PlanTr::tr("%1: must not be blank").arg(path);
}

QString mustBeBetween(const QString &path, int low, int high) {
    return PlanTr::tr("%1: must be between %2 and %3").arg(path).arg(low).arg(high);
}

QString atMostCharacters(const QString &path, int limit) {
    return PlanTr::tr("%1: must be at most %2 characters").arg(path).arg(limit);
}

bool isIntegral(const QJsonValue &value) {
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    return std::floor(number) == number;
}

int codePointLength(const QString &text) {
    return static_cast<int>(text.toUcs4().size());
}

bool validateUnknownKeys(const QJsonObject &object, const QSet<QString> &allowed, const QString &prefix,
                         ParseResult *out) {
    QStringList keys = object.keys();
    keys.sort();
    for (const QString &key : keys) {
        if (!allowed.contains(key)) {
            const QString path = prefix + key;
            *out = errorResult(QStringLiteral("unknown_field"), path, unknownField(path));
            return false;
        }
    }
    return true;
}

QString normalizeLabel(const QString &text) {
    QString value = text.trimmed().normalized(QString::NormalizationForm_KD);
    QString withoutMarks;
    withoutMarks.reserve(value.size());
    for (const QChar c : value) {
        const auto category = c.category();
        if (category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining)
            continue;
        withoutMarks.append(c);
    }
    value = withoutMarks.toCaseFolded();

    QString collapsed;
    collapsed.reserve(value.size());
    bool inWhitespace = false;
    for (const QChar c : value) {
        if (c.isSpace()) {
            if (!collapsed.isEmpty() && !inWhitespace) {
                collapsed.append(QLatin1Char(' '));
                inWhitespace = true;
            }
        } else {
            collapsed.append(c);
            inWhitespace = false;
        }
    }
    while (collapsed.endsWith(QLatin1Char(' ')))
        collapsed.chop(1);
    return collapsed;
}

void applyCounts(SectionProgress *section, int contentLines) {
    if (section->targetBars == 0) {
        section->filledBars = 0;
        section->excessBars = 0;
        section->state = QStringLiteral("no_bars");
        return;
    }
    section->filledBars = std::min(section->targetBars, contentLines);
    section->excessBars = std::max(0, contentLines - section->targetBars);
    if (section->filledBars == 0)
        section->state = QStringLiteral("empty");
    else if (section->filledBars < section->targetBars)
        section->state = QStringLiteral("in_progress");
    else
        section->state = QStringLiteral("complete");
}

struct LineInfo {
    bool blank = false;
    bool marker = false;
    QString markerLabel;

    bool content() const { return !blank && !marker; }
};

} // namespace

QString kindName(Kind kind) {
    switch (kind) {
    case Kind::Intro:
        return QStringLiteral("intro");
    case Kind::Verse:
        return QStringLiteral("verse");
    case Kind::Chorus:
        return QStringLiteral("chorus");
    case Kind::Bridge:
        return QStringLiteral("bridge");
    case Kind::Interlude:
        return QStringLiteral("interlude");
    case Kind::Outro:
        return QStringLiteral("outro");
    }
    return {};
}

bool kindFromName(const QString &name, Kind *out) {
    Kind kind;
    if (name == QLatin1String("intro"))
        kind = Kind::Intro;
    else if (name == QLatin1String("verse"))
        kind = Kind::Verse;
    else if (name == QLatin1String("chorus"))
        kind = Kind::Chorus;
    else if (name == QLatin1String("bridge"))
        kind = Kind::Bridge;
    else if (name == QLatin1String("interlude"))
        kind = Kind::Interlude;
    else if (name == QLatin1String("outro"))
        kind = Kind::Outro;
    else
        return false;
    if (out)
        *out = kind;
    return true;
}

ParseResult parseJson(const QByteArray &json) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        const int offset = std::clamp(parseError.offset, 0, static_cast<int>(json.size()));
        const QByteArray before = json.left(offset);
        const int line = 1 + static_cast<int>(before.count('\n'));
        const int lastNewline = before.lastIndexOf('\n');
        const int column = offset - lastNewline;
        return errorResult(QStringLiteral("invalid_json"), QStringLiteral("$"),
                           PlanTr::tr("invalid JSON at line %1, column %2").arg(line).arg(column));
    }
    if (!document.isObject())
        return errorResult(QStringLiteral("invalid_type"), QStringLiteral("$"),
                           mustBeObject(QStringLiteral("$")));

    const QJsonObject root = document.object();
    Plan plan;
    ParseResult failure;

    const QSet<QString> rootAllowed = {
        QStringLiteral("schema"), QStringLiteral("title"), QStringLiteral("bpm"), QStringLiteral("youtube"),
        QStringLiteral("sections")};
    if (!validateUnknownKeys(root, rootAllowed, QStringLiteral("$."), &failure))
        return failure;

    for (const char *key : {"schema", "title", "sections"}) {
        const QString name = QString::fromLatin1(key);
        if (!root.contains(name)) {
            const QString path = QStringLiteral("$.") + name;
            return errorResult(QStringLiteral("missing_field"), path, requiredMissing(path));
        }
    }

    // schema
    {
        const QString path = QStringLiteral("$.schema");
        const QJsonValue value = root.value(QStringLiteral("schema"));
        if (!value.isString())
            return errorResult(QStringLiteral("invalid_type"), path, mustBeString(path));
        if (value.toString() != QLatin1String("bars.structure-plan/v1"))
            return errorResult(QStringLiteral("invalid_value"), path,
                               PlanTr::tr("%1: unsupported schema, expected bars.structure-plan/v1").arg(path));
    }

    // title
    {
        const QString path = QStringLiteral("$.title");
        const QJsonValue value = root.value(QStringLiteral("title"));
        if (!value.isString())
            return errorResult(QStringLiteral("invalid_type"), path, mustBeString(path));
        const QString title = value.toString();
        if (codePointLength(title) > kMaxTitleChars)
            return errorResult(QStringLiteral("out_of_range"), path, atMostCharacters(path, kMaxTitleChars));
        if (title.trimmed().isEmpty())
            return errorResult(QStringLiteral("empty_value"), path, mustNotBeBlank(path));
        plan.title = title;
    }

    // bpm (optional)
    if (root.contains(QStringLiteral("bpm"))) {
        const QString path = QStringLiteral("$.bpm");
        const QJsonValue value = root.value(QStringLiteral("bpm"));
        if (!isIntegral(value))
            return errorResult(QStringLiteral("invalid_type"), path, mustBeInteger(path));
        const double number = value.toDouble();
        if (number < kMinBpm || number > kMaxBpm)
            return errorResult(QStringLiteral("out_of_range"), path, mustBeBetween(path, kMinBpm, kMaxBpm));
        plan.bpm = static_cast<int>(number);
    }

    // youtube (optional)
    if (root.contains(QStringLiteral("youtube"))) {
        const QString path = QStringLiteral("$.youtube");
        const QJsonValue value = root.value(QStringLiteral("youtube"));
        if (!value.isString())
            return errorResult(QStringLiteral("invalid_type"), path, mustBeString(path));
        const QString raw = value.toString();
        if (codePointLength(raw) > kMaxYoutubeChars)
            return errorResult(QStringLiteral("out_of_range"), path, atMostCharacters(path, kMaxYoutubeChars));
        const YouTubeUrl::Result validated = YouTubeUrl::validate(raw);
        if (!validated.ok)
            return errorResult(QStringLiteral("invalid_value"), path,
                               PlanTr::tr("%1: must be a YouTube URL").arg(path));
        plan.youtube = validated.url;
    }

    // sections
    {
        const QString path = QStringLiteral("$.sections");
        const QJsonValue value = root.value(QStringLiteral("sections"));
        if (!value.isArray())
            return errorResult(QStringLiteral("invalid_type"), path, mustBeArray(path));
        const QJsonArray array = value.toArray();
        if (array.size() < 1 || array.size() > kMaxSections)
            return errorResult(QStringLiteral("out_of_range"), path,
                               PlanTr::tr("%1: must have between %2 and %3 sections").arg(path).arg(1).arg(kMaxSections));

        const QSet<QString> sectionAllowed = {
            QStringLiteral("label"), QStringLiteral("kind"), QStringLiteral("bars"), QStringLiteral("hint")};
        for (int i = 0; i < array.size(); ++i) {
            const QString prefix = QStringLiteral("$.sections[%1].").arg(i);
            const QString objectPath = QStringLiteral("$.sections[%1]").arg(i);
            const QJsonValue entry = array.at(i);
            if (!entry.isObject())
                return errorResult(QStringLiteral("invalid_type"), objectPath, mustBeObject(objectPath));
            const QJsonObject object = entry.toObject();

            if (!validateUnknownKeys(object, sectionAllowed, prefix, &failure))
                return failure;
            for (const char *key : {"label", "kind", "bars"}) {
                const QString name = QString::fromLatin1(key);
                if (!object.contains(name)) {
                    const QString fieldPath = prefix + name;
                    return errorResult(QStringLiteral("missing_field"), fieldPath, requiredMissing(fieldPath));
                }
            }

            Section section;
            // label
            {
                const QString fieldPath = prefix + QStringLiteral("label");
                const QJsonValue field = object.value(QStringLiteral("label"));
                if (!field.isString())
                    return errorResult(QStringLiteral("invalid_type"), fieldPath, mustBeString(fieldPath));
                const QString label = field.toString();
                if (codePointLength(label) > kMaxLabelChars)
                    return errorResult(QStringLiteral("out_of_range"), fieldPath,
                                       atMostCharacters(fieldPath, kMaxLabelChars));
                if (label.trimmed().isEmpty())
                    return errorResult(QStringLiteral("empty_value"), fieldPath, mustNotBeBlank(fieldPath));
                section.label = label;
            }
            // kind
            {
                const QString fieldPath = prefix + QStringLiteral("kind");
                const QJsonValue field = object.value(QStringLiteral("kind"));
                if (!field.isString())
                    return errorResult(QStringLiteral("invalid_type"), fieldPath, mustBeString(fieldPath));
                Kind kind;
                if (!kindFromName(field.toString(), &kind))
                    return errorResult(QStringLiteral("invalid_value"), fieldPath,
                                       PlanTr::tr("%1: must be one of: intro, verse, chorus, bridge, interlude, outro")
                                           .arg(fieldPath));
                section.kind = kind;
            }
            // bars
            {
                const QString fieldPath = prefix + QStringLiteral("bars");
                const QJsonValue field = object.value(QStringLiteral("bars"));
                if (!isIntegral(field))
                    return errorResult(QStringLiteral("invalid_type"), fieldPath, mustBeInteger(fieldPath));
                const double number = field.toDouble();
                if (number < 0 || number > kMaxBarsPerSection)
                    return errorResult(QStringLiteral("out_of_range"), fieldPath,
                                       mustBeBetween(fieldPath, 0, kMaxBarsPerSection));
                section.bars = static_cast<int>(number);
            }
            // hint (optional)
            if (object.contains(QStringLiteral("hint"))) {
                const QString fieldPath = prefix + QStringLiteral("hint");
                const QJsonValue field = object.value(QStringLiteral("hint"));
                if (!field.isString())
                    return errorResult(QStringLiteral("invalid_type"), fieldPath, mustBeString(fieldPath));
                const QString hint = field.toString();
                if (codePointLength(hint) > kMaxHintChars)
                    return errorResult(QStringLiteral("out_of_range"), fieldPath,
                                       atMostCharacters(fieldPath, kMaxHintChars));
                section.hint = hint;
            }
            plan.sections.append(section);
        }
    }

    ParseResult result;
    result.ok = true;
    result.plan = plan;
    return result;
}

ParseResult parseFile(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists())
        return errorResult(QStringLiteral("file_not_found"), QStringLiteral("$"),
                           PlanTr::tr("plan file not found"));
    if (!info.isFile())
        return errorResult(QStringLiteral("file_unreadable"), QStringLiteral("$"),
                           PlanTr::tr("plan file cannot be read"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return errorResult(QStringLiteral("file_unreadable"), QStringLiteral("$"),
                           PlanTr::tr("plan file cannot be read"));
    if (file.size() > kMaxFileBytes)
        return errorResult(QStringLiteral("file_too_large"), QStringLiteral("$"),
                           PlanTr::tr("plan file exceeds 64 KiB"));
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return errorResult(QStringLiteral("file_unreadable"), QStringLiteral("$"),
                           PlanTr::tr("plan file cannot be read"));
    if (bytes.size() > kMaxFileBytes)
        return errorResult(QStringLiteral("file_too_large"), QStringLiteral("$"),
                           PlanTr::tr("plan file exceeds 64 KiB"));
    return parseJson(bytes);
}

Progress computeProgress(const Plan &plan, const QString &documentText, int cursorLine) {
    Progress progress;
    progress.activeSection = -1;
    const int sectionCount = plan.sections.size();
    progress.sections.resize(sectionCount);

    QStringList planNorms;
    planNorms.reserve(sectionCount);
    for (int i = 0; i < sectionCount; ++i) {
        const Section &section = plan.sections.at(i);
        SectionProgress &sp = progress.sections[i];
        sp.label = section.label;
        sp.kind = kindName(section.kind);
        sp.hint = section.hint;
        sp.targetBars = section.bars;
        sp.filledBars = 0;
        sp.excessBars = 0;
        sp.startLine = -1;
        sp.endLine = -1;
        sp.state = section.bars == 0 ? QStringLiteral("no_bars") : QStringLiteral("empty");
        planNorms.append(normalizeLabel(section.label));
    }

    static const QRegularExpression markerRe(QStringLiteral("^\\s*\\[([^\\[\\]]{1,80})\\]\\s*$"),
                                             QRegularExpression::UseUnicodePropertiesOption);
    const QStringList rawLines = documentText.split(QLatin1Char('\n'));
    QVector<LineInfo> lines;
    lines.reserve(rawLines.size());
    bool markerMode = false;
    for (const QString &raw : rawLines) {
        LineInfo info;
        if (raw.trimmed().isEmpty()) {
            info.blank = true;
        } else {
            const QRegularExpressionMatch match = markerRe.match(raw);
            if (match.hasMatch()) {
                info.marker = true;
                info.markerLabel = match.captured(1);
                const QString norm = normalizeLabel(info.markerLabel);
                if (planNorms.contains(norm))
                    markerMode = true;
            }
        }
        lines.append(info);
    }

    const int lineCount = lines.size();
    if (markerMode) {
        QVector<bool> used(sectionCount, false);
        int current = -1;
        for (int line = 0; line < lineCount; ++line) {
            const LineInfo &info = lines.at(line);
            if (info.marker) {
                const QString norm = normalizeLabel(info.markerLabel);
                int found = -1;
                for (int i = 0; i < sectionCount; ++i) {
                    if (!used.at(i) && planNorms.at(i) == norm) {
                        found = i;
                        break;
                    }
                }
                if (found >= 0) {
                    used[found] = true;
                    current = found;
                    progress.sections[found].startLine = line;
                    progress.sections[found].endLine = line;
                } else {
                    current = -1;
                }
            } else if (current >= 0) {
                progress.sections[current].endLine = line;
            }
        }

        for (int i = 0; i < sectionCount; ++i) {
            SectionProgress &sp = progress.sections[i];
            if (sp.startLine < 0)
                continue;
            int content = 0;
            const int last = std::min(sp.endLine, lineCount - 1);
            for (int line = sp.startLine; line <= last; ++line) {
                if (lines.at(line).content())
                    ++content;
            }
            applyCounts(&sp, content);
        }
    } else {
        int offset = 0;
        for (int i = 0; i < sectionCount; ++i) {
            const Section &section = plan.sections.at(i);
            const bool last = (i == sectionCount - 1);
            SectionProgress &sp = progress.sections[i];
            if (!last && section.bars == 0) {
                // A non-last 0-bar section owns no lines; keep the neutral divider state.
                sp.startLine = -1;
                sp.endLine = -1;
                sp.filledBars = 0;
                sp.excessBars = 0;
                sp.state = QStringLiteral("no_bars");
                continue;
            }
            const int start = offset;
            const int end = last ? lineCount - 1 : std::min(offset + section.bars - 1, lineCount - 1);
            offset += section.bars;
            if (start > lineCount - 1 || end < start) {
                sp.startLine = -1;
                sp.endLine = -1;
                sp.filledBars = 0;
                sp.excessBars = 0;
                sp.state = section.bars == 0 ? QStringLiteral("no_bars") : QStringLiteral("empty");
                continue;
            }
            sp.startLine = start;
            sp.endLine = end;
            int content = 0;
            const int lastLine = std::min(end, lineCount - 1);
            for (int line = start; line <= lastLine; ++line) {
                if (lines.at(line).content())
                    ++content;
            }
            applyCounts(&sp, content);
        }
    }

    if (cursorLine >= 0) {
        for (int i = 0; i < sectionCount; ++i) {
            const SectionProgress &sp = progress.sections.at(i);
            if (sp.startLine >= 0 && sp.endLine >= sp.startLine && cursorLine >= sp.startLine
                && cursorLine <= sp.endLine) {
                progress.activeSection = i;
                break;
            }
        }
    }
    return progress;
}

} // namespace StructurePlan
