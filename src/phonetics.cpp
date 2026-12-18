#include "phonetics.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace Phonetics {

namespace {

bool isVowelChar(QChar c) {
    static const QString vowels = QStringLiteral("aeiouáéíóúâêîôûãõàüy");
    return vowels.contains(c);
}

bool isAccentedVowel(QChar c) {
    static const QString accented = QStringLiteral("áéíóúâêîôûãõà");
    return accented.contains(c);
}

bool isStrongAccent(QChar c) {
    static const QString strong = QStringLiteral("áéíóúâêîôûà");
    return strong.contains(c);
}

bool isHighVowel(QChar c) {
    return c == u'i' || c == u'u' || c == u'y';
}

QChar baseVowel(QChar c) {
    switch (c.unicode()) {
    case u'á': case u'â': case u'ã': case u'à': case u'a': return u'a';
    case u'é': case u'ê': case u'e': return u'e';
    case u'í': case u'î': case u'i': case u'y': return u'i';
    case u'ó': case u'ô': case u'õ': case u'o': return u'o';
    case u'ú': case u'û': case u'ü': case u'u': return u'u';
    default: return QChar();
    }
}

QString prettyVowel(QChar v, bool stressed) {
    if (!stressed)
        return QString(v).toUpper();
    switch (v.unicode()) {
    case u'a': return QStringLiteral("Á");
    case u'e': return QStringLiteral("É");
    case u'i': return QStringLiteral("Í");
    case u'o': return QStringLiteral("Ó");
    case u'u': return QStringLiteral("Ú");
    default: return QString(v).toUpper();
    }
}

const QSet<QString> &stopWords() {
    static const QSet<QString> words{
        QStringLiteral("o"),   QStringLiteral("a"),   QStringLiteral("e"),   QStringLiteral("i"),
        QStringLiteral("u"),   QStringLiteral("os"),  QStringLiteral("as"),  QStringLiteral("um"),
        QStringLiteral("uma"), QStringLiteral("de"),  QStringLiteral("do"),  QStringLiteral("da"),
        QStringLiteral("dos"), QStringLiteral("das"), QStringLiteral("no"),  QStringLiteral("na"),
        QStringLiteral("nos"), QStringLiteral("nas"), QStringLiteral("em"),  QStringLiteral("num"),
        QStringLiteral("dum"), QStringLiteral("que"), QStringLiteral("se"),  QStringLiteral("eu"),
        QStringLiteral("tu"),  QStringLiteral("ou"),  QStringLiteral("ao"),  QStringLiteral("pro"),
        QStringLiteral("pra"), QStringLiteral("com"), QStringLiteral("por"), QStringLiteral("sem"),
        QStringLiteral("mas"), QStringLiteral("nem"), QStringLiteral("já"),  QStringLiteral("ja"),
        QStringLiteral("só"),  QStringLiteral("so"),  QStringLiteral("tá"),  QStringLiteral("ta"),
        QStringLiteral("cê"),  QStringLiteral("ce"),  QStringLiteral("é"),   QStringLiteral("nós"),
        QStringLiteral("nos"), QStringLiteral("meu"), QStringLiteral("seu"), QStringLiteral("sua"),
        QStringLiteral("tua"), QStringLiteral("não"), QStringLiteral("nao"), QStringLiteral("sim"),
        QStringLiteral("bem"), QStringLiteral("lá"),  QStringLiteral("la"),  QStringLiteral("aí"),
        QStringLiteral("ai"),  QStringLiteral("aqui"),QStringLiteral("isso"),QStringLiteral("esse"),
        QStringLiteral("essa"),QStringLiteral("mais"),QStringLiteral("quem"),QStringLiteral("vai"),
        QStringLiteral("foi"), QStringLiteral("ter"), QStringLiteral("tô"),  QStringLiteral("to"),
        QStringLiteral("the"), QStringLiteral("and"), QStringLiteral("for"), QStringLiteral("to"),
    };
    return words;
}

// Clean a raw token that may include stencil brackets ([á], !PI-so, fe-CH[á]-do).
QString stripStencilMarkup(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c == u'[' || c == u']' || c == u'!' || c == u'-' || c == u'\'' || c == u'’')
            continue;
        if (c.isLetter())
            out += c.toLower();
    }
    return out;
}

// Segment a lowercase Portuguese word into vocalic syllable nuclei.
struct VowelGroup {
    QString raw;
    QString normalized;
    bool hasStrongAccent = false;
    bool hasTilde = false;
};

