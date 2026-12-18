#pragma once

#include <QString>

// Pure YouTube URL validation. QtCore only: never includes Backend,
// StructurePlan, YtPlayer or GUI headers.
namespace YouTubeUrl {

inline constexpr int kMaxUrlChars = 2048;

struct Result {
    bool ok = false;
    QString url; // trimmed input verbatim when ok, else ""
};

Result validate(const QString &input);

} // namespace YouTubeUrl
