#include "backend.h"

#include <QAbstractTextDocumentLayout>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <algorithm>
#include <cmath>

#include "filepicker.h"
#include "portalfilepicker.h"
#include "raphighlighter.h"
#include "theme.h"
#include "ytplayer.h"

namespace {

bool planEqual(const StructurePlan::Plan &a, const StructurePlan::Plan &b) {
    if (a.title != b.title || a.bpm != b.bpm || a.youtube != b.youtube
        || a.sections.size() != b.sections.size())
        return false;
    for (int i = 0; i < a.sections.size(); ++i) {
        const auto &left = a.sections.at(i);
        const auto &right = b.sections.at(i);
        if (left.label != right.label || left.kind != right.kind || left.bars != right.bars
            || left.hint != right.hint)
            return false;
    }
    return true;
}

bool songMapsEqual(const QVariantList &a, const QVariantList &b) {
    if (a.size() != b.size())
        return false;
    for (int i = 0; i < a.size(); ++i) {
        const QVariantMap left = a.at(i).toMap();
        const QVariantMap right = b.at(i).toMap();
        if (left.size() != right.size())
            return false;
        for (auto it = left.constBegin(); it != left.constEnd(); ++it) {
            const auto found = right.constFind(it.key());
            if (found == right.constEnd() || found.value() != it.value())
                return false;
        }
    }
    return true;
}

} // namespace

Backend::Backend(Theme *theme, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_theme(theme),
      m_picker(picker ? picker : new PortalFilePicker(this)) {
    m_player = new YtPlayer(this);
    m_analyzeDebounce.setSingleShot(true);
    m_analyzeDebounce.setInterval(45);
    connect(&m_analyzeDebounce, &QTimer::timeout, this, &Backend::runAnalysis);

    connect(&m_metronomeTimer, &QTimer::timeout, this, [this] {
        m_currentBeat = (m_currentBeat + 1) % 4;
        emit metronomeChanged();
    });

    if (m_theme) {
        connect(m_theme, &Theme::changed, this, [this] {
            rebuildMetricsAndFamilies();
            refreshActiveLineTelemetry();
            emit analysisChanged();
            emit cursorChanged();
        });
    }

    connect(m_picker, &FilePicker::openChosen, this, [this](const QString &path) {
        if (m_pickerForPlan) {
            m_pickerForPlan = false;
            loadPlan(path);
        } else {
            openPath(path);
        }
    });
    connect(m_picker, &FilePicker::saveChosen, this, [this](const QString &path) { saveToPath(path); });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &reason) {
        m_pickerForPlan = false;
        setError(reason);
    });
    connect(m_picker, &FilePicker::cancelled, this, [this] { m_pickerForPlan = false; });

    runAnalysis();
}

Backend::~Backend() = default;

QString Backend::fileName() const {
    if (m_filePath.isEmpty())
        return QString();
    return QFileInfo(m_filePath).fileName();
}

QString Backend::rawDocumentText(const QTextDocument *doc) {
    if (!doc)
        return {};
    QString raw = doc->toRawText();
    raw.replace(QChar::ParagraphSeparator, u'\n');
    return raw;
}

QString Backend::currentRawText() const {
    return m_doc ? rawDocumentText(m_doc) : m_loadedText;
}

QString Backend::currentDirectory() const {
    if (!m_filePath.isEmpty())
        return QFileInfo(m_filePath).absolutePath();
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return docs.isEmpty() ? QDir::homePath() : docs;
}

void Backend::attachDocument(QQuickTextDocument *quickDoc) {
    QTextDocument *doc = quickDoc ? quickDoc->textDocument() : nullptr;
    if (doc == m_doc)
        return;
    delete m_highlighter;
    m_highlighter = nullptr;
    m_doc = doc;
    if (m_doc) {
        m_highlighter = new RapHighlighter(m_doc, m_theme);
        m_highlighter->setMode(static_cast<RapHighlighter::Mode>(m_highlightMode));
        m_highlighter->setCursorPosition(m_cursorLine, m_cursorColumn);
        connect(m_doc, &QTextDocument::contentsChanged, this, [this] {
            if (!m_applyingLineHeight)
                scheduleLineHeight();
        });
        scheduleLineHeight();
        runAnalysis();
    }
}