QVector<VowelGroup> extractSyllableNuclei(const QString &word) {
    QVector<VowelGroup> groups;
    const int n = word.size();
    int i = 0;
    while (i < n) {
        if (!isVowelChar(word[i])) {
            ++i;
            continue;
        }
        // Silent 'u' in qu/gu before e/i (e.g. "que", "esquina", "gueto").
        if (word[i] == u'u' && i > 0 && (word[i - 1] == u'q' || word[i - 1] == u'g')
            && i + 1 < n && (baseVowel(word[i + 1]) == u'e' || baseVowel(word[i + 1]) == u'i')) {
            ++i;
            continue;
        }

        VowelGroup g;
        g.raw += word[i];
        g.normalized += baseVowel(word[i]);
        g.hasStrongAccent = isStrongAccent(word[i]);
        g.hasTilde = (word[i] == u'ã' || word[i] == u'õ');
        ++i;

        // Attach falling or rising diphthong glides unless the second vowel is
        // accented (hiatus like sa-í-da, ru-í-do, ba-ú) or both are open vowels (ca-o-s, le-a-l).
        while (i < n && isVowelChar(word[i])) {
            const QChar prev = g.raw.back();
            const QChar cur = word[i];
            const QChar prevBase = baseVowel(prev);
            const QChar curBase = baseVowel(cur);

            // Explicit accent on i/u creates a Portuguese hiatus (sa-í-da, ru-í-do).
            if (isStrongAccent(cur) && (curBase == u'i' || curBase == u'u'))
                break;
            // Two non-high vowels (a/e/o + a/e/o) form a hiatus (po-e-ta, a-o-nde) except ãe/ão/õe.
            if (!isHighVowel(prevBase) && !isHighVowel(curBase))
                break;
            // Identical vowels form a hiatus (vo-o, crê-em).
            if (prevBase == curBase)
                break;
            // Falling diphthong (open/mid + i/u, e.g., ai, ei, oi, au, eu, ou, ão, õe, ãe)
            // or rising glide (i/u + a/e/o, e.g., prédio, sério, água, frio).
            const bool falling = !isHighVowel(prevBase) && isHighVowel(curBase) && !isAccentedVowel(cur);
            const bool risingFinal = isHighVowel(prevBase) && !isHighVowel(curBase) && !isAccentedVowel(prev);
            const bool uiIu = isHighVowel(prevBase) && isHighVowel(curBase) && !isAccentedVowel(cur);
            // Word-internal stressed "i/u + a/o" in 2-syllable words like "via", "rua", "lua", "fita"
            // splits into hiatus (ru-a, lu-a, vi-a, di-a) when it's the only cluster in the word.
            const bool shortHiatus = risingFinal && groups.isEmpty() && (i == n - 1 || (i == n - 2 && word[n - 1] == u's'));
            if (shortHiatus)
                break;
            if (falling || risingFinal || uiIu) {
                g.raw += cur;
                g.normalized += curBase;
                g.hasStrongAccent = g.hasStrongAccent || isStrongAccent(cur);
                g.hasTilde = g.hasTilde || (cur == u'ã' || cur == u'õ');
                ++i;
            } else {
                break;
            }
        }
        groups.append(g);
    }
    return groups;
}

int detectStressedIndex(const QString &word, const QVector<VowelGroup> &groups) {
    if (groups.isEmpty())
        return -1;
    if (groups.size() == 1)
        return 0;

    // 1. Explicit acute/circumflex/grave accent always determines stress.
    for (int i = 0; i < groups.size(); ++i)
        if (groups[i].hasStrongAccent)
            return i;

    // 2. Tilde (ã/õ) stresses its syllable unless another strong accent existed.
    for (int i = groups.size() - 1; i >= 0; --i)
        if (groups[i].hasTilde)
            return i;

    // 3. Portuguese oxítona endings: r, l, z, x, i(s), u(s), im, ins, um, uns.
    const QChar last = word.back();
    if (last == u'r' || last == u'l' || last == u'z' || last == u'x' || last == u'i' || last == u'u')
        return groups.size() - 1;
    if (word.endsWith(QStringLiteral("is")) || word.endsWith(QStringLiteral("us"))
        || word.endsWith(QStringLiteral("im")) || word.endsWith(QStringLiteral("ins"))
        || word.endsWith(QStringLiteral("um")) || word.endsWith(QStringLiteral("uns")))
        return groups.size() - 1;

    // 4. Default Portuguese rule: paroxítona (penultimate syllable).
    return groups.size() - 2;
}

