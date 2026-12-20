#include "settingseditormodel.h"

#include <QCoreApplication>
#include <QDebug>
#include <QLocale>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

#include "settings_types.h"
#include "settingsstores.h"

namespace {
using namespace Qt::StringLiterals;

constexpr char kContext[] = "SettingsDialog";

QString translated(const char *text) {
    return QCoreApplication::translate(kContext, text);
}

QString markdownToStyledText(const QString &markdown) {
    QString text = markdown.trimmed().toHtmlEscaped();

    static const QRegularExpression linkRegex(u"\\[([^\\]]+)\\]\\(([^\\)]+)\\)"_s);
    text.replace(linkRegex, u"<a href=\"\\2\">\\1</a>"_s);

    static const QRegularExpression boldRegex(u"\\*\\*([^\\*]+)\\*\\*"_s);
    text.replace(boldRegex, u"<b>\\1</b>"_s);

    text.replace(u'\n', u"<br>"_s);
    return text;
}

bool offers(const SettingsOptionList &options, const QVariant &value) {
    return SettingsOptions::indexOf(options, value) >= 0;
}

// value when options offer it, otherwise fallback.
template <typename T>
T offeredOr(const SettingsOptionList &options, const T &value, const T &fallback) {
    return offers(options, value) ? value : fallback;
}

constexpr int kFallbackScalingFilter = QI_FILTER_BILINEAR;

// value limited to range, as a slider or spin box shows it.
int bounded(int value, const SettingsRange &range) {
    return std::clamp(value, range.from, range.to);
}

// bounded() and moved to the range's step, as the snapping sliders do.
int boundedSnapped(int value, const SettingsRange &range) {
    return SettingsScales::snapped(bounded(value, range), range.step);
}
} // namespace

SettingsEditorModel::SettingsEditorModel(ISettingsValueStore &values,
                                         IShortcutScriptStore &shortcuts, QObject *parent)
    : QObject(parent),
      mValueStore(values),
      mShortcutStore(shortcuts),
      mShortcuts(this),
      mShortcutView(this),
      mScripts(this),
      mShortcutEditor(shortcuts, this),
      mScriptEditor(shortcuts, this) {
    mShortcutView.setSourceModel(&mShortcuts);
    connect(&mShortcutEditor, &EditorSession::accepted, this,
            &SettingsEditorModel::onShortcutAccepted);
    connect(&mScriptEditor, &EditorSession::accepted, this,
            &SettingsEditorModel::onScriptAccepted);
    connect(this, &SettingsEditorModel::upscaleChanged, this,
            &SettingsEditorModel::upscaleStateChanged);
    connect(this, &SettingsEditorModel::environmentChanged, this,
            &SettingsEditorModel::upscaleStateChanged);
}

//--- pages --------------------------------------------------------------------
GeneralSettings SettingsEditorModel::general() const {
    return mValues.general;
}

void SettingsEditorModel::setGeneral(const GeneralSettings &general) {
    if (mValues.general == general)
        return;
    mValues.general = general;
    emit generalChanged();
}

ViewSettings SettingsEditorModel::view() const {
    return mValues.view;
}

void SettingsEditorModel::setView(const ViewSettings &view) {
    if (mValues.view == view)
        return;
    mValues.view = view;
    emit viewChanged();
}

ThemeSettings SettingsEditorModel::theme() const {
    return mValues.theme;
}

void SettingsEditorModel::setTheme(const ThemeSettings &theme) {
    if (mValues.theme == theme)
        return;
    mValues.theme = theme;
    emit themeChanged();
}

ControlsSettings SettingsEditorModel::controls() const {
    return mValues.controls;
}

void SettingsEditorModel::setControls(const ControlsSettings &controls) {
    if (mValues.controls == controls)
        return;
    mValues.controls = controls;
    emit controlsChanged();
}

AdvancedSettings SettingsEditorModel::advanced() const {
    return mValues.advanced;
}

void SettingsEditorModel::setAdvanced(const AdvancedSettings &advanced) {
    if (mValues.advanced == advanced)
        return;
    mValues.advanced = advanced;
    emit advancedChanged();
}

UpscaleSettings SettingsEditorModel::upscale() const {
    return mValues.upscale;
}

void SettingsEditorModel::setUpscale(const UpscaleSettings &upscale) {
    if (mValues.upscale == upscale)
        return;
    mValues.upscale = upscale;
    emit upscaleChanged();
}

SettingsRanges SettingsEditorModel::ranges() {
    return SettingsScales::ranges();
}

SettingsValues SettingsEditorModel::values() const {
    return mValues;
}

