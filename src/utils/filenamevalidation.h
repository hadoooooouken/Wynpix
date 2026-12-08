#pragma once

#include <QString>

#include <functional>

enum class FileNameValidationError {
    None,
    Empty,
    InvalidCharacters,
    TrailingDotOrSpace,
    ReservedDeviceName,
};

enum class TargetEntryKind {
    File,
    Directory,
};

// Pure validation of a single file or directory name (not a path) against
// Windows naming rules.
[[nodiscard]] FileNameValidationError validateFileName(const QString &fileName);

// Human-readable error message for validateFileName(), empty when None.
[[nodiscard]] QString describeFileNameError(FileNameValidationError error);

// Normalizes a directory path for comparisons (canonical path of existing
// directories, falling back to cleaned absolute path).
[[nodiscard]] QString normalizedDirectoryPath(const QString &dirPath);

// Case-insensitive directory equality (Windows filesystem semantics).
[[nodiscard]] bool isSameDirectoryPath(const QString &leftDirPath,
                                         const QString &rightDirPath);

// Case-insensitive file path equality comparing normalized parent directories
// and file names; safe when the target file does not exist yet.
[[nodiscard]] bool isSameFilePath(const QString &leftFilePath,
                                    const QString &rightFilePath);

// Returns fileName when it does not satisfy exists(candidate), otherwise
// generates "stem (N).ext" (for files) or "name (N)" (for directories, keeping
// dots inside the directory name), incrementing any trailing " (N)" suffix with
// overflow-safe quint64 parsing.
[[nodiscard]] QString uniqueFileNameWithCheck(
    const QString &fileName,
    const std::function<bool(const QString &candidate)> &exists,
    TargetEntryKind kind = TargetEntryKind::File);
