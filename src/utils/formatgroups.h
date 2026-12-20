#pragma once

#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

#include <array>

// Canonical fixed list of video file extensions recognized when showVideoFiles is enabled.
inline constexpr auto kVideoFileExtensions = std::to_array<QLatin1StringView>({
    QLatin1StringView("mp4"),
    QLatin1StringView("m4v"),
    QLatin1StringView("mkv"),
    QLatin1StringView("webm"),
    QLatin1StringView("mov"),
    QLatin1StringView("avi"),
    QLatin1StringView("wmv"),
    QLatin1StringView("flv"),
    QLatin1StringView("ts"),
    QLatin1StringView("mts"),
    QLatin1StringView("m2ts"),
    QLatin1StringView("mpeg"),
    QLatin1StringView("mpg"),
    QLatin1StringView("3gp"),
});

struct FormatGroup {
    QString label;          // display label, e.g. "HEIF/HEIC"
    QStringList extensions; // lowercase extensions without the dot, e.g. {"heif", "heic"}
    bool isVideo = false;
};

struct FormatCategory {
    QString label;
    QVector<FormatGroup> groups;
};

// Returns the ordered format categories with translated labels.
// Called once at popup-creation time; the cost is negligible.
QVector<FormatCategory> allFormatCategories();

[[nodiscard]] QStringList videoFormatExtensions();
[[nodiscard]] bool isVideoExtension(QStringView extension);
[[nodiscard]] bool isVideoFilePath(QStringView filePath);