QString formatDisplayFamily(const QString &key) {
    if (key.isEmpty())
        return {};
    if (key == QStringLiteral("ao~"))
        return QStringLiteral("ÃO");
    if (key == QStringLiteral("oe~"))
        return QStringLiteral("ÕE");
    if (key == QStringLiteral("ae~"))
        return QStringLiteral("ÃE");
    const QStringList parts = key.split(u'-', Qt::SkipEmptyParts);
    QStringList out;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &p = parts[i];
        if (p.size() == 1) {
            out << (i == 0 ? prettyVowel(p[0], true) : p.toUpper());
        } else {
            QString s = prettyVowel(p[0], i == 0) + p.mid(1).toUpper();
            out << s;
        }
    }
    return out.join(u'-');
}

// Curated zero-cliché Brazilian Portuguese phonetic bank organized by vowel key.
const QHash<QString, QStringList> &phoneticBank() {
    static const QHash<QString, QStringList> bank{
        {QStringLiteral("a-o"), {
            QStringLiteral("fechado"), QStringLiteral("calado"), QStringLiteral("pesado"),
            QStringLiteral("gelado"), QStringLiteral("dobrado"), QStringLiteral("traçado"),
            QStringLiteral("trocado"), QStringLiteral("cobrado"), QStringLiteral("blindado"),
            QStringLiteral("extrato"), QStringLiteral("recado"), QStringLiteral("gravado"),
            QStringLiteral("asfalto"), QStringLiteral("contrato"), QStringLiteral("retrato"),
            QStringLiteral("contato"), QStringLiteral("impacto"), QStringLiteral("barato"),
        }},
        {QStringLiteral("i-a"), {
            QStringLiteral("saída"), QStringLiteral("neblina"), QStringLiteral("esquina"),
            QStringLiteral("retina"), QStringLiteral("cortina"), QStringLiteral("vitrina"),
            QStringLiteral("rotina"), QStringLiteral("cinza"), QStringLiteral("brilha"),
            QStringLiteral("pista"), QStringLiteral("lista"), QStringLiteral("assina"),
            QStringLiteral("medida"), QStringLiteral("ferida"), QStringLiteral("gasolina"),
            QStringLiteral("fita"), QStringLiteral("dica"), QStringLiteral("trilha"),
        }},
        {QStringLiteral("o-a"), {
            QStringLiteral("hora"), QStringLiteral("fora"), QStringLiteral("porta"),
            QStringLiteral("sobra"), QStringLiteral("cobra"), QStringLiteral("encosta"),
            QStringLiteral("rota"), QStringLiteral("nota"), QStringLiteral("bota"),
            QStringLiteral("volta"), QStringLiteral("solta"), QStringLiteral("sombra"),
            QStringLiteral("escolta"), QStringLiteral("revolta"), QStringLiteral("toca"),
            QStringLiteral("troca"), QStringLiteral("foca"), QStringLiteral("boca"),
        }},
        {QStringLiteral("e-o"), {
            QStringLiteral("tempo"), QStringLiteral("preço"), QStringLiteral("seco"),
            QStringLiteral("endereço"), QStringLiteral("peso"), QStringLiteral("beco"),
            QStringLiteral("medo"), QStringLiteral("segredo"), QStringLiteral("dedo"),
            QStringLiteral("gelo"), QStringLiteral("selo"), QStringLiteral("espelho"),
            QStringLiteral("começo"), QStringLiteral("avesso"), QStringLiteral("acesso"),
            QStringLiteral("silêncio"), QStringLiteral("veneno"), QStringLiteral("terreno"),
        }},
        {QStringLiteral("e-io"), {
            QStringLiteral("prédio"), QStringLiteral("tédio"), QStringLiteral("médio"),
            QStringLiteral("sério"), QStringLiteral("império"), QStringLiteral("mistério"),
            QStringLiteral("critério"), QStringLiteral("remédio"), QStringLiteral("assédio"),
            QStringLiteral("nervo"), QStringLiteral("cerco"), QStringLiteral("etério"),
        }},
        {QStringLiteral("i-o"), {
            QStringLiteral("vidro"), QStringLiteral("tiro"), QStringLiteral("risco"),
            QStringLiteral("aviso"), QStringLiteral("brilho"), QStringLiteral("trilho"),
            QStringLiteral("registro"), QStringLiteral("sigilo"), QStringLiteral("perigo"),
            QStringLiteral("filtro"), QStringLiteral("vício"), QStringLiteral("indício"),
            QStringLiteral("grito"), QStringLiteral("rito"), QStringLiteral("ciclo"),
            QStringLiteral("piso"), QStringLiteral("juízo"), QStringLiteral("preciso"),
        }},
        {QStringLiteral("u-a"), {
            QStringLiteral("chuva"), QStringLiteral("luva"), QStringLiteral("conduta"),
            QStringLiteral("desculpa"), QStringLiteral("madruga"), QStringLiteral("custa"),
            QStringLiteral("curva"), QStringLiteral("rua"), QStringLiteral("lua"),
            QStringLiteral("bruma"), QStringLiteral("postura"), QStringLiteral("altura"),
            QStringLiteral("mistura"), QStringLiteral("fissura"), QStringLiteral("textura"),
            QStringLiteral("escuta"), QStringLiteral("disputa"), QStringLiteral("estrutura"),
        }},
        {QStringLiteral("a-a"), {
            QStringLiteral("madrugada"), QStringLiteral("embaçada"), QStringLiteral("calçada"),
            QStringLiteral("passa"), QStringLiteral("fala"), QStringLiteral("fumaça"),
            QStringLiteral("praça"), QStringLiteral("taça"), QStringLiteral("marca"),
            QStringLiteral("faixa"), QStringLiteral("caixa"), QStringLiteral("baixa"),
            QStringLiteral("bala"), QStringLiteral("sala"), QStringLiteral("escala"),
            QStringLiteral("virada"), QStringLiteral("quebrada"), QStringLiteral("parada"),
        }},
        {QStringLiteral("u-o"), {
            QStringLiteral("escuro"), QStringLiteral("segundo"), QStringLiteral("muro"),
            QStringLiteral("puro"), QStringLiteral("juro"), QStringLiteral("furo"),
            QStringLiteral("vulto"), QStringLiteral("pulso"), QStringLiteral("susto"),
            QStringLiteral("fluxo"), QStringLiteral("luxo"), QStringLiteral("custo"),
            QStringLiteral("mudo"), QStringLiteral("tudo"), QStringLiteral("fundo"),
        }},
        {QStringLiteral("o-o"), {
            QStringLiteral("rosto"), QStringLiteral("dobro"), QStringLiteral("copo"),
            QStringLiteral("jogo"), QStringLiteral("fogo"), QStringLiteral("ouro"),
            QStringLiteral("bolso"), QStringLiteral("foco"), QStringLiteral("bloco"),
            QStringLiteral("troco"), QStringLiteral("sopro"), QStringLiteral("porto"),
            QStringLiteral("corpo"), QStringLiteral("sono"), QStringLiteral("dono"),
        }},
        {QStringLiteral("a-r"), {
            QStringLiteral("apagar"), QStringLiteral("falar"), QStringLiteral("gritar"),
            QStringLiteral("voltar"), QStringLiteral("lembrar"), QStringLiteral("passar"),
            QStringLiteral("virar"), QStringLiteral("pular"), QStringLiteral("solar"),
            QStringLiteral("olhar"), QStringLiteral("mar"), QStringLiteral("ar"),
        }},
        {QStringLiteral("ao~"), {
            QStringLiteral("chão"), QStringLiteral("mão"), QStringLiteral("questão"),
            QStringLiteral("pressão"), QStringLiteral("visão"), QStringLiteral("tensão"),
            QStringLiteral("razão"), QStringLiteral("portão"), QStringLiteral("balcão"),
            QStringLiteral("plantão"), QStringLiteral("cartão"), QStringLiteral("padrão"),
        }},
    };
    return bank;
}

} // namespace

