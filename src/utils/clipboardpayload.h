#pragma once

#include <QList>
#include <QString>

inline constexpr char kWynpixSourcePathMimeType[] =
    "application/x-wynpix-source-path";

class QClipboard;
class QMimeData;

enum class ClipboardDropEffect {
    Copy,
    Move,
};

struct ClipboardInspection {
    bool hasLocalFiles = false;
    bool hasSourceFile = false;
    bool hasImage = false;
    QList<QString> localPaths;
    QString sourcePath;
    ClipboardDropEffect dropEffect = ClipboardDropEffect::Copy;

    [[nodiscard]] bool canPaste() const noexcept {
        return hasLocalFiles || hasSourceFile || hasImage;
    }
};

// Inspects mimeData for pasteable local file/directory URLs, raw image data,
// and Windows Explorer's Preferred DropEffect flag.
[[nodiscard]] ClipboardInspection inspectClipboardMimeData(const QMimeData *mimeData);

// Writes Windows Explorer's Preferred DropEffect format onto mimeData.
void attachClipboardDropEffect(QMimeData &mimeData, ClipboardDropEffect effect);

// Returns true when clipboard currently holds pasteable local files or an image.
[[nodiscard]] bool canPasteFromClipboard(const QClipboard *clipboard);