void SettingsEditorModel::setValues(const SettingsValues &values) {
    setGeneral(values.general);
    setView(values.view);
    setTheme(values.theme);
    setControls(values.controls);
    setAdvanced(values.advanced);
    setUpscale(values.upscale);
}

//--- options ------------------------------------------------------------------
QVariantList SettingsEditorModel::languages() {
    return SettingsOptions::toVariantList(SettingsOptions::languages());
}

QVariantList SettingsEditorModel::zoomIndicatorModes() {
    return SettingsOptions::toVariantList(SettingsOptions::zoomIndicatorModes());
}

QVariantList SettingsEditorModel::thumbPanelStyles() {
    return SettingsOptions::toVariantList(SettingsOptions::thumbPanelStyles());
}

QVariantList SettingsEditorModel::panelPositions() {
    return SettingsOptions::toVariantList(SettingsOptions::panelPositions());
}

QVariantList SettingsEditorModel::folderEndActions() {
    return SettingsOptions::toVariantList(SettingsOptions::folderEndActions());
}

QVariantList SettingsEditorModel::sortingModes() {
    return SettingsOptions::toVariantList(SettingsOptions::sortingModes());
}

QVariantList SettingsEditorModel::folderDropActions() {
    return SettingsOptions::toVariantList(SettingsOptions::folderDropActions());
}

QVariantList SettingsEditorModel::fitModes() {
    return SettingsOptions::toVariantList(SettingsOptions::fitModes());
}

QVariantList SettingsEditorModel::focusPoints() {
    return SettingsOptions::toVariantList(SettingsOptions::focusPoints());
}

QVariantList SettingsEditorModel::scalingFilters() {
    return SettingsOptions::toVariantList(SettingsOptions::scalingFilters());
}

QVariantList SettingsEditorModel::monitorProfiles() {
    return SettingsOptions::toVariantList(SettingsOptions::monitorProfiles());
}

QVariantList SettingsEditorModel::hdrOperators() {
    return SettingsOptions::toVariantList(SettingsOptions::hdrOperators());
}

QVariantList SettingsEditorModel::hdrTargetWhiteLevels() {
    return SettingsOptions::toVariantList(SettingsOptions::hdrTargetWhiteLevels());
}

QVariantList SettingsEditorModel::themeModes() {
    return SettingsOptions::toVariantList(SettingsOptions::themeModes());
}

QVariantList SettingsEditorModel::textRenderTypes() {
    return SettingsOptions::toVariantList(SettingsOptions::textRenderTypes());
}

QVariantList SettingsEditorModel::imageScrollingModes() {
    return SettingsOptions::toVariantList(SettingsOptions::imageScrollingModes());
}

//--- derived state ------------------------------------------------------------
QStringList SettingsEditorModel::upscaylModels() const {
    return mEnvironment.upscaylModels;
}

bool SettingsEditorModel::isUpscaylAvailable() const {
    return !mEnvironment.upscaylModels.isEmpty();
}

bool SettingsEditorModel::upscaylOptionsEnabled() const {
    return isUpscaylAvailable() && mValues.upscale.useUpscayl;
}

bool SettingsEditorModel::upscaylLimitSliderEnabled() const {
    return upscaylOptionsEnabled() && mValues.upscale.limitEnabled;
}

bool SettingsEditorModel::customProfileVisible() const {
    return mValues.view.colorManagementEnabled &&
           mValues.view.monitorProfileType == SettingsOptions::kCustomMonitorProfile;
}

bool SettingsEditorModel::casOptionsVisible() const {
    return mValues.view.scalingFilter == QI_FILTER_CAS;
}

QString SettingsEditorModel::thumbnailCacheSizeText() const {
    return QLocale().formattedDataSize(mThumbnailCacheBytes);
}

ActionShortcutModel *SettingsEditorModel::actionShortcuts() {
    return &mShortcuts;
}

ShortcutFilterModel *SettingsEditorModel::shortcutView() {
    return &mShortcutView;
}

QString SettingsEditorModel::shortcutFilter() const {
    return mShortcutView.filterText();
}

void SettingsEditorModel::setShortcutFilter(const QString &text) {
    if (text.trimmed() == mShortcutView.filterText())
        return;
    mShortcutView.setFilterText(text);
    emit shortcutFilterChanged();
}

QStringListModel *SettingsEditorModel::scriptList() {
    return &mScripts;
}

ShortcutEditorModel *SettingsEditorModel::shortcutEditor() {
    return &mShortcutEditor;
}

ScriptEditorModel *SettingsEditorModel::scriptEditor() {
    return &mScriptEditor;
}