void Backend::attachStencilDocument(QQuickTextDocument *quickDoc) {
    QTextDocument *doc = quickDoc ? quickDoc->textDocument() : nullptr;
    if (doc == m_stencilDoc)
        return;
    delete m_stencilHighlighter;
    m_stencilHighlighter = nullptr;
    m_stencilDoc = doc;
    if (m_stencilDoc) {
        m_stencilHighlighter = new RapHighlighter(m_stencilDoc, m_theme);
        m_stencilHighlighter->setDimmed(true);
        m_stencilHighlighter->setMode(RapHighlighter::AutoMode);
        if (!m_stencilText.isEmpty()) {
            m_stencilAnalysis = Phonetics::analyzeDocument(m_stencilText, m_bpm);
            m_stencilHighlighter->setAnalysis(m_stencilAnalysis);
        }
    }
}

bool Backend::openPath(const QString &path) {
    clearError();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(tr("Could not open %1: %2").arg(QFileInfo(path).fileName(), file.errorString()));
        return false;
    }

    QString content = QString::fromUtf8(file.readAll());
    content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));

    m_loading = true;
    m_filePath = QFileInfo(path).absoluteFilePath();
    m_savedText = content;
    m_loadedText = content;
    ++m_loadRevision;
    emit fileChanged();
    emit documentReloaded();
    m_loading = false;

    m_dirty = false;
    emit dirtyChanged();

    m_cursorPos = 0;
    m_cursorLine = 0;
    m_cursorColumn = 0;

    // Opening lyrics always re-resolves the plan from the sibling sidecar.
    StructurePlan::Plan nextPlan;
    QString nextPlanPath;
    QString sidecarError;
    bool sidecarLoaded = false;
    bool sidecarInvalid = false;
    const QString sidecarPath = m_filePath + QStringLiteral(".bars.json");
    if (QFileInfo::exists(sidecarPath)) {
        const StructurePlan::ParseResult parsed = StructurePlan::parseFile(sidecarPath);
        if (parsed.ok) {
            nextPlan = parsed.plan;
            nextPlanPath = sidecarPath;
            sidecarLoaded = true;
        } else {
            sidecarInvalid = true;
            sidecarError = tr("Invalid plan %1: %2")
                               .arg(QFileInfo(sidecarPath).fileName(), parsed.error.message);
        }
    }
    replacePlan(nextPlan, nextPlanPath);
    if (!sidecarInvalid)
        m_player->setTrackUrl(sidecarLoaded ? nextPlan.youtube : QString());
    if (!sidecarError.isEmpty())
        setError(sidecarError);

    runAnalysis();
    if (m_analysis.detectedBpm > 0)
        setBpm(m_analysis.detectedBpm);
    return true;
}

void Backend::requestOpen() {
    clearError();
    m_picker->openFile(tr("Open lyrics"), currentDirectory());
}

bool Backend::save() {
    if (m_filePath.isEmpty()) {
        requestSaveAs();
        return false;
    }
    return saveToPath(m_filePath);
}

bool Backend::saveToPath(const QString &path) {
    clearError();
    const QString text = currentRawText();

    // Atomic save: never truncate or rewrite the user's file in place.
    QSaveFile out(path);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly)) {
        setError(tr("Could not save %1: %2").arg(QFileInfo(path).fileName(), out.errorString()));
        return false;
    }
    const QByteArray utf8 = text.toUtf8();
    if (out.write(utf8) != utf8.size() || !out.commit()) {
        setError(tr("Could not save %1: %2").arg(QFileInfo(path).fileName(), out.errorString()));
        return false;
    }

    const bool pathChanged = (m_filePath != QFileInfo(path).absoluteFilePath());
    m_filePath = QFileInfo(path).absoluteFilePath();
    m_savedText = text;
    if (pathChanged)
        emit fileChanged();
    updateDirtyState();
    emit savedNotice();
    return true;
}

void Backend::requestSaveAs() {
    clearError();
    const QString suggested = m_filePath.isEmpty() ? QStringLiteral("letra.txt") : QFileInfo(m_filePath).fileName();
    m_picker->saveFile(tr("Save lyrics"), suggested, currentDirectory());
}

void Backend::newDocument() {
    clearError();
    m_loading = true;
    m_filePath.clear();
    m_savedText.clear();
    m_loadedText.clear();
    ++m_loadRevision;
    emit fileChanged();
    emit documentReloaded();
    m_loading = false;

    m_dirty = false;
    emit dirtyChanged();
    m_cursorPos = 0;
    m_cursorLine = 0;
    m_cursorColumn = 0;
    replacePlan(StructurePlan::Plan{}, QString());
    m_player->setTrackUrl(QString());
    runAnalysis();
}

