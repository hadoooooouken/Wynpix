#include "videolauncher.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

namespace {
constexpr INT_PTR kShellExecuteSuccessThreshold = 32;
} // namespace

namespace VideoLauncher {

LaunchResult open(const QString &videoFilePath, const QString &playerPath) {
    if (videoFilePath.isEmpty()) {
        return {false, QCoreApplication::translate(
                           "VideoLauncher", "Video file path is empty.")};
    }

    const QString nativeVideoPath = QDir::toNativeSeparators(videoFilePath);
    const QFileInfo videoInfo(nativeVideoPath);
    const QString workDir =
        QDir::toNativeSeparators(videoInfo.absolutePath());

    const QString trimmedPlayer = playerPath.trimmed();
    if (trimmedPlayer.isEmpty()) {
        const std::wstring wideVideoPath = nativeVideoPath.toStdWString();
        const std::wstring wideWorkDir = workDir.toStdWString();
        const HINSTANCE result = ShellExecuteW(
            nullptr, L"open", wideVideoPath.c_str(), nullptr,
            wideWorkDir.empty() ? nullptr : wideWorkDir.c_str(), SW_SHOWNORMAL);
        const INT_PTR status = reinterpret_cast<INT_PTR>(result);
        if (status <= kShellExecuteSuccessThreshold) {
            return {false,
                    QCoreApplication::translate(
                        "VideoLauncher",
                        "Failed to open video with the system default player (error %1).")
                        .arg(status)};
        }
        return {true, {}};
    }

    const QString nativePlayerPath = QDir::toNativeSeparators(trimmedPlayer);
    const QFileInfo playerInfo(nativePlayerPath);
    if (!playerInfo.exists() || !playerInfo.isFile()) {
        return {false,
                QCoreApplication::translate(
                    "VideoLauncher", "Video player not found: %1")
                    .arg(nativePlayerPath)};
    }

    if (!QProcess::startDetached(nativePlayerPath, {nativeVideoPath}, workDir)) {
        return {false,
                QCoreApplication::translate(
                    "VideoLauncher", "Failed to launch video player: %1")
                    .arg(nativePlayerPath)};
    }

    return {true, {}};
}

} // namespace VideoLauncher
