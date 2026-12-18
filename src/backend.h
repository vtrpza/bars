#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QQuickTextDocument>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "phonetics.h"
#include "structureplan.h"

class FilePicker;
class RapHighlighter;
class Theme;
class YtPlayer;

// Owns document I/O, atomic saving, real-time PT-BR phonetic analysis,
// syntax highlighters, tattoo-stencil split state, and the visual BPM pulse.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString filePath READ filePath NOTIFY fileChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(QString loadedText READ loadedText NOTIFY documentReloaded)
    Q_PROPERTY(int loadRevision READ loadRevision NOTIFY documentReloaded)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)
    Q_PROPERTY(bool hasPlan READ hasPlan NOTIFY planChanged)
    Q_PROPERTY(QString planPath READ planPath NOTIFY planChanged)
    Q_PROPERTY(QString planTitle READ planTitle NOTIFY planChanged)
    Q_PROPERTY(QVariantList songMap READ songMap NOTIFY songMapChanged)
    Q_PROPERTY(int activeSectionIndex READ activeSectionIndex NOTIFY songMapChanged)

    Q_PROPERTY(int highlightMode READ highlightMode NOTIFY highlightModeChanged)
    Q_PROPERTY(bool splitStencil READ splitStencil NOTIFY stencilChanged)
    Q_PROPERTY(bool hasStencil READ hasStencil NOTIFY stencilChanged)
    Q_PROPERTY(QString stencilTitle READ stencilTitle NOTIFY stencilChanged)
    Q_PROPERTY(QString stencilText READ stencilText NOTIFY stencilChanged)
    Q_PROPERTY(int stencilRevision READ stencilRevision NOTIFY stencilChanged)

    Q_PROPERTY(bool inspectorOpen READ inspectorOpen NOTIFY inspectorChanged)
    Q_PROPERTY(int bpm READ bpm NOTIFY bpmChanged)
    Q_PROPERTY(QString detectedKey READ detectedKey NOTIFY analysisChanged)
    Q_PROPERTY(bool metronomeRunning READ metronomeRunning NOTIFY metronomeChanged)
    Q_PROPERTY(int currentBeat READ currentBeat NOTIFY metronomeChanged)
    Q_PROPERTY(int fontSize READ fontSize NOTIFY fontSizeChanged)

    Q_PROPERTY(QVariantList lineMetrics READ lineMetrics NOTIFY analysisChanged)
    Q_PROPERTY(QVariantList rhymeFamilies READ rhymeFamilies NOTIFY analysisChanged)
    Q_PROPERTY(int totalLyricLines READ totalLyricLines NOTIFY analysisChanged)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY analysisChanged)

    Q_PROPERTY(int cursorLine READ cursorLine NOTIFY cursorChanged)
    Q_PROPERTY(int cursorColumn READ cursorColumn NOTIFY cursorChanged)
    Q_PROPERTY(QVariantMap activeLineStats READ activeLineStats NOTIFY cursorChanged)
    Q_PROPERTY(QStringList wordSuggestions READ wordSuggestions NOTIFY cursorChanged)
    Q_PROPERTY(QString activeRhymeFamily READ activeRhymeFamily NOTIFY cursorChanged)
    Q_PROPERTY(QColor activeRhymeColor READ activeRhymeColor NOTIFY cursorChanged)