void Backend::clearError() {
    if (!m_errorMessage.isEmpty()) {
        m_errorMessage.clear();
        emit errorChanged();
    }
}

void Backend::setError(const QString &msg) {
    if (m_errorMessage != msg) {
        m_errorMessage = msg;
        emit errorChanged();
    }
}

bool Backend::replacePlan(const StructurePlan::Plan &plan, const QString &planPath) {
    const bool changed = (m_planPath != planPath) || !planEqual(m_plan, plan);
    m_plan = plan;
    m_planPath = planPath;
    if (changed)
        emit planChanged();
    return changed;
}

void Backend::scheduleLineHeight() {
    if (m_lineHeightPending)
        return;
    m_lineHeightPending = true;
    QTimer::singleShot(0, this, [this] {
        m_lineHeightPending = false;
        applyLineHeight();
    });
}

void Backend::applyLineHeight() {
    if (!m_doc || m_applyingLineHeight)
        return;
    const qreal target = std::max(1.0, static_cast<qreal>(qRound(m_fontSize * 34.0 / 19.0)));
    const QFontMetricsF metrics(m_doc->defaultFont());
    const qreal fallback = std::max(1.0, std::ceil(metrics.height()));
    m_applyingLineHeight = true;
    QTextCursor cursor(m_doc);
    bool started = false;
    for (QTextBlock block = m_doc->begin(); block.isValid();) {
        QTextBlock next = block.next();
        QTextBlockFormat format = block.blockFormat();
        qreal contentHeight = m_doc->documentLayout()->blockBoundingRect(block).height();
        if (contentHeight <= 0.5)
            contentHeight = fallback;
        const qreal margin = std::max(0.0, target - contentHeight);
        if (qAbs(format.bottomMargin() - margin) > 0.25) {
            if (!started) {
                cursor.beginEditBlock();
                started = true;
            }
            format.setBottomMargin(margin);
            cursor.setPosition(block.position());
            cursor.setBlockFormat(format);
        }
        block = next;
    }
    if (started)
        cursor.endEditBlock();
    m_applyingLineHeight = false;
}

void Backend::rebuildSongMap() {
    if (m_plan.sections.isEmpty() && m_songMap.isEmpty())
        return;
    const StructurePlan::Progress progress =
        StructurePlan::computeProgress(m_plan, currentRawText(), m_cursorLine);
    QVariantList next;
    next.reserve(progress.sections.size());
    for (int i = 0; i < progress.sections.size(); ++i) {
        const StructurePlan::SectionProgress &sp = progress.sections.at(i);
        QVariantMap row;
        row.insert(QStringLiteral("label"), sp.label);
        row.insert(QStringLiteral("kind"), sp.kind);
        row.insert(QStringLiteral("hint"), sp.hint);
        row.insert(QStringLiteral("targetBars"), sp.targetBars);
        row.insert(QStringLiteral("filledBars"), sp.filledBars);
        row.insert(QStringLiteral("excessBars"), sp.excessBars);
        row.insert(QStringLiteral("state"), sp.state);
        row.insert(QStringLiteral("startLine"), sp.startLine);
        row.insert(QStringLiteral("endLine"), sp.endLine);
        row.insert(QStringLiteral("active"), i == progress.activeSection);
        next.append(row);
    }
    const bool mapChanged = !songMapsEqual(m_songMap, next);
    const bool activeChanged = m_activeSectionIndex != progress.activeSection;
    if (mapChanged || activeChanged) {
        m_songMap = next;
        m_activeSectionIndex = progress.activeSection;
        emit songMapChanged();
    }
}

bool Backend::loadPlan(const QString &path) {
    clearError();
    const StructurePlan::ParseResult parsed = StructurePlan::parseFile(path);
    if (!parsed.ok) {
        setError(tr("Invalid plan %1: %2").arg(QFileInfo(path).fileName(), parsed.error.message));
        return false;
    }
    replacePlan(parsed.plan, QFileInfo(path).absoluteFilePath());
    m_player->setTrackUrl(parsed.plan.youtube);
    rebuildSongMap();
    return true;
}

void Backend::requestLoadPlan() {
    clearError();
    m_pickerForPlan = true;
    m_picker->openFile(tr("Open structure plan"), currentDirectory());
}