LineKind classifyLine(const QString &line, int *lyricStart, QString *barTag) {
    if (lyricStart)
        *lyricStart = 0;
    if (barTag)
        barTag->clear();

    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return LineKind::Blank;

    // Horizontal dividers (====, ----, ~~~~).
    static const QRegularExpression dividerRe(QStringLiteral("^[=\\-~_]{4,}$"));
    if (dividerRe.match(trimmed).hasMatch())
        return LineKind::Divider;

    // Section headings: [SEÇÃO 2] ..., [VERSO 1], [REFRÃO], --- SUB-POCKET ... ---, # ...
    static const QRegularExpression sectionRe(
        QStringLiteral("^(\\[(?:SEÇÃO|SECAO|INTRO|REFRÃO|REFRAO|VERSO|PONTE|OUTRO|BRIDGE|HOOK|CHORUS|PRE|PRÉ)[^\\]]*\\]|---+\\s+\\S+|#\\s+)"),
        QRegularExpression::CaseInsensitiveOption);
    if (sectionRe.match(trimmed).hasMatch())
        return LineKind::Section;

    // Numbered document headings (e.g. "1. RAIO-X EMPÍRICO...", "DECALQUE DE FLOW...").
    static const QRegularExpression docHeaderRe(
        QStringLiteral("^([0-9]+\\.\\s+[A-ZÁÉÍÓÚÂÊÔÃÕÇ]{3,}|DECALQUE DE |FIM DO DECALQUE)"));
    if (docHeaderRe.match(trimmed).hasMatch())
        return LineKind::Section;

    // Beat / tempo grids (including indented "Grid 808: | 8 ...").
    static const QRegularExpression gridRe(
        QStringLiteral("^(Grid(?:\\s+808)?\\s*:|GRADE\\s+|Tempos\\s*:|\\|?\\s*[1-4]\\s*[.&])"),
        QRegularExpression::CaseInsensitiveOption);
    if (gridRe.match(trimmed).hasMatch())
        return LineKind::Grid;

    // Stencil lyric line prefixed with "Guia : ..."
    static const QRegularExpression guiaRe(QStringLiteral("^(\\s*Guia\\s*:\\s*)"),
                                           QRegularExpression::CaseInsensitiveOption);
    if (const auto m = guiaRe.match(line); m.hasMatch()) {
        if (lyricStart)
            *lyricStart = m.capturedLength(1);
        return LineKind::Lyric;
    }

    // Inline bar-tagged lyric line: "C33 [EbMaj7 | 808] : // NOIte ..." or "C09 : ..."
    static const QRegularExpression inlineBarRe(
        QStringLiteral("^(\\s*(C\\d{2}(?:-C\\d{2})?)\\s*(?:\\[[^\\]]*\\]\\s*)?:\\s*)(.*)$"));
    if (const auto m = inlineBarRe.match(line); m.hasMatch()) {
        if (barTag)
            *barTag = m.captured(2);
        const QString body = m.captured(3).trimmed();
        if (body.isEmpty() || !body.startsWith(u'[')) {
            if (lyricStart)
                *lyricStart = m.capturedLength(1);
            return LineKind::Lyric;
        }
        return LineKind::Meta;
    }

    // Standalone bar header line without lyric body: "  C09 [EbMaj7 | SEM 808] (7 síl ...)"
    static const QRegularExpression barHeaderRe(QStringLiteral("^\\s*(C\\d{2}(?:-C\\d{2})?)\\s*[\\[(]"));
    if (const auto m = barHeaderRe.match(line); m.hasMatch()) {
        if (barTag)
            *barTag = m.captured(1);
        return LineKind::Meta;
    }

    // Deeply indented prose continuations in structured stencil headers (8+ leading spaces
    // that are not "Guia :" or "C09 :"). Ordinary rap lyrics start at column 0..4.
    if (line.startsWith(QStringLiteral("        ")))
        return LineKind::Meta;

    // Technical metadata / rules / notes in stencil files.
    static const QRegularExpression metaRe(
        QStringLiteral("^(Beat analisado|Produtores|Link|Objetivo|Arranjo|Técnica|Tecnica|Região|Regiao|"
                       "Pocket\\s+[A-Z]|Melodia|Fonética|Fonetica|LEIA\\s+|\\(Obs:|\\(Anacruse|>\\s+|[-*]\\s+|"
                       "\\([xa-z]\\)\\s+|[0-9]+\\)\\s+|O que |Em PT-BR|Use para |GUIA RÁPIDO|FIM DO|"
                       "\\s*\\[[1-4]\\]|\\s*808\\s+=|\\s*CAPS\\s+=|\\s*\\[á\\]|\\s*//\\s+=|\\s*>>>\\s+=|"
                       "\\s*\\(\\s*\\.\\.\\.\\s*\\)\\s+=|\\s*!\\s+=)"),
        QRegularExpression::CaseInsensitiveOption);
    if (metaRe.match(trimmed).hasMatch())
        return LineKind::Meta;

    // Purely parenthetical note or indented continuation of a metadata block (starts with >= 4 spaces
    // and no stencil lyric cues — keep plain user lines starting at col 0..2 always Lyric!).
    if (trimmed.startsWith(u'(') && trimmed.endsWith(u')') && !trimmed.contains(QStringLiteral("...")))
        return LineKind::Meta;
    static const QRegularExpression indentedMetaRe(QStringLiteral("^\\s{4,}(->|Rima\\s+[0-9]|[0-9]\\)|\\*|\\([a-z]\\))"));
    if (indentedMetaRe.match(line).hasMatch())
        return LineKind::Meta;

    return LineKind::Lyric;
}

