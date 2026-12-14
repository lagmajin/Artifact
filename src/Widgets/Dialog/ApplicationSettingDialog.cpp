module;
#include <QCheckBox>
#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileInfoList>
#include <QFont>
#include <QFontComboBox>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPalette>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPluginLoader>
#include <QProgressBar>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QMouseEvent>
#include <QKeySequenceEdit>
#include <QShowEvent>
#include <QSlider>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QVariant>
#include <QStackedWidget>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <utility>
#include <cmath>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>

#undef MessageBox
#endif
#include <wobjectimpl.h>

module ApplicationSettingDialog;

import Artifact.Widgets.AppDialogs;
import Settings.Accessibility;
import Color.Float;
import EnvironmentVariable;
import EnvironmentVariable.Expansion;
import Application.AppSettings;
import Artifact.Widgets.PropertyEditor;
import Artifact.Workspace.Modes;
import Artifact.Widgets.AI.ArtifactAICloudSettingsWidget;
import Core.Localization;
import Localization.LocaleFormatting;
import Configuration.ConfigLayer;
import Configuration.ConfigSchema;
import Configuration.LayeredConfigStore;
import Artifact.Audio.ScrubController;
import FloatColorPickerDialog;
import Artifact.Widgets.Dialog.FloatColorPickerHooks;
import Widgets.Utils.CSS;
import UI.ShortcutBindings;
import Undo.UndoManager;

namespace ArtifactCore {

namespace {

struct ThemePresetEntry {
  ArtifactCore::DccStylePreset preset;
};

static const ThemePresetEntry kThemePresetEntries[] = {
    {ArtifactCore::DccStylePreset::ModoStyle},
    {ArtifactCore::DccStylePreset::DefaultQt},
    {ArtifactCore::DccStylePreset::MayaStyle},
    {ArtifactCore::DccStylePreset::StudioStyle},
    {ArtifactCore::DccStylePreset::CalmStyle},
    {ArtifactCore::DccStylePreset::BlenderStyle},
    {ArtifactCore::DccStylePreset::DaVinciStyle},
    {ArtifactCore::DccStylePreset::_3dsMaxStyle},
    {ArtifactCore::DccStylePreset::NukeStyle},
    {ArtifactCore::DccStylePreset::AfterEffectsStyle},
    {ArtifactCore::DccStylePreset::HighContrast},
};

static void populateThemeCombo(QComboBox* combo)
{
  if (!combo) {
    return;
  }
  combo->clear();
  for (const auto& entry : kThemePresetEntries) {
    combo->addItem(ArtifactCore::themePresetLabel(entry.preset),
                   static_cast<int>(entry.preset));
  }
}

static QString canonicalThemeLabel(const QString& name)
{
  return ArtifactCore::themePresetLabel(ArtifactCore::themePresetFromName(name));
}

} // namespace

// GeneralSettingPage Implementation
class GeneralSettingPage::Impl {
public:
  Impl();
  ~Impl();

  QCheckBox *autoSaveCheckBox_;
  QSpinBox *autoSaveIntervalSpinBox_;
  QCheckBox *showStartupDialogCheckBox_;
  QCheckBox *showPropertyResetButtonsCheckBox_;
  QCheckBox *layerCacheEnabledCheckBox_;
  QSpinBox *menuBarFontScaleSpinBox_;
  QSpinBox *dockTabFontSizeSpinBox_;
  QComboBox *themeCombo_;
  QComboBox *accentCombo_;
  QComboBox *languageCombo_;
  QFontComboBox *uiFontCombo_;
  QSpinBox *uiFontSizeSpinBox_;
  QComboBox *handednessCombo_;
  QComboBox *dialogButtonAlignmentCombo_;
  QCheckBox *largeTargetsCheckBox_;
  QCheckBox *highContrastHintsCheckBox_;
  QSpinBox *accessibilityFontScaleSpinBox_;
  QComboBox *colorDeficiencyCombo_;
  QCheckBox *reduceHoverDependencyCheckBox_;
  QCheckBox *stickyKeysCheckBox_;
  QComboBox *stickyKeysModeCombo_;
  QCheckBox *singleHandModeCheckBox_;
  QCheckBox *viewportMagnifierCheckBox_;
  QSpinBox *viewportMagnifierScaleSpinBox_;
};

GeneralSettingPage::Impl::Impl() {}

GeneralSettingPage::Impl::~Impl() {}

GeneralSettingPage::GeneralSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("General application settings"));
  setAccessibleDescription(QStringLiteral("Configure saving, startup, interface, and accessibility preferences"));
  auto *mainLayout = new QVBoxLayout(this);

  // Auto-Save Group
  auto *autoSaveGroup = new QGroupBox("Auto-Save", this);
  auto *autoSaveLayout = new QVBoxLayout(autoSaveGroup);

  impl_->autoSaveCheckBox_ = new QCheckBox("Enable Auto-Save", this);
  impl_->autoSaveCheckBox_->setAccessibleName(QStringLiteral("Enable auto-save"));
  impl_->autoSaveCheckBox_->setAccessibleDescription(QStringLiteral("Automatically save the current project"));
  autoSaveLayout->addWidget(impl_->autoSaveCheckBox_);

  auto *intervalLayout = new QHBoxLayout();
  intervalLayout->addWidget(new QLabel("Save every:", this));
  impl_->autoSaveIntervalSpinBox_ = new QSpinBox(this);
  impl_->autoSaveIntervalSpinBox_->setAccessibleName(QStringLiteral("Auto-save interval"));
  impl_->autoSaveIntervalSpinBox_->setAccessibleDescription(QStringLiteral("Minutes between automatic saves"));
  impl_->autoSaveIntervalSpinBox_->setRange(1, 60);
  impl_->autoSaveIntervalSpinBox_->setSuffix(" minutes");
  intervalLayout->addWidget(impl_->autoSaveIntervalSpinBox_);
  intervalLayout->addStretch();
  autoSaveLayout->addLayout(intervalLayout);

  mainLayout->addWidget(autoSaveGroup);

  // Startup Group
  auto *startupGroup = new QGroupBox("Startup", this);
  auto *startupLayout = new QVBoxLayout(startupGroup);

  impl_->showStartupDialogCheckBox_ =
      new QCheckBox("Load last project on startup", this);
  impl_->showStartupDialogCheckBox_->setAccessibleName(QStringLiteral("Load last project on startup"));
  impl_->showStartupDialogCheckBox_->setAccessibleDescription(QStringLiteral("Restore the last project when the application starts"));
  startupLayout->addWidget(impl_->showStartupDialogCheckBox_);

  mainLayout->addWidget(startupGroup);

  // Language Group
  auto *languageGroup = new QGroupBox("Language", this);
  auto *languageLayout = new QVBoxLayout(languageGroup);

  auto *languageRow = new QHBoxLayout();
  languageRow->addWidget(new QLabel("Interface language:", this));
  impl_->languageCombo_ = new QComboBox(this);
  impl_->languageCombo_->setAccessibleName(QStringLiteral("Interface language"));
  impl_->languageCombo_->setAccessibleDescription(
      QStringLiteral("Choose the application interface language. Changes apply after restart."));
  impl_->languageCombo_->addItem(QStringLiteral("Auto (System)"), QString());
  {
    struct LanguageOption {
      const char *code;
      const char *label;
    };
    static const LanguageOption kLanguageOptions[] = {
        {"en", "English"},     {"ja", "日本語"},    {"zh", "简体中文"},
        {"zh-TW", "繁體中文"}, {"ko", "한국어"},    {"fr", "Français"},
        {"de", "Deutsch"},     {"es", "Español"},   {"pt", "Português"},
        {"ru", "Русский"},     {"ar", "العربية"},    {"it", "Italiano"},    {"nl", "Nederlands"},
        {"pl", "Polski"},     {"tr", "Türkçe"},
    };
    auto &loc = ArtifactCore::LocalizationManager::instance();
    const QStringList loaded = loc.availableLocales();
    // 低カバレッジのスタブ言語（11キー等）は選択肢から除外する。
    // 基準: 英語のキー数の 1/10（最低50キー）。zh / zh-TW は現状 165 キーなので残る。
    const int minKeys = qMax(50, loc.translationCount(QStringLiteral("en")) / 10);
    for (const auto &option : kLanguageOptions) {
      const QString code = QString::fromLatin1(option.code);
      if (!loaded.contains(code)) {
        continue;
      }
      if (code != QStringLiteral("en") && loc.translationCount(code) < minKeys) {
        continue;
      }
      impl_->languageCombo_->addItem(QString::fromUtf8(option.label), code);
    }
  }
  impl_->languageCombo_->setMinimumWidth(220);
  languageRow->addWidget(impl_->languageCombo_);
  languageRow->addStretch();
  languageLayout->addLayout(languageRow);

  auto *languageNote = new QLabel(
      "The interface language is applied the next time Artifact starts.", this);
  languageNote->setWordWrap(true);
  languageLayout->addWidget(languageNote);

  mainLayout->addWidget(languageGroup);

  // UI Group
  auto *uiGroup = new QGroupBox("User Interface", this);
  auto *uiLayout = new QVBoxLayout(uiGroup);

  impl_->showPropertyResetButtonsCheckBox_ =
      new QCheckBox("Show reset buttons in property panels", this);
  impl_->showPropertyResetButtonsCheckBox_->setAccessibleName(QStringLiteral("Show property reset buttons"));
  impl_->showPropertyResetButtonsCheckBox_->setAccessibleDescription(QStringLiteral("Show reset controls in property panels"));
  uiLayout->addWidget(impl_->showPropertyResetButtonsCheckBox_);

  impl_->layerCacheEnabledCheckBox_ =
      new QCheckBox("Enable layer cache", this);
  impl_->layerCacheEnabledCheckBox_->setAccessibleName(QStringLiteral("Enable layer cache"));
  impl_->layerCacheEnabledCheckBox_->setAccessibleDescription(QStringLiteral("Use layer surface and texture caches"));
  impl_->layerCacheEnabledCheckBox_->setToolTip(
      QStringLiteral("Turn this off to bypass all layer surface and texture caches."));
  uiLayout->addWidget(impl_->layerCacheEnabledCheckBox_);

  auto *menuFontLayout = new QHBoxLayout();
  menuFontLayout->addWidget(new QLabel("Menu bar font scale:", this));
  impl_->menuBarFontScaleSpinBox_ = new QSpinBox(this);
  impl_->menuBarFontScaleSpinBox_->setAccessibleName(QStringLiteral("Menu bar font scale"));
  impl_->menuBarFontScaleSpinBox_->setAccessibleDescription(QStringLiteral("Scale menu bar text from 50 to 200 percent"));
  impl_->menuBarFontScaleSpinBox_->setRange(50, 200);
  impl_->menuBarFontScaleSpinBox_->setSuffix(" %");
  menuFontLayout->addWidget(impl_->menuBarFontScaleSpinBox_);
  menuFontLayout->addStretch();
  uiLayout->addLayout(menuFontLayout);

  auto *dockTabFontLayout = new QHBoxLayout();
  dockTabFontLayout->addWidget(new QLabel("Dock tab font size:", this));
  impl_->dockTabFontSizeSpinBox_ = new QSpinBox(this);
  impl_->dockTabFontSizeSpinBox_->setAccessibleName(QStringLiteral("Dock tab font size"));
  impl_->dockTabFontSizeSpinBox_->setAccessibleDescription(QStringLiteral("Set dock tab text size in points"));
  impl_->dockTabFontSizeSpinBox_->setRange(8, 30);
  impl_->dockTabFontSizeSpinBox_->setSuffix(" pt");
  dockTabFontLayout->addWidget(impl_->dockTabFontSizeSpinBox_);
  dockTabFontLayout->addStretch();
  uiLayout->addLayout(dockTabFontLayout);

  auto *themeLayout = new QHBoxLayout();
  themeLayout->addWidget(new QLabel("UI Theme:", this));
  impl_->themeCombo_ = new QComboBox(this);
  impl_->themeCombo_->setAccessibleName(QStringLiteral("UI theme"));
  impl_->themeCombo_->setAccessibleDescription(QStringLiteral("Choose the application color theme"));
  populateThemeCombo(impl_->themeCombo_);
  themeLayout->addWidget(impl_->themeCombo_);
  themeLayout->addStretch();
  uiLayout->addLayout(themeLayout);

  auto *accentLayout = new QHBoxLayout();
  accentLayout->addWidget(new QLabel("Accent:", this));
  impl_->accentCombo_ = new QComboBox(this);
  impl_->accentCombo_->setAccessibleName(QStringLiteral("Application accent color"));
  impl_->accentCombo_->setAccessibleDescription(
      QStringLiteral("Use the theme accent or an Artifact accent preset"));
  impl_->accentCombo_->addItem(QStringLiteral("Theme default"), QString());
  impl_->accentCombo_->addItem(QStringLiteral("Steel Blue"), QStringLiteral("#3878b8"));
  impl_->accentCombo_->addItem(QStringLiteral("Muted Teal"), QStringLiteral("#367f86"));
  impl_->accentCombo_->addItem(QStringLiteral("Soft Amber"), QStringLiteral("#c99543"));
  impl_->accentCombo_->addItem(QStringLiteral("Burnt Orange"), QStringLiteral("#ba713b"));
  impl_->accentCombo_->addItem(QStringLiteral("Neutral Graphite"), QStringLiteral("#555d67"));
  impl_->accentCombo_->addItem(QStringLiteral("Muted Violet"), QStringLiteral("#7968aa"));
  impl_->accentCombo_->addItem(QStringLiteral("Slate Cyan"), QStringLiteral("#407f9b"));
  accentLayout->addWidget(impl_->accentCombo_);
  accentLayout->addStretch();
  uiLayout->addLayout(accentLayout);

  auto *uiFontLayout = new QHBoxLayout();
  uiFontLayout->addWidget(new QLabel("UI font:", this));
  impl_->uiFontCombo_ = new QFontComboBox(this);
  impl_->uiFontCombo_->setAccessibleName(QStringLiteral("Application UI font"));
  impl_->uiFontCombo_->setAccessibleDescription(
      QStringLiteral("Choose the application font without changing project text"));
  uiFontLayout->addWidget(impl_->uiFontCombo_);
  impl_->uiFontSizeSpinBox_ = new QSpinBox(this);
  impl_->uiFontSizeSpinBox_->setRange(8, 24);
  impl_->uiFontSizeSpinBox_->setSuffix(QStringLiteral(" pt"));
  impl_->uiFontSizeSpinBox_->setAccessibleName(QStringLiteral("Application UI font size"));
  uiFontLayout->addWidget(impl_->uiFontSizeSpinBox_);
  uiFontLayout->addStretch();
  uiLayout->addLayout(uiFontLayout);

  auto *accessibilityGroup = new QGroupBox("Accessibility", this);
  accessibilityGroup->setAccessibleName(QStringLiteral("Accessibility settings"));
  accessibilityGroup->setAccessibleDescription(
      QStringLiteral("Configure handedness, dialog button placement, target size, contrast, text scale, and color vision assistance."));
  auto *accessibilityLayout = new QVBoxLayout(accessibilityGroup);
  auto *handednessLayout = new QHBoxLayout();
  handednessLayout->addWidget(new QLabel("Preferred hand:", this));
  impl_->handednessCombo_ = new QComboBox(this);
  impl_->handednessCombo_->addItem("Right", "right");
  impl_->handednessCombo_->addItem("Left", "left");
  impl_->handednessCombo_->setAccessibleName(QStringLiteral("Preferred hand"));
  impl_->handednessCombo_->setAccessibleDescription(
      QStringLiteral("Choose the preferred hand for context menu placement."));
  impl_->handednessCombo_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  handednessLayout->addWidget(impl_->handednessCombo_);
  handednessLayout->addStretch();
  accessibilityLayout->addLayout(handednessLayout);

  auto *dialogButtonAlignmentLayout = new QHBoxLayout();
  dialogButtonAlignmentLayout->addWidget(new QLabel("Dialog buttons:", this));
  impl_->dialogButtonAlignmentCombo_ = new QComboBox(this);
  impl_->dialogButtonAlignmentCombo_->addItem("OS standard", "platform");
  impl_->dialogButtonAlignmentCombo_->addItem("Align left", "left");
  impl_->dialogButtonAlignmentCombo_->addItem("Align right", "right");
  impl_->dialogButtonAlignmentCombo_->setAccessibleName(
      QStringLiteral("Dialog button placement"));
  impl_->dialogButtonAlignmentCombo_->setAccessibleDescription(
      QStringLiteral("Choose OS standard, left-aligned, or right-aligned dialog action buttons. Existing button actions and order are unchanged."));
  impl_->dialogButtonAlignmentCombo_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  dialogButtonAlignmentLayout->addWidget(impl_->dialogButtonAlignmentCombo_);
  dialogButtonAlignmentLayout->addStretch();
  accessibilityLayout->addLayout(dialogButtonAlignmentLayout);

  impl_->largeTargetsCheckBox_ = new QCheckBox("Use larger hit targets", this);
  impl_->highContrastHintsCheckBox_ = new QCheckBox("Emphasize high-contrast hints", this);
  impl_->reduceHoverDependencyCheckBox_ = new QCheckBox("Reduce hover dependency", this);
  impl_->largeTargetsCheckBox_->setAccessibleName(QStringLiteral("Use larger hit targets"));
  impl_->largeTargetsCheckBox_->setAccessibleDescription(
      QStringLiteral("Increase interactive target sizes throughout the editor."));
  impl_->highContrastHintsCheckBox_->setAccessibleName(
      QStringLiteral("Emphasize high-contrast hints"));
  impl_->highContrastHintsCheckBox_->setAccessibleDescription(
      QStringLiteral("Increase contrast for accessibility hints and status cues."));
  impl_->reduceHoverDependencyCheckBox_->setAccessibleName(
      QStringLiteral("Reduce hover dependency"));
  impl_->reduceHoverDependencyCheckBox_->setAccessibleDescription(
      QStringLiteral("Keep important information available without relying on hover."));
  impl_->largeTargetsCheckBox_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  impl_->highContrastHintsCheckBox_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  impl_->reduceHoverDependencyCheckBox_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  accessibilityLayout->addWidget(impl_->largeTargetsCheckBox_);
  accessibilityLayout->addWidget(impl_->highContrastHintsCheckBox_);
  accessibilityLayout->addWidget(impl_->reduceHoverDependencyCheckBox_);

  impl_->stickyKeysCheckBox_ = new QCheckBox("Enable sticky modifier keys", this);
  impl_->stickyKeysCheckBox_->setAccessibleName(QStringLiteral("Enable sticky modifier keys"));
  impl_->stickyKeysCheckBox_->setAccessibleDescription(
      QStringLiteral("Toggle Ctrl, Shift, Alt, and Meta with a single key press."));
  impl_->stickyKeysCheckBox_->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  accessibilityLayout->addWidget(impl_->stickyKeysCheckBox_);

  auto *stickyModeLayout = new QHBoxLayout();
  stickyModeLayout->addWidget(new QLabel("Sticky key release mode:", this));
  impl_->stickyKeysModeCombo_ = new QComboBox(this);
  impl_->stickyKeysModeCombo_->addItem("Latch (release after next key)", "latch");
  impl_->stickyKeysModeCombo_->addItem("Lock (release manually)", "lock");
  impl_->stickyKeysModeCombo_->addItem("Latch and lock", "both");
  impl_->stickyKeysModeCombo_->setAccessibleName(QStringLiteral("Sticky key release mode"));
  impl_->stickyKeysModeCombo_->setAccessibleDescription(
      QStringLiteral("Choose whether sticky modifiers release after the next key."));
  impl_->stickyKeysModeCombo_->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  stickyModeLayout->addWidget(impl_->stickyKeysModeCombo_);
  stickyModeLayout->addStretch();
  accessibilityLayout->addLayout(stickyModeLayout);

  impl_->singleHandModeCheckBox_ = new QCheckBox("Enable single-hand mouse modifiers", this);
  impl_->singleHandModeCheckBox_->setAccessibleName(QStringLiteral("Enable single-hand mouse modifiers"));
  impl_->singleHandModeCheckBox_->setAccessibleDescription(
      QStringLiteral("Use mouse side buttons as Shift and Ctrl while editing."));
  impl_->singleHandModeCheckBox_->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  accessibilityLayout->addWidget(impl_->singleHandModeCheckBox_);

  impl_->viewportMagnifierCheckBox_ = new QCheckBox("Enable viewport magnifier", this);
  impl_->viewportMagnifierCheckBox_->setAccessibleName(QStringLiteral("Enable viewport magnifier"));
  impl_->viewportMagnifierCheckBox_->setAccessibleDescription(
      QStringLiteral("Show an enlarged view around the pointer in the composition viewport."));
  impl_->viewportMagnifierCheckBox_->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  accessibilityLayout->addWidget(impl_->viewportMagnifierCheckBox_);

  auto *magnifierScaleLayout = new QHBoxLayout();
  magnifierScaleLayout->addWidget(new QLabel("Viewport magnifier scale:", this));
  impl_->viewportMagnifierScaleSpinBox_ = new QSpinBox(this);
  impl_->viewportMagnifierScaleSpinBox_->setRange(2, 8);
  impl_->viewportMagnifierScaleSpinBox_->setSuffix("x");
  impl_->viewportMagnifierScaleSpinBox_->setAccessibleName(QStringLiteral("Viewport magnifier scale"));
  impl_->viewportMagnifierScaleSpinBox_->setAccessibleDescription(
      QStringLiteral("Choose a viewport magnification from 2 to 8 times."));
  impl_->viewportMagnifierScaleSpinBox_->setMinimumHeight(Artifact::Accessibility::scaledSize(24));
  magnifierScaleLayout->addWidget(impl_->viewportMagnifierScaleSpinBox_);
  magnifierScaleLayout->addStretch();
  accessibilityLayout->addLayout(magnifierScaleLayout);

  auto *accessibilityFontLayout = new QHBoxLayout();
  accessibilityFontLayout->addWidget(new QLabel("Accessibility font scale:", this));
  impl_->accessibilityFontScaleSpinBox_ = new QSpinBox(this);
  impl_->accessibilityFontScaleSpinBox_->setRange(100, 200);
  impl_->accessibilityFontScaleSpinBox_->setSuffix(" %");
  impl_->accessibilityFontScaleSpinBox_->setAccessibleName(
      QStringLiteral("Accessibility font scale"));
  impl_->accessibilityFontScaleSpinBox_->setAccessibleDescription(
      QStringLiteral("Scale accessibility text from 100 to 200 percent."));
  impl_->accessibilityFontScaleSpinBox_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  accessibilityFontLayout->addWidget(impl_->accessibilityFontScaleSpinBox_);
  accessibilityFontLayout->addStretch();
  accessibilityLayout->addLayout(accessibilityFontLayout);

  auto *colorDeficiencyLayout = new QHBoxLayout();
  colorDeficiencyLayout->addWidget(new QLabel("Color vision assist:", this));
  impl_->colorDeficiencyCombo_ = new QComboBox(this);
  impl_->colorDeficiencyCombo_->addItem("None", "none");
  impl_->colorDeficiencyCombo_->addItem("Protanopia", "protanopia");
  impl_->colorDeficiencyCombo_->addItem("Deuteranopia", "deuteranopia");
  impl_->colorDeficiencyCombo_->addItem("Tritanopia", "tritanopia");
  impl_->colorDeficiencyCombo_->setAccessibleName(QStringLiteral("Color vision assist"));
  impl_->colorDeficiencyCombo_->setAccessibleDescription(
      QStringLiteral("Choose color adjustments for common color vision deficiencies."));
  impl_->colorDeficiencyCombo_->setMinimumHeight(
      Artifact::Accessibility::scaledSize(24));
  colorDeficiencyLayout->addWidget(impl_->colorDeficiencyCombo_);
  colorDeficiencyLayout->addStretch();
  accessibilityLayout->addLayout(colorDeficiencyLayout);
  setTabOrder(impl_->handednessCombo_, impl_->dialogButtonAlignmentCombo_);
  setTabOrder(impl_->dialogButtonAlignmentCombo_, impl_->largeTargetsCheckBox_);
  setTabOrder(impl_->largeTargetsCheckBox_,
              impl_->highContrastHintsCheckBox_);
  setTabOrder(impl_->highContrastHintsCheckBox_,
              impl_->reduceHoverDependencyCheckBox_);
  setTabOrder(impl_->reduceHoverDependencyCheckBox_,
              impl_->accessibilityFontScaleSpinBox_);
  setTabOrder(impl_->accessibilityFontScaleSpinBox_,
              impl_->colorDeficiencyCombo_);
  uiLayout->addWidget(accessibilityGroup);

  mainLayout->addWidget(uiGroup);

  mainLayout->addStretch();

  loadSettings();
}

void GeneralSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  impl_->autoSaveIntervalSpinBox_->setValue(
      settings->autoSaveIntervalMinutes());
  impl_->showStartupDialogCheckBox_->setChecked(
      settings->loadLastProjectOnStartup());
  impl_->showPropertyResetButtonsCheckBox_->setChecked(
      Artifact::artifactShouldShowPropertyResetButtons());
  impl_->layerCacheEnabledCheckBox_->setChecked(
      settings->layerCacheEnabled());
  impl_->menuBarFontScaleSpinBox_->setValue(
      settings->menuBarFontScalePercent());
  impl_->dockTabFontSizeSpinBox_->setValue(settings->dockTabFontPointSize());
  if (impl_->languageCombo_) {
    const QString savedLanguage = settings->appLanguageCode();
    int languageIndex = impl_->languageCombo_->findData(savedLanguage);
    if (languageIndex < 0 && !savedLanguage.isEmpty()) {
      // カタログが未ロードでも保存値を失わないよう、候補に追加して選択する
      impl_->languageCombo_->addItem(savedLanguage, savedLanguage);
      languageIndex = impl_->languageCombo_->count() - 1;
    }
    impl_->languageCombo_->setCurrentIndex(languageIndex >= 0 ? languageIndex : 0);
  }
  if (impl_->themeCombo_) {
    const QString themeLabel = canonicalThemeLabel(settings->themeName());
    const int themeIndex = impl_->themeCombo_->findText(themeLabel);
    if (themeIndex >= 0) {
      impl_->themeCombo_->setCurrentIndex(themeIndex);
    } else if (impl_->themeCombo_->count() > 0) {
      impl_->themeCombo_->setCurrentIndex(0);
    }
  }
  if (impl_->accentCombo_) {
    const int accentIndex = impl_->accentCombo_->findData(settings->uiAccentColor());
    impl_->accentCombo_->setCurrentIndex(accentIndex >= 0 ? accentIndex : 0);
  }
  if (impl_->uiFontCombo_) {
    impl_->uiFontCombo_->setCurrentFont(QFont(settings->defaultFontFamily()));
  }
  if (impl_->uiFontSizeSpinBox_) {
    impl_->uiFontSizeSpinBox_->setValue(settings->uiFontPointSize());
  }
  impl_->handednessCombo_->setCurrentIndex(
      impl_->handednessCombo_->findData(settings->accessibilityHandedness()));
  impl_->dialogButtonAlignmentCombo_->setCurrentIndex(
      impl_->dialogButtonAlignmentCombo_->findData(
          settings->accessibilityDialogButtonAlignment()));
  impl_->largeTargetsCheckBox_->setChecked(settings->accessibilityPreferLargeTargets());
  impl_->highContrastHintsCheckBox_->setChecked(settings->accessibilityPreferHighContrastHints());
  impl_->accessibilityFontScaleSpinBox_->setValue(settings->accessibilityFontScalePercent());
  impl_->colorDeficiencyCombo_->setCurrentIndex(
      impl_->colorDeficiencyCombo_->findData(settings->accessibilityColorDeficiencyMode()));
  impl_->reduceHoverDependencyCheckBox_->setChecked(settings->accessibilityReduceHoverDependency());
  impl_->stickyKeysCheckBox_->setChecked(settings->accessibilityStickyKeysEnabled());
  impl_->stickyKeysModeCombo_->setCurrentIndex(
      impl_->stickyKeysModeCombo_->findData(settings->accessibilityStickyKeysMode()));
  impl_->singleHandModeCheckBox_->setChecked(settings->accessibilitySingleHandModeEnabled());
  impl_->viewportMagnifierCheckBox_->setChecked(settings->accessibilityViewportMagnifierEnabled());
  impl_->viewportMagnifierScaleSpinBox_->setValue(settings->accessibilityViewportMagnifierScale());
  impl_->autoSaveCheckBox_->setChecked(settings->autoSaveEnabled());
}

void GeneralSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  settings->setAutoSaveIntervalMinutes(
      impl_->autoSaveIntervalSpinBox_->value());
  settings->setAutoSaveEnabled(impl_->autoSaveCheckBox_->isChecked());
  settings->setLoadLastProjectOnStartup(
      impl_->showStartupDialogCheckBox_->isChecked());
  Artifact::artifactSetShowPropertyResetButtons(
      impl_->showPropertyResetButtonsCheckBox_->isChecked());
  settings->setLayerCacheEnabled(impl_->layerCacheEnabledCheckBox_->isChecked());
  settings->setMenuBarFontScalePercent(
      impl_->menuBarFontScaleSpinBox_->value());
  settings->setDockTabFontPointSize(
      impl_->dockTabFontSizeSpinBox_->value());
  if (impl_->languageCombo_) {
    const QString selectedLanguage =
        impl_->languageCombo_->currentData().toString();
    settings->setAppLanguageCode(selectedLanguage);
    // 永続化に加えて即時反映も行う。空文字 (Auto) は次回起動時にシステムロケールで
    // 再解決するため、ここでは何もしない。開いているメニューは aboutToShow で
    // rebuildMenu() され、次に開いた時点で新言語のラベルになる。
    if (!selectedLanguage.isEmpty()) {
      ArtifactCore::LocalizationManager::instance().setLanguageCode(
          selectedLanguage);
    }
  }
  if (impl_->themeCombo_) {
    settings->setThemeName(impl_->themeCombo_->currentText());
  }
  if (impl_->accentCombo_) {
    settings->setUiAccentColor(impl_->accentCombo_->currentData().toString());
  }
  if (impl_->uiFontCombo_) {
    settings->setDefaultFontFamily(impl_->uiFontCombo_->currentFont().family());
  }
  if (impl_->uiFontSizeSpinBox_) {
    settings->setUiFontPointSize(impl_->uiFontSizeSpinBox_->value());
  }
  settings->setAccessibilityHandedness(
      impl_->handednessCombo_->currentData().toString());
  settings->setAccessibilityDialogButtonAlignment(
      impl_->dialogButtonAlignmentCombo_->currentData().toString());
  settings->setAccessibilityPreferLargeTargets(
      impl_->largeTargetsCheckBox_->isChecked());
  settings->setAccessibilityPreferHighContrastHints(
      impl_->highContrastHintsCheckBox_->isChecked());
  settings->setAccessibilityFontScalePercent(
      impl_->accessibilityFontScaleSpinBox_->value());
  settings->setAccessibilityColorDeficiencyMode(
      impl_->colorDeficiencyCombo_->currentData().toString());
  settings->setAccessibilityReduceHoverDependency(
      impl_->reduceHoverDependencyCheckBox_->isChecked());
  settings->setAccessibilityStickyKeysEnabled(impl_->stickyKeysCheckBox_->isChecked());
  settings->setAccessibilityStickyKeysMode(
      impl_->stickyKeysModeCombo_->currentData().toString());
  settings->setAccessibilitySingleHandModeEnabled(
      impl_->singleHandModeCheckBox_->isChecked());
  settings->setAccessibilityViewportMagnifierEnabled(
      impl_->viewportMagnifierCheckBox_->isChecked());
  settings->setAccessibilityViewportMagnifierScale(
      impl_->viewportMagnifierScaleSpinBox_->value());
}

QList<SettingItemInfo> GeneralSettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  if (impl_ && impl_->languageCombo_) {
    items.push_back({"Interface language",
                     "Choose the application interface language (applied after restart)",
                     "Language", impl_->languageCombo_, "General/LanguageCode"});
  }
  if (impl_ && impl_->themeCombo_) {
    items.push_back({"UI Theme",
                     "Built-in application theme preset",
                     "User Interface", impl_->themeCombo_, "UI/ThemeName"});
  }
  if (impl_ && impl_->accentCombo_) {
    items.push_back({"Accent", "Override the current theme accent color",
                     "User Interface", impl_->accentCombo_, "UI/AccentColor"});
  }
  if (impl_ && impl_->uiFontCombo_) {
    items.push_back({"UI font", "Choose the application interface font",
                     "User Interface", impl_->uiFontCombo_,
                     "General/DefaultFontFamily"});
  }
  if (impl_ && impl_->uiFontSizeSpinBox_) {
    items.push_back({"UI font size", "Choose the application interface font size",
                     "User Interface", impl_->uiFontSizeSpinBox_,
                     "UI/FontPointSize"});
  }
  if (impl_ && impl_->dialogButtonAlignmentCombo_) {
    items.push_back({"Dialog buttons",
                     "Choose OS-standard, left, or right dialog button placement",
                     "Accessibility", impl_->dialogButtonAlignmentCombo_,
                     "Accessibility/DialogButtonAlignment"});
  }
  if (impl_ && impl_->autoSaveCheckBox_) {
    items.push_back({"Enable Auto-Save",
                     "Automatically save the current project",
                     "General", impl_->autoSaveCheckBox_,
                     "General/AutoSaveEnabled"});
  }
  if (impl_ && impl_->autoSaveIntervalSpinBox_) {
    items.push_back({"Auto-save interval",
                     "Minutes between automatic saves",
                     "General", impl_->autoSaveIntervalSpinBox_,
                     "General/AutoSaveInterval"});
  }
  return items;
}

GeneralSettingPage::~GeneralSettingPage() { delete impl_; }

// ImportSettingPage Implementation
class ImportSettingPage::Impl {
public:
  Impl();
  ~Impl();

  // Media Import Settings
  QComboBox *defaultFrameRateCombo_;
  QComboBox *colorSpaceCombo_;
  QComboBox *audioSampleRateCombo_;

  // Footage Interpretation
  QCheckBox *autoDetectAlphaCheckBox_;
  QCheckBox *interpretFootageCheckBox_;
  QComboBox *fieldOrderCombo_;

  // Sequence Settings
  QSpinBox *stillDurationSpinBox_;
  QCheckBox *createCompositionCheckBox_;
};

ImportSettingPage::Impl::Impl() {}

ImportSettingPage::Impl::~Impl() {}

ImportSettingPage::ImportSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Import settings"));
  setAccessibleDescription(QStringLiteral("Configure default media interpretation and image sequence import behavior"));
  auto *mainLayout = new QVBoxLayout(this);

  // Media Import Group
  auto *mediaImportGroup = new QGroupBox("Media Import", this);
  auto *mediaImportLayout = new QVBoxLayout(mediaImportGroup);

  // Frame Rate
  auto *frameRateLayout = new QHBoxLayout();
  frameRateLayout->addWidget(new QLabel("Default Frame Rate:", this));
  impl_->defaultFrameRateCombo_ = new QComboBox(this);
  impl_->defaultFrameRateCombo_->setAccessibleName(QStringLiteral("Default import frame rate"));
  impl_->defaultFrameRateCombo_->setAccessibleDescription(QStringLiteral("Frame rate used when importing media without embedded timing"));
  impl_->defaultFrameRateCombo_->addItems({"23.976 fps", "24 fps", "25 fps",
                                           "29.97 fps", "30 fps", "50 fps",
                                           "59.94 fps", "60 fps"});
  frameRateLayout->addWidget(impl_->defaultFrameRateCombo_);
  frameRateLayout->addStretch();
  mediaImportLayout->addLayout(frameRateLayout);

  // Color Space
  auto *colorSpaceLayout = new QHBoxLayout();
  colorSpaceLayout->addWidget(new QLabel("Color Space:", this));
  impl_->colorSpaceCombo_ = new QComboBox(this);
  impl_->colorSpaceCombo_->setAccessibleName(QStringLiteral("Default import color space"));
  impl_->colorSpaceCombo_->setAccessibleDescription(QStringLiteral("Color space used when importing media"));
  impl_->colorSpaceCombo_->addItems(
      {"sRGB", "Linear", "Rec.709", "Rec.2020", "DCI-P3", "Adobe RGB"});
  colorSpaceLayout->addWidget(impl_->colorSpaceCombo_);
  colorSpaceLayout->addStretch();
  mediaImportLayout->addLayout(colorSpaceLayout);

  // Audio Sample Rate
  auto *audioSampleLayout = new QHBoxLayout();
  audioSampleLayout->addWidget(new QLabel("Audio Sample Rate:", this));
  impl_->audioSampleRateCombo_ = new QComboBox(this);
  impl_->audioSampleRateCombo_->setAccessibleName(QStringLiteral("Default audio sample rate"));
  impl_->audioSampleRateCombo_->setAccessibleDescription(QStringLiteral("Sample rate used when importing audio"));
  impl_->audioSampleRateCombo_->addItems(
      {"44100 Hz", "48000 Hz", "96000 Hz", "192000 Hz"});
  audioSampleLayout->addWidget(impl_->audioSampleRateCombo_);
  audioSampleLayout->addStretch();
  mediaImportLayout->addLayout(audioSampleLayout);

  mainLayout->addWidget(mediaImportGroup);

  // Footage Interpretation Group
  auto *footageGroup = new QGroupBox("Footage Interpretation", this);
  auto *footageLayout = new QVBoxLayout(footageGroup);

  impl_->autoDetectAlphaCheckBox_ =
      new QCheckBox("Auto-detect alpha channel", this);
  impl_->autoDetectAlphaCheckBox_->setAccessibleName(QStringLiteral("Auto-detect alpha channel"));
  impl_->autoDetectAlphaCheckBox_->setAccessibleDescription(QStringLiteral("Detect transparency information when importing images"));
  footageLayout->addWidget(impl_->autoDetectAlphaCheckBox_);

  impl_->interpretFootageCheckBox_ =
      new QCheckBox("Interpret footage on import", this);
  impl_->interpretFootageCheckBox_->setAccessibleName(QStringLiteral("Interpret footage on import"));
  impl_->interpretFootageCheckBox_->setAccessibleDescription(QStringLiteral("Apply footage interpretation settings during import"));
  footageLayout->addWidget(impl_->interpretFootageCheckBox_);

  // Field Order
  auto *fieldOrderLayout = new QHBoxLayout();
  fieldOrderLayout->addWidget(new QLabel("Field Order:", this));
  impl_->fieldOrderCombo_ = new QComboBox(this);
  impl_->fieldOrderCombo_->setAccessibleName(QStringLiteral("Field order"));
  impl_->fieldOrderCombo_->setAccessibleDescription(QStringLiteral("Choose the field order for interlaced footage"));
  impl_->fieldOrderCombo_->addItems(
      {"Progressive", "Upper Field First", "Lower Field First"});
  fieldOrderLayout->addWidget(impl_->fieldOrderCombo_);
  fieldOrderLayout->addStretch();
  footageLayout->addLayout(fieldOrderLayout);

  mainLayout->addWidget(footageGroup);

  // Sequence Settings Group
  auto *sequenceGroup = new QGroupBox("Sequence Settings", this);
  auto *sequenceLayout = new QVBoxLayout(sequenceGroup);

  // Still Duration
  auto *durationLayout = new QHBoxLayout();
  durationLayout->addWidget(new QLabel("Still Image Duration:", this));
  impl_->stillDurationSpinBox_ = new QSpinBox(this);
  impl_->stillDurationSpinBox_->setAccessibleName(QStringLiteral("Still image duration"));
  impl_->stillDurationSpinBox_->setAccessibleDescription(QStringLiteral("Default duration of imported still images in seconds"));
  impl_->stillDurationSpinBox_->setRange(1, 3600);
  impl_->stillDurationSpinBox_->setSuffix(" seconds");
  durationLayout->addWidget(impl_->stillDurationSpinBox_);
  durationLayout->addStretch();
  sequenceLayout->addLayout(durationLayout);

  impl_->createCompositionCheckBox_ =
      new QCheckBox("Create composition when importing sequences", this);
  impl_->createCompositionCheckBox_->setAccessibleName(QStringLiteral("Create composition for image sequences"));
  impl_->createCompositionCheckBox_->setAccessibleDescription(QStringLiteral("Create a composition automatically when importing a numbered image sequence"));
  sequenceLayout->addWidget(impl_->createCompositionCheckBox_);

  mainLayout->addWidget(sequenceGroup);

  mainLayout->addStretch();
}

ImportSettingPage::~ImportSettingPage() { delete impl_; }

// PreviewSettingPage Implementation
class PreviewSettingPage::Impl {
public:
  Impl();
  ~Impl();

  // Preview Quality
  QComboBox *previewQualityCombo_;
  QSlider *previewResolutionSlider_;
  QLabel *resolutionLabel_;

  // Cache Settings
  QCheckBox *enableCacheCheckBox_;
  QSpinBox *cacheSizeSpinBox_;
  QCheckBox *enableDiskCacheCheckBox_;

  // Thumbnail Settings
  QCheckBox *generateThumbnailsCheckBox_;
  QComboBox *thumbnailQualityCombo_;

  // GPU Acceleration
  QCheckBox *enableGPUCheckBox_;
  QComboBox *antiAliasingModeCombo_;
  QDoubleSpinBox *shutterPhaseSpinBox_;
  QDoubleSpinBox *shutterAngleSpinBox_;
  QComboBox *shutterShapeCombo_;
  QDoubleSpinBox *shutterPlateauSpinBox_;
  QComboBox *gpuDeviceCombo_;
};