QString SettingsEditorModel::windowTitle() {
    return translated(QT_TRANSLATE_NOOP("SettingsDialog", "Settings — ")) + QCoreApplication::applicationName();
}

QString SettingsEditorModel::aboutText() {
    return markdownToStyledText(translated(QT_TRANSLATE_NOOP(
        "SettingsDialog",
        "This is a fast and easy to use image viewer\n"
        "\n"
        "**Github page:** [https://github.com/hadoooooouken/wynpix](https://github.com/hadoooooouken/wynpix)\n"
        "\n"
        "**Developer:** [hadooooouken](https://github.com/hadoooooouken)\n"
        "\n"
        "Wynpix is licensed under [GNU GPL Version 3](https://www.gnu.org/licenses/gpl-3.0.en.html)\n"
        "\n"
        "Report any issues / request features [here](https://github.com/hadoooooouken/wynpix/issues)\n")));
}

QString SettingsEditorModel::applicationVersion() {
    return QCoreApplication::applicationVersion();
}

QString SettingsEditorModel::qtVersion() {
    return QString::fromLatin1(qVersion());
}

QString SettingsEditorModel::colorProfileDialogTitle() {
    return translated(QT_TRANSLATE_NOOP("SettingsDialog", "Select Monitor Color Profile"));
}

QStringList SettingsEditorModel::colorProfileFilters() {
    return {translated(QT_TRANSLATE_NOOP("SettingsDialog", "Color Profiles (*.icc *.icm)"))};
}

QString SettingsEditorModel::videoPlayerDialogTitle() {
    return translated(QT_TRANSLATE_NOOP("SettingsDialog", "Select Video Player"));
}

QStringList SettingsEditorModel::videoPlayerFilters() {
    return {translated(QT_TRANSLATE_NOOP("SettingsDialog", "Executables (*.exe *.bat *.cmd)"))};
}

//--- load / apply -------------------------------------------------------------
void SettingsEditorModel::load() {
    mEnvironment = mValueStore.environment();
    emit environmentChanged();
    SettingsValues loaded = mValueStore.load();
    normalize(loaded);
    setValues(loaded);
    setShortcutFilter({});
    refreshScripts();
    mShortcuts.setEntries(mShortcutStore.shortcuts());
    refreshThumbnailCacheSize();
}

void SettingsEditorModel::normalize(SettingsValues &values) const {
    values.general.language =
        offeredOr(SettingsOptions::languages(), values.general.language,
                  SettingsOptions::kFallbackLanguage.toString());
    values.general.folderDropAction =
        offeredOr(SettingsOptions::folderDropActions(), values.general.folderDropAction,
                  static_cast<int>(DROP_ASK));
    values.view.scalingFilter = offeredOr(SettingsOptions::scalingFilters(),
                                          values.view.scalingFilter, kFallbackScalingFilter);

    const SettingsOptionList profiles = SettingsOptions::monitorProfiles();
    values.view.monitorProfileType = offeredOr(profiles, values.view.monitorProfileType,
                                               profiles.constFirst().value.toString());
    const SettingsOptionList operators = SettingsOptions::hdrOperators();
    values.view.hdrOperator =
        offeredOr(operators, values.view.hdrOperator, operators.constFirst().value.toInt());
    const SettingsOptionList whiteLevels = SettingsOptions::hdrTargetWhiteLevels();
    values.view.hdrTargetWhiteLevel = offeredOr(whiteLevels, values.view.hdrTargetWhiteLevel,
                                                whiteLevels.constFirst().value.toInt());
    const SettingsOptionList textTypes = SettingsOptions::textRenderTypes();
    values.theme.textRenderType = offeredOr(textTypes, values.theme.textRenderType,
                                            static_cast<int>(kDefaultTextRenderType));

    const SettingsRanges r = SettingsScales::ranges();
    GeneralSettings &general = values.general;
    general.autoResizeLimitStep = bounded(general.autoResizeLimitStep, r.autoResizeLimit);
    general.slideshowIntervalMs = bounded(general.slideshowIntervalMs, r.slideshowInterval);
    ViewSettings &view = values.view;
    view.panelHideDelayMs = boundedSnapped(view.panelHideDelayMs, r.panelHideDelay);
    view.panelSizeStep = bounded(view.panelSizeStep, r.panelSize);
    view.expandLimit = bounded(view.expandLimit, r.expandLimit);
    view.zoomStepPercent = bounded(view.zoomStepPercent, r.zoomStep);
    view.casSharpeningPercent = bounded(view.casSharpeningPercent, r.casSharpening);
    view.casContrastPercent = bounded(view.casContrastPercent, r.casContrast);
    ThemeSettings &theme = values.theme;
    theme.backgroundOpacityPercent = bounded(theme.backgroundOpacityPercent, r.opacity);
    theme.thumbnailOpacityPercent = bounded(theme.thumbnailOpacityPercent, r.opacity);
    ControlsSettings &controls = values.controls;
    controls.mouseScrollingSpeedStep =
        bounded(controls.mouseScrollingSpeedStep, r.mouseScrollingSpeed);
    AdvancedSettings &advanced = values.advanced;
    advanced.thumbnailerThreads = bounded(advanced.thumbnailerThreads, r.thumbnailerThreads);
    advanced.thumbnailResolution =
        boundedSnapped(advanced.thumbnailResolution, r.thumbnailResolution);
    advanced.thumbnailCacheMaxSizeMB =
        bounded(advanced.thumbnailCacheMaxSizeMB, r.thumbnailCacheSize);
    advanced.jpegQuality = bounded(advanced.jpegQuality, r.quality);
    advanced.modernQuality = bounded(advanced.modernQuality, r.quality);
    advanced.pngCompression = bounded(advanced.pngCompression, r.pngCompression);
    advanced.memoryLimitMB = bounded(advanced.memoryLimitMB, r.memoryLimit);

    UpscaleSettings &upscale = values.upscale;
    upscale.limitPercent = boundedSnapped(upscale.limitPercent, r.upscaylLimit);
    const QStringList &models = mEnvironment.upscaylModels;
    if (models.isEmpty()) {
        upscale.useUpscayl = false;
        upscale.preloadUpscayl = false;
        upscale.limitEnabled = false;
    } else if (!models.contains(upscale.model)) {
        upscale.model = models.contains(mEnvironment.defaultUpscaylModel)
                            ? mEnvironment.defaultUpscaylModel
                            : models.constFirst();
    }
}

