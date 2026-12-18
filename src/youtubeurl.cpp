#include "youtubeurl.h"

#include <QStringList>
#include <QUrl>

namespace YouTubeUrl {
namespace {

bool validVideoId(const QString &id) {
    if (id.size() != 11)
        return false;
    for (const QChar c : id) {
        const ushort u = c.unicode();
        const bool accepted = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')
                              || u == '_' || u == '-';
        if (!accepted)
            return false;
    }
    return true;
}

bool pathWithOptionalTrailingSlashId(const QString &path, const QString &prefix) {
    QString rest = path;
    if (rest.endsWith(QLatin1Char('/')))
        rest.chop(1);
    return rest.startsWith(prefix) && validVideoId(rest.mid(prefix.size()));
}

bool watchQueryVideoId(const QUrl &url) {
    const QString query = url.query(QUrl::FullyEncoded);
    if (query.isEmpty())
        return false;
    const QStringList items = query.split(QLatin1Char('&'), Qt::KeepEmptyParts);
    for (const QString &item : items) {
        const int eq = item.indexOf(QLatin1Char('='));
        const QString key = eq < 0 ? item : item.left(eq);
        if (key == QLatin1String("v"))
            return eq >= 0 && validVideoId(item.mid(eq + 1));
    }
    return false;
}

} // namespace

Result validate(const QString &input) {
    // The 2048 code-point cap applies to the raw string (matching JSON Schema
    // maxLength), before trimming; surrounding spaces count toward the cap.
    if (input.toUcs4().size() > kMaxUrlChars)
        return {false, QString()};
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty())
        return {false, QString()};

    const QUrl url(trimmed, QUrl::StrictMode);
    if (!url.isValid())
        return {false, QString()};

    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return {false, QString()};
    if (url.host().isEmpty() || !url.userInfo().isEmpty() || url.port() != -1)
        return {false, QString()};

    const QString host = url.host().toLower();
    const QString path = url.path(QUrl::FullyEncoded);
    bool ok = false;

    if (host == QLatin1String("youtu.be") || host == QLatin1String("www.youtu.be")) {
        ok = pathWithOptionalTrailingSlashId(path, QStringLiteral("/"));
    } else if (host == QLatin1String("youtube.com") || host == QLatin1String("www.youtube.com")
               || host == QLatin1String("m.youtube.com") || host == QLatin1String("music.youtube.com")) {
        if (path == QLatin1String("/watch") || path == QLatin1String("/watch/")) {
            ok = watchQueryVideoId(url);
        } else {
            ok = pathWithOptionalTrailingSlashId(path, QStringLiteral("/shorts/"))
                 || pathWithOptionalTrailingSlashId(path, QStringLiteral("/embed/"))
                 || pathWithOptionalTrailingSlashId(path, QStringLiteral("/live/"));
        }
    } else if (host == QLatin1String("youtube-nocookie.com")
               || host == QLatin1String("www.youtube-nocookie.com")) {
        ok = pathWithOptionalTrailingSlashId(path, QStringLiteral("/embed/"));
    }

    if (!ok)
        return {false, QString()};
    return {true, trimmed};
}

} // namespace YouTubeUrl