namespace {

QLabel* makePreviewSectionHeading(const QString& text, QWidget* parent) {
  auto* heading = new QLabel(text, parent);
  QFont font = heading->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() + 1.0);
  heading->setFont(font);
  heading->setAccessibleName(text);
  return heading;
}

QLabel* makePreviewFieldLabel(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(188);
  label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  return label;
}

QFrame* makePreviewDivider(QWidget* parent) {
  auto* divider = new QFrame(parent);
  divider->setFrameShape(QFrame::HLine);
  divider->setFrameShadow(QFrame::Plain);
  divider->setFixedHeight(1);
  return divider;
}

} // namespace

PreviewSettingPage::Impl::Impl() {}

PreviewSettingPage::Impl::~Impl() {}

PreviewSettingPage::PreviewSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Preview settings"));
  setAccessibleDescription(QStringLiteral("Configure preview quality, caches, thumbnails, and GPU acceleration"));
  auto *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(18, 8, 18, 18);
  mainLayout->setSpacing(12);

  auto *qualityLayout = new QVBoxLayout();
  qualityLayout->setSpacing(10);
  qualityLayout->addWidget(makePreviewSectionHeading(QStringLiteral("Preview Quality"), this));

  // Quality Preset
  auto *presetLayout = new QHBoxLayout();
  presetLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Quality Preset"), this));
  impl_->previewQualityCombo_ = new QComboBox(this);
  impl_->previewQualityCombo_->setAccessibleName(QStringLiteral("Preview quality preset"));
  impl_->previewQualityCombo_->setAccessibleDescription(QStringLiteral("Choose the quality preset used for previews"));
  impl_->previewQualityCombo_->addItems(
      {"Draft", "Fast", "Adaptive", "Full Quality"});
  impl_->previewQualityCombo_->setCurrentText("Adaptive");
  impl_->previewQualityCombo_->setMinimumSize(220, 28);
  presetLayout->addWidget(impl_->previewQualityCombo_);
  presetLayout->addStretch();
  qualityLayout->addLayout(presetLayout);

  // Preview Resolution
  auto *resolutionLayout = new QHBoxLayout();
  resolutionLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Preview Resolution"), this));
  impl_->previewResolutionSlider_ = new QSlider(Qt::Horizontal, this);
  impl_->previewResolutionSlider_->setAccessibleName(QStringLiteral("Preview resolution"));
  impl_->previewResolutionSlider_->setAccessibleDescription(QStringLiteral("Set preview resolution from 25 to 100 percent"));
  impl_->previewResolutionSlider_->setRange(25, 100);
  impl_->previewResolutionSlider_->setValue(50);
  impl_->previewResolutionSlider_->setTickPosition(QSlider::TicksBelow);
  impl_->previewResolutionSlider_->setTickInterval(25);
  impl_->previewResolutionSlider_->setMinimumWidth(220);
  resolutionLayout->addWidget(impl_->previewResolutionSlider_);
  impl_->resolutionLabel_ = new QLabel("50%", this);
  impl_->resolutionLabel_->setMinimumWidth(42);
  resolutionLayout->addWidget(impl_->resolutionLabel_);
  resolutionLayout->addStretch();
  qualityLayout->addLayout(resolutionLayout);

  QObject::connect(impl_->previewResolutionSlider_, &QSlider::valueChanged,
                   [this](int value) {
                     impl_->resolutionLabel_->setText(QString::number(value) +
                                                      "%");
                   });

  // Anti-aliasing mode
  auto *aaLayout = new QHBoxLayout();
  aaLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Anti-aliasing"), this));
  impl_->antiAliasingModeCombo_ = new QComboBox(this);
  impl_->antiAliasingModeCombo_->setAccessibleName(QStringLiteral("Anti-aliasing mode"));
  impl_->antiAliasingModeCombo_->setAccessibleDescription(QStringLiteral("Choose the viewport anti-aliasing mode for 3D content"));
  impl_->antiAliasingModeCombo_->addItem(QStringLiteral("Off"), 0);
  impl_->antiAliasingModeCombo_->addItem(QStringLiteral("FXAA"), 1);
  impl_->antiAliasingModeCombo_->addItem(QStringLiteral("MSAA 4x"), 2);
  impl_->antiAliasingModeCombo_->setMinimumSize(220, 28);
  aaLayout->addWidget(impl_->antiAliasingModeCombo_);
  aaLayout->addStretch();
  qualityLayout->addLayout(aaLayout);

  // Motion blur shutter
  auto *shutterShapeLayout = new QHBoxLayout();
  shutterShapeLayout->addWidget(
      makePreviewFieldLabel(QStringLiteral("Motion Blur Shutter Shape"), this));
  impl_->shutterShapeCombo_ = new QComboBox(this);
  impl_->shutterShapeCombo_->setAccessibleName(
      QStringLiteral("Motion blur shutter shape"));
  impl_->shutterShapeCombo_->setAccessibleDescription(
      QStringLiteral("Choose the temporal weight profile for motion blur samples"));
  impl_->shutterShapeCombo_->addItem(QStringLiteral("Rectangular"), 0);
  impl_->shutterShapeCombo_->addItem(QStringLiteral("Triangle"), 1);
  impl_->shutterShapeCombo_->addItem(QStringLiteral("Trapezoid"), 2);
  impl_->shutterShapeCombo_->setMinimumSize(180, 28);
  shutterShapeLayout->addWidget(impl_->shutterShapeCombo_);
  shutterShapeLayout->addWidget(new QLabel(QStringLiteral("Plateau:"), this));
  impl_->shutterPlateauSpinBox_ = new QDoubleSpinBox(this);
  impl_->shutterPlateauSpinBox_->setAccessibleName(
      QStringLiteral("Motion blur trapezoid plateau"));
  impl_->shutterPlateauSpinBox_->setAccessibleDescription(
      QStringLiteral("Set the full-weight center width of the trapezoid shutter profile"));
  impl_->shutterPlateauSpinBox_->setRange(0.0, 99.99);
  impl_->shutterPlateauSpinBox_->setSuffix(QStringLiteral("%"));
  impl_->shutterPlateauSpinBox_->setMinimumSize(110, 28);
  shutterShapeLayout->addWidget(impl_->shutterPlateauSpinBox_);
  shutterShapeLayout->addStretch();
  qualityLayout->addLayout(shutterShapeLayout);

  auto *shutterLayout = new QHBoxLayout();
  shutterLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Motion Blur Shutter Angle"), this));
  impl_->shutterAngleSpinBox_ = new QDoubleSpinBox(this);
  impl_->shutterAngleSpinBox_->setAccessibleName(QStringLiteral("Motion blur shutter angle"));
  impl_->shutterAngleSpinBox_->setAccessibleDescription(QStringLiteral("Shutter angle in degrees used by timeline motion blur"));
  impl_->shutterAngleSpinBox_->setRange(0.0, 720.0);
  impl_->shutterAngleSpinBox_->setSuffix(QString::fromUtf8("°"));
  impl_->shutterAngleSpinBox_->setMinimumSize(130, 28);
  shutterLayout->addWidget(impl_->shutterAngleSpinBox_);
  shutterLayout->addWidget(new QLabel("Phase:", this));
  impl_->shutterPhaseSpinBox_ = new QDoubleSpinBox(this);
  impl_->shutterPhaseSpinBox_->setAccessibleName(QStringLiteral("Motion blur shutter phase"));
  impl_->shutterPhaseSpinBox_->setAccessibleDescription(QStringLiteral("Shutter phase offset in degrees applied to motion blur samples"));
  impl_->shutterPhaseSpinBox_->setRange(-360.0, 360.0);
  impl_->shutterPhaseSpinBox_->setSuffix(QString::fromUtf8("°"));
  impl_->shutterPhaseSpinBox_->setMinimumSize(130, 28);
  shutterLayout->addWidget(impl_->shutterPhaseSpinBox_);
  shutterLayout->addStretch();
  qualityLayout->addLayout(shutterLayout);

  mainLayout->addLayout(qualityLayout);
  mainLayout->addWidget(makePreviewDivider(this));

  auto *cacheLayout = new QVBoxLayout();
  cacheLayout->setSpacing(10);
  cacheLayout->addWidget(makePreviewSectionHeading(QStringLiteral("Cache"), this));

  impl_->enableCacheCheckBox_ = new QCheckBox("Enable RAM cache", this);
  impl_->enableCacheCheckBox_->setAccessibleName(QStringLiteral("Enable RAM cache"));
  impl_->enableCacheCheckBox_->setAccessibleDescription(QStringLiteral("Cache preview frames in memory"));
  impl_->enableCacheCheckBox_->setChecked(true);
  cacheLayout->addWidget(impl_->enableCacheCheckBox_);

  auto *cacheSizeLayout = new QHBoxLayout();
  cacheSizeLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Cache Size"), this));
  impl_->cacheSizeSpinBox_ = new QSpinBox(this);
  impl_->cacheSizeSpinBox_->setAccessibleName(QStringLiteral("RAM cache size"));
  impl_->cacheSizeSpinBox_->setAccessibleDescription(QStringLiteral("Maximum RAM cache size in megabytes"));
  impl_->cacheSizeSpinBox_->setRange(512, 32768);
  impl_->cacheSizeSpinBox_->setValue(4096);
  impl_->cacheSizeSpinBox_->setSuffix(" MB");
  impl_->cacheSizeSpinBox_->setSingleStep(512);
  impl_->cacheSizeSpinBox_->setMinimumSize(160, 28);
  cacheSizeLayout->addWidget(impl_->cacheSizeSpinBox_);
  cacheSizeLayout->addStretch();
  cacheLayout->addLayout(cacheSizeLayout);

  impl_->enableDiskCacheCheckBox_ = new QCheckBox("Enable disk cache", this);
  impl_->enableDiskCacheCheckBox_->setAccessibleName(QStringLiteral("Enable disk cache"));
  impl_->enableDiskCacheCheckBox_->setAccessibleDescription(QStringLiteral("Store preview cache on disk"));
  impl_->enableDiskCacheCheckBox_->setChecked(false);
  cacheLayout->addWidget(impl_->enableDiskCacheCheckBox_);

  mainLayout->addLayout(cacheLayout);
  mainLayout->addWidget(makePreviewDivider(this));

  auto *thumbnailLayout = new QVBoxLayout();
  thumbnailLayout->setSpacing(10);
  thumbnailLayout->addWidget(makePreviewSectionHeading(QStringLiteral("Thumbnail Generation"), this));

  impl_->generateThumbnailsCheckBox_ =
      new QCheckBox("Generate thumbnails for media files", this);
  impl_->generateThumbnailsCheckBox_->setAccessibleName(QStringLiteral("Generate media thumbnails"));
  impl_->generateThumbnailsCheckBox_->setAccessibleDescription(QStringLiteral("Generate thumbnails for imported media files"));
  impl_->generateThumbnailsCheckBox_->setChecked(true);
  thumbnailLayout->addWidget(impl_->generateThumbnailsCheckBox_);

  auto *thumbQualityLayout = new QHBoxLayout();
  thumbQualityLayout->addWidget(makePreviewFieldLabel(QStringLiteral("Thumbnail Quality"), this));
  impl_->thumbnailQualityCombo_ = new QComboBox(this);
  impl_->thumbnailQualityCombo_->setAccessibleName(QStringLiteral("Thumbnail quality"));
  impl_->thumbnailQualityCombo_->setAccessibleDescription(QStringLiteral("Choose the quality of generated media thumbnails"));
  impl_->thumbnailQualityCombo_->addItems({"Low", "Medium", "High"});
  impl_->thumbnailQualityCombo_->setCurrentText("Medium");
  impl_->thumbnailQualityCombo_->setMinimumSize(220, 28);
  thumbQualityLayout->addWidget(impl_->thumbnailQualityCombo_);
  thumbQualityLayout->addStretch();
  thumbnailLayout->addLayout(thumbQualityLayout);

  mainLayout->addLayout(thumbnailLayout);
  mainLayout->addWidget(makePreviewDivider(this));

  auto *gpuLayout = new QVBoxLayout();
  gpuLayout->setSpacing(10);
  gpuLayout->addWidget(makePreviewSectionHeading(QStringLiteral("GPU Acceleration"), this));

  impl_->enableGPUCheckBox_ = new QCheckBox("Enable GPU acceleration", this);
  impl_->enableGPUCheckBox_->setAccessibleName(QStringLiteral("Enable GPU acceleration"));
  impl_->enableGPUCheckBox_->setAccessibleDescription(QStringLiteral("Use GPU acceleration for preview processing"));
  impl_->enableGPUCheckBox_->setChecked(true);
  gpuLayout->addWidget(impl_->enableGPUCheckBox_);

  auto *gpuDeviceLayout = new QHBoxLayout();
  gpuDeviceLayout->addWidget(makePreviewFieldLabel(QStringLiteral("GPU Device"), this));
  impl_->gpuDeviceCombo_ = new QComboBox(this);
  impl_->gpuDeviceCombo_->setAccessibleName(QStringLiteral("GPU device"));
  impl_->gpuDeviceCombo_->setAccessibleDescription(QStringLiteral("Choose the GPU used for preview processing"));
  impl_->gpuDeviceCombo_->addItems(
      {"Auto (Best Available)", "NVIDIA GPU", "AMD GPU", "Intel GPU"});
  impl_->gpuDeviceCombo_->setCurrentText("Auto (Best Available)");
  impl_->gpuDeviceCombo_->setMinimumSize(260, 28);
  gpuDeviceLayout->addWidget(impl_->gpuDeviceCombo_);
  gpuDeviceLayout->addStretch();
  gpuLayout->addLayout(gpuDeviceLayout);

  mainLayout->addLayout(gpuLayout);

  mainLayout->addStretch();
}

PreviewSettingPage::~PreviewSettingPage() { delete impl_; }

namespace {
static QString frameRateLabelFor(double fps) {
  struct Pair {
    double value;
    const char *label;
  };
  static const Pair presets[] = {
      {23.976, "23.976 fps"}, {24.0, "24 fps"},   {25.0, "25 fps"},
      {29.97, "29.97 fps"},   {30.0, "30 fps"},   {50.0, "50 fps"},
      {59.94, "59.94 fps"},   {60.0, "60 fps"}};
  for (const auto &preset : presets) {
    if (std::abs(preset.value - fps) < 0.001) {
      return QString::fromLatin1(preset.label);
    }
  }
  return QStringLiteral("%1 fps").arg(fps, 0, 'f', 3);
}

static double frameRateValueForLabel(const QString &label, double fallback) {
  QString trimmed = label.trimmed().toLower();
  struct Pair {
    double value;
    const char *label;
  };
  static const Pair presets[] = {
      {23.976, "23.976 fps"}, {24.0, "24 fps"},   {25.0, "25 fps"},
      {29.97, "29.97 fps"},   {30.0, "30 fps"},   {50.0, "50 fps"},
      {59.94, "59.94 fps"},   {60.0, "60 fps"}};
  for (const auto &preset : presets) {
    if (trimmed == QString::fromLatin1(preset.label).toLower()) {
      return preset.value;
    }
  }
  bool ok = false;
  const double parsed = trimmed.remove(QStringLiteral("fps")).trimmed().toDouble(&ok);
  return ok ? parsed : fallback;
}

static QString workspaceModeValueForLabel(const QString &label,
                                          const QString &fallback) {
  const QString normalized = label.trimmed();
  if (!normalized.isEmpty()) {
    return Artifact::workspaceModeInfoForText(normalized).label;
  }
  return Artifact::workspaceModeInfoForText(fallback).label;
}

static void setButtonColor(QPushButton *button, const QColor &color) {
  if (!button) {
    return;
  }
  QPalette pal = button->palette();
  pal.setColor(QPalette::Button, color);
  const QColor text =
      color.lightnessF() < 0.45f ? QColor(Qt::white) : QColor(Qt::black);
  pal.setColor(QPalette::ButtonText, text);
  button->setPalette(pal);
  button->setAutoFillBackground(true);
  button->setText(color.name(QColor::HexArgb));
}
} // namespace

// ProjectDefaultsSettingPage Implementation
class ProjectDefaultsSettingPage::Impl {
public:
  Impl();
  ~Impl();

  QSpinBox *widthSpinBox_;
  QSpinBox *heightSpinBox_;
  QComboBox *frameRateCombo_;
  QComboBox *workspaceModeCombo_;
  QComboBox *projectWorkingSpaceCombo_;
  QPushButton *backgroundColorButton_;
  QColor backgroundColor_;
};

ProjectDefaultsSettingPage::Impl::Impl() {}

ProjectDefaultsSettingPage::Impl::~Impl() {}

ProjectDefaultsSettingPage::ProjectDefaultsSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Project default settings"));
  setAccessibleDescription(QStringLiteral("Configure default composition size, frame rate, workspace, and background color"));
  auto *mainLayout = new QVBoxLayout(this);

  auto *group = new QGroupBox("Project Defaults", this);
  auto *groupLayout = new QVBoxLayout(group);

  auto *sizeLayout = new QHBoxLayout();
  sizeLayout->addWidget(new QLabel("Default Composition Size:", this));
  impl_->widthSpinBox_ = new QSpinBox(this);
  impl_->widthSpinBox_->setAccessibleName(QStringLiteral("Default composition width"));
  impl_->widthSpinBox_->setAccessibleDescription(QStringLiteral("Default composition width in pixels"));
  impl_->widthSpinBox_->setRange(1, 16384);
  impl_->widthSpinBox_->setSuffix(" px");
  impl_->widthSpinBox_->setValue(1920);
  sizeLayout->addWidget(impl_->widthSpinBox_);
  sizeLayout->addWidget(new QLabel("x", this));
  impl_->heightSpinBox_ = new QSpinBox(this);
  impl_->heightSpinBox_->setAccessibleName(QStringLiteral("Default composition height"));
  impl_->heightSpinBox_->setAccessibleDescription(QStringLiteral("Default composition height in pixels"));
  impl_->heightSpinBox_->setRange(1, 16384);
  impl_->heightSpinBox_->setSuffix(" px");
  impl_->heightSpinBox_->setValue(1080);
  sizeLayout->addWidget(impl_->heightSpinBox_);
  sizeLayout->addStretch();
  groupLayout->addLayout(sizeLayout);

  auto *fpsLayout = new QHBoxLayout();
  fpsLayout->addWidget(new QLabel("Default Frame Rate:", this));
  impl_->frameRateCombo_ = new QComboBox(this);
  impl_->frameRateCombo_->setAccessibleName(QStringLiteral("Default composition frame rate"));
  impl_->frameRateCombo_->setAccessibleDescription(QStringLiteral("Default frame rate for new compositions"));
  impl_->frameRateCombo_->addItem("23.976 fps", 23.976);
  impl_->frameRateCombo_->addItem("24 fps", 24.0);
  impl_->frameRateCombo_->addItem("25 fps", 25.0);
  impl_->frameRateCombo_->addItem("29.97 fps", 29.97);
  impl_->frameRateCombo_->addItem("30 fps", 30.0);
  impl_->frameRateCombo_->addItem("50 fps", 50.0);
  impl_->frameRateCombo_->addItem("59.94 fps", 59.94);
  impl_->frameRateCombo_->addItem("60 fps", 60.0);
  fpsLayout->addWidget(impl_->frameRateCombo_);
  fpsLayout->addStretch();
  groupLayout->addLayout(fpsLayout);

  auto *workspaceLayout = new QHBoxLayout();
  workspaceLayout->addWidget(new QLabel("Default Workspace:", this));
  impl_->workspaceModeCombo_ = new QComboBox(this);
  impl_->workspaceModeCombo_->setAccessibleName(QStringLiteral("Default workspace"));
  impl_->workspaceModeCombo_->setAccessibleDescription(QStringLiteral("Initial workspace mode for new projects"));
  for (const auto &info : Artifact::workspaceModeInfos()) {
    impl_->workspaceModeCombo_->addItem(info.label);
  }
  workspaceLayout->addWidget(impl_->workspaceModeCombo_);
  workspaceLayout->addStretch();
  groupLayout->addLayout(workspaceLayout);

  auto *bgLayout = new QHBoxLayout();
  bgLayout->addWidget(new QLabel("Default Composition Background Color:", this));
  impl_->backgroundColorButton_ = new QPushButton(this);
  impl_->backgroundColorButton_->setAccessibleName(QStringLiteral("Default composition background color"));
  impl_->backgroundColorButton_->setAccessibleDescription(QStringLiteral("Choose the default background color for new compositions"));
  bgLayout->addWidget(impl_->backgroundColorButton_);
  bgLayout->addStretch();
  groupLayout->addLayout(bgLayout);

  // Project Color: default working color space for new compositions.
  // Items are index-aligned with ArtifactCore::ColorSpace enum order.
  auto *workingSpaceLayout = new QHBoxLayout();
  workingSpaceLayout->addWidget(new QLabel("Default Working Color Space:", this));
  impl_->projectWorkingSpaceCombo_ = new QComboBox(this);
  impl_->projectWorkingSpaceCombo_->setAccessibleName(
      QStringLiteral("Project working color space"));
  impl_->projectWorkingSpaceCombo_->setAccessibleDescription(
      QStringLiteral("Default working color space for new compositions"));
  impl_->projectWorkingSpaceCombo_->addItems(
      {QStringLiteral("Linear"), QStringLiteral("sRGB"),
       QStringLiteral("Rec.709"), QStringLiteral("Rec.2020"),
       QStringLiteral("DCI-P3"), QStringLiteral("ACEScg"),
       QStringLiteral("ACEScct")});
  workingSpaceLayout->addWidget(impl_->projectWorkingSpaceCombo_);
  workingSpaceLayout->addStretch();
  groupLayout->addLayout(workingSpaceLayout);

  mainLayout->addWidget(group);
  mainLayout->addStretch();

  QObject::connect(impl_->backgroundColorButton_, &QPushButton::clicked, this,
                   [this]() {
                     ArtifactWidgets::FloatColorPicker picker(this);
                     picker.setWindowTitle(
                         QStringLiteral("Select Default Composition Background Color"));
                     picker.setInitialColor(ArtifactCore::FloatColor(
                         impl_->backgroundColor_.redF(),
                         impl_->backgroundColor_.greenF(),
                         impl_->backgroundColor_.blueF(),
                         impl_->backgroundColor_.alphaF()));
                     Artifact::configureFloatColorPicker(&picker, Artifact::ColorSelectionPurpose::Edit);
                     if (picker.exec() != QDialog::Accepted) {
                       return;
                     }
                     const ArtifactCore::FloatColor picked = picker.getColor();
                     const QColor color = QColor::fromRgbF(
                         picked.r(), picked.g(), picked.b(), picked.a());
                     if (!color.isValid()) {
                       return;
                     }
                     impl_->backgroundColor_ = color;
                     setButtonColor(impl_->backgroundColorButton_, color);
                   });

  loadSettings();
}

void ProjectDefaultsSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  impl_->widthSpinBox_->setValue(settings->projectDefaultCompositionWidth());
  impl_->heightSpinBox_->setValue(settings->projectDefaultCompositionHeight());
  impl_->frameRateCombo_->setCurrentText(
      frameRateLabelFor(settings->projectDefaultCompositionFrameRate()));
  const auto modeInfo =
      Artifact::workspaceModeInfoForText(settings->projectDefaultWorkspaceModeText());
  impl_->workspaceModeCombo_->setCurrentText(modeInfo.label);
  impl_->backgroundColor_ =
      QColor(settings->projectDefaultCompositionBackgroundColor());
  if (!impl_->backgroundColor_.isValid()) {
    impl_->backgroundColor_ = QColor(0, 0, 0);
  }
  setButtonColor(impl_->backgroundColorButton_, impl_->backgroundColor_);
  impl_->projectWorkingSpaceCombo_->setCurrentIndex(
      qBound(0, settings->projectWorkingColorSpaceIndex(), 6));
}

void ProjectDefaultsSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  settings->setProjectDefaultCompositionWidth(impl_->widthSpinBox_->value());
  settings->setProjectDefaultCompositionHeight(impl_->heightSpinBox_->value());
  settings->setProjectDefaultCompositionFrameRate(frameRateValueForLabel(
      impl_->frameRateCombo_->currentText(),
      settings->projectDefaultCompositionFrameRate()));
  settings->setProjectDefaultWorkspaceModeText(workspaceModeValueForLabel(
      impl_->workspaceModeCombo_->currentText(),
      settings->projectDefaultWorkspaceModeText()));
  settings->setProjectDefaultCompositionBackgroundColor(
      impl_->backgroundColor_.name(QColor::HexArgb));
  settings->setProjectWorkingColorSpaceIndex(
      impl_->projectWorkingSpaceCombo_->currentIndex());
}

QList<SettingItemInfo> ProjectDefaultsSettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  if (!impl_) {
    return items;
  }

    items.push_back({"Default Composition Size",
                     "Default width and height for new compositions",
                   "Project Defaults", impl_->widthSpinBox_, "ProjectDefaults/CompositionWidth"});
  items.push_back({"Default Frame Rate",
                   "Default frame rate for new compositions",
                   "Project Defaults", impl_->frameRateCombo_, "ProjectDefaults/CompositionFrameRate"});
  items.push_back({"Default Workspace",
                   "Initial workspace mode used for new projects",
                   "Project Defaults", impl_->workspaceModeCombo_, "ProjectDefaults/WorkspaceMode"});
  items.push_back({"Default Background Color",
                   "Default background color for new compositions only",
                   "Project Defaults", impl_->backgroundColorButton_, "ProjectDefaults/CompositionBackgroundColor"});
  items.push_back({"Project Working Color Space",
                   "Default working color space for new compositions",
                   "Project Defaults", impl_->projectWorkingSpaceCombo_, "Project/WorkingColorSpaceIndex"});
  return items;
}

ProjectDefaultsSettingPage::~ProjectDefaultsSettingPage() { delete impl_; }

// CompositionSettingPage Implementation
class CompositionSettingPage::Impl {
public:
  Impl();
  ~Impl();

  QCheckBox *showGizmoDuringDragCheckBox_;
};

CompositionSettingPage::Impl::Impl()
    : showGizmoDuringDragCheckBox_(nullptr) {}

CompositionSettingPage::Impl::~Impl() {}

CompositionSettingPage::CompositionSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Composition view settings"));
  setAccessibleDescription(QStringLiteral("Configure composition viewport interaction behavior"));
  auto *mainLayout = new QVBoxLayout(this);

  auto *group = new QGroupBox("Composition View", this);
  auto *groupLayout = new QVBoxLayout(group);

  impl_->showGizmoDuringDragCheckBox_ = new QCheckBox(
      "Show transform gizmo while dragging", this);
  impl_->showGizmoDuringDragCheckBox_->setAccessibleName(QStringLiteral("Show transform gizmo while dragging"));
  impl_->showGizmoDuringDragCheckBox_->setAccessibleDescription(QStringLiteral("Display the transform gizmo during drag operations in the composition view"));
  groupLayout->addWidget(impl_->showGizmoDuringDragCheckBox_);

  mainLayout->addWidget(group);
  mainLayout->addStretch();

  loadSettings();
}

void CompositionSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  impl_->showGizmoDuringDragCheckBox_->setChecked(
      settings->compositionShowGizmoDuringDrag());
}

void CompositionSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  settings->setCompositionShowGizmoDuringDrag(
      impl_->showGizmoDuringDragCheckBox_->isChecked());
}

QList<SettingItemInfo> CompositionSettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  if (!impl_) {
    return items;
  }
  items.push_back({"Show transform gizmo while dragging",
                   "Keep the transform gizmo visible while moving layers",
                   "Composition View", impl_->showGizmoDuringDragCheckBox_});
  return items;
}

CompositionSettingPage::~CompositionSettingPage() { delete impl_; }

LabelColorSettingWidget::LabelColorSettingWidget(const QString &labelname,
                                                 const QColor &color,
                                                 QWidget *parent /*= NULL*/) {}

LabelColorSettingWidget::~LabelColorSettingWidget() {}

// MemoryAndCpuSettingPage Implementation
class MemoryAndCpuSettingPage::Impl {
public:
  Impl()
      : memoryUsageBar_(nullptr), memoryLabel_(nullptr), cpuUsageBar_(nullptr),
        cpuLabel_(nullptr), workerThreadsSpinBox_(nullptr),
        undoHistorySpinBox_(nullptr), undoMemorySpinBox_(nullptr),
        autoTuneButton_(nullptr), clearCacheButton_(nullptr),
        updateTimer_(nullptr), prevProcessTimeMs_(0), prevTickMs_(0),
        processorCount_(1) {}
  ~Impl() {}

  QProgressBar *memoryUsageBar_;
  QLabel *memoryLabel_;
  QProgressBar *cpuUsageBar_;
  QLabel *cpuLabel_;
  QSpinBox *workerThreadsSpinBox_;
  QSpinBox *undoHistorySpinBox_;
  QSpinBox *undoMemorySpinBox_;
  QPushButton *autoTuneButton_;
  QPushButton *clearCacheButton_;
  QTimer *updateTimer_;

  // for CPU calculation (Windows)
  unsigned long long prevProcessTimeMs_;
  unsigned long long prevTickMs_;
  int processorCount_;

  struct CacheClearStats {
    int removedFiles = 0;
    int removedDirectories = 0;
    int failedPaths = 0;
  };

  void initializeProcessorCount() {
#ifdef Q_OS_WIN
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);
    processorCount_ = (int)sysInfo.dwNumberOfProcessors;
    if (processorCount_ < 1)
      processorCount_ = 1;
#else
    processorCount_ = QThread::idealThreadCount();
    if (processorCount_ < 1)
      processorCount_ = 1;
#endif
  }

  unsigned long long fileTimeToMs(const FILETIME &ft) {
    unsigned long long high = (unsigned long long)ft.dwHighDateTime;
    unsigned long long low = (unsigned long long)ft.dwLowDateTime;
    unsigned long long val100ns = (high << 32) | low; // 100-ns intervals
    return val100ns / 10000ULL;                       // to ms
  }

  void updateStats(QWidget *parent) {
#ifdef Q_OS_WIN
    // Memory (system)
    MEMORYSTATUSEX memx;
    memx.dwLength = sizeof(memx);
    GlobalMemoryStatusEx(&memx);
    unsigned long long totalPhys = memx.ullTotalPhys;
    unsigned long long availPhys = memx.ullAvailPhys;
    unsigned long long usedPhys = totalPhys - availPhys;
    int memPercent = 0;
    if (totalPhys > 0)
      memPercent = int((usedPhys * 100ULL) / totalPhys);

    if (memoryUsageBar_)
      memoryUsageBar_->setValue(memPercent);
    if (memoryLabel_)
      memoryLabel_->setText(
          QStringLiteral("%1 / %2 (%3)")
              .arg(ArtifactCore::LocaleFormatting::formatFileSize(
                  static_cast<qint64>(usedPhys)))
              .arg(ArtifactCore::LocaleFormatting::formatFileSize(
                  static_cast<qint64>(totalPhys)))
              .arg(ArtifactCore::LocaleFormatting::formatPercentage(
                  memPercent / 100.0, 0)));

    // CPU (process percentage)
    FILETIME ftCreation, ftExit, ftKernel, ftUser;
    if (GetProcessTimes(GetCurrentProcess(), &ftCreation, &ftExit, &ftKernel,
                        &ftUser)) {
      unsigned long long procMs = fileTimeToMs(ftKernel) + fileTimeToMs(ftUser);
      unsigned long long curTick = GetTickCount64();

      if (prevTickMs_ == 0) {
        prevTickMs_ = curTick;
        prevProcessTimeMs_ = procMs;
      }

      unsigned long long deltaProc = procMs - prevProcessTimeMs_;
      unsigned long long deltaTime = curTick - prevTickMs_;

      double cpuPercent = 0.0;
      if (deltaTime > 0) {
        cpuPercent = (double)deltaProc / (double)deltaTime /
                     (double)processorCount_ * 100.0;
        if (cpuPercent < 0.0)
          cpuPercent = 0.0;
        if (cpuPercent > 100.0)
          cpuPercent = 100.0 * processorCount_; // clamp high but allow
                                                // multi-core >100 theoretical
      }

      int cpuInt = int(cpuPercent);
      if (cpuUsageBar_)
        cpuUsageBar_->setValue(qBound(0, cpuInt, 100));
      if (cpuLabel_)
        cpuLabel_->setText(
            QStringLiteral("%1 (process)")
                .arg(ArtifactCore::LocaleFormatting::formatPercentage(
                    cpuPercent / 100.0, 1)));

      prevProcessTimeMs_ = procMs;
      prevTickMs_ = curTick;
    }
#else
    Q_UNUSED(parent);
    // Non-Windows platforms: show placeholders
    if (memoryUsageBar_)
      memoryUsageBar_->setValue(0);
    if (memoryLabel_)
      memoryLabel_->setText("N/A");
    if (cpuUsageBar_)
      cpuUsageBar_->setValue(0);
    if (cpuLabel_)
      cpuLabel_->setText("N/A");
#endif
  }

  void clearPathRecursive(const QString &path, CacheClearStats &stats) {
    QFileInfo info(path);
    if (!info.exists()) {
      return;
    }

    if (info.isDir()) {
      QDir dir(path);
      const QFileInfoList entries =
          dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
      for (const QFileInfo &entry : entries) {
        clearPathRecursive(entry.absoluteFilePath(), stats);
      }
      QDir parentDir = info.dir();
      if (parentDir.rmdir(info.fileName())) {
        ++stats.removedDirectories;
      } else {
        ++stats.failedPaths;
      }
      return;
    }

    if (QFile::remove(path)) {
      ++stats.removedFiles;
    } else {
      ++stats.failedPaths;
    }
  }

  CacheClearStats clearAppCaches() {
    CacheClearStats stats;
    const QString appDataDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appDataDir.isEmpty()) {
      return stats;
    }

    const QStringList cacheTargets = {
        QDir(appDataDir).filePath(QStringLiteral("ProxyCache")),
        QDir(appDataDir).filePath(QStringLiteral("Recovery")),
        QDir(appDataDir)
            .filePath(QStringLiteral("RecoveredProject.artifact.json"))};

    for (const QString &target : cacheTargets) {
      clearPathRecursive(target, stats);
    }

    return stats;
  }
};

MemoryAndCpuSettingPage::MemoryAndCpuSettingPage(QWidget *parent /*= nullptr*/)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Memory and performance settings"));
  setAccessibleDescription(QStringLiteral("Monitor resource usage and configure worker thread performance"));
  impl_->initializeProcessorCount();

  auto *mainLayout = new QVBoxLayout(this);

  auto *statsGroup = new QGroupBox("Memory & CPU", this);
  auto *statsLayout = new QVBoxLayout(statsGroup);

  // Memory
  auto *memLayout = new QHBoxLayout();
  memLayout->addWidget(new QLabel("System Memory Usage:", this));
  impl_->memoryUsageBar_ = new QProgressBar(this);
  impl_->memoryUsageBar_->setAccessibleName(QStringLiteral("System memory usage"));
  impl_->memoryUsageBar_->setAccessibleDescription(QStringLiteral("Current system memory usage percentage"));
  impl_->memoryUsageBar_->setRange(0, 100);
  impl_->memoryUsageBar_->setValue(0);
  impl_->memoryUsageBar_->setTextVisible(false);
  memLayout->addWidget(impl_->memoryUsageBar_);
  impl_->memoryLabel_ = new QLabel("", this);
  memLayout->addWidget(impl_->memoryLabel_);
  statsLayout->addLayout(memLayout);

  // CPU
  auto *cpuLayout = new QHBoxLayout();
  cpuLayout->addWidget(new QLabel("CPU Usage:", this));
  impl_->cpuUsageBar_ = new QProgressBar(this);
  impl_->cpuUsageBar_->setAccessibleName(QStringLiteral("CPU usage"));
  impl_->cpuUsageBar_->setAccessibleDescription(QStringLiteral("Current processor usage percentage"));
  impl_->cpuUsageBar_->setRange(0, 100);
  impl_->cpuUsageBar_->setValue(0);
  impl_->cpuUsageBar_->setTextVisible(false);
  cpuLayout->addWidget(impl_->cpuUsageBar_);
  impl_->cpuLabel_ = new QLabel("", this);
  cpuLayout->addWidget(impl_->cpuLabel_);
  statsLayout->addLayout(cpuLayout);

  mainLayout->addWidget(statsGroup);

  // Performance tuning
  auto *perfGroup = new QGroupBox("Performance Tuning", this);
  auto *perfLayout = new QVBoxLayout(perfGroup);

  auto *threadLayout = new QHBoxLayout();
  threadLayout->addWidget(new QLabel("Worker Threads:", this));
  impl_->workerThreadsSpinBox_ = new QSpinBox(this);
  impl_->workerThreadsSpinBox_->setAccessibleName(QStringLiteral("Worker threads"));
  impl_->workerThreadsSpinBox_->setAccessibleDescription(QStringLiteral("Number of worker threads used for rendering"));
  impl_->workerThreadsSpinBox_->setRange(1, qMax(1, impl_->processorCount_));
  impl_->workerThreadsSpinBox_->setValue(qMax(1, impl_->processorCount_ - 1));
  threadLayout->addWidget(impl_->workerThreadsSpinBox_);
  impl_->autoTuneButton_ = new QPushButton("Auto-tune", this);
  impl_->autoTuneButton_->setAccessibleName(QStringLiteral("Auto-tune worker threads"));
  impl_->autoTuneButton_->setAccessibleDescription(QStringLiteral("Set the recommended worker thread count"));
  threadLayout->addWidget(impl_->autoTuneButton_);
  threadLayout->addStretch();
  perfLayout->addLayout(threadLayout);

  auto *undoHistoryLayout = new QHBoxLayout();
  undoHistoryLayout->addWidget(new QLabel("Undo History Entries:", this));
  impl_->undoHistorySpinBox_ = new QSpinBox(this);
  impl_->undoHistorySpinBox_->setAccessibleName(QStringLiteral("Undo history entries"));
  impl_->undoHistorySpinBox_->setAccessibleDescription(QStringLiteral("Maximum number of undo entries retained"));
  impl_->undoHistorySpinBox_->setRange(1, 10000);
  impl_->undoHistorySpinBox_->setValue(100);
  undoHistoryLayout->addWidget(impl_->undoHistorySpinBox_);
  undoHistoryLayout->addStretch();
  perfLayout->addLayout(undoHistoryLayout);

  auto *undoMemoryLayout = new QHBoxLayout();
  undoMemoryLayout->addWidget(new QLabel("Undo Memory (MB):", this));
  impl_->undoMemorySpinBox_ = new QSpinBox(this);
  impl_->undoMemorySpinBox_->setAccessibleName(QStringLiteral("Undo memory limit"));
  impl_->undoMemorySpinBox_->setAccessibleDescription(QStringLiteral("Maximum memory used by undo history in megabytes"));
  impl_->undoMemorySpinBox_->setRange(16, 8192);
  impl_->undoMemorySpinBox_->setValue(256);
  undoMemoryLayout->addWidget(impl_->undoMemorySpinBox_);
  undoMemoryLayout->addStretch();
  perfLayout->addLayout(undoMemoryLayout);

  impl_->clearCacheButton_ = new QPushButton("Clear Cache", this);
  impl_->clearCacheButton_->setAccessibleName(QStringLiteral("Clear application cache"));
  impl_->clearCacheButton_->setAccessibleDescription(QStringLiteral("Remove generated proxy and recovery cache files"));
  perfLayout->addWidget(impl_->clearCacheButton_);

  mainLayout->addWidget(perfGroup);

  mainLayout->addStretch();

  // Timer for live updates
  impl_->updateTimer_ = new QTimer(this);
  connect(impl_->updateTimer_, &QTimer::timeout, this,
          [this]() { impl_->updateStats(this); });
  impl_->updateTimer_->start(1000);

  // Auto-tune handler
  connect(impl_->autoTuneButton_, &QPushButton::clicked, this, [this]() {
    int recommended = qMax(1, impl_->processorCount_ - 1);
    impl_->workerThreadsSpinBox_->setValue(recommended);
  });

  // Clear cache handler
  connect(impl_->clearCacheButton_, &QPushButton::clicked, this, [this]() {
    if (!Artifact::ArtifactMessageBox::confirmDelete(
            this, QStringLiteral("Clear Cache"),
            QStringLiteral(
                "Remove generated proxy and recovery cache files?"))) {
      return;
    }

    const Impl::CacheClearStats stats = impl_->clearAppCaches();
    const QString summary =
        QStringLiteral("Removed %1 file(s), %2 folder(s).%3")
            .arg(stats.removedFiles)
            .arg(stats.removedDirectories)
            .arg(stats.failedPaths > 0
                     ? QStringLiteral("\nFailed to remove %1 path(s).")
                           .arg(stats.failedPaths)
                     : QString());
    QMessageBox::information(this, QStringLiteral("Clear Cache"), summary);
  });

  loadSettings();
}

void MemoryAndCpuSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  int count = settings->renderThreadCount();
  if (count <= 0) {
    impl_->workerThreadsSpinBox_->setValue(qMax(1, impl_->processorCount_ - 1));
  } else {
    impl_->workerThreadsSpinBox_->setValue(count);
  }
  impl_->undoHistorySpinBox_->setValue(
      qBound(1, settings->undoHistoryLimit(), 10000));
  impl_->undoMemorySpinBox_->setValue(
      qBound(16, settings->undoMemoryLimitMB(), 8192));
}

void MemoryAndCpuSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  settings->setRenderThreadCount(impl_->workerThreadsSpinBox_->value());
  settings->setUndoHistoryLimit(impl_->undoHistorySpinBox_->value());
  settings->setUndoMemoryLimitMB(impl_->undoMemorySpinBox_->value());
  if (auto *undoManager = Artifact::UndoManager::instance()) {
    Artifact::UndoManager::UndoBudget budget = undoManager->budget();
    budget.maxEntryCount =
        static_cast<size_t>(qMax(1, impl_->undoHistorySpinBox_->value()));
    budget.maxMemoryBytes =
        static_cast<size_t>(qMax(1, impl_->undoMemorySpinBox_->value())) *
        1024u * 1024u;
    undoManager->setBudget(budget);
  }
}

QList<SettingItemInfo> MemoryAndCpuSettingPage::searchableItems() const {
  if (!impl_) return {};
  QList<SettingItemInfo> items;
  items.push_back({QStringLiteral("Render worker threads"),
                   QStringLiteral("Number of worker threads used for rendering"),
                   QStringLiteral("Memory & Performance"),
                   impl_->workerThreadsSpinBox_, "Render/ThreadCount"});
  if (impl_->undoHistorySpinBox_) {
    items.push_back({QStringLiteral("Undo history entries"),
                     QStringLiteral("Maximum number of undo entries retained"),
                     QStringLiteral("Memory & Performance"),
                     impl_->undoHistorySpinBox_, "Undo/HistoryLimit"});
  }
  if (impl_->undoMemorySpinBox_) {
    items.push_back({QStringLiteral("Undo memory limit"),
                     QStringLiteral("Maximum memory used by undo history in megabytes"),
                     QStringLiteral("Memory & Performance"),
                     impl_->undoMemorySpinBox_, "Undo/MemoryLimitMB"});
  }
  return items;
}

MemoryAndCpuSettingPage::~MemoryAndCpuSettingPage() {
  if (impl_) {
    if (impl_->updateTimer_)
      impl_->updateTimer_->stop();
    delete impl_;
    impl_ = nullptr;
  }
}

void ImportSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  impl_->defaultFrameRateCombo_->setCurrentText(settings->importDefaultFrameRateText());
  impl_->colorSpaceCombo_->setCurrentText(settings->importColorSpaceText());
  impl_->audioSampleRateCombo_->setCurrentText(settings->importAudioSampleRateText());
  impl_->autoDetectAlphaCheckBox_->setChecked(settings->importAutoDetectAlpha());
  impl_->interpretFootageCheckBox_->setChecked(settings->importInterpretFootage());
  impl_->fieldOrderCombo_->setCurrentText(settings->importFieldOrderText());
  impl_->stillDurationSpinBox_->setValue(settings->importStillImageDurationSeconds());
  impl_->createCompositionCheckBox_->setChecked(settings->importCreateCompositionOnImport());
}

void ImportSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  settings->setImportDefaultFrameRateText(impl_->defaultFrameRateCombo_->currentText());
  settings->setImportColorSpaceText(impl_->colorSpaceCombo_->currentText());
  settings->setImportAudioSampleRateText(impl_->audioSampleRateCombo_->currentText());
  settings->setImportAutoDetectAlpha(impl_->autoDetectAlphaCheckBox_->isChecked());
  settings->setImportInterpretFootage(impl_->interpretFootageCheckBox_->isChecked());
  settings->setImportFieldOrderText(impl_->fieldOrderCombo_->currentText());
  settings->setImportStillImageDurationSeconds(impl_->stillDurationSpinBox_->value());
  settings->setImportCreateCompositionOnImport(impl_->createCompositionCheckBox_->isChecked());
}
QList<SettingItemInfo> ImportSettingPage::searchableItems() const {
  if (!impl_) return {};
  return {
      {QStringLiteral("Default frame rate"), QStringLiteral("Frame rate used for imported footage"), QStringLiteral("Import"), impl_->defaultFrameRateCombo_, "Import/DefaultFrameRateText"},
      {QStringLiteral("Import color space"), QStringLiteral("Color space assigned to imported media"), QStringLiteral("Import"), impl_->colorSpaceCombo_, "Import/ColorSpaceText"},
      {QStringLiteral("Audio sample rate"), QStringLiteral("Sample rate used for imported audio"), QStringLiteral("Import"), impl_->audioSampleRateCombo_, "Import/AudioSampleRateText"},
      {QStringLiteral("Detect alpha automatically"), QStringLiteral("Detect transparency in imported images"), QStringLiteral("Import"), impl_->autoDetectAlphaCheckBox_, "Import/AutoDetectAlpha"},
      {QStringLiteral("Interpret footage"), QStringLiteral("Apply footage interpretation during import"), QStringLiteral("Import"), impl_->interpretFootageCheckBox_, "Import/InterpretFootage"},
      {QStringLiteral("Field order"), QStringLiteral("Field order for imported footage"), QStringLiteral("Import"), impl_->fieldOrderCombo_, "Import/FieldOrderText"},
      {QStringLiteral("Still image duration"), QStringLiteral("Default duration for imported still images"), QStringLiteral("Import"), impl_->stillDurationSpinBox_, "Import/StillImageDurationSeconds"},
      {QStringLiteral("Create composition on import"), QStringLiteral("Create a composition when importing media"), QStringLiteral("Import"), impl_->createCompositionCheckBox_, "Import/CreateCompositionOnImport"},
  };
}
void PreviewSettingPage::loadSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  impl_->previewQualityCombo_->setCurrentText(settings->previewQualityText());
  impl_->previewResolutionSlider_->setValue(settings->previewResolutionPercent());
  impl_->enableCacheCheckBox_->setChecked(settings->previewEnableRamCache());
  impl_->cacheSizeSpinBox_->setValue(settings->previewCacheSizeMB());
  impl_->enableDiskCacheCheckBox_->setChecked(settings->previewEnableDiskCache());
  impl_->generateThumbnailsCheckBox_->setChecked(settings->previewGenerateThumbnails());
  impl_->thumbnailQualityCombo_->setCurrentText(settings->previewThumbnailQualityText());
  impl_->enableGPUCheckBox_->setChecked(settings->previewEnableGpuAcceleration());
  impl_->gpuDeviceCombo_->setCurrentText(settings->previewGpuDeviceText());
  {
    const int aaIndex = impl_->antiAliasingModeCombo_->findData(
        settings->compositionAntiAliasingMode());
    impl_->antiAliasingModeCombo_->setCurrentIndex(aaIndex < 0 ? 1 : aaIndex);
  }
  const int shutterShapeIndex = impl_->shutterShapeCombo_->findData(
      settings->timelineMotionBlurShutterShape());
  impl_->shutterShapeCombo_->setCurrentIndex(shutterShapeIndex < 0
                                                ? 0
                                                : shutterShapeIndex);
  impl_->shutterPlateauSpinBox_->setValue(
      settings->timelineMotionBlurTrapezoidPlateau() * 100.0);
  impl_->shutterAngleSpinBox_->setValue(settings->timelineMotionBlurShutterAngle());
  impl_->shutterPhaseSpinBox_->setValue(settings->timelineMotionBlurShutterPhase());
}

void PreviewSettingPage::saveSettings() {
  auto *settings = ArtifactAppSettings::instance();
  if (!settings || !impl_) {
    return;
  }
  settings->setPreviewQualityText(impl_->previewQualityCombo_->currentText());
  settings->setPreviewResolutionPercent(impl_->previewResolutionSlider_->value());
  settings->setPreviewEnableRamCache(impl_->enableCacheCheckBox_->isChecked());
  settings->setPreviewCacheSizeMB(impl_->cacheSizeSpinBox_->value());
  settings->setPreviewEnableDiskCache(impl_->enableDiskCacheCheckBox_->isChecked());
  settings->setPreviewGenerateThumbnails(impl_->generateThumbnailsCheckBox_->isChecked());
  settings->setPreviewThumbnailQualityText(impl_->thumbnailQualityCombo_->currentText());
  settings->setPreviewEnableGpuAcceleration(impl_->enableGPUCheckBox_->isChecked());
  settings->setPreviewGpuDeviceText(impl_->gpuDeviceCombo_->currentText());
  if (const QVariant aaData = impl_->antiAliasingModeCombo_->currentData(); aaData.isValid()) {
    settings->setCompositionAntiAliasingMode(aaData.toInt());
  }
  if (const QVariant shapeData = impl_->shutterShapeCombo_->currentData();
      shapeData.isValid()) {
    settings->setTimelineMotionBlurShutterShape(shapeData.toInt());
  }
  settings->setTimelineMotionBlurTrapezoidPlateau(
      impl_->shutterPlateauSpinBox_->value() / 100.0);
  settings->setTimelineMotionBlurShutterAngle(impl_->shutterAngleSpinBox_->value());
  settings->setTimelineMotionBlurShutterPhase(impl_->shutterPhaseSpinBox_->value());
}
QList<SettingItemInfo> PreviewSettingPage::searchableItems() const {
  if (!impl_) return {};
  return {
      {QStringLiteral("Preview quality"), QStringLiteral("Quality used for interactive previews"), QStringLiteral("Preview"), impl_->previewQualityCombo_, "Preview/QualityText"},
      {QStringLiteral("Preview resolution"), QStringLiteral("Resolution percentage for previews"), QStringLiteral("Preview"), impl_->previewResolutionSlider_, "Preview/ResolutionPercent"},
      {QStringLiteral("RAM preview cache"), QStringLiteral("Keep preview frames in memory"), QStringLiteral("Preview"), impl_->enableCacheCheckBox_, "Preview/EnableRamCache"},
      {QStringLiteral("Preview cache size"), QStringLiteral("Maximum memory cache size"), QStringLiteral("Preview"), impl_->cacheSizeSpinBox_, "Preview/CacheSizeMB"},
      {QStringLiteral("Disk preview cache"), QStringLiteral("Use a persistent disk cache for previews"), QStringLiteral("Preview"), impl_->enableDiskCacheCheckBox_, "Preview/EnableDiskCache"},
      {QStringLiteral("Generate thumbnails"), QStringLiteral("Generate asset preview thumbnails"), QStringLiteral("Preview"), impl_->generateThumbnailsCheckBox_, "Preview/GenerateThumbnails"},
      {QStringLiteral("Thumbnail quality"), QStringLiteral("Quality used for generated thumbnails"), QStringLiteral("Preview"), impl_->thumbnailQualityCombo_, "Preview/ThumbnailQualityText"},
      {QStringLiteral("GPU acceleration"), QStringLiteral("Use GPU acceleration for previews"), QStringLiteral("Preview"), impl_->enableGPUCheckBox_, "Preview/EnableGpuAcceleration"},
      {QStringLiteral("Anti-aliasing mode"), QStringLiteral("Viewport anti-aliasing mode for 3D content"), QStringLiteral("Preview"), impl_->antiAliasingModeCombo_, "UI/Composition/AntiAliasingMode"},
      {QStringLiteral("Motion blur shutter shape"), QStringLiteral("Temporal sample weight profile used by motion blur"), QStringLiteral("Preview"), impl_->shutterShapeCombo_, "UI/Timeline/MotionBlurShutterShape"},
      {QStringLiteral("Motion blur trapezoid plateau"), QStringLiteral("Full-weight center width of the trapezoid shutter profile"), QStringLiteral("Preview"), impl_->shutterPlateauSpinBox_, "UI/Timeline/MotionBlurTrapezoidPlateau"},
      {QStringLiteral("Motion blur shutter angle"), QStringLiteral("Shutter angle in degrees used by timeline motion blur"), QStringLiteral("Preview"), impl_->shutterAngleSpinBox_, "UI/Timeline/MotionBlurShutterAngle"},
      {QStringLiteral("Motion blur shutter phase"), QStringLiteral("Shutter phase offset in degrees for motion blur samples"), QStringLiteral("Preview"), impl_->shutterPhaseSpinBox_, "UI/Timeline/MotionBlurShutterPhase"},
      {QStringLiteral("GPU device"), QStringLiteral("GPU device selected for preview rendering"), QStringLiteral("Preview"), impl_->gpuDeviceCombo_, "Preview/GpuDeviceText"},
  };
}
class ShortcutSettingPage::Impl {
public:
  Impl();
  ~Impl();

  QVBoxLayout *layout_ = nullptr;
  QLabel *descriptionLabel_ = nullptr;
  QLabel *contextsLabel_ = nullptr;
  QComboBox *profileCombo_ = nullptr;
  QComboBox *contextCombo_ = nullptr;
  QLineEdit *filterEdit_ = nullptr;
  QCheckBox *conflictsOnlyCheckBox_ = nullptr;
  QLabel *conflictLabel_ = nullptr;
  QTreeWidget *contextTree_ = nullptr;
  QTableWidget *table_ = nullptr;
  QPushButton *importPresetButton_ = nullptr;
  QPushButton *exportPresetButton_ = nullptr;
  QPushButton *resetSelectedButton_ = nullptr;
  QPushButton *resetDefaultsButton_ = nullptr;
};

namespace {
QString shortcutContext(ArtifactCore::ShortcutId id) {
  // Context assignment lives in ShortcutBindings (single source of truth).
  return ArtifactCore::ShortcutBindings::instance().shortcutContext(id);
}

QString shortcutCategory(ArtifactCore::ShortcutId id) {
  const QString context = shortcutContext(id);
  if (context == QStringLiteral("Global")) return QStringLiteral("General");
  if (context.contains(QStringLiteral("Timeline"))) return QStringLiteral("Timeline");
  if (context.contains(QStringLiteral("Viewport")) ||
      context.contains(QStringLiteral("Composition"))) return QStringLiteral("Composition");
  if (context.contains(QStringLiteral("Project")) ||
      context.contains(QStringLiteral("Layer"))) return QStringLiteral("Layers & Project");
  if (context.contains(QStringLiteral("Inspector"))) return QStringLiteral("Effects");
  if (context.contains(QStringLiteral("Render"))) return QStringLiteral("Render");
  return QStringLiteral("Tools");
}
}

ShortcutSettingPage::Impl::Impl() = default;
ShortcutSettingPage::Impl::~Impl() = default;

ShortcutSettingPage::ShortcutSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Shortcut settings"));
  setAccessibleDescription(QStringLiteral("Review and manage shortcut bindings for application and workspace commands"));
  impl_->layout_ = new QVBoxLayout(this);
  impl_->layout_->setContentsMargins(12, 12, 12, 12);
  impl_->layout_->setSpacing(10);

  impl_->descriptionLabel_ = new QLabel(this);
  impl_->descriptionLabel_->setWordWrap(true);
  impl_->descriptionLabel_->setText(
      QStringLiteral("Shared shortcut bindings used by timeline, viewport, and app-level commands."));
  impl_->layout_->addWidget(impl_->descriptionLabel_);

  impl_->contextsLabel_ = new QLabel(this);
  impl_->contextsLabel_->setWordWrap(true);
  impl_->contextsLabel_->setText(QStringLiteral(
      "Context priority: Modal > Panel / Viewport > Workspace > Global. "
      "Bindings only conflict inside the same context."));
  impl_->layout_->addWidget(impl_->contextsLabel_);

  auto* controls = new QHBoxLayout;
  impl_->profileCombo_ = new QComboBox(this);
  impl_->profileCombo_->addItems({QStringLiteral("Artifact Studio"),
                                  QStringLiteral("Blender (viewport transform)"),
                                  QStringLiteral("After Effects (current defaults)"),
                                  QStringLiteral("Custom")});
  impl_->profileCombo_->setAccessibleName(QStringLiteral("Keymap preset"));
  impl_->profileCombo_->installEventFilter(this);
  impl_->profileCombo_->view()->viewport()->installEventFilter(this);
  controls->addWidget(impl_->profileCombo_);
  controls->addWidget(impl_->importPresetButton_ = new QPushButton(QStringLiteral("Import Preset"), this));
  controls->addWidget(impl_->exportPresetButton_ = new QPushButton(QStringLiteral("Export Preset"), this));
  impl_->contextCombo_ = new QComboBox(this);
  impl_->contextCombo_->setAccessibleName(QStringLiteral("Shortcut context filter"));
  impl_->contextCombo_->addItem(QStringLiteral("All contexts"));
  impl_->contextCombo_->installEventFilter(this);
  impl_->contextCombo_->view()->viewport()->installEventFilter(this);
  controls->addWidget(impl_->contextCombo_);
  impl_->filterEdit_ = new QLineEdit(this);
  impl_->filterEdit_->setPlaceholderText(QStringLiteral("Search actions or shortcuts"));
  impl_->filterEdit_->setAccessibleName(QStringLiteral("Search shortcuts"));
  impl_->filterEdit_->installEventFilter(this);
  controls->addWidget(impl_->filterEdit_, 1);
  impl_->conflictsOnlyCheckBox_ = new QCheckBox(QStringLiteral("Show conflicts only"), this);
  impl_->conflictsOnlyCheckBox_->setAccessibleName(QStringLiteral("Show shortcut conflicts only"));
  impl_->conflictsOnlyCheckBox_->installEventFilter(this);
  controls->addWidget(impl_->conflictsOnlyCheckBox_);
  impl_->layout_->addLayout(controls);

  impl_->conflictLabel_ = new QLabel(QStringLiteral("No context conflicts"), this);
  impl_->layout_->addWidget(impl_->conflictLabel_);

  impl_->table_ = new QTableWidget(this);
  impl_->table_->setAccessibleName(QStringLiteral("Shortcut bindings table"));
  impl_->table_->setAccessibleDescription(QStringLiteral("Editable shortcut list grouped by category and input context"));
  impl_->table_->setColumnCount(6);
  impl_->table_->setHorizontalHeaderLabels({
      QStringLiteral("Category"),
      QStringLiteral("Context"),
      QStringLiteral("Action"),
      QStringLiteral("Default"),
      QStringLiteral("Current"),
      QStringLiteral("Status"),
  });
  impl_->table_->horizontalHeader()->setStretchLastSection(true);
  impl_->table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  impl_->table_->verticalHeader()->setVisible(false);
  impl_->table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  impl_->table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  impl_->table_->setSelectionMode(QAbstractItemView::SingleSelection);
  auto *content = new QSplitter(Qt::Horizontal, this);
  impl_->contextTree_ = new QTreeWidget(content);
  impl_->contextTree_->setHeaderLabel(QStringLiteral("Contexts"));
  impl_->contextTree_->setAccessibleName(QStringLiteral("Shortcut context tree"));
  impl_->contextTree_->setAccessibleDescription(
      QStringLiteral("Filter shortcut actions by the surface where they are active"));
  impl_->contextTree_->setMinimumWidth(185);
  impl_->contextTree_->installEventFilter(this);
  content->addWidget(impl_->contextTree_);
  content->addWidget(impl_->table_);
  content->setStretchFactor(0, 0);
  content->setStretchFactor(1, 1);
  impl_->layout_->addWidget(content, 1);

  auto *footerLayout = new QHBoxLayout();
  footerLayout->addWidget(impl_->resetSelectedButton_ = new QPushButton(QStringLiteral("Reset Selected"), this));
  footerLayout->addWidget(impl_->resetDefaultsButton_ = new QPushButton(QStringLiteral("Reset to Defaults"), this));
  impl_->importPresetButton_->setAccessibleName(QStringLiteral("Import shortcut preset"));
  impl_->importPresetButton_->setAccessibleDescription(QStringLiteral("Load shortcut bindings from a preset"));
  impl_->exportPresetButton_->setAccessibleName(QStringLiteral("Export shortcut preset"));
  impl_->exportPresetButton_->setAccessibleDescription(QStringLiteral("Save current shortcut bindings as a preset"));
  impl_->resetDefaultsButton_->setAccessibleName(QStringLiteral("Reset shortcuts to defaults"));
  impl_->resetDefaultsButton_->setAccessibleDescription(QStringLiteral("Restore default shortcut bindings"));
  impl_->resetSelectedButton_->setAccessibleName(QStringLiteral("Reset selected shortcut"));
  impl_->resetSelectedButton_->setAccessibleDescription(
      QStringLiteral("Restore the selected shortcut to its factory default"));
  footerLayout->addStretch();
  impl_->importPresetButton_->installEventFilter(this);
  impl_->exportPresetButton_->installEventFilter(this);
  impl_->resetSelectedButton_->installEventFilter(this);
  impl_->resetDefaultsButton_->installEventFilter(this);
  impl_->layout_->addLayout(footerLayout);

  loadSettings();
}

ShortcutSettingPage::~ShortcutSettingPage() { delete impl_; }

QVector<QWidget *> ShortcutSettingPage::settingWidgets() const {
  return {impl_ ? impl_->table_ : nullptr};
}

void ShortcutSettingPage::resetToDefaults() {
  if (!impl_ || !impl_->table_) {
    return;
  }

  const auto ids = ArtifactCore::allShortcutIds();
  const auto &bindings = ArtifactCore::ShortcutBindings::instance();
  for (int row = 0; row < static_cast<int>(ids.size()); ++row) {
    const auto id = ids[static_cast<std::size_t>(row)];
    if (auto *editor = qobject_cast<QKeySequenceEdit *>(impl_->table_->cellWidget(row, 4))) {
      editor->setKeySequence(bindings.defaultShortcut(id));
    }
  }
  if (impl_->profileCombo_) impl_->profileCombo_->setCurrentIndex(0);
  updateShortcutConflicts();
}

