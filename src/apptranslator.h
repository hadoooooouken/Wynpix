#pragma once

#include <QString>
#include <QStringList>
#include <QTranslator>

// Picks a .qm filename from availableQmFiles matching configuredLanguage
// (or uiLanguages when configuredLanguage is empty or "system"), falling
// back from an exact locale match to its base language. Returns an empty
// string when the built-in English source strings should be used.
[[nodiscard]] QString resolveTranslationFile(const QString &configuredLanguage,
                                             const QStringList &uiLanguages,
                                             const QStringList &availableQmFiles);

// Installs the translation selected in settings for the lifetime of one
// application run and removes it again on destruction. Must be constructed
// before any user interface, so that strings translated during UI
// construction already use it.
class AppTranslator {
public:
    AppTranslator();
    ~AppTranslator();

    AppTranslator(const AppTranslator &) = delete;
    AppTranslator &operator=(const AppTranslator &) = delete;
    AppTranslator(AppTranslator &&) = delete;
    AppTranslator &operator=(AppTranslator &&) = delete;

private:
    QTranslator translator;
    bool installed = false;
};
