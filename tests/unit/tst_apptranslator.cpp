#include <QTest>

#include "apptranslator.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;
} // namespace

class AppTranslatorTests : public QObject {
    Q_OBJECT

private slots:
    void explicitLanguageExactMatchIgnoresUiLanguages() {
        QCOMPARE(resolveTranslationFile(u"ru_RU"_s, {u"en-US"_s}, {u"de_DE.qm"_s, u"ru_RU.qm"_s}),
                 u"ru_RU.qm"_s);
    }

    void explicitEnglishIgnoresUiLanguages() {
        QCOMPARE(resolveTranslationFile(u"en_US"_s, {u"ru-RU"_s}, {u"ru_RU.qm"_s}), QString{});
    }

    void explicitLanguageFallsBackToBaseLanguage() {
        QCOMPARE(resolveTranslationFile(u"ru_KZ"_s, {u"en-US"_s}, {u"de_DE.qm"_s, u"ru_RU.qm"_s}),
                 u"ru_RU.qm"_s);
    }

    void systemExactMatch() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"ru-RU"_s, u"en-US"_s},
                                        {u"de_DE.qm"_s, u"ru_RU.qm"_s}),
                 u"ru_RU.qm"_s);
    }

    void systemRegionalFallback() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"ru-UA"_s, u"en-US"_s},
                                        {u"de_DE.qm"_s, u"ru_RU.qm"_s}),
                 u"ru_RU.qm"_s);
    }

    void systemBcp47WithScript() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"zh-Hans-CN"_s, u"en-US"_s},
                                        {u"ru_RU.qm"_s, u"zh_CN.qm"_s}),
                 u"zh_CN.qm"_s);
    }

    void systemEnglishStopsFallbackSearch() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"en-US"_s, u"ru-RU"_s}, {u"ru_RU.qm"_s}),
                 QString{});
    }

    void systemSkipsUnavailableLanguageToNext() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"pl-PL"_s, u"uk-UA"_s, u"en-US"_s},
                                        {u"ru_RU.qm"_s, u"uk_UA.qm"_s}),
                 u"uk_UA.qm"_s);
    }

    void systemNoMatchReturnsEmpty() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"pl-PL"_s, u"cs-CZ"_s},
                                        {u"de_DE.qm"_s, u"ru_RU.qm"_s}),
                 QString{});
    }

    void deterministicOrderAcrossMultipleRegions() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"de-AT"_s}, {u"de_DE.qm"_s, u"de_CH.qm"_s}),
                 u"de_CH.qm"_s);
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"de-AT"_s}, {u"de_CH.qm"_s, u"de_DE.qm"_s}),
                 u"de_CH.qm"_s);
    }

    void invalidAndEmptyTagsAreSkipped() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {QString{}, u"not-a-locale"_s, u"ru-RU"_s},
                                        {u"ru_RU.qm"_s}),
                 u"ru_RU.qm"_s);
    }

    void emptyConfiguredLanguageAndEmptyUiLanguages() {
        QCOMPARE(resolveTranslationFile(QString{}, {u"ru-RU"_s}, {u"ru_RU.qm"_s}), u"ru_RU.qm"_s);
        QCOMPARE(resolveTranslationFile(u"system"_s, {}, {u"ru_RU.qm"_s}), QString{});
    }

    void baseStemWinsOverRegionalVariant() {
        QCOMPARE(resolveTranslationFile(u"system"_s, {u"ru-UA"_s}, {u"ru_RU.qm"_s, u"ru.qm"_s}),
                 u"ru.qm"_s);
    }
};

int runAppTranslatorTests(int argc, char **argv) {
    AppTranslatorTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_apptranslator.moc"
