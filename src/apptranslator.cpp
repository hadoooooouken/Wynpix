#include "apptranslator.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QLocale>

#include <algorithm>

#include "components/settingseditor/settingsoptions.h"
#include "settings.h"

namespace {
using namespace Qt::StringLiterals;

constexpr QStringView kTranslationsDirectoryName = u"translations";
constexpr QStringView kQmSuffix = u".qm";
constexpr QLatin1Char kLocaleSeparator('_');

struct TranslationEntry {
    QString fileName;
    QString stem;
};

QString stripQmSuffix(const QString &fileName) {
    return fileName.endsWith(kQmSuffix, Qt::CaseInsensitive)
               ? fileName.chopped(kQmSuffix.size())
               : fileName;
}
} // namespace

QString resolveTranslationFile(const QString &configuredLanguage,
                               const QStringList &uiLanguages,
                               const QStringList &availableQmFiles) {
    QList<TranslationEntry> entries;
    entries.reserve(availableQmFiles.size());
    for (const QString &fileName : availableQmFiles) {
        entries.push_back({.fileName = fileName, .stem = stripQmSuffix(fileName)});
    }
    std::ranges::sort(entries, [](const TranslationEntry &a, const TranslationEntry &b) {
        const int cmp = a.fileName.compare(b.fileName, Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a.fileName.compare(b.fileName, Qt::CaseSensitive) < 0;
    });

    const QStringList candidates =
        (configuredLanguage.isEmpty() ||
         configuredLanguage == SettingsOptions::kSystemLanguage)
            ? uiLanguages
            : QStringList{configuredLanguage};

    for (const QString &tag : candidates) {
        const QString trimmed = tag.trimmed();
        if (trimmed.isEmpty())
            continue;

        const QLocale loc(trimmed);
        // English is built into the source strings; do not fall through to lower-priority languages.
        if (loc.language() == QLocale::English)
            return {};
        if (loc.language() == QLocale::C)
            continue;

        const QString normalized = loc.name();
        const auto exactIt = std::ranges::find_if(entries, [&normalized](const TranslationEntry &entry) {
            return entry.stem.compare(normalized, Qt::CaseInsensitive) == 0;
        });
        if (exactIt != entries.end())
            return exactIt->fileName;

        const QString baseLang = normalized.section(kLocaleSeparator, 0, 0);
        if (baseLang.isEmpty())
            continue;

        const auto baseExactIt = std::ranges::find_if(entries, [&baseLang](const TranslationEntry &entry) {
            return entry.stem.compare(baseLang, Qt::CaseInsensitive) == 0;
        });
        if (baseExactIt != entries.end())
            return baseExactIt->fileName;

        const QString basePrefix = baseLang + kLocaleSeparator;
        const auto baseRegionIt = std::ranges::find_if(entries, [&basePrefix](const TranslationEntry &entry) {
            return entry.stem.startsWith(basePrefix, Qt::CaseInsensitive);
        });
        if (baseRegionIt != entries.end())
            return baseRegionIt->fileName;
    }

    return {};
}

AppTranslator::AppTranslator() {
    if (!settings) {
        qWarning() << "Settings service is unavailable; skipping translation loading";
        return;
    }

    const QString trPath =
        QCoreApplication::applicationDirPath() + u'/' + kTranslationsDirectoryName;
    const QStringList availableFiles =
        QDir(trPath).entryList({u"*.qm"_s}, QDir::Files, QDir::Name);
    const QString resolvedFile = resolveTranslationFile(
        settings->language(), QLocale::system().uiLanguages(), availableFiles);
    if (resolvedFile.isEmpty())
        return;

    const QString trFile = trPath + u'/' + resolvedFile;
    if (!translator.load(trFile)) {
        qWarning() << "Could not load translation file: " << trFile;
        return;
    }
    installed = QCoreApplication::installTranslator(&translator);
    if (!installed)
        qWarning() << "Could not install translation file:" << resolvedFile;
}

AppTranslator::~AppTranslator() {
    if (installed)
        QCoreApplication::removeTranslator(&translator);
}