WordToken analyzeWord(const QString &rawWord, int startOffset) {
    WordToken tok;
    tok.start = startOffset;
    tok.length = rawWord.size();
    tok.cleanWord = stripStencilMarkup(rawWord);
    if (tok.cleanWord.isEmpty())
        return tok;

    const QVector<VowelGroup> groups = extractSyllableNuclei(tok.cleanWord);
    tok.syllables = std::max(1, static_cast<int>(groups.size()));
    tok.stopWord = stopWords().contains(tok.cleanWord);

    const int stressed = detectStressedIndex(tok.cleanWord, groups);
    if (stressed < 0)
        return tok;

    // Build vowel skeleton from the stressed syllable through the end of the word.
    QStringList parts;
    for (int i = stressed; i < groups.size(); ++i) {
        const auto &g = groups[i];
        QString piece = g.normalized;
        if (i == stressed && g.hasTilde) {
            if (piece == QStringLiteral("ao") || piece == QStringLiteral("oe") || piece == QStringLiteral("ae"))
                piece += u'~';
        }
        // Collapse simple rising/falling glides on the stressed syllable when
        // followed by a trailing vowel so "meio/risco" or "noite/vidro" still link cleanly.
        if (i == stressed && groups.size() - stressed >= 2 && piece.size() > 1 && !g.hasTilde)
            piece = piece.left(1);
        parts << piece;
    }

    // Distinguish oxítona endings in -r / -l / -z (falar/voltar vs. lá/tá).
    if (stressed == groups.size() - 1 && parts.size() == 1 && !tok.cleanWord.isEmpty()) {
        const QChar last = tok.cleanWord.back();
        if (last == u'r' || last == u'l' || last == u'z')
            parts << QString(last);
        else if (tok.cleanWord.endsWith(QStringLiteral("em")) || tok.cleanWord.endsWith(QStringLiteral("ens")))
            parts[0] = QStringLiteral("e~");
        else if (tok.cleanWord.endsWith(QStringLiteral("am")) && groups.size() == 1)
            parts[0] = QStringLiteral("ao~");
    }

    tok.rhymeKey = parts.join(u'-');
    tok.displayFamily = formatDisplayFamily(tok.rhymeKey);
    return tok;
}