void SettingsEditorModel::apply() {
    mValueStore.apply(mValues, mShortcuts.entries());
}

//--- edits --------------------------------------------------------------------
void SettingsEditorModel::resetZoomLevels() {
    ViewSettings edited = mValues.view;
    edited.zoomLevels = mEnvironment.defaultZoomLevels;
    setView(edited);
}

void SettingsEditorModel::setMonitorProfileFile(const QUrl &url) {
    if (!url.isLocalFile()) {
        qWarning() << "SettingsEditorModel: not a local file:" << url;
        return;
    }
    ViewSettings edited = mValues.view;
    edited.monitorProfilePath = url.toLocalFile();
    setView(edited);
}

void SettingsEditorModel::setVideoPlayerFile(const QUrl &url) {
    if (!url.isLocalFile()) {
        qWarning() << "SettingsEditorModel: not a local file:" << url;
        return;
    }
    AdvancedSettings edited = mValues.advanced;
    edited.videoPlayerPath = url.toLocalFile();
    setAdvanced(edited);
}

void SettingsEditorModel::setThemeMode(int themeMode) {
    if (!offers(SettingsOptions::themeModes(), themeMode)) {
        qWarning() << "SettingsEditorModel: unknown theme mode" << themeMode;
        return;
    }
    ThemeSettings edited = mValues.theme;
    edited.themeMode = themeMode;
    edited.accentColor = mValueStore.previewThemeMode(themeMode);
    setTheme(edited);
}

void SettingsEditorModel::setUseBlackBackground(bool useBlackBackground) {
    ThemeSettings edited = mValues.theme;
    edited.useBlackBackground = useBlackBackground;
    edited.accentColor = mValueStore.previewBlackBackground(useBlackBackground);
    setTheme(edited);
}

void SettingsEditorModel::setThumbnailOpacityPercent(int percent, bool preview) {
    ThemeSettings edited = mValues.theme;
    edited.thumbnailOpacityPercent = percent;
    setTheme(edited);
    if (preview)
        mValueStore.previewThumbnailOpacity(SettingsScales::opacity(percent));
}

void SettingsEditorModel::setCustomAccent(bool customAccent) {
    ThemeSettings edited = mValues.theme;
    if (edited.customAccent)
        edited.lastCustomAccent = edited.accentColor;
    edited.customAccent = customAccent;
    // Turned back on, the custom accent is the last one; the first time, the
    // accent shown so far.
    const QColor custom = edited.lastCustomAccent.isValid() ? edited.lastCustomAccent
                                                            : edited.accentColor;
    edited.accentColor = mValueStore.previewAccent(
        customAccent ? std::optional<QColor>(custom) : std::nullopt);
    setTheme(edited);
}