void Backend::clearPlan() {
    clearError();
    replacePlan(StructurePlan::Plan{}, QString());
    m_player->setTrackUrl(QString());
    rebuildSongMap();
}

int Backend::sectionStartPosition(int index) const {
    if (index < 0 || index >= m_songMap.size())
        return -1;
    const int startLine = m_songMap.at(index).toMap().value(QStringLiteral("startLine")).toInt();
    if (startLine < 0)
        return -1;
    if (m_doc) {
        const QTextBlock block = m_doc->findBlockByNumber(startLine);
        return block.isValid() ? block.position() : -1;
    }
    const QString text = currentRawText();
    if (startLine == 0)
        return 0;
    int line = 0;
    int offset = 0;
    while (line < startLine) {
        const int newline = text.indexOf(QLatin1Char('\n'), offset);
        if (newline < 0)
            return -1;
        offset = newline + 1;
        ++line;
    }
    return offset;
}

void Backend::onDocumentEdited() {
    if (m_loading)
        return;
    updateDirtyState();
    m_analyzeDebounce.start();
}

void Backend::updateDirtyState() {
    const bool nowDirty = currentRawText() != m_savedText;
    if (nowDirty != m_dirty) {
        m_dirty = nowDirty;
        emit dirtyChanged();
    }
}

void Backend::updateCursorPosition(int position) {
    m_cursorPos = std::max(0, position);
    if (m_doc) {
        const QTextBlock block = m_doc->findBlock(std::min(m_cursorPos, std::max(0, m_doc->characterCount() - 1)));
        m_cursorLine = block.isValid() ? block.blockNumber() : 0;
        m_cursorColumn = block.isValid() ? (m_cursorPos - block.position()) : 0;
    } else {
        const QString text = currentRawText();
        const int clamped = std::min(m_cursorPos, static_cast<int>(text.size()));
        m_cursorLine = text.left(clamped).count(u'\n');
        const int lastNl = text.lastIndexOf(u'\n', clamped - 1);
        m_cursorColumn = lastNl < 0 ? clamped : (clamped - lastNl - 1);
    }
    if (m_highlighter)
        m_highlighter->setCursorPosition(m_cursorLine, m_cursorColumn);
    refreshActiveLineTelemetry();
    rebuildSongMap();
    emit cursorChanged();
}

void Backend::cycleHighlightMode() {
    setHighlightMode((m_highlightMode + 1) % 3);
}

void Backend::setHighlightMode(int mode) {
    const int clamped = std::clamp(mode, 0, 2);
    if (m_highlightMode == clamped)
        return;
    m_highlightMode = clamped;
    if (m_highlighter)
        m_highlighter->setMode(static_cast<RapHighlighter::Mode>(m_highlightMode));
    emit highlightModeChanged();
}

void Backend::toggleSplitStencil() {
    if (!m_splitStencil && m_stencilText.isEmpty()) {
        // Populate the stencil pane from the current text without overwriting the editor.
        const QString text = currentRawText();
        if (!text.isEmpty()) {
            m_stencilText = text;
            m_stencilTitle = fileName().isEmpty() ? QStringLiteral("Decalque") : fileName();
            ++m_stencilRevision;
            if (m_stencilHighlighter) {
                m_stencilAnalysis = Phonetics::analyzeDocument(m_stencilText, m_bpm);
                m_stencilHighlighter->setAnalysis(m_stencilAnalysis);
            }
        }
    }
    m_splitStencil = !m_splitStencil;
    emit stencilChanged();
}

QString Backend::buildTraceTemplate(const QString &stencilText) {
    QStringList out;
    const QStringList lines = stencilText.split(u'\n');
    static const QRegularExpression barCueRe(
        QStringLiteral("^\\s*(C\\d{2}(?:-C\\d{2})?)\\s*\\[([^\\]]*)\\]"));
    static const QRegularExpression muteRe(QStringLiteral("(MUTE TOTAL|CORTE SECO)"));

    bool anySection = false;
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        const auto kind = Phonetics::classifyLine(line);
        if (kind == Phonetics::LineKind::Section && trimmed.startsWith(u'[')) {
            if (!out.isEmpty())
                out << QString();
            out << trimmed;
            anySection = true;
            continue;
        }
        if (const auto m = barCueRe.match(line); m.hasMatch()) {
            const QString barId = m.captured(1);
            const QString meta = m.captured(2);
            if (muteRe.match(meta).hasMatch())
                out << QStringLiteral("%1 [%2] : ").arg(barId, meta);
            else
                out << QStringLiteral("%1 : ").arg(barId);
        }
    }

    if (!anySection) {
        out << QStringLiteral("[REFRÃO]") << QString() << QString()
            << QStringLiteral("[VERSO 1]") << QString() << QString()
            << QStringLiteral("[PONTE]") << QString() << QString()
            << QStringLiteral("[VERSO 2]") << QString();
    }
    return out.join(u'\n') + u'\n';
}