int countLineSyllables(const QString &lyricSlice, QVector<WordToken> *outTokens, int baseOffset,
                       int *outPlosives, int *outLiquids) {
    if (outTokens)
        outTokens->clear();
    int plosives = 0;
    int liquids = 0;
    int totalSyllables = 0;

    // Mask out parenthetical ad-libs "(yeah, yeah)" and editorial notes "[VOZ SECA]:"
    // so they never inflate the rapper's spoken bar syllable count.
    QVector<bool> masked(lyricSlice.size(), false);
    int parenDepth = 0;
    for (int i = 0; i < lyricSlice.size(); ++i) {
        const QChar c = lyricSlice[i];
        if (c == u'(') {
            ++parenDepth;
            masked[i] = true;
        } else if (c == u')' && parenDepth > 0) {
            masked[i] = true;
            --parenDepth;
        } else if (parenDepth > 0) {
            masked[i] = true;
        }
    }
    // Mask editorial bracket directives like [VOZ SECA], [SILÊNCIO -> ...], [1 tempo vazio]
    // while KEEPING short phonetic anchors like [á], [í-a], or mosaic blocks [MEI-o do TI-ro].
    static const QRegularExpression directiveRe(
        QStringLiteral("\\[(?:VOZ SECA|SILÊNCIO|SILENCIO|CORTE TOTAL|DEIXE O BEAT|[0-9]+\\s+tempo|===)[^\\]]*\\]"));
    for (auto it = directiveRe.globalMatch(lyricSlice); it.hasNext();) {
        const auto m = it.next();
        for (int k = m.capturedStart(); k < m.capturedEnd(); ++k)
            masked[k] = true;
    }

    // Tokenize words allowing inline stencil marks (!PI-so, fe-CH[á]-do).
    static const QRegularExpression wordRe(
        QStringLiteral("[!]?[A-Za-zÀ-ÖØ-öø-ÿ]+(?:\\[[A-Za-zÀ-ÖØ-öø-ÿ\\-]+\\]|[A-Za-zÀ-ÖØ-öø-ÿ\\-'])*"));

    QString prevClean;
    bool prevEndedUnstressedVowel = false;
    bool prevWasPaused = false;

    int prevEnd = 0;
    for (auto it = wordRe.globalMatch(lyricSlice); it.hasNext();) {
        const auto m = it.next();
        const int s = m.capturedStart();
        const int len = m.capturedLength();
        if (s < masked.size() && masked[s])
            continue;

        // Check if there was a breath pause (// or comma/dash/pipe) between previous word and this one.
        const QString between = lyricSlice.mid(prevEnd, s - prevEnd);
        prevWasPaused = between.contains(QStringLiteral("//")) || between.contains(u'|')
                        || between.contains(u',') || between.contains(u'—');
        prevEnd = s + len;

        WordToken tok = analyzeWord(m.captured(), baseOffset + s);
        if (tok.cleanWord.isEmpty())
            continue;

        totalSyllables += tok.syllables;

        // Spoken Brazilian Portuguese sinalefa: unstressed trailing vowel merges with
        // an initial vowel on the next word when there is no breath pause between them
        // (e.g., "que eu", "para o", "de ouro", "tenta a", "lendo o aviso").
        if (!prevClean.isEmpty() && !prevWasPaused && prevEndedUnstressedVowel
            && isVowelChar(tok.cleanWord.front()) && !isStrongAccent(tok.cleanWord.front())
            && totalSyllables > 1) {
            --totalSyllables;
        }

        // Count consonant texture (plosives vs liquids/nasals).
        for (int ci = 0; ci < tok.cleanWord.size(); ++ci) {
            const QChar ch = tok.cleanWord[ci];
            if (ch == u'p' || ch == u't' || ch == u'k' || ch == u'b' || ch == u'd'
                || ch == u'q' || ch == u'g' || ch == u'c') {
                // Soft c/g before e/i behaves as fricative/sibilant rather than plosive.
                const bool soft = (ch == u'c' || ch == u'g') && ci + 1 < tok.cleanWord.size()
                                  && (baseVowel(tok.cleanWord[ci + 1]) == u'e'
                                      || baseVowel(tok.cleanWord[ci + 1]) == u'i');
                if (!soft)
                    ++plosives;
                else
                    ++liquids;
            } else if (ch == u'm' || ch == u'n' || ch == u'l' || ch == u'r'
                       || ch == u's' || ch == u'z' || ch == u'v' || ch == u'f') {
                ++liquids;
            }
        }

        const QChar lastCh = tok.cleanWord.back();
        prevEndedUnstressedVowel = (lastCh == u'a' || lastCh == u'e' || lastCh == u'o')
                                   && !isAccentedVowel(lastCh);
        prevClean = tok.cleanWord;

        if (outTokens)
            outTokens->append(tok);
    }

    if (outPlosives)
        *outPlosives = plosives;
    if (outLiquids)
        *outLiquids = liquids;
    return totalSyllables;
}