void ShortcutSettingPage::applyTableToBindings() {
  if (!impl_ || !impl_->table_) {
    return;
  }

  const auto ids = ArtifactCore::allShortcutIds();
  auto &bindings = ArtifactCore::ShortcutBindings::instance();
  for (int row = 0; row < static_cast<int>(ids.size()); ++row) {
    const auto id = ids[static_cast<std::size_t>(row)];
    if (auto *editor = qobject_cast<QKeySequenceEdit *>(impl_->table_->cellWidget(row, 4))) {
      bindings.setShortcut(id, editor->keySequence());
    }
  }
}

void ShortcutSettingPage::applyShortcutProfile() {
  if (!impl_ || !impl_->profileCombo_ || !impl_->table_) return;
  const int profile = impl_->profileCombo_->currentIndex();
  if (profile == 3) return;
  resetToDefaults();
  impl_->profileCombo_->setCurrentIndex(profile);
  if (profile == 1) {
    auto set = [this](ArtifactCore::ShortcutId id, const QKeySequence& sequence) {
      const int row = static_cast<int>(id);
      if (row >= 0 && row < impl_->table_->rowCount()) {
        if (auto* editor = qobject_cast<QKeySequenceEdit*>(impl_->table_->cellWidget(row, 4)))
          editor->setKeySequence(sequence);
      }
    };
    set(ArtifactCore::ShortcutId::SelectionTool, QKeySequence(Qt::Key_Q));
    set(ArtifactCore::ShortcutId::HandTool, QKeySequence(Qt::Key_H));
    set(ArtifactCore::ShortcutId::ZoomTool, QKeySequence(Qt::Key_Z));
    // R is owned by the configurable Viewport.Composition rotate-gizmo bind.
    set(ArtifactCore::ShortcutId::RotateTool, QKeySequence());
    set(ArtifactCore::ShortcutId::TimelineSelectionTool, QKeySequence(Qt::Key_Q));
    set(ArtifactCore::ShortcutId::TimelineHandTool, QKeySequence(Qt::Key_H));
    set(ArtifactCore::ShortcutId::TimelineZoomTool, QKeySequence(Qt::Key_Z));
    set(ArtifactCore::ShortcutId::TimelineRotateTool, QKeySequence(Qt::Key_R));
    set(ArtifactCore::ShortcutId::TimelineSlideTool, QKeySequence(Qt::Key_G));
    set(ArtifactCore::ShortcutId::ViewFitToScreen, QKeySequence(Qt::Key_Home));
  }
  updateShortcutConflicts();
  filterShortcutRows();
}

QString ShortcutSettingPage::selectedShortcutContext() const {
  if (!impl_) return {};
  if (impl_->contextTree_ && impl_->contextTree_->currentItem()) {
    const QString selected = impl_->contextTree_->currentItem()->data(0, Qt::UserRole).toString();
    if (!selected.isEmpty()) return selected;
  }
  return impl_->contextCombo_ ? impl_->contextCombo_->currentText() : QString();
}

void ShortcutSettingPage::rebuildShortcutContextTree() {
  if (!impl_ || !impl_->contextTree_) return;

  const QString previousContext = selectedShortcutContext();
  impl_->contextTree_->clear();
  for (const auto id : ArtifactCore::allShortcutIds()) {
    const QString context = shortcutContext(id);
    QTreeWidgetItem* parent = nullptr;
    const QStringList parts = context.split(QLatin1Char('.'));
    for (int depth = 0; depth < parts.size(); ++depth) {
      const QString& label = parts.at(depth);
      QTreeWidgetItem* current = nullptr;
      const int candidateCount = parent ? parent->childCount() : impl_->contextTree_->topLevelItemCount();
      for (int candidate = 0; candidate < candidateCount; ++candidate) {
        QTreeWidgetItem* item = parent ? parent->child(candidate)
                                       : impl_->contextTree_->topLevelItem(candidate);
        if (item && item->text(0) == label) {
          current = item;
          break;
        }
      }
      if (!current) {
        current = parent ? new QTreeWidgetItem(parent, QStringList{label})
                         : new QTreeWidgetItem(impl_->contextTree_, QStringList{label});
      }
      parent = current;
      parent->setData(0, Qt::UserRole, parts.mid(0, depth + 1).join(QLatin1Char('.')));
    }
  }

  impl_->contextTree_->expandAll();
  const std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findContext =
      [&findContext, &previousContext](QTreeWidgetItem* item) -> QTreeWidgetItem* {
        if (!item) return nullptr;
        if (item->data(0, Qt::UserRole).toString() == previousContext) return item;
        for (int child = 0; child < item->childCount(); ++child) {
          if (auto* match = findContext(item->child(child))) return match;
        }
        return nullptr;
      };
  for (int topLevel = 0; topLevel < impl_->contextTree_->topLevelItemCount(); ++topLevel) {
    if (auto* match = findContext(impl_->contextTree_->topLevelItem(topLevel))) {
      impl_->contextTree_->setCurrentItem(match);
      break;
    }
  }
}

void ShortcutSettingPage::filterShortcutRows() {
  if (!impl_ || !impl_->table_) return;
  const QString context = selectedShortcutContext();
  const QString query = impl_->filterEdit_ ? impl_->filterEdit_->text().trimmed() : QString();
  const bool conflictsOnly = impl_->conflictsOnlyCheckBox_ && impl_->conflictsOnlyCheckBox_->isChecked();
  for (int row = 0; row < impl_->table_->rowCount(); ++row) {
    const QString rowContext = impl_->table_->item(row, 1)
                                   ? impl_->table_->item(row, 1)->text() : QString();
    const QString action = impl_->table_->item(row, 2)
                               ? impl_->table_->item(row, 2)->text() : QString();
    const auto* editor = qobject_cast<QKeySequenceEdit*>(impl_->table_->cellWidget(row, 4));
    const QString shortcut = editor
                                 ? editor->keySequence().toString(QKeySequence::NativeText)
                                 : QString();
    const bool contextMatches = context.isEmpty() || context == QStringLiteral("All contexts") ||
                                rowContext == context ||
                                rowContext.startsWith(context + QLatin1Char('.'));
    const bool queryMatches = query.isEmpty() || action.contains(query, Qt::CaseInsensitive) ||
                              rowContext.contains(query, Qt::CaseInsensitive) ||
                              shortcut.contains(query, Qt::CaseInsensitive);
    const auto* status = impl_->table_->item(row, 5);
    const bool hasConflict = status && status->data(Qt::UserRole).toBool();
    impl_->table_->setRowHidden(row, !contextMatches || !queryMatches ||
                                     (conflictsOnly && !hasConflict));
  }
}

void ShortcutSettingPage::updateShortcutConflicts() {
  if (!impl_ || !impl_->table_) return;
  int conflictPairs = 0;
  for (int row = 0; row < impl_->table_->rowCount(); ++row) {
    auto* status = impl_->table_->item(row, 5);
    if (!status) {
      status = new QTableWidgetItem;
      impl_->table_->setItem(row, 5, status);
    }
    status->setText(QString());
    status->setToolTip(QString());
    status->setData(Qt::UserRole, false);
    const QString context = impl_->table_->item(row, 1)
                                ? impl_->table_->item(row, 1)->text() : QString();
    const auto* editor = qobject_cast<QKeySequenceEdit*>(impl_->table_->cellWidget(row, 4));
    const QKeySequence sequence = editor ? editor->keySequence() : QKeySequence();
    if (sequence.isEmpty()) continue;
    for (int other = 0; other < row; ++other) {
      const QString otherContext = impl_->table_->item(other, 1)
                                       ? impl_->table_->item(other, 1)->text() : QString();
      const auto* otherEditor = qobject_cast<QKeySequenceEdit*>(
          impl_->table_->cellWidget(other, 4));
      if (context == otherContext && otherEditor && otherEditor->keySequence() == sequence) {
        const QString action = impl_->table_->item(row, 2)
                                   ? impl_->table_->item(row, 2)->text() : QString();
        const QString otherAction = impl_->table_->item(other, 2)
                                        ? impl_->table_->item(other, 2)->text() : QString();
        const auto appendConflict = [](QTableWidgetItem* item, const QString& counterpart) {
          if (!item) return;
          const QString existing = item->text();
          item->setText(existing.isEmpty()
                            ? QStringLiteral("Conflicts with %1").arg(counterpart)
                            : QStringLiteral("%1, %2").arg(existing, counterpart));
          item->setToolTip(item->text());
          item->setData(Qt::UserRole, true);
        };
        appendConflict(status, otherAction);
        appendConflict(impl_->table_->item(other, 5), action);
        ++conflictPairs;
      }
    }
  }
  if (impl_->conflictLabel_) {
    impl_->conflictLabel_->setText(
        conflictPairs == 0 ? QStringLiteral("No context conflicts")
                           : QStringLiteral("%1 context conflict(s) — review the affected rows before applying")
                                 .arg(conflictPairs));
  }
  filterShortcutRows();
}

void ShortcutSettingPage::resetSelectedShortcut() {
  if (!impl_ || !impl_->table_) return;
  const int row = impl_->table_->currentRow();
  const auto* action = row >= 0 ? impl_->table_->item(row, 2) : nullptr;
  if (!action) return;
  const auto id = static_cast<ArtifactCore::ShortcutId>(action->data(Qt::UserRole).toInt());
  if (auto* editor = qobject_cast<QKeySequenceEdit*>(impl_->table_->cellWidget(row, 4))) {
    editor->setKeySequence(ArtifactCore::ShortcutBindings::instance().defaultShortcut(id));
    if (impl_->profileCombo_) impl_->profileCombo_->setCurrentIndex(3);
    updateShortcutConflicts();
  }
}

void ShortcutSettingPage::exportPreset() {
  if (!impl_) {
    return;
  }

  const QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  const QString defaultPath = defaultDir.isEmpty()
                                  ? QStringLiteral("shortcut-preset.json")
                                  : QDir(defaultDir).filePath(QStringLiteral("shortcut-preset.json"));
  const QString path = QFileDialog::getSaveFileName(
      this, QStringLiteral("Export Shortcut Preset"), defaultPath,
      QStringLiteral("Shortcut Preset (*.json)"));
  if (path.isEmpty()) {
    return;
  }

  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    QMessageBox::warning(this, QStringLiteral("Export Shortcut Preset"),
                         QStringLiteral("Could not open the preset file for writing."));
    return;
  }

  applyTableToBindings();
  const QJsonDocument doc(ArtifactCore::ShortcutBindings::instance().toJson());
  file.write(doc.toJson(QJsonDocument::Indented));
}

void ShortcutSettingPage::importPreset() {
  if (!impl_) {
    return;
  }

  const QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  const QString defaultPath = defaultDir.isEmpty()
                                  ? QString()
                                  : QDir(defaultDir).filePath(QStringLiteral("shortcut-preset.json"));
  const QString path = QFileDialog::getOpenFileName(
      this, QStringLiteral("Import Shortcut Preset"), defaultPath,
      QStringLiteral("Shortcut Preset (*.json)"));
  if (path.isEmpty()) {
    return;
  }

  QFile file(path);
  constexpr qint64 kMaxShortcutPresetBytes = 4LL * 1024LL * 1024LL;
  if (file.size() <= 0 || file.size() > kMaxShortcutPresetBytes ||
      !file.open(QIODevice::ReadOnly)) {
    QMessageBox::warning(this, QStringLiteral("Import Shortcut Preset"),
                         QStringLiteral("Could not open the preset file for reading."));
    return;
  }

  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject()) {
    QMessageBox::warning(this, QStringLiteral("Import Shortcut Preset"),
                         QStringLiteral("The preset file does not contain a valid JSON object."));
    return;
  }

  auto &bindings = ArtifactCore::ShortcutBindings::instance();
  if (!bindings.loadFromJson(doc.object())) {
    QMessageBox::warning(this, QStringLiteral("Import Shortcut Preset"),
                         QStringLiteral("The preset file did not contain any recognized shortcuts."));
    return;
  }

  if (impl_->profileCombo_) impl_->profileCombo_->setCurrentIndex(3);
  loadSettings();
}

void ShortcutSettingPage::loadSettings() {
  if (!impl_ || !impl_->table_) {
    return;
  }

  const auto ids = ArtifactCore::allShortcutIds();
  const auto &bindings = ArtifactCore::ShortcutBindings::instance();
  impl_->table_->setRowCount(static_cast<int>(ids.size()));
  if (impl_->contextCombo_) {
    const QString selectedContext = impl_->contextCombo_->currentText();
    impl_->contextCombo_->clear();
    impl_->contextCombo_->addItem(QStringLiteral("All contexts"));
    for (const auto id : ids) {
      const QString context = shortcutContext(id);
      if (impl_->contextCombo_->findText(context) < 0)
        impl_->contextCombo_->addItem(context);
    }
    const int selectedIndex = impl_->contextCombo_->findText(selectedContext);
    impl_->contextCombo_->setCurrentIndex(selectedIndex >= 0 ? selectedIndex : 0);
  }
  rebuildShortcutContextTree();

  for (int row = 0; row < static_cast<int>(ids.size()); ++row) {
    const auto id = ids[static_cast<std::size_t>(row)];
    const QString category = shortcutCategory(id);
    const QString context = shortcutContext(id);
    const QString actionLabel = ArtifactCore::shortcutDisplayName(id);
    const QString defaultShortcut = bindings.defaultShortcut(id).toString(QKeySequence::NativeText);

    impl_->table_->setItem(row, 0, new QTableWidgetItem(category));
    impl_->table_->setItem(row, 1, new QTableWidgetItem(context));
    auto* actionItem = new QTableWidgetItem(actionLabel);
    actionItem->setData(Qt::UserRole, static_cast<int>(id));
    impl_->table_->setItem(row, 2, actionItem);
    impl_->table_->setItem(row, 3, new QTableWidgetItem(defaultShortcut));
    auto *editor = new QKeySequenceEdit(impl_->table_);
    editor->setKeySequence(bindings.shortcut(id));
    editor->setMaximumWidth(240);
    editor->installEventFilter(this);
    impl_->table_->setCellWidget(row, 4, editor);
    impl_->table_->setItem(row, 5, new QTableWidgetItem);
  }
  impl_->table_->resizeColumnsToContents();
  updateShortcutConflicts();
  filterShortcutRows();
}

void ShortcutSettingPage::saveSettings() {
  if (!impl_ || !impl_->table_) {
    return;
  }

  applyTableToBindings();
  updateShortcutConflicts();
}

bool ShortcutSettingPage::eventFilter(QObject *watched, QEvent *event) {
  if (impl_ && watched && event) {
    const bool profileControl = watched == impl_->profileCombo_ ||
        (impl_->profileCombo_ && watched == impl_->profileCombo_->view()->viewport());
    const bool contextControl = watched == impl_->contextCombo_ ||
        (impl_->contextCombo_ && watched == impl_->contextCombo_->view()->viewport());
    const bool contextTree = watched == impl_->contextTree_;
    if (watched == impl_->filterEdit_ &&
        (event->type() == QEvent::KeyRelease || event->type() == QEvent::FocusOut)) {
      filterShortcutRows();
    } else if (profileControl &&
               (event->type() == QEvent::MouseButtonRelease ||
                event->type() == QEvent::KeyRelease)) {
      QTimer::singleShot(0, this, [this]() { applyShortcutProfile(); });
    } else if (contextControl &&
               (event->type() == QEvent::MouseButtonRelease ||
                event->type() == QEvent::KeyRelease)) {
      QTimer::singleShot(0, this, [this]() {
        if (impl_ && impl_->contextTree_) impl_->contextTree_->setCurrentItem(nullptr);
        filterShortcutRows();
      });
    } else if (contextTree &&
               (event->type() == QEvent::MouseButtonRelease ||
                event->type() == QEvent::KeyRelease)) {
      QTimer::singleShot(0, this, [this]() { filterShortcutRows(); });
    } else if (watched == impl_->conflictsOnlyCheckBox_ &&
               (event->type() == QEvent::MouseButtonRelease ||
                event->type() == QEvent::KeyRelease)) {
      QTimer::singleShot(0, this, [this]() { filterShortcutRows(); });
    } else if (qobject_cast<QKeySequenceEdit*>(watched) &&
               (event->type() == QEvent::KeyRelease || event->type() == QEvent::FocusOut)) {
      if (impl_->profileCombo_) impl_->profileCombo_->setCurrentIndex(3);
      QTimer::singleShot(0, this, [this]() {
        updateShortcutConflicts();
        filterShortcutRows();
      });
    } else if (watched == impl_->importPresetButton_) {
      const auto type = event->type();
      if (type == QEvent::MouseButtonRelease) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent && mouseEvent->button() == Qt::LeftButton) {
          importPreset();
          return true;
        }
      } else if (type == QEvent::KeyRelease) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent && (keyEvent->key() == Qt::Key_Return ||
                         keyEvent->key() == Qt::Key_Enter ||
                         keyEvent->key() == Qt::Key_Space)) {
          importPreset();
          return true;
        }
      }
    } else if (watched == impl_->exportPresetButton_) {
      const auto type = event->type();
      if (type == QEvent::MouseButtonRelease) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent && mouseEvent->button() == Qt::LeftButton) {
          exportPreset();
          return true;
        }
      } else if (type == QEvent::KeyRelease) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent && (keyEvent->key() == Qt::Key_Return ||
                         keyEvent->key() == Qt::Key_Enter ||
                         keyEvent->key() == Qt::Key_Space)) {
          exportPreset();
          return true;
        }
      }
    } else if (watched == impl_->resetDefaultsButton_) {
      const auto type = event->type();
      if (type == QEvent::MouseButtonRelease) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent && mouseEvent->button() == Qt::LeftButton) {
          resetToDefaults();
          return true;
        }
      } else if (type == QEvent::KeyRelease) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent && (keyEvent->key() == Qt::Key_Return ||
                         keyEvent->key() == Qt::Key_Enter ||
                         keyEvent->key() == Qt::Key_Space)) {
          resetToDefaults();
          return true;
        }
      }
    } else if (watched == impl_->resetSelectedButton_) {
      const auto type = event->type();
      if (type == QEvent::MouseButtonRelease) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent && mouseEvent->button() == Qt::LeftButton) {
          resetSelectedShortcut();
          return true;
        }
      } else if (type == QEvent::KeyRelease) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent && (keyEvent->key() == Qt::Key_Return ||
                         keyEvent->key() == Qt::Key_Enter ||
                         keyEvent->key() == Qt::Key_Space)) {
          resetSelectedShortcut();
          return true;
        }
      }
    }
  }

  return QObject::eventFilter(watched, event);
}

QList<SettingItemInfo> ShortcutSettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  const auto ids = ArtifactCore::allShortcutIds();
  const auto &bindings = ArtifactCore::ShortcutBindings::instance();
  for (const auto id : ids) {
    const bool isTimeline = shortcutContext(id).contains(QStringLiteral("Timeline"));
    items.push_back({
        ArtifactCore::shortcutDisplayName(id),
        bindings.shortcutText(id),
        isTimeline ? QStringLiteral("Timeline") : shortcutCategory(id),
        nullptr,
    });
  }
  return items;
}

namespace {

bool isEnvironmentVariableName(const QString &name) {
  if (name.isEmpty()) return false;
  const QChar first = name.front();
  if (!((first >= QChar(u'a') && first <= QChar(u'z')) ||
        (first >= QChar(u'A') && first <= QChar(u'Z')) ||
        first == QChar(u'_'))) {
    return false;
  }
  for (const QChar character : name) {
    const bool isLetter = (character >= QChar(u'a') && character <= QChar(u'z')) ||
        (character >= QChar(u'A') && character <= QChar(u'Z'));
    if (!isLetter && !character.isDigit() && character != QChar(u'_')) return false;
  }
  return true;
}

QVariantMap applicationEnvironmentOverrides() {
  return QSettings().value(QStringLiteral("EnvironmentVariables/ApplicationOverrides")).toMap();
}

} // namespace

class EnvironmentVariableSettingPage::Impl {
public:
  QTableWidget *table_ = nullptr;
  QLabel *nameValue_ = nullptr;
  QLabel *sourceValue_ = nullptr;
  QLineEdit *expandedValue_ = nullptr;
  QLabel *hint_ = nullptr;

  void updateDetails() {
    if (!table_ || !nameValue_ || !sourceValue_ || !expandedValue_ || !hint_) return;
    const int row = table_->currentRow();
    const auto *nameItem = row >= 0 ? table_->item(row, 0) : nullptr;
    const auto *valueItem = row >= 0 ? table_->item(row, 1) : nullptr;
    const auto *sourceItem = row >= 0 ? table_->item(row, 2) : nullptr;
    const QString name = nameItem ? nameItem->text().trimmed() : QString();
    const QString value = valueItem ? valueItem->text() : QString();
    nameValue_->setText(name.isEmpty() ? QStringLiteral("Select a variable") : name);
    sourceValue_->setText(sourceItem ? sourceItem->text() : QString());
    expandedValue_->setText(ArtifactCore::expandTokens(value, {}));
    hint_->setText(name.isEmpty()
        ? QStringLiteral("Edit the blank application row to add an override.")
        : QStringLiteral("Use ${NAME} or $NAME to reference another variable."));
  }
};