void SettingsEditorModel::setAccentColor(const QColor &color) {
    if (!color.isValid())
        return;
    ThemeSettings edited = mValues.theme;
    edited.accentColor = mValueStore.previewAccent(color);
    edited.lastCustomAccent = edited.accentColor;
    setTheme(edited);
}

void SettingsEditorModel::clearThumbnailCache() {
    mValueStore.clearThumbnailCache();
    refreshThumbnailCacheSize();
}

void SettingsEditorModel::refreshThumbnailCacheSize() {
    mThumbnailCacheBytes = mValueStore.thumbnailCacheBytes();
    emit thumbnailCacheSizeChanged();
}

//--- shortcuts ----------------------------------------------------------------
void SettingsEditorModel::addShortcut(const QString &action) {
    if (mShortcuts.rowOf(action) < 0) {
        qWarning() << "SettingsEditorModel: no action" << action;
        return;
    }
    mShortcutEditor.startAdd(action, mShortcuts.entries());
}

void SettingsEditorModel::editShortcut(const QString &action, const QString &shortcut) {
    const ShortcutEntry entry{.action = action, .shortcut = shortcut};
    const ShortcutList entries = mShortcuts.entries();
    if (!entries.contains(entry)) {
        qWarning() << "SettingsEditorModel: no shortcut" << shortcut << "of" << action;
        return;
    }
    mShortcutEditor.startEdit(entry, entries);
}

void SettingsEditorModel::removeShortcut(const QString &action, const QString &shortcut) {
    if (!mShortcuts.remove({.action = action, .shortcut = shortcut}))
        qWarning() << "SettingsEditorModel: no shortcut" << shortcut << "of" << action;
}

void SettingsEditorModel::resetShortcuts() {
    mShortcuts.setEntries(mShortcutStore.defaultShortcuts());
}

void SettingsEditorModel::onShortcutAccepted() {
    const int row = mShortcuts.put(mShortcutEditor.result(), mShortcutEditor.edited());
    if (row < 0)
        return;
    const QModelIndex shown = mShortcutView.mapFromSource(mShortcuts.index(row));
    if (shown.isValid())
        emit shortcutPut(shown.row());
}

//--- scripts ------------------------------------------------------------------
void SettingsEditorModel::addScript() {
    mScriptEditor.startNew();
}

void SettingsEditorModel::editScript(int row) {
    const QStringList names = mScripts.stringList();
    if (row < 0 || row >= names.size()) {
        qWarning() << "SettingsEditorModel: no script in row" << row;
        return;
    }
    mScriptEditor.startEdit(names.at(row));
}

void SettingsEditorModel::removeScript(int row) {
    const QStringList names = mScripts.stringList();
    if (row < 0 || row >= names.size()) {
        qWarning() << "SettingsEditorModel: no script in row" << row;
        return;
    }
    mShortcuts.setEntries(mShortcutStore.removeScript(names.at(row), mShortcuts.entries()));
    refreshScripts();
}

void SettingsEditorModel::onScriptAccepted() {
    mShortcutStore.addScript(mScriptEditor.resultName(), mScriptEditor.resultScript());
    refreshScripts();
}

void SettingsEditorModel::refreshScripts() {
    QStringList names = mShortcutStore.scriptNames();
    names.sort();
    mScripts.setStringList(names);
    mShortcuts.setActions(mShortcutStore.actionInfos(), names);
}

//--- texts --------------------------------------------------------------------
QString SettingsEditorModel::autoResizeLimitText(int step) {
    return SettingsScales::autoResizeLimitText(step);
}

QString SettingsEditorModel::panelHideDelayText(int ms) {
    return SettingsScales::panelHideDelayText(ms);
}

QString SettingsEditorModel::panelSizeText(int step) {
    return SettingsScales::panelSizeText(step);
}

QString SettingsEditorModel::expandLimitText(int limit) {
    return SettingsScales::expandLimitText(limit);
}

QString SettingsEditorModel::zoomStepText(int percent) {
    return SettingsScales::zoomStepText(percent);
}

QString SettingsEditorModel::casValueText(int percent) {
    return SettingsScales::casValueText(percent);
}

QString SettingsEditorModel::percentText(int percent) {
    return SettingsScales::percentText(percent);
}

QString SettingsEditorModel::mouseScrollingSpeedText(int step) {
    return SettingsScales::mouseScrollingSpeedText(step);
}

QString SettingsEditorModel::thumbnailResolutionText(int pixels) {
    return SettingsScales::thumbnailResolutionText(pixels);
}

QString SettingsEditorModel::pngCompressionText(int level) {
    return SettingsScales::pngCompressionText(level);
}
