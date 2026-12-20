#pragma once

#include <QByteArray>
#include <QList>
#include <QSet>
#include <QString>

namespace FormatRegistry {

// Returns every extension that wynpix can decode or render as an image,
// normalized to lowercase and without a leading dot.
[[nodiscard]] QList<QByteArray> supportedExtensions();

// Set form used by directory scanners and other extension lookups.
[[nodiscard]] QSet<QString> supportedExtensionSet();

// Fixed video extensions supported for Folder View preview and external playback.
// Intentionally excluded from supportedExtensions() so image-only pipelines never pick them up.
[[nodiscard]] QStringList videoExtensions();
[[nodiscard]] QSet<QString> videoExtensionSet();
[[nodiscard]] bool isVideoFile(const QString &filePath);

} // namespace FormatRegistry