EnvironmentVariableSettingPage::EnvironmentVariableSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Environment variables"));
  setAccessibleDescription(QStringLiteral("Configure ArtifactStudio-only environment variable overrides"));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(10);
  auto *note = new QLabel(
      QStringLiteral("Application overrides are used by ArtifactStudio only. System environment variables are read-only here."), this);
  note->setWordWrap(true);
  layout->addWidget(note);

  auto *content = new QHBoxLayout();
  content->setContentsMargins(0, 0, 0, 0);
  content->setSpacing(14);
  impl_->table_ = new QTableWidget(this);
  impl_->table_->setColumnCount(3);
  impl_->table_->setHorizontalHeaderLabels(
      {QStringLiteral("Variable"), QStringLiteral("Value"), QStringLiteral("Source")});
  impl_->table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  impl_->table_->setSelectionMode(QAbstractItemView::SingleSelection);
  impl_->table_->setEditTriggers(QAbstractItemView::DoubleClicked |
                                 QAbstractItemView::EditKeyPressed |
                                 QAbstractItemView::SelectedClicked);
  impl_->table_->horizontalHeader()->setStretchLastSection(false);
  impl_->table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  impl_->table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  impl_->table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  impl_->table_->verticalHeader()->setVisible(false);
  impl_->table_->setAccessibleName(QStringLiteral("Environment variable list"));
  impl_->table_->setAccessibleDescription(
      QStringLiteral("Application overrides are editable. System variables are displayed for reference."));
  impl_->table_->installEventFilter(this);
  content->addWidget(impl_->table_, 3);

  auto *details = new QGroupBox(QStringLiteral("Variable details"), this);
  details->setMinimumWidth(250);
  auto *detailsLayout = new QVBoxLayout(details);
  detailsLayout->addWidget(new QLabel(QStringLiteral("Variable"), details));
  impl_->nameValue_ = new QLabel(details);
  QFont nameFont = impl_->nameValue_->font();
  nameFont.setBold(true);
  impl_->nameValue_->setFont(nameFont);
  detailsLayout->addWidget(impl_->nameValue_);
  detailsLayout->addWidget(new QLabel(QStringLiteral("Source"), details));
  impl_->sourceValue_ = new QLabel(details);
  detailsLayout->addWidget(impl_->sourceValue_);
  detailsLayout->addWidget(new QLabel(QStringLiteral("Expanded value"), details));
  impl_->expandedValue_ = new QLineEdit(details);
  impl_->expandedValue_->setReadOnly(true);
  impl_->expandedValue_->setAccessibleName(QStringLiteral("Expanded environment variable value"));
  detailsLayout->addWidget(impl_->expandedValue_);
  impl_->hint_ = new QLabel(details);
  impl_->hint_->setWordWrap(true);
  detailsLayout->addWidget(impl_->hint_);
  detailsLayout->addStretch(1);
  content->addWidget(details, 2);
  layout->addLayout(content, 1);
  loadSettings();
}

EnvironmentVariableSettingPage::~EnvironmentVariableSettingPage() { delete impl_; }

bool EnvironmentVariableSettingPage::eventFilter(QObject *watched, QEvent *event) {
  if (impl_ && watched == impl_->table_ &&
      (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::KeyRelease ||
       event->type() == QEvent::FocusOut)) {
    impl_->updateDetails();
  }
  return QWidget::eventFilter(watched, event);
}

void EnvironmentVariableSettingPage::loadSettings() {
  if (!impl_ || !impl_->table_) return;
  const QVariantMap overrides = applicationEnvironmentOverrides();
  const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
  QStringList names = system.keys();
  for (auto it = overrides.cbegin(); it != overrides.cend(); ++it) {
    if (!names.contains(it.key(), Qt::CaseInsensitive)) names.append(it.key());
  }
  names.sort(Qt::CaseInsensitive);

  impl_->table_->setRowCount(0);
  for (const QString &name : names) {
    const bool applicationOverride = overrides.contains(name);
    const int row = impl_->table_->rowCount();
    impl_->table_->insertRow(row);
    auto *nameItem = new QTableWidgetItem(name);
    auto *valueItem = new QTableWidgetItem(
        applicationOverride ? overrides.value(name).toString() : system.value(name));
    auto *sourceItem = new QTableWidgetItem(
        applicationOverride ? QStringLiteral("Application") : QStringLiteral("System"));
    sourceItem->setData(Qt::UserRole, applicationOverride);
    if (!applicationOverride) {
      const Qt::ItemFlags readOnly = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
      nameItem->setFlags(readOnly);
      valueItem->setFlags(readOnly);
      sourceItem->setFlags(readOnly);
    } else {
      sourceItem->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    }
    impl_->table_->setItem(row, 0, nameItem);
    impl_->table_->setItem(row, 1, valueItem);
    impl_->table_->setItem(row, 2, sourceItem);
  }
  const int newRow = impl_->table_->rowCount();
  impl_->table_->insertRow(newRow);
  auto *newName = new QTableWidgetItem();
  newName->setToolTip(QStringLiteral("Enter a variable name to add an application override"));
  auto *newValue = new QTableWidgetItem();
  auto *newSource = new QTableWidgetItem(QStringLiteral("Application"));
  newSource->setData(Qt::UserRole, true);
  newSource->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
  impl_->table_->setItem(newRow, 0, newName);
  impl_->table_->setItem(newRow, 1, newValue);
  impl_->table_->setItem(newRow, 2, newSource);
  if (impl_->table_->rowCount() > 0) impl_->table_->selectRow(0);
  impl_->updateDetails();
}

void EnvironmentVariableSettingPage::saveSettings() {
  if (!impl_ || !impl_->table_) return;
  QVariantMap nextOverrides;
  for (int row = 0; row < impl_->table_->rowCount(); ++row) {
    const auto *nameItem = impl_->table_->item(row, 0);
    const auto *valueItem = impl_->table_->item(row, 1);
    const auto *sourceItem = impl_->table_->item(row, 2);
    if (!nameItem || !valueItem || !sourceItem || !sourceItem->data(Qt::UserRole).toBool()) continue;
    const QString name = nameItem->text().trimmed();
    if (name.isEmpty()) continue;
    if (!isEnvironmentVariableName(name)) {
      QMessageBox::warning(this, QStringLiteral("Invalid environment variable"),
          QStringLiteral("%1 is not a valid environment variable name.").arg(name));
      return;
    }
    nextOverrides.insert(name, valueItem->text());
  }

  const QVariantMap previousOverrides = applicationEnvironmentOverrides();
  QSettings settings;
  settings.setValue(QStringLiteral("EnvironmentVariables/ApplicationOverrides"), nextOverrides);
  auto *manager = ArtifactCore::EnvironmentVariableManager::instance();
  const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
  for (auto it = previousOverrides.cbegin(); it != previousOverrides.cend(); ++it) {
    if (!nextOverrides.contains(it.key())) {
      if (system.keys().contains(it.key(), Qt::CaseInsensitive)) {
        manager->setVariable(it.key(), system.value(it.key()));
      } else {
        manager->unsetVariable(it.key());
      }
    }
  }
  for (auto it = nextOverrides.cbegin(); it != nextOverrides.cend(); ++it) {
    manager->setVariable(it.key(), it.value());
  }
}

QList<SettingItemInfo> EnvironmentVariableSettingPage::searchableItems() const {
  if (!impl_) return {};
  return {{QStringLiteral("Environment variables"),
           QStringLiteral("Application-only environment variable overrides and token expansion"),
           QStringLiteral("Environment Variables"), impl_->table_}};
}

class ApplicationSettingDialog::Impl {
private:
public:
  Impl();
  ~Impl();
  QListWidget *categoryList_;
  QStackedWidget *settingPages_;
  QDialogButtonBox *buttonBox_;
  QLineEdit *searchBox_;
  QLabel *overrideSummary_;
  QPushButton *resetOverridesButton_;
  QLabel *pageTitle_;
  QLabel *pageDescription_;

  GeneralSettingPage *generalPage_;
  ImportSettingPage *importPage_;
  PreviewSettingPage *previewPage_;
  ProjectDefaultsSettingPage *projectPage_;
  CompositionSettingPage *compositionPage_;
  MemoryAndCpuSettingPage *memoryPage_;
  ShortcutSettingPage *shortcutPage_;
  PluginSettingPage *pluginPage_;
  AISettingPage *aiPage_;
  AudioScrubSettingPage *audioScrubPage_;
  EnvironmentVariableSettingPage *environmentVariablePage_;
  QVector<ISettingPage *> pages_;

  void setupUI(ApplicationSettingDialog *dialog);
  void onCategoryChanged(int index);
  void applySearch(const QString &query);
  void updateOverrideSummary();
  void resetProjectOverrides();
};

class SettingSearchEdit final : public QLineEdit {
public:
  using ChangeHandler = std::function<void(const QString &)>;
  explicit SettingSearchEdit(QWidget *parent = nullptr) : QLineEdit(parent) {}
  void setChangeHandler(ChangeHandler handler) { handler_ = std::move(handler); }

protected:
  void keyReleaseEvent(QKeyEvent *event) override {
    QLineEdit::keyReleaseEvent(event);
    if (handler_) handler_(text());
  }

private:
  ChangeHandler handler_;
};

class ResetButtonHandler final : public QPushButton {
public:
  using Handler = std::function<void()>;
  explicit ResetButtonHandler(QWidget *parent = nullptr) : QPushButton(parent) {}
  void setHandler(Handler handler) { handler_ = std::move(handler); }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    QPushButton::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && handler_) handler_();
  }

private:
  Handler handler_;
};

ApplicationSettingDialog::Impl::Impl()
    : categoryList_(nullptr), settingPages_(nullptr), buttonBox_(nullptr),
      searchBox_(nullptr),
      overrideSummary_(nullptr),
      resetOverridesButton_(nullptr),
      pageTitle_(nullptr), pageDescription_(nullptr),
      generalPage_(nullptr), importPage_(nullptr), previewPage_(nullptr),
      projectPage_(nullptr), compositionPage_(nullptr), memoryPage_(nullptr),
      shortcutPage_(nullptr), pluginPage_(nullptr), audioScrubPage_(nullptr),
      environmentVariablePage_(nullptr) {}

ApplicationSettingDialog::Impl::~Impl() {}

void ApplicationSettingDialog::Impl::setupUI(ApplicationSettingDialog *dialog) {
  const auto& theme = ArtifactCore::currentDCCTheme();
  const QColor background(theme.backgroundColor);
  const QColor surface(theme.secondaryBackgroundColor);
  const QColor inputBg(theme.inputBackgroundColor.isEmpty()
      ? theme.secondaryBackgroundColor : theme.inputBackgroundColor);
  const QColor text(theme.textColor);
  const QColor accent(theme.accentColor);
  QPalette dialogPalette = dialog->palette();
  dialogPalette.setColor(QPalette::Window, background);
  dialogPalette.setColor(QPalette::WindowText, text);
  dialogPalette.setColor(QPalette::Base, inputBg.isValid() ? inputBg : surface);
  dialogPalette.setColor(QPalette::AlternateBase, background.darker(108));
  dialogPalette.setColor(QPalette::Button, surface);
  dialogPalette.setColor(QPalette::ButtonText, text);
  dialogPalette.setColor(QPalette::Text, text);
  dialogPalette.setColor(QPalette::Highlight, accent);
  dialogPalette.setColor(QPalette::HighlightedText, QColor(Qt::white));
  dialogPalette.setColor(QPalette::Mid, surface.lighter(116));
  dialog->setPalette(dialogPalette);

  auto *mainLayout = new QVBoxLayout(dialog);
  mainLayout->setContentsMargins(18, 16, 18, 14);
  mainLayout->setSpacing(14);

  auto *contentLayout = new QHBoxLayout();
  contentLayout->setContentsMargins(0, 0, 0, 0);
  contentLayout->setSpacing(20);

  auto *navigationLayout = new QVBoxLayout();
  navigationLayout->setContentsMargins(0, 0, 0, 0);
  navigationLayout->setSpacing(12);

  searchBox_ = new SettingSearchEdit(dialog);
  searchBox_->setPlaceholderText(QStringLiteral("Search settings..."));
  searchBox_->setAccessibleName(QStringLiteral("Search settings"));
  searchBox_->setAccessibleDescription(QStringLiteral("Filter settings by name or description"));
  searchBox_->setMinimumHeight(30);
  navigationLayout->addWidget(searchBox_);

  categoryList_ = new QListWidget(dialog);
  categoryList_->setAccessibleName(QStringLiteral("Settings categories"));
  categoryList_->setAccessibleDescription(QStringLiteral("Choose an application settings category"));
  categoryList_->setMinimumWidth(204);
  categoryList_->setMaximumWidth(204);
  categoryList_->setFrameShape(QFrame::NoFrame);
  categoryList_->setSpacing(2);
  categoryList_->addItem("General");
  categoryList_->addItem("Import");
  categoryList_->addItem("Preview");
  categoryList_->addItem("Project Defaults");
  categoryList_->addItem("Composition View");
  categoryList_->addItem("Memory & Performance");
  categoryList_->addItem("Shortcuts");
  categoryList_->addItem("Audio Scrubbing");
  categoryList_->addItem("Plugins");
  categoryList_->addItem("Environment Variables");
  categoryList_->addItem("AI");
  categoryList_->setCurrentRow(0);
  navigationLayout->addWidget(categoryList_, 1);
  contentLayout->addLayout(navigationLayout);

  auto *pageLayout = new QVBoxLayout();
  pageLayout->setContentsMargins(0, 0, 0, 0);
  pageLayout->setSpacing(12);

  auto *pageHeaderLayout = new QHBoxLayout();
  pageHeaderLayout->setContentsMargins(0, 0, 0, 0);
  auto *titleLayout = new QVBoxLayout();
  titleLayout->setSpacing(3);
  pageTitle_ = new QLabel(dialog);
  QFont titleFont = pageTitle_->font();
  titleFont.setBold(true);
  titleFont.setPointSizeF(titleFont.pointSizeF() + 6.0);
  pageTitle_->setFont(titleFont);
  pageTitle_->setAccessibleName(QStringLiteral("Settings page title"));
  titleLayout->addWidget(pageTitle_);
  pageDescription_ = new QLabel(dialog);
  pageDescription_->setWordWrap(true);
  QPalette descriptionPalette = pageDescription_->palette();
  descriptionPalette.setColor(QPalette::WindowText, text.darker(130));
  pageDescription_->setPalette(descriptionPalette);
  pageDescription_->setAccessibleName(QStringLiteral("Settings page description"));
  titleLayout->addWidget(pageDescription_);
  pageHeaderLayout->addLayout(titleLayout, 1);

  auto *overrideLayout = new QVBoxLayout();
  overrideLayout->setAlignment(Qt::AlignRight | Qt::AlignTop);
  overrideSummary_ = new QLabel(dialog);
  overrideSummary_->setAccessibleName(QStringLiteral("Project setting overrides"));
  QPalette summaryPalette = overrideSummary_->palette();
  summaryPalette.setColor(QPalette::WindowText, accent);
  overrideSummary_->setPalette(summaryPalette);
  overrideLayout->addWidget(overrideSummary_, 0, Qt::AlignRight);
  resetOverridesButton_ = new ResetButtonHandler(dialog);
  resetOverridesButton_->setText(QStringLiteral("Reset Project Overrides"));
  resetOverridesButton_->setAccessibleName(QStringLiteral("Reset project overrides"));
  resetOverridesButton_->setAccessibleDescription(QStringLiteral("Remove all project-specific setting overrides"));
  resetOverridesButton_->setEnabled(false);
  overrideLayout->addWidget(resetOverridesButton_, 0, Qt::AlignRight);
  pageHeaderLayout->addLayout(overrideLayout);
  pageLayout->addLayout(pageHeaderLayout);
  pageLayout->addWidget(makePreviewDivider(dialog));

  settingPages_ = new QStackedWidget(dialog);
  settingPages_->setAccessibleName(QStringLiteral("Settings page"));

  // Add pages
  generalPage_ = new GeneralSettingPage(dialog);
  importPage_ = new ImportSettingPage(dialog);
  previewPage_ = new PreviewSettingPage(dialog);
  projectPage_ = new ProjectDefaultsSettingPage(dialog);
  compositionPage_ = new CompositionSettingPage(dialog);
  memoryPage_ = new MemoryAndCpuSettingPage(dialog);
  shortcutPage_ = new ShortcutSettingPage(dialog);

  settingPages_->addWidget(generalPage_);
  settingPages_->addWidget(importPage_);
  settingPages_->addWidget(previewPage_);
  settingPages_->addWidget(projectPage_);
  settingPages_->addWidget(compositionPage_);
  settingPages_->addWidget(memoryPage_);
  settingPages_->addWidget(shortcutPage_);
  settingPages_->addWidget(audioScrubPage_ = new AudioScrubSettingPage(dialog));
  settingPages_->addWidget(pluginPage_ = new PluginSettingPage(dialog));
  settingPages_->addWidget(environmentVariablePage_ = new EnvironmentVariableSettingPage(dialog));
  settingPages_->addWidget(aiPage_ = new AISettingPage(dialog));

  pages_ = {generalPage_, importPage_, previewPage_, projectPage_, compositionPage_,
            memoryPage_, shortcutPage_, audioScrubPage_, pluginPage_, environmentVariablePage_, aiPage_};

  pageLayout->addWidget(settingPages_, 1);
  contentLayout->addLayout(pageLayout, 1);
  mainLayout->addLayout(contentLayout, 1);

  // Button box
  buttonBox_ = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply,
      dialog);
  buttonBox_->setAccessibleName(QStringLiteral("Application settings actions"));
  if (auto* ok = buttonBox_->button(QDialogButtonBox::Ok)) {
    ok->setAccessibleName(QStringLiteral("Save and close settings"));
    ok->setAccessibleDescription(QStringLiteral("Save changes and close the settings dialog"));
    QPalette okPalette = ok->palette();
    okPalette.setColor(QPalette::Button, accent);
    okPalette.setColor(QPalette::ButtonText, QColor(Qt::white));
    ok->setPalette(okPalette);
    ok->setAutoFillBackground(true);
    ok->setDefault(true);
  }
  if (auto* cancel = buttonBox_->button(QDialogButtonBox::Cancel)) {
    cancel->setAccessibleName(QStringLiteral("Cancel settings"));
    cancel->setAccessibleDescription(QStringLiteral("Close without saving changes"));
  }
  if (auto* apply = buttonBox_->button(QDialogButtonBox::Apply)) {
    apply->setAccessibleName(QStringLiteral("Apply settings"));
    apply->setAccessibleDescription(QStringLiteral("Save settings and keep the dialog open"));
  }
  mainLayout->addWidget(buttonBox_);

  // Connect signals
  QObject::connect(categoryList_, &QListWidget::currentRowChanged,
                   [this](int index) { onCategoryChanged(index); });
  QObject::connect(buttonBox_, &QDialogButtonBox::accepted, dialog,
                   &ApplicationSettingDialog::accept);
  QObject::connect(buttonBox_, &QDialogButtonBox::rejected, dialog,
                   &QDialog::reject);
  QObject::connect(buttonBox_->button(QDialogButtonBox::Apply),
                   &QPushButton::clicked, dialog,
                   &ApplicationSettingDialog::saveSettings);

  static_cast<SettingSearchEdit *>(searchBox_)->setChangeHandler(
      [this](const QString &query) { applySearch(query); });
  static_cast<ResetButtonHandler *>(resetOverridesButton_)->setHandler(
      [this]() { resetProjectOverrides(); });

  onCategoryChanged(categoryList_->currentRow());
}

void ApplicationSettingDialog::Impl::onCategoryChanged(int index) {
  settingPages_->setCurrentIndex(index);
  if (!pageTitle_ || !pageDescription_ || index < 0 || index >= categoryList_->count()) {
    return;
  }
  static const QStringList descriptions = {
      QStringLiteral("Saving, interface, theme, and accessibility preferences."),
      QStringLiteral("Default handling for imported footage and image sequences."),
      QStringLiteral("Preview quality, cache, thumbnails, and GPU acceleration."),
      QStringLiteral("Defaults used when creating new compositions and projects."),
      QStringLiteral("Viewport interaction and composition display preferences."),
      QStringLiteral("Memory budget, CPU allocation, and background performance."),
      QStringLiteral("Review and customize keyboard commands by workspace context."),
      QStringLiteral("Audio feedback settings used while scrubbing the timeline."),
      QStringLiteral("Discover and manage installed application plugins."),
      QStringLiteral("Manage environment overrides used by ArtifactStudio and preview token expansion.")};
  pageTitle_->setText(categoryList_->item(index)->text());
  pageDescription_->setText(descriptions.value(index));
}