DensityLevel densityForSyllables(int syllables, int bpm) {
    if (syllables <= 0)
        return DensityLevel::None;
    // Scale comfortable syllable capacity inversely with BPM (calibrated to 125 BPM).
    const double scale = 125.0 / std::clamp(bpm, 60, 220);
    const double melodicMax = 8.5 * scale;
    const double convMax = 11.5 * scale;
    const double techMax = 16.5 * scale;
    if (syllables <= melodicMax)
        return DensityLevel::Melodic;
    if (syllables <= convMax)
        return DensityLevel::Conversational;
    if (syllables <= techMax)
        return DensityLevel::Technical;
    return DensityLevel::Overflow;
}

DocumentAnalysis analyzeDocument(const QString &text, int bpm, bool bpmOverridesHeader) {
    DocumentAnalysis doc;
    const QStringList rawLines = text.split(u'\n');
    doc.lines.resize(rawLines.size());

    // Detect BPM and Key hints embedded in the document header (e.g. "125.0 BPM", "(Fm)").
    static const QRegularExpression bpmRe(QStringLiteral("(\\d{2,3})(?:\\.\\d+)?\\s*BPM"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression keyRe(
        QStringLiteral("(?:Tom|Escala|Key)[^\\n]*\\(([A-G][b#]?m?(?:\\s*(?:Minor|Major|Menor|Maior))?)\\)"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto bm = bpmRe.match(text.left(2000)); bm.hasMatch()) {
        const int candidate = bm.captured(1).toInt();
        if (candidate >= 60 && candidate <= 220)
            doc.detectedBpm = candidate;
    }
    if (const auto km = keyRe.match(text.left(2000)); km.hasMatch())
        doc.detectedKey = km.captured(1).trimmed();

    const int effectiveBpm = (bpmOverridesHeader && bpm > 0)
                                 ? bpm
                                 : (doc.detectedBpm > 0 ? doc.detectedBpm : (bpm > 0 ? bpm : 125));

    // Pass 1: classify every line and tokenize lyrics.
    QVector<int> lyricLineIndices;
    for (int i = 0; i < rawLines.size(); ++i) {
        LineAnalysis &la = doc.lines[i];
        la.kind = classifyLine(rawLines[i], &la.lyricStart, &la.barTag);
        if (la.kind == LineKind::Lyric) {
            const QString slice = rawLines[i].mid(la.lyricStart);
            la.syllables = countLineSyllables(slice, &la.tokens, la.lyricStart, &la.plosives, &la.liquids);
            if (la.syllables > 0) {
                la.density = densityForSyllables(la.syllables, effectiveBpm);
                ++doc.totalLyricLines;
                lyricLineIndices.append(i);
            }
        }
    }

    // Pass 2: group lyric lines into local stanzas (breaking at Section headers or 2+ blank lines),
    // find recurring rhyme families inside a rolling ±5 lyric-line neighborhood, and assign colors.
    QHash<QString, int> familyColor;
    QHash<QString, RhymeFamilySummary> familyStats;
    int nextColor = 0;

    // Track stanza boundaries so unrelated sections don't steal colors unnecessarily,
    // while still keeping the same family color consistent across the whole song!
    QVector<int> stanzaId(rawLines.size(), 0);
    int curStanza = 0;
    int blankRun = 0;
    for (int i = 0; i < rawLines.size(); ++i) {
        if (doc.lines[i].kind == LineKind::Section || doc.lines[i].kind == LineKind::Divider) {
            ++curStanza;
            blankRun = 0;
        } else if (doc.lines[i].kind == LineKind::Blank) {
            if (++blankRun >= 2)
                ++curStanza;
        } else {
            blankRun = 0;
        }
        stanzaId[i] = curStanza;
    }

    for (int li = 0; li < lyricLineIndices.size(); ++li) {
        const int lineIdx = lyricLineIndices[li];
        LineAnalysis &la = doc.lines[lineIdx];

        // Count rhyme keys appearing within ±5 lyric lines in the same stanza.
        QHash<QString, int> localCounts;
        const int lo = std::max(0, li - 5);
        const int hi = std::min(static_cast<int>(lyricLineIndices.size()) - 1, li + 5);
        for (int lj = lo; lj <= hi; ++lj) {
            const int otherIdx = lyricLineIndices[lj];
            if (stanzaId[otherIdx] != stanzaId[lineIdx])
                continue;
            for (const WordToken &t : doc.lines[otherIdx].tokens) {
                if (!t.stopWord && !t.rhymeKey.isEmpty() && t.cleanWord.size() >= 3)
                    localCounts[t.rhymeKey] += 1;
            }
        }

        // Color every token whose rhymeKey appears at least twice locally!
        QHash<QString, int> lineFamilyHits;
        for (WordToken &t : la.tokens) {
            if (t.stopWord || t.rhymeKey.isEmpty() || t.cleanWord.size() < 3)
                continue;
            if (localCounts.value(t.rhymeKey) >= 2) {
                if (!familyColor.contains(t.rhymeKey)) {
                    familyColor.insert(t.rhymeKey, nextColor % 6);
                    ++nextColor;
                }
                t.colorSlot = familyColor.value(t.rhymeKey);
                lineFamilyHits[t.rhymeKey] += 1;

                auto &stat = familyStats[t.rhymeKey];
                if (stat.key.isEmpty()) {
                    stat.key = t.rhymeKey;
                    stat.display = t.displayFamily;
                    stat.colorSlot = t.colorSlot;
                }
                stat.occurrences += 1;
                if (!stat.words.contains(t.cleanWord))
                    stat.words.append(t.cleanWord);
            }
        }

        // Pick the dominant family on this line (preferring the last rhyming word on the bar).
        for (int ti = la.tokens.size() - 1; ti >= 0; --ti) {
            if (la.tokens[ti].colorSlot >= 0) {
                la.dominantFamily = la.tokens[ti].displayFamily;
                la.dominantColorSlot = la.tokens[ti].colorSlot;
                break;
            }
        }
    }

    doc.families = familyStats.values().toVector();
    std::sort(doc.families.begin(), doc.families.end(), [](const RhymeFamilySummary &a, const RhymeFamilySummary &b) {
        if (a.occurrences != b.occurrences)
            return a.occurrences > b.occurrences;
        return a.key < b.key;
    });
    return doc;
}

QStringList suggestionsForFamily(const QString &rhymeKey, const QStringList &excludeWords) {
    QStringList pool = phoneticBank().value(rhymeKey);
    if (pool.isEmpty() && !rhymeKey.isEmpty()) {
        // Fallback: match the first vowel of the family if exact 2-vowel key isn't listed.
        const QString prefix = rhymeKey.section(u'-', 0, 0) + u'-';
        for (auto it = phoneticBank().constBegin(); it != phoneticBank().constEnd(); ++it) {
            if (it.key().startsWith(prefix))
                pool.append(it.value());
        }
    }
    if (pool.isEmpty())
        pool = phoneticBank().value(QStringLiteral("a-o"));

    QSet<QString> excluded;
    for (const QString &w : excludeWords)
        excluded.insert(w.toLower());

    QStringList out;
    for (const QString &w : pool) {
        if (!excluded.contains(w.toLower()))
            out << w;
        if (out.size() >= 14)
            break;
    }
    return out;
}

} // namespace Phonetics
