#include "formatgroups.h"

QStringList videoFormatExtensions() {
    QStringList extensions;
    extensions.reserve(static_cast<qsizetype>(kVideoFileExtensions.size()));
    for (const QLatin1StringView ext : kVideoFileExtensions)
        extensions.append(QString(ext));
    return extensions;
}

bool isVideoExtension(QStringView extension) {
    if (extension.startsWith(u'.'))
        extension = extension.mid(1);
    if (extension.isEmpty())
        return false;
    for (const QLatin1StringView candidate : kVideoFileExtensions) {
        if (extension.compare(candidate, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool isVideoFilePath(QStringView filePath) {
    const qsizetype lastSep = std::max(filePath.lastIndexOf(u'/'), filePath.lastIndexOf(u'\\'));
    const qsizetype lastDot = filePath.lastIndexOf(u'.');
    if (lastDot < 0 || lastDot <= lastSep || lastDot + 1 >= filePath.size())
        return false;
    return isVideoExtension(filePath.mid(lastDot + 1));
}

QVector<FormatCategory> allFormatCategories() {
    return {
        { QCoreApplication::translate("FormatFilterComboBox", "Common"), {
            { "JPG",       {"jpg", "jpeg"} },
            { "PNG",       {"png", "apng"} },
            { "WEBP",      {"webp"} },
            { "GIF",       {"gif"} },
            { "BMP",       {"bmp"} },
            { "AVIF",      {"avif", "avifs"} },
            { "HEIF",      {"heif"} },
            { "HEIC",      {"heic"} },
            { "JXL",       {"jxl"} },
            { "QOI",       {"qoi"} },
        } },
        { QCoreApplication::translate("FormatFilterComboBox", "Specialized"), {
            { "RAW", {
                "3fr",
                "arw",
                "crw", "cr2", "cr3",
                "dcr", "dng",
                "erf",
                "fff",
                "iiq",
                "k25", "kdc",
                "mdc", "mef", "mos", "mrw",
                "nef", "nrw",
                "orf",
                "pef",
                "raf", "raw", "rwl", "rw2",
                "sr2", "srf", "srw", "sti",
                "x3f"
            } },
            { "EXR",       {"exr"} },
            { "HDR",       {"hdr"} },
            { "DDS",       {"dds"} },
            { "TGA",       {"tga"} },
            { "JPEG 2000", {"jp2", "j2k", "jpf", "jpx", "jpc", "jph"} },
            { "JXR",       {"jxr", "hdp"} },
        } },
        { QCoreApplication::translate("FormatFilterComboBox", "Vector / Design"), {
            { "SVG",       {"svg"} },
            { "AI",        {"ai"} },
            { "PSD",       {"psd"} },
            { "PSB",       {"psb"} },
            { "KRA",       {"kra"} },
            { "ORA",       {"ora"} },
        } },
        { QCoreApplication::translate("FormatFilterComboBox", "Documents / Archives"), {
            { "PDF",       {"pdf"} },
            { "ZIP",       {"zip"} },
            { "RAR",       {"rar"} },
            { "7Z",        {"7z"} },
            { "DjVu",      {"djvu", "djv"} },
            { "CBZ",       {"cbz"} },
            { "CBR",       {"cbr"} },
            { "CB7",       {"cb7"} },
        } },
        { QCoreApplication::translate("FormatFilterComboBox", "Other"), {
            { "ICO",       {"ico"} },
            { "BLEND",     {"blend"} },
            { QCoreApplication::translate("FormatFilterComboBox", "Fonts"), {"ttf", "otf", "ttc"} },
            { QCoreApplication::translate("FormatFilterComboBox", "Video"), videoFormatExtensions(), true },
        } },
    };
}