void ApplicationSettingDialog::Impl::applySearch(const QString &query) {
  const QString normalized = query.trimmed();
  int firstVisible = -1;
  for (int index = 0; index < pages_.size(); ++index) {
    const auto *page = pages_.at(index);
    const QString categoryName = index < categoryList_->count()
        ? categoryList_->item(index)->text() : QString();
    bool matches = normalized.isEmpty() ||
        categoryName.contains(normalized, Qt::CaseInsensitive);
    for (const auto &item : page->searchableItems()) {
      const bool itemMatches = normalized.isEmpty() ||
          item.label.contains(normalized, Qt::CaseInsensitive) ||
          item.description.contains(normalized, Qt::CaseInsensitive) ||
          item.category.contains(normalized, Qt::CaseInsensitive);
      if (item.widget) item.widget->setVisible(itemMatches);
      if (item.widget && !item.key.isEmpty()) {
        QFont font = item.widget->font();
        font.setBold(LayeredConfigStore::instance().sourceLayer(item.key.toStdString()) ==
                     ConfigLayer::Project);
        item.widget->setFont(font);
      }
      matches = matches || itemMatches;
    }
    if (normalized.isEmpty() && index < categoryList_->count()) matches = true;
    if (index < categoryList_->count()) categoryList_->setRowHidden(index, !matches);
    if (matches && firstVisible < 0) firstVisible = index;
  }
  if (firstVisible >= 0 && categoryList_->currentRow() >= 0 &&
      categoryList_->isRowHidden(categoryList_->currentRow())) {
    categoryList_->setCurrentRow(firstVisible);
  }
}

void ApplicationSettingDialog::Impl::updateOverrideSummary() {
  if (!overrideSummary_) return;
  const auto& config = LayeredConfigStore::instance();
  int overrideCount = 0;
  for (const auto* property : ConfigSchema::instance().allProperties()) {
    if (property && config.sourceLayer(property->key) == ConfigLayer::Project) {
      ++overrideCount;
    }
  }
  overrideSummary_->setText(
      overrideCount == 0
          ? QStringLiteral("No project setting overrides")
          : QStringLiteral("Project overrides active: %1").arg(overrideCount));
  if (resetOverridesButton_) resetOverridesButton_->setEnabled(overrideCount > 0);
}

void ApplicationSettingDialog::Impl::resetProjectOverrides() {
  if (!resetOverridesButton_) return;
  if (QMessageBox::question(nullptr, QStringLiteral("Reset Project Overrides"),
                            QStringLiteral("Remove all project-specific setting overrides?")) !=
      QMessageBox::Yes) return;
  LayeredConfigStore::instance().clearLayer(ConfigLayer::Project);
  updateOverrideSummary();
  if (generalPage_) generalPage_->loadSettings();
  if (importPage_) importPage_->loadSettings();
  if (previewPage_) previewPage_->loadSettings();
  if (projectPage_) projectPage_->loadSettings();
  if (compositionPage_) compositionPage_->loadSettings();
  if (memoryPage_) memoryPage_->loadSettings();
  if (shortcutPage_) shortcutPage_->loadSettings();
  if (audioScrubPage_) audioScrubPage_->loadSettings();
  if (environmentVariablePage_) environmentVariablePage_->loadSettings();
  if (pluginPage_) pluginPage_->loadSettings();
  if (aiPage_) aiPage_->loadSettings();
}

ApplicationSettingDialog::ApplicationSettingDialog(
    QWidget *parent /*= nullptr*/)
    : QDialog(parent), impl_(new Impl) {
  setWindowTitle("Application Settings");
  setAccessibleName(QStringLiteral("Application Settings Dialog"));
  setAccessibleDescription(QStringLiteral("Configure application, import, preview, composition, and accessibility settings"));
  setMinimumSize(900, 650);

  impl_->setupUI(this);
}

ApplicationSettingDialog::~ApplicationSettingDialog() { delete impl_; }

void ApplicationSettingDialog::loadSettings() {
  impl_->generalPage_->loadSettings();
  impl_->importPage_->loadSettings();
  impl_->previewPage_->loadSettings();
  impl_->projectPage_->loadSettings();
  impl_->compositionPage_->loadSettings();
  impl_->memoryPage_->loadSettings();
  if (impl_->shortcutPage_) {
    impl_->shortcutPage_->loadSettings();
  }
  if (impl_->audioScrubPage_) {
    impl_->audioScrubPage_->loadSettings();
  }
  if (impl_->environmentVariablePage_) {
    impl_->environmentVariablePage_->loadSettings();
  }
  if (impl_->aiPage_) {
    impl_->aiPage_->loadSettings();
  }
  impl_->updateOverrideSummary();
}

void ApplicationSettingDialog::saveSettings() {
  impl_->generalPage_->saveSettings();
  impl_->importPage_->saveSettings();
  impl_->previewPage_->saveSettings();
  impl_->projectPage_->saveSettings();
  impl_->compositionPage_->saveSettings();
  impl_->memoryPage_->saveSettings();
  if (impl_->shortcutPage_) {
    impl_->shortcutPage_->saveSettings();
  }
  if (impl_->audioScrubPage_) {
    impl_->audioScrubPage_->saveSettings();
  }
  if (impl_->environmentVariablePage_) {
    impl_->environmentVariablePage_->saveSettings();
  }
  if (impl_->aiPage_) {
    impl_->aiPage_->saveSettings();
  }

  ArtifactAppSettings::instance()->sync();
}

void ApplicationSettingDialog::accept() {
  saveSettings();
  QDialog::accept();
}

// PluginSettingPage Implementation

W_OBJECT_IMPL(PluginSettingPage)

class PluginSettingPage::Impl {
public:
  Impl();
  ~Impl();
  QTableWidget *pluginTable_;
  QPushButton *refreshButton_;
  QPushButton *openFolderButton_;
  QString pluginDirectory_;
  void loadPlugins(PluginSettingPage *page);
  QStringList getPluginPaths();
};

PluginSettingPage::Impl::Impl() {
  pluginDirectory_ = QCoreApplication::applicationDirPath() + "/plugins";
}
PluginSettingPage::Impl::~Impl() {}

QStringList PluginSettingPage::Impl::getPluginPaths() {
  QStringList paths;
  QDir dir(pluginDirectory_);
  if (dir.exists()) {
    QFileInfoList entries =
        dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
      if (entry.isDir()) {
        QDir subDir(entry.absoluteFilePath());
        QFileInfoList plugins = subDir.entryInfoList(
            QStringList() << "*.dll" << "*.so" << "*.dylib", QDir::Files);
        for (const QFileInfo &plugin : plugins)
          paths.append(plugin.absoluteFilePath());
      } else if (entry.suffix() == "dll" || entry.suffix() == "so" ||
                 entry.suffix() == "dylib") {
        paths.append(entry.absoluteFilePath());
      }
    }
  }
  return paths;
}

void PluginSettingPage::Impl::loadPlugins(PluginSettingPage *page) {
  if (!pluginTable_)
    return;
  pluginTable_->setRowCount(0);
  QStringList pluginPaths = getPluginPaths();
  for (const QString &path : pluginPaths) {
    QPluginLoader loader(path);
    QJsonObject metaData = loader.metaData();
    int row = pluginTable_->rowCount();
    pluginTable_->insertRow(row);
    QString name = metaData.value("Name").toString();
    if (name.isEmpty()) {
      QFileInfo info(path);
      name = info.baseName();
    }
    pluginTable_->setItem(row, 0, new QTableWidgetItem(name));
    pluginTable_->setItem(
        row, 1, new QTableWidgetItem(metaData.value("Version").toString()));
    QString vendor = metaData.value("Vendor").toString();
    if (vendor.isEmpty())
      vendor = metaData.value("Author").toString();
    pluginTable_->setItem(row, 2, new QTableWidgetItem(vendor));
    pluginTable_->setItem(
        row, 3, new QTableWidgetItem(metaData.value("Description").toString()));
    QString status =
        loader.isLoaded() ? "Loaded" : (loader.load() ? "Loaded" : "Failed");
    pluginTable_->setItem(row, 4, new QTableWidgetItem(status));
    pluginTable_->item(row, 0)->setData(Qt::UserRole, path);
  }
  pluginTable_->resizeColumnsToContents();
}

PluginSettingPage::PluginSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Plugin settings"));
  setAccessibleDescription(QStringLiteral("View installed plugins and manage plugin loading"));
  auto *mainLayout = new QVBoxLayout(this);
  auto *infoGroup = new QGroupBox("Plugin Directory", this);
  auto *infoLayout = new QHBoxLayout(infoGroup);
  auto *dirLabel = new QLabel(impl_->pluginDirectory_, this);
  {
    QPalette pal = dirLabel->palette();
    pal.setColor(QPalette::WindowText, Qt::gray);
    dirLabel->setPalette(pal);
  }
  infoLayout->addWidget(dirLabel);
  impl_->openFolderButton_ = new QPushButton("Open Folder", this);
  impl_->openFolderButton_->setAccessibleName(QStringLiteral("Open plugin folder"));
  impl_->openFolderButton_->setAccessibleDescription(QStringLiteral("Open the folder containing installed plugins"));
  infoLayout->addWidget(impl_->openFolderButton_);
  mainLayout->addWidget(infoGroup);
  auto *tableGroup = new QGroupBox("Installed Plugins", this);
  auto *tableLayout = new QVBoxLayout(tableGroup);
  impl_->pluginTable_ = new QTableWidget(this);
  impl_->pluginTable_->setAccessibleName(QStringLiteral("Installed plugins table"));
  impl_->pluginTable_->setAccessibleDescription(QStringLiteral("List of installed plugins with name, version, vendor, description, and status"));
  impl_->pluginTable_->setColumnCount(5);
  impl_->pluginTable_->setHorizontalHeaderLabels(
      {"Name", "Version", "Vendor", "Description", "Status"});
  impl_->pluginTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
  impl_->pluginTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  impl_->pluginTable_->horizontalHeader()->setStretchLastSection(true);
  tableLayout->addWidget(impl_->pluginTable_);
  mainLayout->addWidget(tableGroup);
  auto *buttonLayout = new QHBoxLayout();
  impl_->refreshButton_ = new QPushButton("Refresh", this);
  impl_->refreshButton_->setAccessibleName(QStringLiteral("Refresh plugin list"));
  impl_->refreshButton_->setAccessibleDescription(QStringLiteral("Rescan the plugin folder"));
  buttonLayout->addWidget(impl_->refreshButton_);
  buttonLayout->addStretch();
  auto *unloadButton = new QPushButton("Unload Selected", this);
  unloadButton->setAccessibleName(QStringLiteral("Unload selected plugins"));
  unloadButton->setAccessibleDescription(QStringLiteral("Unload the selected plugins"));
  buttonLayout->addWidget(unloadButton);
  auto *loadButton = new QPushButton("Load Selected", this);
  loadButton->setAccessibleName(QStringLiteral("Load selected plugins"));
  loadButton->setAccessibleDescription(QStringLiteral("Load the selected plugins"));
  buttonLayout->addWidget(loadButton);
  mainLayout->addLayout(buttonLayout);
  impl_->loadPlugins(this);
  connect(impl_->refreshButton_, &QPushButton::clicked, this,
          [this]() { impl_->loadPlugins(this); });
  connect(impl_->openFolderButton_, &QPushButton::clicked, this, [this]() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(impl_->pluginDirectory_));
  });
  connect(unloadButton, &QPushButton::clicked, this, [this]() {
    QModelIndexList selected =
        impl_->pluginTable_->selectionModel()->selectedRows();
    if (selected.isEmpty()) {
      QMessageBox::information(this, "Unload Plugin",
                               "Please select a plugin to unload.");
      return;
    }
    for (const QModelIndex &index : selected) {
      QString path = impl_->pluginTable_->item(index.row(), 0)
                         ->data(Qt::UserRole)
                         .toString();
      QPluginLoader loader(path);
      if (loader.isLoaded())
        loader.unload();
    }
    impl_->loadPlugins(this);
  });
  connect(loadButton, &QPushButton::clicked, this, [this]() {
    QModelIndexList selected =
        impl_->pluginTable_->selectionModel()->selectedRows();
    if (selected.isEmpty()) {
      QMessageBox::information(this, "Load Plugin",
                               "Please select a plugin to load.");
      return;
    }
    for (const QModelIndex &index : selected) {
      QString path = impl_->pluginTable_->item(index.row(), 0)
                         ->data(Qt::UserRole)
                         .toString();
      QPluginLoader loader(path);
      if (!loader.isLoaded())
        loader.load();
    }
    impl_->loadPlugins(this);
  });
}

PluginSettingPage::~PluginSettingPage() { delete impl_; }
QVector<QWidget *> PluginSettingPage::settingWidgets() const {
  return QVector<QWidget *>();
}
void PluginSettingPage::loadSettings() {
  if (impl_)
    impl_->loadPlugins(this);
}
void PluginSettingPage::saveSettings() {}
QList<SettingItemInfo> PluginSettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  if (impl_ && impl_->pluginTable_) {
    items.push_back({"Installed plugins",
                     "List of installed plugins with name, version, vendor, description, and status",
                     "Plugins", impl_->pluginTable_, ""});
  }
  if (impl_ && impl_->refreshButton_) {
    items.push_back({"Refresh plugin list",
                     "Rescan the plugin folder",
                     "Plugins", impl_->refreshButton_, ""});
  }
  if (impl_ && impl_->openFolderButton_) {
    items.push_back({"Open plugin folder",
                     "Open the folder containing installed plugins",
                     "Plugins", impl_->openFolderButton_, ""});
  }
  return items;
}

// AISettingPage Implementation
class AISettingPage::Impl {
public:
  Impl() = default;
  ~Impl() = default;
  QLabel *label_ = nullptr;
  Artifact::ArtifactAICloudSettingsWidget *cloudSettings_ = nullptr;
};

W_OBJECT_IMPL(AISettingPage)

AISettingPage::AISettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("AI connection settings"));
  setAccessibleDescription(QStringLiteral("Configure the isolated cloud AI connection settings"));
  auto *layout = new QVBoxLayout(this);
  impl_->label_ = new QLabel(
      QStringLiteral("Cloud AI connection settings are isolated here."), this);
  impl_->label_->setAccessibleName(QStringLiteral("AI settings description"));
  impl_->label_->setWordWrap(true);
  layout->addWidget(impl_->label_);
  impl_->cloudSettings_ = new Artifact::ArtifactAICloudSettingsWidget(this);
  impl_->cloudSettings_->setAccessibleName(QStringLiteral("Cloud AI connection settings"));
  impl_->cloudSettings_->setAccessibleDescription(QStringLiteral("Configure cloud AI connection options"));
  layout->addWidget(impl_->cloudSettings_);
  layout->addStretch();
}

AISettingPage::~AISettingPage() { delete impl_; }

QVector<QWidget *> AISettingPage::settingWidgets() const { return {}; }

void AISettingPage::loadSettings() {
  if (impl_->cloudSettings_) {
    impl_->cloudSettings_->loadSettings();
  }
}
void AISettingPage::saveSettings() {
  if (impl_->cloudSettings_) {
    impl_->cloudSettings_->saveSettings();
  }
}
QList<SettingItemInfo> AISettingPage::searchableItems() const {
  QList<SettingItemInfo> items;
  if (impl_ && impl_->cloudSettings_) {
    items.push_back({"Cloud AI connection settings",
                     "Configure the isolated cloud AI connection settings",
                     "AI", impl_->cloudSettings_, ""});
  }
  return items;
}

// ── AudioScrubSettingPage ──────────────────────────
class AudioScrubSettingPage::Impl {
public:
  QCheckBox *enabledCheckBox_;
  QComboBox *latencyCombo_;
  QDoubleSpinBox *volumeScaleSpinBox_;
};

AudioScrubSettingPage::AudioScrubSettingPage(QWidget *parent)
    : QWidget(parent), impl_(new Impl()) {
  setAccessibleName(QStringLiteral("Audio scrubbing settings"));
  setAccessibleDescription(QStringLiteral("Configure audio preview while dragging the timeline"));
  auto *mainLayout = new QVBoxLayout(this);

  auto *group = new QGroupBox(QStringLiteral("Audio Scrubbing"), this);
  auto *layout = new QVBoxLayout(group);

  impl_->enabledCheckBox_ =
      new QCheckBox(QStringLiteral("Enable audio scrubbing during timeline drag"), this);
  impl_->enabledCheckBox_->setAccessibleName(QStringLiteral("Enable audio scrubbing during timeline drag"));
  impl_->enabledCheckBox_->setAccessibleDescription(QStringLiteral("Play a short audio preview while scrubbing the timeline"));
  layout->addWidget(impl_->enabledCheckBox_);
  layout->addWidget(new QLabel(
      QStringLiteral("When enabled, the timeline plays a short preview while you scrub."), this));

  auto *latencyRow = new QHBoxLayout();
  latencyRow->addWidget(new QLabel(QStringLiteral("Latency target:"), this));
  impl_->latencyCombo_ = new QComboBox(this);
  impl_->latencyCombo_->setAccessibleName(QStringLiteral("Audio scrubbing latency target"));
  impl_->latencyCombo_->setAccessibleDescription(QStringLiteral("Choose the response latency for audio scrubbing"));
  impl_->latencyCombo_->addItems({
      QStringLiteral("5 ms"),
      QStringLiteral("10 ms"),
      QStringLiteral("20 ms"),
      QStringLiteral("50 ms"),
  });
  latencyRow->addWidget(impl_->latencyCombo_);
  latencyRow->addStretch();
  layout->addLayout(latencyRow);
  layout->addWidget(new QLabel(
      QStringLiteral("Lower latency reacts faster; higher values are steadier on slow systems."), this));

  auto *volumeRow = new QHBoxLayout();
  volumeRow->addWidget(new QLabel(QStringLiteral("Volume scale:"), this));
  impl_->volumeScaleSpinBox_ = new QDoubleSpinBox(this);
  impl_->volumeScaleSpinBox_->setAccessibleName(QStringLiteral("Audio scrubbing volume scale"));
  impl_->volumeScaleSpinBox_->setAccessibleDescription(QStringLiteral("Set the volume of the audio scrubbing preview"));
  impl_->volumeScaleSpinBox_->setRange(0.0, 1.0);
  impl_->volumeScaleSpinBox_->setSingleStep(0.05);
  impl_->volumeScaleSpinBox_->setDecimals(2);
  impl_->volumeScaleSpinBox_->setValue(0.5);
  volumeRow->addWidget(impl_->volumeScaleSpinBox_);
  volumeRow->addStretch();
  layout->addLayout(volumeRow);
  layout->addWidget(new QLabel(
      QStringLiteral("Volume scales the scrub preview, independent of normal playback."), this));

  mainLayout->addWidget(group);
  mainLayout->addStretch();
}

AudioScrubSettingPage::~AudioScrubSettingPage() { delete impl_; }

void AudioScrubSettingPage::loadSettings() {
  auto &ctrl = Artifact::ArtifactAudioScrubController::instance();
  impl_->enabledCheckBox_->setChecked(ctrl.isEnabled());
  const int latency = ctrl.latencyTargetMs();
  int idx = 0;
  if (latency <= 5) idx = 0;
  else if (latency <= 10) idx = 1;
  else if (latency <= 20) idx = 2;
  else idx = 3;
  impl_->latencyCombo_->setCurrentIndex(idx);
  impl_->volumeScaleSpinBox_->setValue(ctrl.volumeScale());
}

void AudioScrubSettingPage::saveSettings() {
  auto &ctrl = Artifact::ArtifactAudioScrubController::instance();
  ctrl.setEnabled(impl_->enabledCheckBox_->isChecked());
  static constexpr int kLatencyValues[] = {5, 10, 20, 50};
  const int latencyMs = kLatencyValues[qMin(3, impl_->latencyCombo_->currentIndex())];
  ctrl.setLatencyTargetMs(latencyMs);
  ctrl.setVolumeScale(static_cast<float>(impl_->volumeScaleSpinBox_->value()));
  ctrl.saveSettings();
}

QList<SettingItemInfo> AudioScrubSettingPage::searchableItems() const {
  if (!impl_) return {};
  return {
      {QStringLiteral("Audio scrubbing"), QStringLiteral("Play audio while dragging the timeline"), QStringLiteral("Audio Scrubbing"), impl_->enabledCheckBox_},
      {QStringLiteral("Scrubbing latency"), QStringLiteral("Latency target for audio scrubbing"), QStringLiteral("Audio Scrubbing"), impl_->latencyCombo_},
      {QStringLiteral("Scrubbing volume"), QStringLiteral("Volume scale for audio scrubbing"), QStringLiteral("Audio Scrubbing"), impl_->volumeScaleSpinBox_},
  };
}

void ApplicationSettingDialog::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  loadSettings();
}

}; // namespace ArtifactCore