public:
    explicit Backend(Theme *theme = nullptr, FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    QString filePath() const { return m_filePath; }
    QString fileName() const;
    QString loadedText() const { return m_loadedText; }
    int loadRevision() const { return m_loadRevision; }
    bool dirty() const { return m_dirty; }
    QString errorMessage() const { return m_errorMessage; }
    bool hasPlan() const { return !m_planPath.isEmpty(); }
    QString planPath() const { return m_planPath; }
    QString planTitle() const { return m_plan.title; }
    QVariantList songMap() const { return m_songMap; }
    int activeSectionIndex() const { return m_activeSectionIndex; }
    YtPlayer *player() const { return m_player; }

    int highlightMode() const { return m_highlightMode; }
    bool splitStencil() const { return m_splitStencil; }
    bool hasStencil() const { return !m_stencilText.isEmpty(); }
    QString stencilTitle() const { return m_stencilTitle; }
    QString stencilText() const { return m_stencilText; }
    int stencilRevision() const { return m_stencilRevision; }

    bool inspectorOpen() const { return m_inspectorOpen; }
    int bpm() const { return m_bpm; }
    int metronomeIntervalMs() const { return m_metronomeTimer.interval(); }
    QString detectedKey() const { return m_analysis.detectedKey; }
    bool metronomeRunning() const { return m_metronomeRunning; }
    int currentBeat() const { return m_currentBeat; }
    int fontSize() const { return m_fontSize; }

    QVariantList lineMetrics() const { return m_lineMetrics; }
    QVariantList rhymeFamilies() const { return m_rhymeFamilies; }
    int totalLyricLines() const { return m_analysis.totalLyricLines; }
    int lineCount() const { return m_analysis.lines.size(); }

    int cursorLine() const { return m_cursorLine; }
    int cursorColumn() const { return m_cursorColumn; }
    QVariantMap activeLineStats() const { return m_activeLineStats; }
    QStringList wordSuggestions() const { return m_wordSuggestions; }
    QString activeRhymeFamily() const { return m_activeRhymeFamily; }
    QColor activeRhymeColor() const { return m_activeRhymeColor; }

    // QML hooks & actions.
    Q_INVOKABLE void attachDocument(QQuickTextDocument *quickDoc);
    Q_INVOKABLE void attachStencilDocument(QQuickTextDocument *quickDoc);
    Q_INVOKABLE bool openPath(const QString &path);
    Q_INVOKABLE void requestOpen();
    Q_INVOKABLE bool save();
    Q_INVOKABLE bool saveToPath(const QString &path);
    Q_INVOKABLE void requestSaveAs();
    Q_INVOKABLE void newDocument();
    Q_INVOKABLE void discardChanges();
    Q_INVOKABLE void clearError();
    Q_INVOKABLE bool loadPlan(const QString &path);
    Q_INVOKABLE void requestLoadPlan();
    Q_INVOKABLE void clearPlan();
    Q_INVOKABLE int sectionStartPosition(int index) const;

    Q_INVOKABLE void onDocumentEdited();
    Q_INVOKABLE void updateCursorPosition(int position);

    Q_INVOKABLE void cycleHighlightMode();
    Q_INVOKABLE void setHighlightMode(int mode);
    Q_INVOKABLE void toggleSplitStencil();
    Q_INVOKABLE void pinCurrentAsStencil(bool createBlankTraceSheet = true);
    Q_INVOKABLE void toggleInspector();

    Q_INVOKABLE void toggleMetronome();
    Q_INVOKABLE void tapTempo();
    Q_INVOKABLE void adjustBpm(int delta);
    Q_INVOKABLE void setBpm(int bpm);

    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void resetZoom();

    // Builds a clean tracing skeleton from a stencil (sections + bar cues + mutes).
    static QString buildTraceTemplate(const QString &stencilText);
    static QString rawDocumentText(const QTextDocument *doc);

signals:
    void fileChanged();
    void documentReloaded();
    void dirtyChanged();
    void errorChanged();
    void highlightModeChanged();
    void stencilChanged();
    void inspectorChanged();
    void bpmChanged();
    void metronomeChanged();
    void fontSizeChanged();
    void analysisChanged();
    void cursorChanged();
    void savedNotice();
    void planChanged();
    void songMapChanged();

private:
    void runAnalysis();
    void rebuildMetricsAndFamilies();
    void refreshActiveLineTelemetry();
    void rebuildSongMap();
    bool replacePlan(const StructurePlan::Plan &plan, const QString &planPath);
    void updateDirtyState();
    void setError(const QString &msg);
    QString currentRawText() const;
    QString currentDirectory() const;

    Theme *m_theme = nullptr;
    FilePicker *m_picker = nullptr;
    YtPlayer *m_player = nullptr;
    QTextDocument *m_doc = nullptr;
    QTextDocument *m_stencilDoc = nullptr;
    RapHighlighter *m_highlighter = nullptr;
    RapHighlighter *m_stencilHighlighter = nullptr;

    QString m_filePath;
    QString m_savedText;
    QString m_loadedText;
    int m_loadRevision = 0;
    bool m_dirty = false;
    bool m_loading = false;
    QString m_errorMessage;

    int m_highlightMode = 0;
    bool m_splitStencil = false;
    QString m_stencilTitle;
    QString m_stencilText;
    int m_stencilRevision = 0;
    bool m_inspectorOpen = false;

    int m_bpm = 125;
    // True once an adopted plan's bpm owns the working BPM; overrides any inline
    // lyric BPM header for syllable-density computation (docs/plan-bpm.md §3.1).
    bool m_planBpmActive = false;
    bool m_metronomeRunning = false;
    int m_currentBeat = 0;
    QTimer m_metronomeTimer;
    QElapsedTimer m_tapClock;
    QVector<qint64> m_tapIntervals;

    int m_fontSize = 19;
    QTimer m_analyzeDebounce;

    Phonetics::DocumentAnalysis m_analysis;
    Phonetics::DocumentAnalysis m_stencilAnalysis;
    QVariantList m_lineMetrics;
    QVariantList m_rhymeFamilies;

    int m_cursorPos = 0;
    int m_cursorLine = 0;
    int m_cursorColumn = 0;
    QVariantMap m_activeLineStats;
    QStringList m_wordSuggestions;
    QString m_activeRhymeFamily;
    QColor m_activeRhymeColor;

    StructurePlan::Plan m_plan;
    QString m_planPath;
    QVariantList m_songMap;
    int m_activeSectionIndex = -1;
    bool m_pickerForPlan = false;
};