void Backend::pinCurrentAsStencil(bool createBlankTraceSheet) {
    const QString text = currentRawText();
    if (text.trimmed().isEmpty())
        return;

    m_stencilText = text;
    m_stencilTitle = fileName().isEmpty() ? QStringLiteral("Decalque") : fileName();
    ++m_stencilRevision;
    m_splitStencil = true;
    if (m_stencilHighlighter) {
        m_stencilAnalysis = Phonetics::analyzeDocument(m_stencilText, m_bpm);
        m_stencilHighlighter->setAnalysis(m_stencilAnalysis);
    }
    emit stencilChanged();

    if (createBlankTraceSheet) {
        const QString skeleton = buildTraceTemplate(text);
        m_loading = true;
        m_filePath.clear();
        m_savedText = skeleton;
        m_loadedText = skeleton;
        ++m_loadRevision;
        emit fileChanged();
        emit documentReloaded();
        m_loading = false;
        m_dirty = false;
        emit dirtyChanged();
        m_cursorPos = 0;
        m_cursorLine = 0;
        m_cursorColumn = 0;
        runAnalysis();
    }
}

void Backend::toggleInspector() {
    m_inspectorOpen = !m_inspectorOpen;
    emit inspectorChanged();
}

void Backend::toggleMetronome() {
    m_metronomeRunning = !m_metronomeRunning;
    if (m_metronomeRunning) {
        m_currentBeat = 0;
        m_metronomeTimer.start(std::max(100, qRound(60000.0 / m_bpm)));
    } else {
        m_metronomeTimer.stop();
        m_currentBeat = 0;
    }
    emit metronomeChanged();
}

void Backend::tapTempo() {
    if (!m_tapClock.isValid() || m_tapClock.elapsed() > 2200) {
        m_tapIntervals.clear();
        m_tapClock.restart();
        return;
    }
    const qint64 elapsed = m_tapClock.restart();
    if (elapsed < 220)
        return;
    m_tapIntervals.append(elapsed);
    if (m_tapIntervals.size() > 6)
        m_tapIntervals.removeFirst();

    qint64 sum = 0;
    for (qint64 v : m_tapIntervals)
        sum += v;
    const double avgMs = static_cast<double>(sum) / m_tapIntervals.size();
    setBpm(qRound(60000.0 / avgMs));
}

void Backend::adjustBpm(int delta) {
    setBpm(m_bpm + delta);
}

void Backend::setBpm(int bpm) {
    const int clamped = std::clamp(bpm, 60, 220);
    if (m_bpm == clamped)
        return;
    m_bpm = clamped;
    if (m_metronomeRunning)
        m_metronomeTimer.setInterval(std::max(100, qRound(60000.0 / m_bpm)));
    emit bpmChanged();
    runAnalysis();
}

void Backend::zoomIn() {
    if (m_fontSize < 32) {
        ++m_fontSize;
        emit fontSizeChanged();
        scheduleLineHeight();
    }
}

void Backend::zoomOut() {
    if (m_fontSize > 14) {
        --m_fontSize;
        emit fontSizeChanged();
        scheduleLineHeight();
    }
}

void Backend::resetZoom() {
    if (m_fontSize != 19) {
        m_fontSize = 19;
        emit fontSizeChanged();
        scheduleLineHeight();
    }
}

void Backend::runAnalysis() {
    const QString text = currentRawText();
    m_analysis = Phonetics::analyzeDocument(text, m_bpm);
    if (m_highlighter)
        m_highlighter->setAnalysis(m_analysis);
    scheduleLineHeight();
    rebuildMetricsAndFamilies();
    refreshActiveLineTelemetry();
    rebuildSongMap();
    emit analysisChanged();
    emit cursorChanged();
}

