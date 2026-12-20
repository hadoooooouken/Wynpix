#pragma once

#include <QString>

namespace VideoLauncher {

struct LaunchResult {
    bool success = false;
    QString errorMessage;
};

// Opens a video file using either the system default handler (when
// playerPath is empty) or the configured external executable.
[[nodiscard]] LaunchResult open(const QString &videoFilePath,
                                const QString &playerPath);

} // namespace VideoLauncher