void Backend::rebuildMetricsAndFamilies() {
    m_lineMetrics.clear();
    m_lineMetrics.reserve(m_analysis.lines.size());
    for (int i = 0; i < m_analysis.lines.size(); ++i) {
        const auto &la = m_analysis.lines[i];
        QVariantMap row;
        row.insert(QStringLiteral("line"), i + 1);
        row.insert(QStringLiteral("syllables"), la.syllables);
        row.insert(QStringLiteral("kind"), static_cast<int>(la.kind));
        row.insert(QStringLiteral("density"), static_cast<int>(la.density));
        row.insert(QStringLiteral("barTag"), la.barTag);
        row.insert(QStringLiteral("family"), la.dominantFamily);
        row.insert(QStringLiteral("color"), QColor(Qt::transparent));
        row.insert(QStringLiteral("colorSlot"), la.dominantColorSlot);
        m_lineMetrics.append(row);
    }

    m_rhymeFamilies.clear();
    QColor familyInk = m_theme ? m_theme->foreground() : QColor(230, 230, 233);
    familyInk.setAlphaF(0.85);
    const int limit = std::min(12, static_cast<int>(m_analysis.families.size()));
    for (int i = 0; i < limit; ++i) {
        const auto &f = m_analysis.families[i];
        QVariantMap item;
        item.insert(QStringLiteral("key"), f.key);
        item.insert(QStringLiteral("display"), f.display);
        item.insert(QStringLiteral("count"), f.occurrences);
        item.insert(QStringLiteral("words"), f.words.mid(0, 8));
        item.insert(QStringLiteral("color"), familyInk);
        item.insert(QStringLiteral("colorSlot"), f.colorSlot);
        m_rhymeFamilies.append(item);
    }
}

void Backend::refreshActiveLineTelemetry() {
    QVariantMap stats;
    QString targetKey;
    QString targetDisplay;
    QStringList lineWords;

    if (m_cursorLine >= 0 && m_cursorLine < m_analysis.lines.size()) {
        const auto &la = m_analysis.lines[m_cursorLine];
        stats.insert(QStringLiteral("syllables"), la.syllables);
        stats.insert(QStringLiteral("density"), static_cast<int>(la.density));
        stats.insert(QStringLiteral("plosives"), la.plosives);
        stats.insert(QStringLiteral("liquids"), la.liquids);
        stats.insert(QStringLiteral("isLyric"), la.kind == Phonetics::LineKind::Lyric && la.syllables > 0);

        // Texture: 0 = balanced, 1 = percussive/staccato, 2 = smooth/melodic.
        int texture = 0;
        if (la.plosives + la.liquids >= 4) {
            if (la.plosives >= la.liquids * 0.9)
                texture = 1;
            else if (la.liquids >= la.plosives * 2.0)
                texture = 2;
        }
        stats.insert(QStringLiteral("texture"), texture);

        // Prefer the token directly under the cursor; fall back to the last content word on the line.
        const Phonetics::WordToken *picked = nullptr;
        for (const auto &tok : la.tokens) {
            lineWords << tok.cleanWord;
            if (m_cursorColumn >= tok.start && m_cursorColumn <= tok.start + tok.length && !tok.rhymeKey.isEmpty())
                picked = &tok;
        }
        if (!picked) {
            for (int ti = la.tokens.size() - 1; ti >= 0; --ti) {
                if (!la.tokens[ti].stopWord && !la.tokens[ti].rhymeKey.isEmpty()) {
                    picked = &la.tokens[ti];
                    break;
                }
            }
        }
        if (picked) {
            targetKey = picked->rhymeKey;
            targetDisplay = picked->displayFamily;
            stats.insert(QStringLiteral("focusWord"), picked->cleanWord);
            stats.insert(QStringLiteral("focusSyllables"), picked->syllables);
        }
    } else {
        stats.insert(QStringLiteral("syllables"), 0);
        stats.insert(QStringLiteral("density"), 0);
        stats.insert(QStringLiteral("plosives"), 0);
        stats.insert(QStringLiteral("liquids"), 0);
        stats.insert(QStringLiteral("isLyric"), false);
        stats.insert(QStringLiteral("texture"), 0);
    }

    if (targetKey.isEmpty() && !m_analysis.families.isEmpty()) {
        targetKey = m_analysis.families.first().key;
        targetDisplay = m_analysis.families.first().display;
    }

    m_activeLineStats = stats;
    m_activeRhymeFamily = targetDisplay;
    m_activeRhymeColor = m_theme ? m_theme->foreground() : QColor(230, 230, 233);
    m_wordSuggestions = Phonetics::suggestionsForFamily(targetKey, lineWords);
}
