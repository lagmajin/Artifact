module;
#include <utility>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <wobjectimpl.h>
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QList>
#include <QPushButton>
#include <QFileDialog>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QSize>
#include <numeric>
#include <QLabel>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QVariant>
#include <QVariantMap>
#include <QCheckBox>
#include <QGroupBox>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStringList>
#include <QTime>
#include <QTimeEdit>
#include <QVector>
#include <QCoreApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QPalette>
#include <QColor>
#include <QFont>
#include <QMessageBox>
module Artifact.Widget.Dialog.RenderOutputSetting;

import Artifact.Widgets.DialogButtons;
import Encoder.FFmpegEncoder;
import Artifact.Render.Queue.Encoder;
import Artifact.Render.Queue.Presets;
import Artifact.Render.Queue.Service;
import Artifact.Render.Queue.Encoder;
import Artifact.Widgets.RelativeSpinBox;
import Translation.Manager;
import Time.Code;
import Utils.Id;


namespace Artifact
{
bool resolveRenderMatrixComposition(
    ArtifactCore::CompositionID& compositionId,
    QString& compositionName,
    bool& projectServiceAvailable,
    QSize* compositionSize = nullptr,
    double* durationSeconds = nullptr);

 namespace {

 // The project intentionally avoids adding new Qt signal/slot wiring.  This
 // button keeps a small, local dialog action explicit without widening the
 // dialog's public event surface.
 class CallbackButton final : public QPushButton
 {
 public:
  explicit CallbackButton(const QString& text, QWidget* parent = nullptr)
      : QPushButton(text, parent)
  {
  }

  void setClickHandler(std::function<void()> handler)
  {
   handler_ = std::move(handler);
  }

 protected:
  void nextCheckState() override
  {
   // Qt routes pointer, keyboard, and programmatic activation through here.
   QPushButton::nextCheckState();
   const auto handler = handler_;
   if (handler) {
    handler();
   }
  }

 private:
  std::function<void()> handler_;
 };

 static void applyRenderDialogPalette(QWidget& dialog)
 {
  QPalette palette = dialog.palette();
  palette.setColor(QPalette::Window, QColor(QStringLiteral("#181B20")));
  palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#E9EDF3")));
  palette.setColor(QPalette::Base, QColor(QStringLiteral("#20242B")));
  palette.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#252930")));
  palette.setColor(QPalette::Text, QColor(QStringLiteral("#E9EDF3")));
  palette.setColor(QPalette::Button, QColor(QStringLiteral("#292E37")));
  palette.setColor(QPalette::ButtonText, QColor(QStringLiteral("#E9EDF3")));
  palette.setColor(QPalette::Highlight, QColor(QStringLiteral("#3E6392")));
  palette.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
  palette.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#B2BBC8")));
  for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
   palette.setColor(QPalette::Disabled, role, QColor(QStringLiteral("#8993A1")));
  }
  dialog.setPalette(palette);
 }

 static void applyPrimaryRenderButtonPalette(QPushButton& button)
 {
  QPalette palette = button.palette();
  palette.setColor(QPalette::Active, QPalette::Button, palette.color(QPalette::Active, QPalette::Highlight));
  palette.setColor(QPalette::Inactive, QPalette::Button, palette.color(QPalette::Inactive, QPalette::Highlight));
  palette.setColor(QPalette::Active, QPalette::ButtonText, palette.color(QPalette::Active, QPalette::HighlightedText));
  palette.setColor(QPalette::Inactive, QPalette::ButtonText, palette.color(QPalette::Inactive, QPalette::HighlightedText));
  button.setPalette(palette);
 }

 static QString formatEstimatedBytes(qint64 bytes);

 static qint64 planningSizeBytes(long double bitsPerSecond, long double durationSeconds)
 {
  if (bitsPerSecond <= 0.0L || durationSeconds <= 0.0L) {
   return 0;
  }
  // Allow for bitrate variation and container overhead.
  const long double bytes = std::ceil(bitsPerSecond * durationSeconds / 8.0L * 1.2L);
  if (!std::isfinite(bytes) || bytes >= static_cast<long double>(std::numeric_limits<qint64>::max())) {
   return 0;
  }
  return static_cast<qint64>(bytes);
 }

 class RenderMatrixDialog final : public QDialog
 {
 public:
  explicit RenderMatrixDialog(QWidget* parent = nullptr)
      : QDialog(parent)
  {
   applyRenderDialogPalette(*this);
   setWindowTitle(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix"), QStringLiteral("レンダーマトリックス")));
   setAccessibleName(QStringLiteral("Render matrix"));
   setAccessibleDescription(QStringLiteral(
       "Create several output jobs for the current composition from purpose-based presets"));
   setMinimumSize(980, 620);

   auto* mainLayout = new QVBoxLayout(this);
   mainLayout->setContentsMargins(16, 16, 16, 16);
   mainLayout->setSpacing(12);

   auto* header = new QFrame(this);
   header->setFrameShape(QFrame::StyledPanel);
   header->setFrameShadow(QFrame::Raised);
   QPalette headerPalette = header->palette();
   headerPalette.setColor(QPalette::Window, QColor(QStringLiteral("#20242B")));
   header->setPalette(headerPalette);
   header->setAutoFillBackground(true);
   auto* headerLayout = new QVBoxLayout(header);
   headerLayout->setContentsMargins(14, 12, 14, 12);
   auto* title = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.matrix_subtitle"), QStringLiteral("同じコンポジションから、用途別の出力をまとめて作成")), header);
   QFont titleFont = title->font();
   titleFont.setBold(true);
   titleFont.setPointSize(titleFont.pointSize() + 2);
   title->setFont(titleFont);
   auto* subtitle = new QLabel(
       TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variations_note"), QStringLiteral("選択したバリエーションはレンダーキューへ個別ジョブとして追加されます。")), header);
   subtitle->setWordWrap(true);
   headerLayout->addWidget(title);
   headerLayout->addWidget(subtitle);

   auto* contentLayout = new QHBoxLayout();
   contentLayout->setSpacing(12);
   auto* variantsGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.output_variations"), QStringLiteral("出力バリエーション")), this);
   auto* variantsLayout = new QVBoxLayout(variantsGroup);
   variantsLayout->setSpacing(8);
   variantDetails_ = new QStackedWidget(this);
   ArtifactCore::CompositionID compositionId;
   QString compositionName;
   bool projectServiceAvailable = false;
   resolveRenderMatrixComposition(compositionId, compositionName,
                                  projectServiceAvailable, &compositionSize_);
   addVariant(variantsLayout, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_pc"), QStringLiteral("PC 配布版")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_high_quality"), QStringLiteral("高画質配布(H.264 MP4)")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.recommended_summary"), QStringLiteral("16:9  •  MP4 / H.264  •  透過なし")),
              QStringLiteral("h264_mp4_high"), 1920, 1080, true);
   addVariant(variantsLayout, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_mobile"), QStringLiteral("スマホ版")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_standard"), QStringLiteral("標準配布(H.264 MP4)")),
              QStringLiteral("9:16  •  1080 × 1920  •  MP4 / H.264"),
              QStringLiteral("h264_mp4_standard"), 1080, 1920, true);
   addVariant(variantsLayout, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.intermediate_short"), QStringLiteral("編集用中間素材")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_editing"), QStringLiteral("編集ソフト用(ProRes 4444 MOV)")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.high_quality_alpha"), QStringLiteral("高品質  •  Alpha / Straight を想定")),
              QStringLiteral("prores_4444_mov"), 1920, 1080, true);
   addVariant(variantsLayout, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_review"), QStringLiteral("レビュー版")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.variant_webm"), QStringLiteral("背景透過動画(WebM/VP9)")),
              TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_web"), QStringLiteral("Web 確認・透過素材の共有向け")),
              QStringLiteral("webm_vp9"), 1920, 1080, false);
   variantsLayout->addStretch(1);

   contentLayout->addWidget(variantsGroup, 3);
   contentLayout->addWidget(variantDetails_, 4);

   const DialogButtonRow buttons = createDialogButtonRow(
       this, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.add_selected_to_queue"), QStringLiteral("選択した出力をキューに追加")), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.cancel"), QStringLiteral("キャンセル")));
   auto* queueButton = new CallbackButton(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.add_selected_to_queue"), QStringLiteral("選択した出力をキューに追加")), buttons.widget);
   queueButton->setDefault(true);
   queueButton->setAccessibleName(QStringLiteral("Add selected render matrix outputs to queue"));
   queueButton->setClickHandler([this]() { queueSelected(false); });
   auto* renderButton = new CallbackButton(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.matrix_render_selected"), QStringLiteral("Render selected outputs")), buttons.widget);
   renderButton->setAutoDefault(false);
   applyPrimaryRenderButtonPalette(*renderButton);
   renderButton->setClickHandler([this]() { queueSelected(true); });
   auto* buttonLayout = static_cast<QHBoxLayout*>(buttons.widget->layout());
   if (buttonLayout) {
    buttonLayout->removeWidget(buttons.okButton);
    buttons.okButton->deleteLater();
    buttonLayout->insertWidget(std::max(0, buttonLayout->count() - 1), queueButton);
    buttonLayout->addWidget(renderButton);
   }
   if (buttonLayout && buttons.cancelButton) {
    auto* cancelButton = new CallbackButton(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.cancel"), QStringLiteral("キャンセル")), buttons.widget);
    cancelButton->setClickHandler([this]() { reject(); });
    buttonLayout->replaceWidget(buttons.cancelButton, cancelButton);
    buttons.cancelButton->deleteLater();
   }

   mainLayout->addWidget(header);
   mainLayout->addLayout(contentLayout, 1);
   const QString folderLabel = TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.matrix_output_folder"), QStringLiteral("Output folder"));
   auto* folderRow = new QHBoxLayout();
   auto* folderCaption = new QLabel(folderLabel, this);
   outputFolder_ = new QLineEdit(this);
   outputFolder_->setReadOnly(true);
   outputFolder_->setAccessibleName(folderLabel);
   auto* chooseFolder = new CallbackButton(folderLabel + QStringLiteral("…"), this);
   chooseFolder->setAutoDefault(false);
   chooseFolder->setClickHandler([this, folderLabel]() {
    const QString selected = QFileDialog::getExistingDirectory(this, folderLabel, outputFolder_->text());
    if (!selected.isEmpty()) {
     outputFolder_->setText(QDir::toNativeSeparators(selected));
    }
   });
   folderRow->addWidget(folderCaption);
   folderRow->addWidget(outputFolder_, 1);
   folderRow->addWidget(chooseFolder);
   mainLayout->addLayout(folderRow);
   auto* sizeNote = new QLabel(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.matrix_size_note"),
       QStringLiteral("Total size is unavailable for these presets. Check the estimate in the render queue after choosing bitrate settings.")), this);
   sizeNote->setWordWrap(true);
   auto* estimateRow = new QHBoxLayout();
   auto* refreshEstimate = new CallbackButton(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.matrix_calculate_estimate"),
       QStringLiteral("Calculate size estimate")), this);
   refreshEstimate->setAutoDefault(false);
   refreshEstimate->setClickHandler([this, sizeNote]() {
    int estimatedCount = 0;
    int selectedCount = 0;
    qint64 totalKbps = 0;
    for (const auto& variant : variants_) {
     if (!variant.enabled->isChecked()) {
      continue;
     }
     ++selectedCount;
     const int bitrate = variant.requestedBitrate();
     if (bitrate > 0) {
      totalKbps += bitrate;
      ++estimatedCount;
     }
    }
    double durationSeconds = 0.0;
    ArtifactCore::CompositionID compositionId;
    QString compositionName;
    bool projectServiceAvailable = false;
    resolveRenderMatrixComposition(compositionId, compositionName, projectServiceAvailable,
                                   nullptr, &durationSeconds);
    const qint64 bytes = planningSizeBytes(totalKbps * 1000.0L, durationSeconds);
    if (bytes == 0) {
     sizeNote->setText(TranslationManager::instance().tr(
         QStringLiteral("dialog.render_output.matrix_size_note"),
         QStringLiteral("Choose a bitrate and an active composition to estimate video size.")));
     return;
    }
    sizeNote->setText(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.matrix_estimate_result"),
        QStringLiteral("Video estimate for %1 of %2 selected outputs: ~%3 (includes 20% margin; audio excluded)."))
        .arg(estimatedCount).arg(selectedCount).arg(formatEstimatedBytes(bytes)));
   });
   estimateRow->addWidget(sizeNote, 1);
   estimateRow->addWidget(refreshEstimate);
   mainLayout->addLayout(estimateRow);
   mainLayout->addWidget(buttons.widget);
  }

 private:
  struct Variant {
   QCheckBox* enabled = nullptr;
   QString presetId;
   QSpinBox* width = nullptr;
   QSpinBox* height = nullptr;
   bool preserveAlpha = false;
   QSpinBox* bitrate = nullptr;
   QCheckBox* useBitrate = nullptr;

   int requestedBitrate() const
   {
    return useBitrate && useBitrate->isChecked() ? bitrate->value() : 0;
   }
   QFrame* row = nullptr;
   QWidget* page = nullptr;
  };

  void selectVariantPage(QWidget* page)
  {
   variantDetails_->setCurrentWidget(page);
   for (const auto& variant : variants_) {
    const bool selected = variant.page == page;
    variant.row->setAutoFillBackground(selected);
    variant.row->setFrameShadow(selected ? QFrame::Raised : QFrame::Plain);
   }
  }

  void addVariant(QVBoxLayout* layout, const QString& label,
                  const QString& presetName, const QString& detail,
                  const QString& presetId, int width, int height, bool enabled)
  {
   auto* row = new QFrame(this);
   row->setFrameShape(QFrame::StyledPanel);
   row->setFrameShadow(QFrame::Plain);
   auto* rowLayout = new QVBoxLayout(row);
   rowLayout->setContentsMargins(10, 8, 10, 8);
   auto* check = new QCheckBox(label, row);
   check->setChecked(enabled);
   QFont labelFont = check->font();
   labelFont.setBold(true);
   check->setFont(labelFont);
   auto* preset = new QLabel(presetName, row);
   auto* description = new QLabel(detail, row);
   description->setWordWrap(true);
   QPalette presetPalette = preset->palette();
   presetPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#A7BBD2")));
   preset->setPalette(presetPalette);
   rowLayout->addWidget(check);
   rowLayout->addWidget(preset);
   rowLayout->addWidget(description);
   layout->addWidget(row);
   auto* page = new QGroupBox(label, variantDetails_);
   auto* settings = new QFormLayout(page);
   auto* summary = new QLabel(detail, page);
   summary->setWordWrap(true);
   settings->addRow(summary);
   auto* presetSummary = new QLabel(presetName, page);
   presetSummary->setWordWrap(true);
   settings->addRow(presetSummary);
   const bool preserveAlpha = presetId == QStringLiteral("prores_4444_mov")
       || presetId == QStringLiteral("webm_vp9");
   auto* alphaSummary = new QLabel(preserveAlpha
       ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_straight"),
           QStringLiteral("Straight alpha"))
       : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_no_short"),
           QStringLiteral("No alpha")), page);
   settings->addRow(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.matrix_transparency"), QStringLiteral("Transparency")), alphaSummary);
   auto* widthEditor = new QSpinBox(page);
   auto* heightEditor = new QSpinBox(page);
   for (auto* editor : {widthEditor, heightEditor}) {
    editor->setRange(16, 16384);
    editor->setSuffix(QStringLiteral(" px"));
   }
   widthEditor->setValue(width);
   heightEditor->setValue(height);
   QSpinBox* bitrateEditor = nullptr;
   QCheckBox* useBitrate = nullptr;
   if (presetId == QStringLiteral("h264_mp4_standard") || presetId == QStringLiteral("h264_mp4_high")) {
    bitrateEditor = new QSpinBox(page);
    bitrateEditor->setRange(128, 200000);
    bitrateEditor->setSingleStep(100);
    bitrateEditor->setValue(presetId == QStringLiteral("h264_mp4_high") ? 12000 : 8000);
    bitrateEditor->setSuffix(QStringLiteral(" kbps"));
    useBitrate = new QCheckBox(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.rate_control_bitrate"), QStringLiteral("Target bitrate")), page);
    auto* rateControls = new QHBoxLayout();
    rateControls->addWidget(useBitrate);
    rateControls->addWidget(bitrateEditor);
    settings->addRow(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.rate_control"), QStringLiteral("Rate control")), rateControls);
   }
   settings->addRow(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.width"), QStringLiteral("Width")), widthEditor);
   settings->addRow(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.height"), QStringLiteral("Height")), heightEditor);
   auto* preview = new QWidget(page);
   auto* previewLayout = new QHBoxLayout(preview);
   previewLayout->setContentsMargins(0, 0, 0, 0);
   auto* sourceFrame = new QFrame(preview);
   auto* outputFrame = new QFrame(preview);
   for (auto* frame : {sourceFrame, outputFrame}) {
    frame->setFrameShape(QFrame::Box);
    frame->setAutoFillBackground(true);
    previewLayout->addWidget(frame, 0, Qt::AlignCenter);
   }
   auto* dimensions = new QLabel(page);
   dimensions->setWordWrap(true);
   const auto refreshPreview = [this, widthEditor, heightEditor, sourceFrame, outputFrame, dimensions]() {
    const QSize outputSize(widthEditor->value(), heightEditor->value());
    const auto ratio = [](QSize size) {
     const int divisor = std::gcd(size.width(), size.height());
     return QStringLiteral("%1:%2").arg(size.width() / divisor).arg(size.height() / divisor);
    };
    const auto setOutlineSize = [](QFrame* frame, QSize size) {
     const QSize scaled = size.scaled(128, 80, Qt::KeepAspectRatio);
     frame->setFixedSize(std::max(2, scaled.width()), std::max(2, scaled.height()));
    };
    const bool hasSource = compositionSize_.width() > 0 && compositionSize_.height() > 0;
    sourceFrame->setVisible(hasSource);
    if (hasSource) {
     setOutlineSize(sourceFrame, compositionSize_);
    }
    setOutlineSize(outputFrame, outputSize);
    dimensions->setText(hasSource ? QStringLiteral("%1 → %2").arg(ratio(compositionSize_), ratio(outputSize))
                                  : ratio(outputSize));
   };
   auto* refresh = new CallbackButton(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.refresh_aspect_preview"),
       QStringLiteral("Update aspect ratio preview")), page);
   refresh->setClickHandler(refreshPreview);
   settings->addRow(preview);
   settings->addRow(dimensions);
   settings->addRow(refresh);
   refreshPreview();
   variantDetails_->addWidget(page);
   QPalette rowPalette = row->palette();
   rowPalette.setColor(QPalette::Window, QColor(QStringLiteral("#252F40")));
   row->setPalette(rowPalette);
   auto* showSettings = new CallbackButton(TranslationManager::instance().tr(
       QStringLiteral("dialog.render_output.output_details"), QStringLiteral("出力の詳細")), row);
   showSettings->setAccessibleDescription(label);
   showSettings->setClickHandler([this, page, refreshPreview]() {
    refreshPreview();
    selectVariantPage(page);
   });
   rowLayout->addWidget(showSettings);
   variants_.push_back({check, presetId, widthEditor, heightEditor, preserveAlpha, bitrateEditor, useBitrate, row, page});
   if (variantDetails_->currentWidget() == page) {
    selectVariantPage(page);
   }
  }

  void queueSelected(bool startNow)
  {
   QVector<const Variant*> selectedVariants;
   QVector<QString> presetIds;
   for (const Variant& variant : variants_) {
    if (variant.enabled && variant.enabled->isChecked()) {
     selectedVariants.push_back(&variant);
     presetIds.push_back(variant.presetId);
    }
   }
   if (presetIds.isEmpty()) {
    QMessageBox::information(this, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix"), QStringLiteral("レンダーマトリックス")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.render_output.select_at_least_one"), QStringLiteral("少なくとも1つの出力を選択してください。")));
    return;
   }
   for (const Variant* variant : selectedVariants) {
    const auto* preset = ArtifactRenderFormatPresetManager::instance().findPresetById(variant->presetId);
    if (preset && preset->codec.compare(QStringLiteral("h264"), Qt::CaseInsensitive) == 0
        && (variant->width->value() % 2 != 0 || variant->height->value() % 2 != 0)) {
     selectVariantPage(variant->page);
     QMessageBox::warning(this, windowTitle(), TranslationManager::instance().tr(
         QStringLiteral("dialog.render_output.matrix_even_dimensions"),
         QStringLiteral("%1: H.264 requires even width and height.")).arg(variant->enabled->text()));
     (variant->width->value() % 2 != 0 ? variant->width : variant->height)->setFocus();
     return;
    }
   }
   ArtifactCore::CompositionID compositionId;
   QString compositionName;
   bool projectServiceAvailable = false;
   const bool hasComposition = resolveRenderMatrixComposition(
       compositionId, compositionName, projectServiceAvailable);
   if (!hasComposition && !projectServiceAvailable) {
    QMessageBox::warning(this, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix"), QStringLiteral("レンダーマトリックス")),
                         TranslationManager::instance().tr(QStringLiteral("dialog.render_output.project_service_unavailable"), QStringLiteral("Project Service を利用できません。")));
    return;
   }
   if (!hasComposition) {
    QMessageBox::information(this, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix"), QStringLiteral("レンダーマトリックス")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.render_output.no_active_composition"), QStringLiteral("アクティブなコンポジションがありません。")));
    return;
   }
   auto* queueService = ArtifactRenderQueueService::instance();
   if (!queueService) {
    QMessageBox::warning(this, TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix"), QStringLiteral("レンダーマトリックス")),
                         TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_queue_unavailable"), QStringLiteral("Render Queue を利用できません。")));
    return;
   }
   const QString outputFolder = outputFolder_->text();
   if (!outputFolder.isEmpty() && !QFileInfo(outputFolder).isDir()) {
    QMessageBox::warning(this, windowTitle(), TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.matrix_folder_missing"),
        QStringLiteral("The output folder no longer exists. Choose another folder.")));
    return;
   }
   QList<int> configuredIndices;
   const int firstAddedJobIndex = queueService->jobCount();
   queueService->addMultipleRenderQueuesForComposition(
       compositionId, compositionName, presetIds);
   for (int index = 0; index < selectedVariants.size(); ++index) {
    const Variant* variant = selectedVariants.at(index);
    QString format;
    QString codec;
    QString codecProfile;
    int width = 0;
    int height = 0;
    double frameRate = 0.0;
    int bitrate = 0;
    const int jobIndex = firstAddedJobIndex + index;
    if (!variant || !queueService->jobOutputSettingsAt(
            jobIndex, &format, &codec, &codecProfile, &width, &height, &frameRate, &bitrate)) {
     continue;
    }
    const int requestedBitrate = variant->requestedBitrate();
    queueService->setJobOutputSettingsAt(
        jobIndex, format, codec, codecProfile, variant->width->value(), variant->height->value(),
        frameRate, requestedBitrate > 0 ? requestedBitrate : bitrate);
    if (requestedBitrate > 0) {
     queueService->setJobRateControlModeAt(jobIndex, ArtifactRenderJob::RateControlMode::Bitrate);
    }
    queueService->setJobSelectiveSettingsAt(jobIndex, {
        {QStringLiteral("resolutionPreset"), static_cast<int>(ArtifactRenderJob::ResolutionPreset::Custom)},
    });
    if (variant->preserveAlpha) {
     queueService->setJobAlphaStateAt(jobIndex, QStringLiteral("straight"));
    }
    const QString defaultPath = queueService->jobOutputPathAt(jobIndex);
    if (defaultPath.isEmpty()) {
     continue;
    }
    const QString path = outputFolder.isEmpty() ? defaultPath
        : QDir(outputFolder).filePath(QFileInfo(defaultPath).fileName());
    const QFileInfo info(path);
    const auto isTaken = [queueService, jobIndex](const QString& candidate) {
     if (QFileInfo::exists(candidate)) {
      return true;
     }
     const QString normalized = QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());
     for (int other = 0; other < jobIndex; ++other) {
      const QString otherPath = queueService->jobOutputPathAt(other);
      if (!otherPath.isEmpty()
          && normalized.compare(QDir::cleanPath(QFileInfo(otherPath).absoluteFilePath()),
                                Qt::CaseInsensitive) == 0) {
       return true;
      }
     }
     return false;
    };
    if (isTaken(path)) {
     QString candidate;
     for (int suffix = 2; ; ++suffix) {
      const QString stem = QStringLiteral("%1_%2").arg(info.completeBaseName()).arg(suffix);
      candidate = info.dir().filePath(info.suffix().isEmpty()
          ? stem : stem + QStringLiteral(".") + info.suffix());
      if (!isTaken(candidate)) {
       break;
      }
     }
     queueService->setJobOutputPathAt(jobIndex, candidate);
    } else if (path != defaultPath) {
     queueService->setJobOutputPathAt(jobIndex, path);
    }
    configuredIndices.append(jobIndex);
   }
   if (startNow) {
    const int started = queueService->startRenderQueuesAt(configuredIndices);
    if (started < selectedVariants.size()) {
     QMessageBox::information(this, windowTitle(), TranslationManager::instance().tr(
         QStringLiteral("dialog.render_output.matrix_render_partial"),
         QStringLiteral("Started %1 of %2 outputs. Check the render queue for the remaining jobs."))
         .arg(started).arg(selectedVariants.size()));
    }
   }
   accept();
  }

  QLineEdit* outputFolder_ = nullptr;
  QSize compositionSize_;
  QStackedWidget* variantDetails_ = nullptr;
  QVector<Variant> variants_;
 };

 struct RenderSizeEstimateInputs
 {
  QString format;
  QString codec;
  QString encoderBackend;
  int bitrateKbps = 0;
  // Bitrate mode makes bitrateKbps authoritative on every backend, so the
  // estimate is no longer limited to the hardware pipe backends.
  bool bitrateMode = false;
  bool includeAudio = false;
  QString audioCodec;
  int audioBitrateKbps = 0;
  QString audioChannelMode;
  int audioSampleRate = 0;
  int frameCount = 0;
  double frameRate = 0.0;
 };

 static QString formatEstimatedBytes(const qint64 bytes)
 {
  static const char* const units[] = {"B", "KB", "MB", "GB", "TB"};
  double value = static_cast<double>(bytes);
  int unit = 0;
  while (value >= 1000.0 && unit < 4) {
   value /= 1000.0;
   ++unit;
  }
  const int precision = value < 10.0 && unit > 0 ? 1 : 0;
  return QStringLiteral("%1 %2").arg(QString::number(value, 'f', precision),
                                      QString::fromLatin1(units[unit]));
 }

 static int estimateAudioChannelCount(const QString& mode)
 {
  const QString normalized = mode.trimmed().toLower();
  if (normalized == QStringLiteral("mono")) return 1;
  if (normalized == QStringLiteral("stereo")) return 2;
  if (normalized == QStringLiteral("5.1")) return 6;
  if (normalized == QStringLiteral("7.1")) return 8;
  if (normalized == QStringLiteral("7.1.4")) return 12;
  // Source-compliant audio can have any supported channel layout; use the
  // largest selectable layout so a PCM estimate does not understate it.
  return 12;
 }

 static bool estimateRenderBytes(const RenderSizeEstimateInputs& inputs,
                                 qint64* estimatedBytes)
 {
  if (!estimatedBytes || inputs.frameCount <= 0 || inputs.frameRate <= 0.0
      || inputs.format.contains(QStringLiteral("Sequence"), Qt::CaseInsensitive)
      || inputs.format.compare(QStringLiteral("HTML"), Qt::CaseInsensitive) == 0
      || (!inputs.bitrateMode
          && inputs.encoderBackend.compare(QStringLiteral("pipe-vulkan"), Qt::CaseInsensitive) != 0
          && !inputs.encoderBackend.contains(QStringLiteral("pipe-hw"), Qt::CaseInsensitive))
      || inputs.bitrateKbps <= 0) {
   return false;
  }

  const QString codec = inputs.codec.trimmed().toLower();
  if (codec != QStringLiteral("h.264") && codec != QStringLiteral("h264")
      && codec != QStringLiteral("h.265") && codec != QStringLiteral("h265")
      && codec != QStringLiteral("hevc")) {
   return false;
  }

  const long double durationSeconds =
      static_cast<long double>(inputs.frameCount) / inputs.frameRate;
  long double bitsPerSecond = static_cast<long double>(inputs.bitrateKbps) * 1000.0L;
  if (inputs.includeAudio) {
   if (inputs.audioCodec.compare(QStringLiteral("pcm_s24le"), Qt::CaseInsensitive) == 0
       || inputs.audioCodec.compare(QStringLiteral("pcm"), Qt::CaseInsensitive) == 0) {
    const int sampleRate = inputs.audioSampleRate > 0 ? inputs.audioSampleRate : 48000;
    const int channels = estimateAudioChannelCount(inputs.audioChannelMode);
    bitsPerSecond += static_cast<long double>(sampleRate) * channels * 24.0L;
   } else if (inputs.audioBitrateKbps > 0) {
    bitsPerSecond += static_cast<long double>(inputs.audioBitrateKbps) * 1000.0L;
   }
  }

  *estimatedBytes = planningSizeBytes(bitsPerSecond, durationSeconds);
  return *estimatedBytes > 0;
 }

 struct OutputFramePatternMarker
 {
  int position = -1;
  int length = 0;
 };

 static OutputFramePatternMarker firstOutputFramePatternMarker(
     const QString& fileName)
 {
  OutputFramePatternMarker marker;
  const auto consider = [&marker](int position, int length) {
   if (position >= 0 &&
       (marker.position < 0 || position < marker.position)) {
    marker = OutputFramePatternMarker{position, length};
   }
  };

  const int bracketedHashPosition = fileName.indexOf(QStringLiteral("[####]"));
  consider(bracketedHashPosition, bracketedHashPosition >= 0 ? 6 : 0);
  const int hashPosition = fileName.indexOf(QStringLiteral("####"));
  consider(hashPosition, hashPosition >= 0 ? 4 : 0);
  const int wildcardPosition = fileName.indexOf(QLatin1Char('*'));
  consider(wildcardPosition, wildcardPosition >= 0 ? 1 : 0);
  static const QRegularExpression percentFrameToken(
      QStringLiteral("%(?:0\\d+)?d"));
  const auto percentMatch = percentFrameToken.match(fileName);
  if (percentMatch.hasMatch()) {
   consider(percentMatch.capturedStart(), percentMatch.capturedLength());
  }
  return marker;
 }

 static bool sequenceFramesExist(const QString& outputPath,
                                 const QString& frameExtension,
                                 const QStringList& directoryEntries)
 {
  const QFileInfo info(outputPath);
  QString baseName = info.completeBaseName();
  if (baseName.isEmpty()) baseName = QStringLiteral("render");
  const OutputFramePatternMarker marker =
      firstOutputFramePatternMarker(baseName);
  QString expression = QStringLiteral("^");
  if (marker.position >= 0) {
   expression += QRegularExpression::escape(baseName.left(marker.position));
   expression += QStringLiteral("\\d+");
   expression += QRegularExpression::escape(
       baseName.mid(marker.position + marker.length));
  } else {
   expression += QRegularExpression::escape(baseName);
   expression += QStringLiteral("_\\d+");
  }
  const QString extension = frameExtension.trimmed().isEmpty()
      ? info.suffix() : frameExtension.trimmed();
  if (!extension.isEmpty()) {
   expression += QStringLiteral("\\.") +
                 QRegularExpression::escape(extension);
  }
  expression += QLatin1Char('$');
  QRegularExpression matcher(expression);
#ifdef _WIN32
  matcher.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
#endif
  for (const QString& entry : directoryEntries) {
   if (matcher.match(entry).hasMatch()) return true;
  }
  return false;
 }

 class RenderDestinationPickerDialog final : public QDialog
 {
 public:
  explicit RenderDestinationPickerDialog(const QString& initialPath,
                                         const RenderSizeEstimateInputs& estimateInputs,
                                         QWidget* parent = nullptr)
      : QDialog(parent)
      , estimateInputs_(estimateInputs)
  {
   setWindowTitle(QStringLiteral("Render Destination"));
   setAccessibleName(QStringLiteral("Render destination picker"));
   setMinimumSize(830, 500);
   resize(960, 560);
   const QFileInfo initial(initialPath);
   const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
   const QString defaultDir = documents.isEmpty() ? QDir::homePath() : documents;
   const QString initialDirectory = initialPath.trimmed().isEmpty() ? defaultDir : initial.absolutePath();
   const QString suffix = initial.suffix().isEmpty() ? QStringLiteral("mp4") : initial.suffix();
   const QString baseName = initial.completeBaseName().isEmpty()
       ? QStringLiteral("composition") : initial.completeBaseName();

   auto* root = new QVBoxLayout(this);
   root->setContentsMargins(14, 12, 14, 12);
   root->setSpacing(8);
   auto* title = new QLabel(QStringLiteral("Render Destination"), this);
   QFont titleFont = title->font();
   titleFont.setBold(true);
   title->setFont(titleFont);
   root->addWidget(title);
   auto* content = new QHBoxLayout();
   content->setSpacing(8);
   auto* places = new QGroupBox(QStringLiteral("Places"), this);
   places->setFixedWidth(170);
   auto* placesLayout = new QVBoxLayout(places);
   auto addPlace = [this, placesLayout](const QString& text, const QString& path) {
    auto* button = new CallbackButton(text, this);
    button->setClickHandler([this, path]() { folderEdit_->setText(QDir::toNativeSeparators(path)); updatePreview(); });
    placesLayout->addWidget(button);
   };
   addPlace(QStringLiteral("Desktop"), QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
   addPlace(QStringLiteral("Documents"), documents);
   addPlace(QStringLiteral("Home"), QDir::homePath());
   placesLayout->addStretch();
   auto* native = new CallbackButton(QStringLiteral("System Picker…"), places);
   native->setClickHandler([this]() {
    const QString selected = QFileDialog::getSaveFileName(
        this, QStringLiteral("Select Output File"), outputPath(),
        QStringLiteral("Video (*.mp4 *.mov *.avi *.mkv *.webm);;Image Sequence (*.png *.jpg *.tiff *.bmp *.exr);;All Files (*.*)"));
    if (selected.isEmpty()) return;
    const QFileInfo info(selected);
    folderEdit_->setText(QDir::toNativeSeparators(info.absolutePath()));
    baseEdit_->setText(info.completeBaseName());
    extensionEdit_->setText(info.suffix());
    updatePreview();
   });
   placesLayout->addWidget(native);
   content->addWidget(places);

   auto* controls = new QGroupBox(QStringLiteral("Output naming"), this);
   auto* form = new QFormLayout(controls);
   folderEdit_ = new QLineEdit(QDir::toNativeSeparators(initialDirectory), controls);
   folderEdit_->setAccessibleName(QStringLiteral("Output folder"));
   baseEdit_ = new QLineEdit(baseName, controls);
   baseEdit_->setAccessibleName(QStringLiteral("Output base name"));
   versionSpin_ = new QSpinBox(controls);
   versionSpin_->setRange(1, 9999);
   versionSpin_->setValue(1);
   tokenCheck_ = new QCheckBox(QStringLiteral("Append image-sequence frame token [####]"), controls);
   extensionEdit_ = new QLineEdit(suffix, controls);
   extensionEdit_->setAccessibleName(QStringLiteral("Output extension"));
   auto* note = new QLabel(QStringLiteral("The selected Render Output format remains authoritative. Filename extension can be updated when that format changes."), controls);
   note->setWordWrap(true);
   QPalette notePalette = note->palette();
   notePalette.setColor(QPalette::WindowText, palette().color(QPalette::PlaceholderText));
   note->setPalette(notePalette);
   form->addRow(QStringLiteral("Folder"), folderEdit_);
   form->addRow(QStringLiteral("Base name"), baseEdit_);
   form->addRow(QStringLiteral("Version"), versionSpin_);
   form->addRow(QString(), tokenCheck_);
   form->addRow(QStringLiteral("Extension"), extensionEdit_);
   form->addRow(QString(), note);
   content->addWidget(controls, 1);

   auto* preview = new QFrame(this);
   preview->setFrameShape(QFrame::StyledPanel);
   preview->setFixedWidth(280);
   auto* previewLayout = new QVBoxLayout(preview);
   auto* previewTitle = new QLabel(QStringLiteral("Output preview"), preview);
   QFont previewTitleFont = previewTitle->font();
   previewTitleFont.setBold(true);
   previewTitle->setFont(previewTitleFont);
   previewPath_ = new QLabel(preview);
   previewPath_->setObjectName(QStringLiteral("renderDestinationPreview"));
   previewPath_->setWordWrap(true);
   sizeEstimateLabel_ = new QLabel(preview);
   sizeEstimateLabel_->setObjectName(QStringLiteral("renderDestinationSizeEstimate"));
   sizeEstimateLabel_->setWordWrap(true);
   freeSpaceLabel_ = new QLabel(preview);
   freeSpaceLabel_->setObjectName(QStringLiteral("renderDestinationFreeSpace"));
   freeSpaceLabel_->setWordWrap(true);
   capacityWarningLabel_ = new QLabel(preview);
   capacityWarningLabel_->setObjectName(QStringLiteral("renderDestinationCapacityWarning"));
   capacityWarningLabel_->setWordWrap(true);
   conflictLabel_ = new QLabel(preview);
   conflictLabel_->setWordWrap(true);
   previewLayout->addWidget(previewTitle);
   previewLayout->addWidget(previewPath_);
   previewLayout->addWidget(sizeEstimateLabel_);
   previewLayout->addWidget(freeSpaceLabel_);
   previewLayout->addWidget(capacityWarningLabel_);
   previewLayout->addStretch();
   previewLayout->addWidget(conflictLabel_);
   content->addWidget(preview);
   root->addLayout(content, 1);

   auto* footer = new QHBoxLayout();
   auto* policy = new QLabel(QStringLiteral("Conflict policy: Create next version (no overwrite)"), this);
   QPalette policyPalette = policy->palette();
   policyPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#A7BBD2")));
   policy->setPalette(policyPalette);
   auto* cancel = new CallbackButton(QStringLiteral("Cancel"), this);
   cancel->setClickHandler([this]() { reject(); });
   auto* use = new CallbackButton(QStringLiteral("Use Destination"), this);
   use->setDefault(true);
   use->setClickHandler([this]() { accept(); });
   footer->addWidget(policy);
   footer->addStretch();
#ifdef _WIN32
   footer->addWidget(use);
   footer->addWidget(cancel);
   QWidget::setTabOrder(use, cancel);
#else
   footer->addWidget(cancel);
   footer->addWidget(use);
#endif
   root->addLayout(footer);
   for (QLineEdit* edit : {folderEdit_, baseEdit_, extensionEdit_}) edit->installEventFilter(this);
   versionSpin_->installEventFilter(this);
   tokenCheck_->installEventFilter(this);
   updatePreview();
  }

  QString outputPath()
  {
   int version = versionSpin_->value();
   QString candidate = pathForVersion(version);
   const bool imageSequence =
       Artifact::isImageSequenceContainer(estimateInputs_.format);
   const QString frameExtension = Artifact::sequenceExtension(
       estimateInputs_.format, estimateInputs_.codec);
   const QFileInfo candidateInfo(candidate);
   static const QStringList emptyDirectoryEntries;
   const QStringList& directoryEntries = imageSequence
       ? sequenceOutputDirectoryEntries(candidateInfo)
       : emptyDirectoryEntries;
   while ((QFileInfo(candidate).exists() ||
           (imageSequence && sequenceFramesExist(
                                 candidate, frameExtension, directoryEntries))) &&
          version < 9999) {
    candidate = pathForVersion(++version);
   }
   return candidate;
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
   if (event->type() == QEvent::KeyRelease || event->type() == QEvent::MouseButtonRelease)
    updatePreview();
   return QDialog::eventFilter(watched, event);
  }

 private:
  QString pathForVersion(const int version) const
  {
   const QString folder = QDir::fromNativeSeparators(folderEdit_->text().trimmed());
   const QString base = baseEdit_->text().trimmed().isEmpty() ? QStringLiteral("composition") : baseEdit_->text().trimmed();
   const QString extension = extensionEdit_->text().trimmed().isEmpty() ? QStringLiteral("mp4") : extensionEdit_->text().trimmed();
   const QString token = tokenCheck_->isChecked() ? QStringLiteral("_[####]") : QString();
   return QDir(folder).filePath(QStringLiteral("%1_v%2%3.%4")
       .arg(base).arg(version, 3, 10, QLatin1Char('0')).arg(token, extension));
  }

  const QStringList& sequenceOutputDirectoryEntries(const QFileInfo& info)
  {
   QString directoryKey = QDir::cleanPath(info.dir().absolutePath());
#ifdef _WIN32
   directoryKey = directoryKey.toCaseFolded();
#endif
   if (directoryKey != sequenceOutputDirectoryCachePath_) {
    sequenceOutputDirectoryCachePath_ = directoryKey;
    sequenceOutputDirectoryCacheEntries_ = info.dir().entryList(
        QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
   }
   return sequenceOutputDirectoryCacheEntries_;
  }

  void updatePreview()
  {
   if (!previewPath_ || !conflictLabel_) return;
   const QString candidate = outputPath();
   previewPath_->setText(QDir::toNativeSeparators(candidate));
   updateCapacityPreview(candidate);
   const QString requested = pathForVersion(versionSpin_->value());
   if (candidate == requested) {
    conflictLabel_->setText(QStringLiteral("Available. The current version does not overwrite an existing file."));
    return;
   }
   conflictLabel_->setText(QStringLiteral("A matching output already exists. Preview advanced to the next available version; existing files are never overwritten."));
  }

  void updateCapacityPreview(const QString& candidate)
  {
   const auto tr = [](const QString& key, const QString& fallback) {
    return TranslationManager::instance().tr(key, fallback);
   };
   qint64 estimatedBytes = 0;
   const bool hasEstimate = estimateRenderBytes(estimateInputs_, &estimatedBytes);
   if (hasEstimate) {
    sizeEstimateLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_video"),
        QStringLiteral("Estimated size: ~%1 (target bitrate + 20% margin; actual may vary)"))
        .arg(formatEstimatedBytes(estimatedBytes)));
   } else if (estimateInputs_.format.contains(QStringLiteral("Sequence"), Qt::CaseInsensitive)) {
    sizeEstimateLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_sequence"),
        QStringLiteral("Image sequence size depends on content and compression; no reliable pre-render estimate.")));
   } else {
    sizeEstimateLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_unavailable"),
        QStringLiteral("A reliable estimate needs a known frame range, H.264/H.265, and the Bitrate rate control mode.")));
   }

   QString folder = QFileInfo(candidate).absolutePath();
   QDir existingDirectory(folder);
   while (!existingDirectory.exists()) {
    const QString parentPath = QFileInfo(existingDirectory.absolutePath()).absolutePath();
    if (parentPath == existingDirectory.absolutePath()) break;
    existingDirectory.setPath(parentPath);
   }
   const QStorageInfo storage(existingDirectory.absolutePath());
   if (storage.isValid() && storage.isReady() && storage.bytesAvailable() >= 0) {
    const qint64 freeBytes = storage.bytesAvailable();
    freeSpaceLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_free_space"),
        QStringLiteral("Free space: %1"))
        .arg(formatEstimatedBytes(freeBytes)));
    const bool insufficient = hasEstimate && estimatedBytes > freeBytes;
    capacityWarningLabel_->setVisible(insufficient);
    if (insufficient) {
     capacityWarningLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_insufficient"),
         QStringLiteral("The estimate with its 20% margin exceeds available space.")));
    }
   } else {
    freeSpaceLabel_->setText(tr(QStringLiteral("dialog.render_output.size_estimate_space_unavailable"),
        QStringLiteral("Free space is unavailable for this folder.")));
    capacityWarningLabel_->setVisible(false);
   }
  }

  QLineEdit* folderEdit_ = nullptr;
  QLineEdit* baseEdit_ = nullptr;
  QLineEdit* extensionEdit_ = nullptr;
  QSpinBox* versionSpin_ = nullptr;
  QCheckBox* tokenCheck_ = nullptr;
  QLabel* previewPath_ = nullptr;
  QLabel* conflictLabel_ = nullptr;
  QLabel* sizeEstimateLabel_ = nullptr;
  QLabel* freeSpaceLabel_ = nullptr;
  QLabel* capacityWarningLabel_ = nullptr;
  RenderSizeEstimateInputs estimateInputs_;
  QString sequenceOutputDirectoryCachePath_;
  QStringList sequenceOutputDirectoryCacheEntries_;
 };

 } // namespace
	
 class ArtifactRenderOutputSettingDialog::Impl
 {
 private:

 public:
  Impl();
  ~Impl();
  QLineEdit* outputPathEdit = nullptr;
  QPushButton* browseButton = nullptr;
  QComboBox* presetCombo = nullptr;  // フォーマットプリセット選択
  QComboBox* formatCombo = nullptr;
    QComboBox* codecCombo = nullptr;
    QComboBox* hevcProfileCombo = nullptr;
    QString codecProfile;
  QComboBox* backendCombo = nullptr;
  QLabel* backendInfoLabel = nullptr;
  QLabel* presetSummaryLabel = nullptr;
  QLabel* formatGuideLabel = nullptr;
  QCheckBox* alphaEnabledCheck = nullptr;
  QGroupBox* advancedGroup = nullptr;
  QLabel* advancedAlphaLabel = nullptr;
  QLabel* advancedFilenameLabel = nullptr;
  QLabel* advancedTimecodeLabel = nullptr;
  // Timecode editor. The label above only echoes the source fps; these two carry
  // the actual start Timecode and the drop-frame flag into the render job.
  QTimeEdit* advancedTimecodeEdit = nullptr;
  QCheckBox* advancedDropFrameCheck = nullptr;
  // Bit depth written to image-sequence outputs (8 / 10 / 12 / 16 / 32).
  QComboBox* bitDepthCombo = nullptr;
  // EXR compression method (none / zip / zips / piz / pxr24).
  QComboBox* exrCompressionCombo = nullptr;
  QLabel* advancedColorLabel = nullptr;
  QLabel* advancedEncodeLabel = nullptr;
  QLabel* preflightSummaryLabel = nullptr;
  QLabel* preflightDetailsLabel = nullptr;
  QFrame* playbackGuideFrame = nullptr;
  QFrame* intermediateGuideFrame = nullptr;
  QFrame* noAlphaGuideFrame = nullptr;
  QFrame* alphaGuideFrame = nullptr;
  QFrame* straightGuideFrame = nullptr;
  QFrame* premultipliedGuideFrame = nullptr;
  QLabel* recommendationLabel = nullptr;
  QLabel* transparencyWarningLabel = nullptr;
  QLabel* outputPackageLabel = nullptr;
  double compositionFrameRate = 30.0;
  int estimatedFrameCount = 0;
    QComboBox* renderBackendCombo = nullptr;
  // Alpha contract selection shown next to the backends.
  QComboBox* alphaStateCombo = nullptr;
    QComboBox* resolutionCombo = nullptr;
  QSpinBox* widthSpin = nullptr;
  QSpinBox* heightSpin = nullptr;
  QDoubleSpinBox* fpsSpin = nullptr;
  QSpinBox* bitrateSpin = nullptr;
  // Bit allocation for h264/h265/vp9. Crf keeps the historical constant-quality
  // encode; Bitrate makes bitrateSpin authoritative.
  QComboBox* rateControlCombo = nullptr;
  QSpinBox* crfSpin = nullptr;
  QCheckBox* includeAudioCheck = nullptr;
  QCheckBox* multiChannelCheck = nullptr;
  QCheckBox* deepExportCheck = nullptr;
  QGroupBox* multiChannelGroup = nullptr;
  QCheckBox* beautyChannelCheck = nullptr;
  QCheckBox* alphaChannelCheck = nullptr;
  QCheckBox* depthChannelCheck = nullptr;
  QCheckBox* normalChannelCheck = nullptr;
  QCheckBox* velocityChannelCheck = nullptr;
  QCheckBox* objectIdChannelCheck = nullptr;
  QCheckBox* materialIdChannelCheck = nullptr;
  QCheckBox* albedoChannelCheck = nullptr;
  QCheckBox* emissionChannelCheck = nullptr;
  QCheckBox* positionChannelCheck = nullptr;
  QCheckBox* uvChannelCheck = nullptr;
  QSpinBox* framePaddingSpin = nullptr;
  QComboBox* audioCodecCombo = nullptr;
  QComboBox* audioChannelCombo = nullptr;
  QLineEdit* audioSourcePathEdit = nullptr;
  QComboBox* audioSampleRateCombo = nullptr;
  QSpinBox* audioBitrateSpin = nullptr;
  QWidget* buttonRow = nullptr;
  QPushButton* okButton = nullptr;
  QPushButton* cancelButton = nullptr;

  void handleBrowseClicked(ArtifactRenderOutputSettingDialog* dialog);
  void syncResolutionEditors();
  void syncResolutionPreset();
  void updateBackendInfo();
  static QString resolveFfmpegExePath();
  static bool ffmpegExeSupportsEncoder(const QString& ffmpegPath, const QString& encoderName);
  static void ensureComboContains(QComboBox* combo, const QString& value);
  void loadFormatPresets();
  void applyPresetToEditors(const QString& presetId);
  void updatePresetSummary();
  void updateFormatGuide();
  void updateAdvancedSummary();
  void updateActionLabels();
  void updateFrameRatePreflight();
  void updateRateControlUi();
  void updateMultiChannelUi();
  QString recommendedGuidePresetId() const;
  void updateBeginnerGuide();
  bool hasIncompatibleTransparency(const QString& outputPath = {}) const;
  void updateOutputPackageGuide();
  void updateContainerCompatibility();
  void updateHevcProfileControl();
  QStringList selectedMultiChannelChannels() const;
  void setSelectedMultiChannelChannels(const QStringList& channels);
 static QString normalizeBackend(const QString& backend);
 static QString normalizeRenderBackend(const QString& backend);
 };

 ArtifactRenderOutputSettingDialog::Impl::Impl()
 {

 }

 ArtifactRenderOutputSettingDialog::Impl::~Impl()
 {

 }

 void ArtifactRenderOutputSettingDialog::Impl::handleBrowseClicked(ArtifactRenderOutputSettingDialog* dialog)
 {
      const RenderSizeEstimateInputs estimateInputs{
          .format = dialog->outputFormat(),
          .codec = dialog->codec(),
          .encoderBackend = dialog->encoderBackend(),
          .bitrateKbps = dialog->bitrateKbps(),
          .bitrateMode = dialog->rateControlMode() == QStringLiteral("bitrate"),
          .includeAudio = dialog->includeAudio(),
          .audioCodec = dialog->audioCodec(),
          .audioBitrateKbps = dialog->audioBitrateKbps(),
          .audioChannelMode = dialog->audioChannelMode(),
          .audioSampleRate = dialog->audioSampleRate(),
          .frameCount = estimatedFrameCount,
          .frameRate = dialog->frameRate()};
      RenderDestinationPickerDialog picker(
          outputPathEdit ? outputPathEdit->text() : QString(), estimateInputs, dialog);
      if (picker.exec() != QDialog::Accepted) return;
      const QString filePath = picker.outputPath();
     if (!filePath.isEmpty()) {
         outputPathEdit->setText(filePath);
     }
 }

 void ArtifactRenderOutputSettingDialog::Impl::syncResolutionEditors()
 {
   if (!resolutionCombo || !widthSpin || !heightSpin) {
     return;
   }
   const QString preset = resolutionCombo->currentText();
   if (preset == "3840 x 2160") {
     widthSpin->setValue(3840);
     heightSpin->setValue(2160);
     widthSpin->setEnabled(false);
     heightSpin->setEnabled(false);
     return;
   }
   if (preset == "1920 x 1080") {
     widthSpin->setValue(1920);
     heightSpin->setValue(1080);
     widthSpin->setEnabled(false);
     heightSpin->setEnabled(false);
     return;
   }
   if (preset == "1280 x 720") {
     widthSpin->setValue(1280);
     heightSpin->setValue(720);
     widthSpin->setEnabled(false);
     heightSpin->setEnabled(false);
     return;
   }
   widthSpin->setEnabled(true);
   heightSpin->setEnabled(true);
 }

 void ArtifactRenderOutputSettingDialog::Impl::syncResolutionPreset()
 {
   if (!resolutionCombo || !widthSpin || !heightSpin) {
     return;
   }
   QString preset = "Custom";
   if (widthSpin->value() == 3840 && heightSpin->value() == 2160) {
     preset = "3840 x 2160";
   } else if (widthSpin->value() == 1920 && heightSpin->value() == 1080) {
     preset = "1920 x 1080";
   } else if (widthSpin->value() == 1280 && heightSpin->value() == 720) {
     preset = "1280 x 720";
   }
   const QSignalBlocker blocker(resolutionCombo);
   const int index = resolutionCombo->findText(preset);
   resolutionCombo->setCurrentIndex(index >= 0 ? index : resolutionCombo->findText("Custom"));
   widthSpin->setEnabled(preset == "Custom");
   heightSpin->setEnabled(preset == "Custom");
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateBackendInfo()
 {
   if (!backendInfoLabel) {
     return;
   }

  const QStringList codecs = ArtifactCore::FFmpegEncoder::availableVideoCodecs();
  QStringList visibleCodecs;
   for (const QString& codec : codecs) {
     const QString normalized = codec.trimmed().toLower();
     if (normalized == QStringLiteral("h264") || normalized == QStringLiteral("h265")
         || normalized == QStringLiteral("hevc") || normalized == QStringLiteral("prores")
         || normalized == QStringLiteral("vp9") || normalized == QStringLiteral("dnxhd")
         || normalized == QStringLiteral("mjpeg")) {
       visibleCodecs << codec;
     }
   }
   if (visibleCodecs.isEmpty()) {
     visibleCodecs = codecs.mid(0, 6);
   }

   const QString ffmpegPath = resolveFfmpegExePath();
   const bool nvencH264 = ffmpegExeSupportsEncoder(ffmpegPath, QStringLiteral("h264_nvenc"));
   const bool nvencHevc = ffmpegExeSupportsEncoder(ffmpegPath, QStringLiteral("hevc_nvenc"));
   const bool vulkanH264 = ffmpegExeSupportsEncoder(ffmpegPath, QStringLiteral("h264_vulkan"));
   const bool vulkanHevc = ffmpegExeSupportsEncoder(ffmpegPath, QStringLiteral("hevc_vulkan"));

   QStringList lines;
   lines << QStringLiteral("Hardware FFmpeg: %1")
               .arg((nvencH264 || nvencHevc) ? QStringLiteral("NVENC available") : QStringLiteral("NVENC unavailable, will fallback"));
   lines << QStringLiteral("Vulkan encode: %1")
               .arg((vulkanH264 || vulkanHevc) ? QStringLiteral("available") : QStringLiteral("unavailable"));
   lines << QStringLiteral("Auto order: native GPU -> pipe-hw -> pipe-vulkan -> native -> pipe");
   if (visibleCodecs.isEmpty()) {
     lines << QStringLiteral("FFmpeg codecs: unavailable");
   } else {
     lines << QStringLiteral("FFmpeg codecs: %1").arg(visibleCodecs.join(QStringLiteral(", ")));
   }
   backendInfoLabel->setText(lines.join(QStringLiteral(" | ")));
   backendInfoLabel->setToolTip(QStringLiteral("Auto first probes native hardware encoding, then NVENC through FFmpeg.exe and Vulkan encoding. If those are unavailable, it falls back to native software FFmpeg and finally the pipe backend."));
 }

 QString ArtifactRenderOutputSettingDialog::Impl::resolveFfmpegExePath()
 {
   const QString executableName = QStringLiteral("ffmpeg.exe");
   const QString executableStem = QStringLiteral("ffmpeg");
   const QString appDir = QCoreApplication::applicationDirPath();
   const QString currentDir = QDir::currentPath();
   const QStringList candidatePaths = {
     QDir(appDir).filePath(executableName),
     QDir(appDir).filePath(executableStem),
     QDir(appDir).filePath(QStringLiteral("bin/") + executableName),
     QDir(appDir).filePath(QStringLiteral("bin/") + executableStem),
     QDir(currentDir).filePath(executableName),
     QDir(currentDir).filePath(executableStem),
     QDir(currentDir).filePath(QStringLiteral("bin/") + executableName),
     QDir(currentDir).filePath(QStringLiteral("bin/") + executableStem)
   };
   for (const QString& candidate : candidatePaths) {
     const QFileInfo info(candidate);
     if (info.exists() && info.isFile()) {
       return info.absoluteFilePath();
     }
   }
   const QStringList envPath = QProcessEnvironment::systemEnvironment()
                                   .value(QStringLiteral("PATH"))
                                   .split(QDir::listSeparator(), Qt::SkipEmptyParts);
   for (const QString& pathEntry : envPath) {
     const QString candidate = QDir(pathEntry).filePath(executableName);
     const QFileInfo info(candidate);
     if (info.exists() && info.isFile()) {
       return info.absoluteFilePath();
     }
   }
   return executableName;
 }

 bool ArtifactRenderOutputSettingDialog::Impl::ffmpegExeSupportsEncoder(const QString& ffmpegPath, const QString& encoderName)
 {
   if (ffmpegPath.trimmed().isEmpty() || encoderName.trimmed().isEmpty()) {
     return false;
   }

   QProcess probe;
   probe.setProcessChannelMode(QProcess::MergedChannels);
   probe.start(ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
   if (!probe.waitForFinished(5000)) {
     probe.kill();
     probe.waitForFinished(1000);
     return false;
   }
   const QString output = QString::fromUtf8(probe.readAllStandardOutput());
   return output.contains(encoderName, Qt::CaseInsensitive);
 }

 void ArtifactRenderOutputSettingDialog::Impl::ensureComboContains(QComboBox* combo, const QString& value)
 {
   if (!combo || value.trimmed().isEmpty()) {
     return;
   }
   if (combo->findText(value) < 0) {
     combo->addItem(value);
   }
 }

 void ArtifactRenderOutputSettingDialog::Impl::loadFormatPresets()
 {
   if (!presetCombo) return;
   
   presetCombo->clear();
   presetCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.select_preset"), QStringLiteral("─ プリセットを選択 ─")), QString());
   presetCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_playback_detail"), QStringLiteral("再生・配布用 — MP4 / H.264")), QStringLiteral("guide.playback"));
   presetCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_intermediate_422"), QStringLiteral("編集用中間素材 — ProRes 422")), QStringLiteral("guide.intermediate"));
   presetCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_intermediate_4444"), QStringLiteral("透過つき編集素材 — ProRes 4444")), QStringLiteral("guide.alpha"));
   presetCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_png_sequence"), QStringLiteral("連番素材 — PNG Sequence")), QStringLiteral("guide.sequence"));
   presetCombo->insertSeparator(presetCombo->count());
   
   const auto presets = ArtifactRenderFormatPresetManager::instance().allPresets();
  for (const auto& preset : presets) {
     presetCombo->addItem(
       QStringLiteral("%1 (%2/%3)").arg(preset.name, preset.container, preset.codec),
       preset.id);
   }
 }

 void ArtifactRenderOutputSettingDialog::Impl::updatePresetSummary()
 {
   if (!presetSummaryLabel) {
     return;
   }

  const QString presetName = presetCombo ? presetCombo->currentText() : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.unselected"), QStringLiteral("未選択"));
  const QString container = formatCombo ? formatCombo->currentText() : QStringLiteral("MP4");
  const QString codec = codecCombo ? codecCombo->currentText() : QStringLiteral("H.264");
  const bool audioEnabled = includeAudioCheck ? includeAudioCheck->isChecked() : false;
   const bool alphaEnabled = alphaEnabledCheck ? alphaEnabledCheck->isChecked()
       : (container != QStringLiteral("MP4") || codec == QStringLiteral("ProRes") || codec == QStringLiteral("VP9"));

  const QString alphaText = alphaEnabled ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_yes_short"), QStringLiteral("Alphaあり")) : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_no_short"), QStringLiteral("Alphaなし"));
  const bool isWebPlayer = container == QStringLiteral("HTML") || codec == QStringLiteral("CSS");
  const QString usageText = isWebPlayer
      ? QStringLiteral("Web player")
      : (container == QStringLiteral("WebM") || codec == QStringLiteral("VP9")
             ? QStringLiteral("Web video")
             : (container.endsWith(QStringLiteral(" Sequence"))
                    ? QStringLiteral("Image sequence")
                    : QStringLiteral("Standard export")));
   QStringList lines;
   lines << QStringLiteral("<span style='font-size:14px;font-weight:600;'>%1</span>").arg(presetName.isEmpty() ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.unselected"), QStringLiteral("未選択")) : presetName);
   lines << QStringLiteral("<span>Usage: %1</span>").arg(usageText);
   lines << QStringLiteral("<span>Container: %1</span>").arg(container);
   lines << QStringLiteral("<span>Codec: %1</span>").arg(codec);
   lines << QStringLiteral("<span>%1</span>").arg(alphaText);
   lines << QStringLiteral("<span>Audio: %1</span>").arg(audioEnabled ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.yes"), QStringLiteral("あり")) : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.no"), QStringLiteral("なし")));
   presetSummaryLabel->setText(QStringLiteral("<div style='line-height:1.5;'>%1</div>").arg(lines.join(QStringLiteral("<br/>"))));
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateFormatGuide()
 {
   if (!formatGuideLabel) {
     return;
   }

  const QString format = formatCombo ? formatCombo->currentText() : QStringLiteral("MP4");
  const QString codec = codecCombo ? codecCombo->currentText() : QStringLiteral("H.264");
  const bool alphaEnabled = alphaEnabledCheck ? alphaEnabledCheck->isChecked() : true;

  QString guide;
  if (format == QStringLiteral("HTML") || codec == QStringLiteral("CSS")) {
    guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_web_player"), QStringLiteral("Web向け。ブラウザで直接開ける self-contained player。"));
  } else if (format == QStringLiteral("WAV") || format == QStringLiteral("MP3")
             || format == QStringLiteral("FLAC") || format == QStringLiteral("OGG")
             || format == QStringLiteral("M4A")) {
    guide = TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.purpose_audio_only"),
        QStringLiteral("音声のみを書き出します。コンポジションの音声をミックスして保存します。"));
  } else if (format == QStringLiteral("WebM") || codec == QStringLiteral("VP9")) {
    guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_web_alpha"), QStringLiteral("Web向け。透過を扱いやすい。"));
   } else if (format == QStringLiteral("MOV") && codec == QStringLiteral("ProRes")) {
     guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_editing"), QStringLiteral("編集向け。ProRes 4444 なら透過を残しやすい。"));
   } else if (format == QStringLiteral("PNG Sequence")) {
     guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.png_sequence_note"), QStringLiteral("静止画連番。1枚ずつ透明を保てる。"));
   } else if (format == QStringLiteral("MP4")) {
     guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.h264_safe"), QStringLiteral("配布向け。迷ったら H.264 + AAC が無難。"));
  } else {
    guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_note"), QStringLiteral("用途に応じてコンテナとコーデックを選ぶ。"));
  }
  if (!alphaEnabled) {
    guide = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_no_message"), QStringLiteral("Alphaなし。透過は書き出されません。"));
  }
  formatGuideLabel->setText(guide);
  updateBeginnerGuide();
  updateRateControlUi();
 }

 void setGuideFrameState(QFrame* frame, bool selected, bool warning = false)
 {
   if (!frame) {
     return;
   }
   QPalette palette = frame->palette();
   const QPalette base = frame->parentWidget()->palette();
   palette.setColor(QPalette::Window, selected ? QColor(QStringLiteral("#252F40"))
                                               : base.color(QPalette::Window));
   palette.setColor(QPalette::WindowText,
                    warning ? QColor(QStringLiteral("#E8B970"))
                            : (selected ? QColor(QStringLiteral("#A7BBD2"))
                                        : base.color(QPalette::WindowText)));
   frame->setPalette(palette);
   frame->setAutoFillBackground(selected);
   frame->setFrameShadow(selected ? QFrame::Raised : QFrame::Plain);
 }

 QString ArtifactRenderOutputSettingDialog::Impl::recommendedGuidePresetId() const
 {
   if (alphaEnabledCheck && alphaEnabledCheck->isChecked()) {
     return QStringLiteral("guide.alpha");
   }
   const QString codec = codecCombo ? codecCombo->currentText() : QString();
   if (formatCombo && formatCombo->currentText() == QStringLiteral("MOV")
       && (codec == QStringLiteral("ProRes") || codec == QStringLiteral("DNxHD"))) {
     return QStringLiteral("guide.intermediate");
   }
   return QStringLiteral("guide.playback");
 }

 bool ArtifactRenderOutputSettingDialog::Impl::hasIncompatibleTransparency(const QString& outputPath) const
 {
   if (!alphaEnabledCheck || !alphaEnabledCheck->isChecked() || !formatCombo || !codecCombo) {
     return false;
   }
   ArtifactRenderJob output;
   output.outputFormat = formatCombo->currentText();
   output.codec = codecCombo->currentText();
   output.codecProfile = codecProfile;
   output.outputPath = outputPath;
   return deriveContainerFromJob(output) == QStringLiteral("mp4")
       || !outputFormatCarriesAlpha(output);
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateBeginnerGuide()
 {
   const QString container = formatCombo ? formatCombo->currentText() : QStringLiteral("MP4");
   const QString codec = codecCombo ? codecCombo->currentText() : QStringLiteral("H.264");
   const bool alphaEnabled = alphaEnabledCheck && alphaEnabledCheck->isChecked();
   const bool intermediate = container == QStringLiteral("MOV")
       && (codec == QStringLiteral("ProRes") || codec == QStringLiteral("DNxHD"));

   setGuideFrameState(playbackGuideFrame, !intermediate);
   setGuideFrameState(intermediateGuideFrame, intermediate);
   setGuideFrameState(noAlphaGuideFrame, !alphaEnabled);
   setGuideFrameState(alphaGuideFrame, alphaEnabled);
   setGuideFrameState(straightGuideFrame, false);
   setGuideFrameState(premultipliedGuideFrame, false, true);
   if (alphaStateCombo) {
     alphaStateCombo->setEnabled(alphaEnabled);
   }

   const bool incompatibleTransparency = hasIncompatibleTransparency();
   if (transparencyWarningLabel) {
     transparencyWarningLabel->setVisible(incompatibleTransparency);
   }
   if (okButton) {
     okButton->setEnabled(!incompatibleTransparency);
     okButton->setAccessibleDescription(incompatibleTransparency && transparencyWarningLabel
         ? transparencyWarningLabel->text()
         : QStringLiteral("Apply these render output settings and export"));
   }

   if (recommendationLabel) {
     const QString presetId = recommendedGuidePresetId();
     if (presetId == QStringLiteral("guide.alpha")) {
       recommendationLabel->setText(
           TranslationManager::instance().tr(QStringLiteral("dialog.render_output.recommend_intermediate_4444"), QStringLiteral("おすすめ: 編集用中間素材 / ProRes 4444 / Straight")));
     } else if (presetId == QStringLiteral("guide.playback")) {
       recommendationLabel->setText(
           TranslationManager::instance().tr(QStringLiteral("dialog.render_output.recommend_playback"), QStringLiteral("おすすめ: 再生・配布用 / MP4 / H.264 / 透過なし")));
     } else {
       recommendationLabel->setText(
           TranslationManager::instance().tr(QStringLiteral("dialog.render_output.recommend_intermediate_422"), QStringLiteral("おすすめ: 編集用中間素材 / ProRes 422 / 透過なし")));
     }
   }
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateOutputPackageGuide()
 {
   if (!outputPackageLabel || !formatCombo || !includeAudioCheck) {
     return;
   }

   const QString format = formatCombo->currentText();
   const bool imageSequence = format.endsWith(QStringLiteral(" Sequence"));
   // Audio-only containers carry the audio stream itself, so "include audio"
   // would be a second, unrelated stream. Treat them as not-integrated.
   const bool audioOnly =
       format == QStringLiteral("WAV") || format == QStringLiteral("MP3")
       || format == QStringLiteral("FLAC") || format == QStringLiteral("OGG")
       || format == QStringLiteral("M4A");
   const bool supportsIntegratedAudio =
       !audioOnly &&
       (format == QStringLiteral("MP4") || format == QStringLiteral("MOV")
        || format == QStringLiteral("WebM") || format == QStringLiteral("MKV")
        || format == QStringLiteral("AVI"));
   if (!supportsIntegratedAudio && includeAudioCheck->isChecked()) {
     const QSignalBlocker blocker(includeAudioCheck);
     includeAudioCheck->setChecked(false);
   }
   includeAudioCheck->setEnabled(supportsIntegratedAudio);

   QPalette palette = outputPackageLabel->palette();
   if (imageSequence) {
     outputPackageLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.package_image_sequence_full"),
         TranslationManager::instance().tr(QStringLiteral("dialog.render_output.image_seq_no_audio"), QStringLiteral("出力パッケージ: 画像連番のみ。連番には音声を格納できません。音声が必要な場合はレンダーキューで音声形式（WAV PCM）を別ジョブとして追加してください。"))));
     palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8B970")));
   } else if (audioOnly) {
     outputPackageLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.package_audio_only"), QStringLiteral("出力パッケージ: 音声ファイル1つ（映像なし）")));
     palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#A7BBD2")));
   } else if (!supportsIntegratedAudio) {
     outputPackageLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.package_audio_unavailable"), QStringLiteral("出力パッケージ: この形式では音声同梱を利用できません。")));
     palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8B970")));
   } else if (includeAudioCheck->isChecked()) {
     outputPackageLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.package_video_audio"), QStringLiteral("出力パッケージ: 動画1ファイル（映像＋音声を同梱）")));
     palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#A7BBD2")));
   } else {
     outputPackageLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.package_video_only"), QStringLiteral("出力パッケージ: 動画1ファイル（映像のみ）")));
     palette.setColor(QPalette::WindowText, palette.color(QPalette::Text));
   }
   outputPackageLabel->setPalette(palette);

   // Audio-only containers: the audio codec/sample-rate come from the container
   // itself, but the bitrate field drives the transcode, so keep it usable.
   const bool audioEditable =
       supportsIntegratedAudio && includeAudioCheck->isChecked();
   if (audioCodecCombo) audioCodecCombo->setEnabled(audioEditable);
   if (audioChannelCombo) audioChannelCombo->setEnabled(audioEditable);
   if (audioSampleRateCombo) {
     audioSampleRateCombo->setEnabled(audioEditable || audioOnly);
   }
   if (audioBitrateSpin) {
     const bool losslessPcm = audioCodecCombo
         && audioCodecCombo->currentText() == QStringLiteral("PCM 24-bit");
     const bool losslessAudioOnly = audioOnly && format == QStringLiteral("FLAC");
     audioBitrateSpin->setEnabled(
         (audioEditable || audioOnly) && !losslessPcm && !losslessAudioOnly);
     audioBitrateSpin->setToolTip(losslessPcm || losslessAudioOnly
         ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.pcm_note"), QStringLiteral("PCMは非圧縮のためビットレート指定を使用しません。"))
         : QString());
   }
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateContainerCompatibility()
 {
   if (!formatCombo || !codecCombo || !audioCodecCombo) {
     return;
   }

   const QString previousCodec = codecCombo->currentText().trimmed().toLower();
   if ((previousCodec == QStringLiteral("h.265") || previousCodec == QStringLiteral("h265")) &&
       hevcProfileCombo) {
     codecProfile = hevcProfileCombo->currentData().toString();
   }

   const QString format = formatCombo->currentText();
   QStringList videoCodecs;
   QStringList audioCodecs;
   QString preferredVideo;
   QString preferredAudio;

   if (format == QStringLiteral("MP4")) {
     videoCodecs = {QStringLiteral("H.264"), QStringLiteral("H.265")};
     audioCodecs = {QStringLiteral("AAC")};
     preferredVideo = QStringLiteral("H.264");
     preferredAudio = QStringLiteral("AAC");
   } else if (format == QStringLiteral("MOV")) {
     videoCodecs = {QStringLiteral("ProRes"), QStringLiteral("DNxHD"),
                    QStringLiteral("H.264"), QStringLiteral("H.265")};
     audioCodecs = {QStringLiteral("PCM 24-bit")};
     preferredVideo = QStringLiteral("ProRes");
     preferredAudio = QStringLiteral("PCM 24-bit");
   } else if (format == QStringLiteral("WebM")) {
     videoCodecs = {QStringLiteral("VP9")};
     audioCodecs = {QStringLiteral("Opus"), QStringLiteral("Vorbis")};
     preferredVideo = QStringLiteral("VP9");
     preferredAudio = QStringLiteral("Opus");
   } else if (format == QStringLiteral("MKV")) {
     videoCodecs = {QStringLiteral("H.264"), QStringLiteral("H.265"), QStringLiteral("VP9")};
     audioCodecs = {QStringLiteral("AAC"), QStringLiteral("Opus"), QStringLiteral("FLAC")};
     preferredVideo = QStringLiteral("H.264");
     preferredAudio = QStringLiteral("AAC");
   } else if (format == QStringLiteral("AVI")) {
     videoCodecs = {QStringLiteral("rawvideo"), QStringLiteral("H.264")};
     audioCodecs = {QStringLiteral("PCM 24-bit")};
     preferredVideo = QStringLiteral("rawvideo");
     preferredAudio = QStringLiteral("PCM 24-bit");
   } else if (format == QStringLiteral("WMV")) {
     videoCodecs = {QStringLiteral("wmv2")};
     preferredVideo = QStringLiteral("wmv2");
   } else if (format == QStringLiteral("GIF")) {
     videoCodecs = {QStringLiteral("gif")};
     preferredVideo = QStringLiteral("gif");
   } else if (format == QStringLiteral("APNG")) {
     videoCodecs = {QStringLiteral("apng")};
     preferredVideo = QStringLiteral("apng");
   } else if (format == QStringLiteral("WEBP")) {
     videoCodecs = {QStringLiteral("webp")};
     preferredVideo = QStringLiteral("webp");
   } else if (format == QStringLiteral("HTML")) {
     videoCodecs = {QStringLiteral("CSS / HTML player")};
     preferredVideo = videoCodecs.front();
   } else if (format == QStringLiteral("WAV")) {
     // Audio-only: the "codec" combo carries the PCM flavour.
     videoCodecs = {QStringLiteral("PCM 16-bit"), QStringLiteral("PCM 24-bit")};
     preferredVideo = QStringLiteral("PCM 24-bit");
   } else if (format == QStringLiteral("MP3")) {
     videoCodecs = {QStringLiteral("MP3")};
     preferredVideo = QStringLiteral("MP3");
   } else if (format == QStringLiteral("FLAC")) {
     videoCodecs = {QStringLiteral("FLAC")};
     preferredVideo = QStringLiteral("FLAC");
   } else if (format == QStringLiteral("OGG")) {
     videoCodecs = {QStringLiteral("Vorbis")};
     preferredVideo = QStringLiteral("Vorbis");
   } else if (format == QStringLiteral("M4A")) {
     videoCodecs = {QStringLiteral("AAC")};
     preferredVideo = QStringLiteral("AAC");
   } else {
     QString imageCodec = format;
     imageCodec.remove(QStringLiteral(" Sequence"));
     videoCodecs = {imageCodec};
     preferredVideo = imageCodec;
   }

   {
     const QSignalBlocker videoBlocker(codecCombo);
     codecCombo->clear();
     codecCombo->addItems(videoCodecs);
     codecCombo->setCurrentText(preferredVideo);
   }
   {
     const QSignalBlocker audioBlocker(audioCodecCombo);
     audioCodecCombo->clear();
     audioCodecCombo->addItems(audioCodecs);
     if (!audioCodecs.isEmpty()) {
       audioCodecCombo->setCurrentText(preferredAudio);
     }
   }
   const QString selectedCodec = codecCombo->currentText().trimmed().toLower();
   if (selectedCodec == QStringLiteral("prores")) {
     const QString profile = codecProfile.trimmed().toLower();
     if (profile.isEmpty() || profile == QStringLiteral("main") ||
         profile == QStringLiteral("main10")) {
       codecProfile = QStringLiteral("hq");
     }
   } else if (selectedCodec == QStringLiteral("h.265") ||
              selectedCodec == QStringLiteral("h265")) {
     const QString profile = codecProfile.trimmed().toLower();
     codecProfile = profile == QStringLiteral("main10")
         ? QStringLiteral("main10") : QStringLiteral("main");
   } else {
     codecProfile.clear();
   }
   updateHevcProfileControl();
   if (audioChannelCombo) {
     audioChannelCombo->setCurrentIndex(
         audioChannelCombo->findData(format == QStringLiteral("MOV")
                                         ? QStringLiteral("source")
                                         : QStringLiteral("stereo")));
     // Native FFmpeg AAC likely cannot open the 12-channel 7.1.4 layout. MP4 is
     // AAC-only in this dialog; disable that item until bundled/pipe ffmpeg is verified.
     const bool aacOnlyContainer = format == QStringLiteral("MP4");
     if (auto* channelModel =
             qobject_cast<QStandardItemModel*>(audioChannelCombo->model())) {
       const int height14Index =
           audioChannelCombo->findData(QStringLiteral("7.1.4"));
       if (height14Index >= 0 && channelModel->item(height14Index)) {
         channelModel->item(height14Index)->setEnabled(!aacOnlyContainer);
       }
     }
   }
   if (audioSampleRateCombo) {
     audioSampleRateCombo->setCurrentIndex(audioSampleRateCombo->findData(48000));
   }
   updateOutputPackageGuide();
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateHevcProfileControl()
 {
   if (!hevcProfileCombo || !codecCombo) {
     return;
   }
   const QString codec = codecCombo->currentText().trimmed().toLower();
   const bool isHevc = codec == QStringLiteral("h.265") || codec == QStringLiteral("h265");
   if (isHevc) {
     const QString profile = codecProfile.trimmed().toLower() == QStringLiteral("main10")
         ? QStringLiteral("main10") : QStringLiteral("main");
     codecProfile = profile;
     const int index = hevcProfileCombo->findData(profile);
     if (index >= 0 && hevcProfileCombo->currentIndex() != index) {
       hevcProfileCombo->setCurrentIndex(index);
     }
   }
   hevcProfileCombo->setEnabled(isHevc);
 }

 void ArtifactRenderOutputSettingDialog::Impl::updateAdvancedSummary()
 {
   const QString container = formatCombo ? formatCombo->currentText() : QStringLiteral("MP4");
   const QString codec = codecCombo ? codecCombo->currentText() : QStringLiteral("H.264");
   const QString backend = backendCombo ? backendCombo->currentText() : QStringLiteral("auto");
   const bool audioEnabled = includeAudioCheck ? includeAudioCheck->isChecked() : false;
   const bool alphaEnabled = alphaEnabledCheck ? alphaEnabledCheck->isChecked() : true;
   const QString fpsText = fpsSpin ? QString::number(fpsSpin->value(), 'f', 3) : QStringLiteral("30.000");
   const QString bitrateText = bitrateSpin ? QString::number(bitrateSpin->value()) + QStringLiteral(" kbps") : QStringLiteral("8000 kbps");

   if (advancedAlphaLabel) {
     advancedAlphaLabel->setText(alphaEnabled ? TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_yes"), QStringLiteral("Alpha: あり")) : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_no"), QStringLiteral("Alpha: なし")));
   }
   if (advancedFilenameLabel) {
     advancedFilenameLabel->setText(QStringLiteral("ProjectName_[Preset]_[Date] / %1").arg(container));
   }
   if (advancedTimecodeLabel) {
     advancedTimecodeLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.source_compliant_fps"), QStringLiteral("ソース準拠 / %1 fps")).arg(fpsText));
   }
  if (advancedColorLabel) {
    advancedColorLabel->setText(QStringLiteral("%1 / Rec.709").arg(backend == QStringLiteral("gpu") ? QStringLiteral("GPU") : TranslationManager::instance().tr(QStringLiteral("dialog.render_output.auto"), QStringLiteral("自動"))));
  }
  if (advancedFilenameLabel) {
    const QString backendText = backend == QStringLiteral("auto")
        ? QStringLiteral("auto")
        : backend;
    advancedFilenameLabel->setText(QStringLiteral("ProjectName_[Preset]_[Date] / %1 / %2")
                                      .arg(container, backendText));
  }
  if (advancedEncodeLabel) {
    QString text = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.encode_help"), QStringLiteral("2-pass / HW 支援 / 連続書き出し"));
     if (container == QStringLiteral("MOV") && codec == QStringLiteral("ProRes")) {
       text = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.prores4444_recommended"), QStringLiteral("ProRes 4444 推奨 / 透過対応"));
     } else if (container == QStringLiteral("WebM") || codec == QStringLiteral("VP9")) {
       text = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.container_webm"), QStringLiteral("WebM / VP9 / 透過向け"));
     } else if (container == QStringLiteral("MP4")) {
       text = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.h264_distribution"), QStringLiteral("H.264 + AAC / 配布向け / %1")).arg(bitrateText);
     }
     advancedEncodeLabel->setText(text);
   }
   if (!audioEnabled && advancedEncodeLabel) {
     advancedEncodeLabel->setText(advancedEncodeLabel->text() + TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_none_suffix"), QStringLiteral(" / 音声なし")));
   }
 }

void ArtifactRenderOutputSettingDialog::Impl::updateActionLabels()
{
   if (!okButton) {
     return;
   }
   okButton->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_with_settings"), QStringLiteral("この設定でレンダー")));
  if (cancelButton) {
    cancelButton->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.cancel"), QStringLiteral("キャンセル")));
  }
}

void ArtifactRenderOutputSettingDialog::Impl::updateFrameRatePreflight()
{
  if (!preflightSummaryLabel || !preflightDetailsLabel || !fpsSpin) {
    return;
  }
  const double outputFps = std::max(1.0, fpsSpin->value());
  const double compFps = compositionFrameRate > 0.0 ? compositionFrameRate : outputFps;
  if (std::abs(outputFps - compFps) > 0.01) {
    preflightSummaryLabel->setText(QStringLiteral("Preflight: frame rate mismatch"));
    preflightDetailsLabel->setText(
        QStringLiteral("Composition is %1 fps, output is %2 fps.")
            .arg(QString::number(compFps, 'f', 3))
            .arg(QString::number(outputFps, 'f', 3)));
  } else {
    preflightSummaryLabel->setText(QStringLiteral("Preflight: frame rate matches composition"));
    preflightDetailsLabel->setText(QStringLiteral("Output frame rate matches the active composition."));
  }
}

void ArtifactRenderOutputSettingDialog::Impl::updateRateControlUi()
{
  if (!rateControlCombo) {
    return;
  }
  // Only the codecs the encoder rate-controls actually respond to these rows.
  // ProRes/DNxHD/PNG/JPEG/TIFF/BMP/EXR use fixed profiles or their own quality
  // knobs, so leaving them enabled would promise something the writer ignores.
  const QString codec = codecCombo ? codecCombo->currentText().toLower() : QString();
  const bool rateControlled =
      codec == QStringLiteral("h.264") || codec == QStringLiteral("h265")
      || codec == QStringLiteral("h.265") || codec == QStringLiteral("vp9");
  rateControlCombo->setEnabled(rateControlled);
  const bool bitrateMode = rateControlled
      && rateControlCombo->currentData().toString() == QStringLiteral("bitrate");
  if (bitrateSpin) {
    bitrateSpin->setEnabled(bitrateMode);
    bitrateSpin->setToolTip(bitrateMode
        ? TranslationManager::instance().tr(
              QStringLiteral("dialog.render_output.bitrate_tip"),
              QStringLiteral("Target video bitrate. Used by the Bitrate rate control mode."))
        : TranslationManager::instance().tr(
              QStringLiteral("dialog.render_output.bitrate_ignored_tip"),
              QStringLiteral("Ignored unless Rate control is set to Bitrate.")));
  }
  if (crfSpin) {
    crfSpin->setEnabled(rateControlled && !bitrateMode);
  }
}

void ArtifactRenderOutputSettingDialog::Impl::updateMultiChannelUi()
{
  const bool enabled = multiChannelCheck && multiChannelCheck->isChecked();
  if (multiChannelGroup) {
    multiChannelGroup->setEnabled(enabled);
  }
  if (deepExportCheck) {
    deepExportCheck->setEnabled(enabled);
    if (!enabled && deepExportCheck->isChecked()) {
      // Deep is encoded from Beauty/Depth AOVs. Do not retain a checked but
      // disabled Deep option after the user turns the required AOV export off.
      deepExportCheck->setChecked(false);
    }
  }
  if (enabled && formatCombo) {
    formatCombo->setCurrentText(QStringLiteral("EXR Sequence"));
  }
  if (enabled && codecCombo) {
    codecCombo->setCurrentText(QStringLiteral("EXR"));
  }
}

QStringList ArtifactRenderOutputSettingDialog::Impl::selectedMultiChannelChannels() const
{
  QStringList channels;
  if (beautyChannelCheck && beautyChannelCheck->isChecked()) {
    channels << QStringLiteral("R") << QStringLiteral("G") << QStringLiteral("B");
  }
  if (alphaChannelCheck && alphaChannelCheck->isChecked()) {
    channels << QStringLiteral("A");
  }
  if (depthChannelCheck && depthChannelCheck->isChecked()) {
    channels << QStringLiteral("Depth");
  }
  if (normalChannelCheck && normalChannelCheck->isChecked()) {
    channels << QStringLiteral("Normal.X") << QStringLiteral("Normal.Y")
             << QStringLiteral("Normal.Z");
  }
  if (velocityChannelCheck && velocityChannelCheck->isChecked()) {
    channels << QStringLiteral("Velocity.X") << QStringLiteral("Velocity.Y");
  }
  if (objectIdChannelCheck && objectIdChannelCheck->isChecked()) {
    channels << QStringLiteral("ObjectId");
  }
  if (materialIdChannelCheck && materialIdChannelCheck->isChecked()) {
    channels << QStringLiteral("MaterialId");
  }
  if (albedoChannelCheck && albedoChannelCheck->isChecked()) {
    channels << QStringLiteral("Albedo.R") << QStringLiteral("Albedo.G")
             << QStringLiteral("Albedo.B");
  }
  if (emissionChannelCheck && emissionChannelCheck->isChecked()) {
    channels << QStringLiteral("Emission");
  }
  if (positionChannelCheck && positionChannelCheck->isChecked()) {
    channels << QStringLiteral("Position.X") << QStringLiteral("Position.Y")
             << QStringLiteral("Position.Z");
  }
  if (uvChannelCheck && uvChannelCheck->isChecked()) {
    channels << QStringLiteral("UV.U") << QStringLiteral("UV.V");
  }
  return channels;
}

void ArtifactRenderOutputSettingDialog::Impl::setSelectedMultiChannelChannels(const QStringList& channels)
{
  const auto hasAny = [&](const QStringList& names) {
    for (const auto& name : names) {
      if (channels.contains(name, Qt::CaseInsensitive)) {
        return true;
      }
    }
    return false;
  };
  if (beautyChannelCheck) {
    beautyChannelCheck->setChecked(hasAny({QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B")}));
  }
  if (alphaChannelCheck) {
    alphaChannelCheck->setChecked(hasAny({QStringLiteral("A"), QStringLiteral("Alpha")}));
  }
  if (depthChannelCheck) {
    depthChannelCheck->setChecked(hasAny({QStringLiteral("Depth")}));
  }
  if (normalChannelCheck) {
    normalChannelCheck->setChecked(hasAny({QStringLiteral("Normal.X"), QStringLiteral("Normal.Y"), QStringLiteral("Normal.Z")}));
  }
  if (velocityChannelCheck) {
    velocityChannelCheck->setChecked(hasAny({QStringLiteral("Velocity.X"), QStringLiteral("Velocity.Y")}));
  }
  if (objectIdChannelCheck) {
    objectIdChannelCheck->setChecked(hasAny({QStringLiteral("ObjectId")}));
  }
  if (materialIdChannelCheck) {
    materialIdChannelCheck->setChecked(hasAny({QStringLiteral("MaterialId")}));
  }
  if (albedoChannelCheck) {
    albedoChannelCheck->setChecked(hasAny({QStringLiteral("Albedo.R"), QStringLiteral("Albedo.G"), QStringLiteral("Albedo.B")}));
  }
  if (emissionChannelCheck) {
    emissionChannelCheck->setChecked(hasAny({QStringLiteral("Emission")}));
  }
  if (positionChannelCheck) {
    positionChannelCheck->setChecked(hasAny({QStringLiteral("Position.X"), QStringLiteral("Position.Y"), QStringLiteral("Position.Z")}));
  }
  if (uvChannelCheck) {
    uvChannelCheck->setChecked(hasAny({QStringLiteral("UV.U"), QStringLiteral("UV.V")}));
  }
}

 void updateAlphaUi(QCheckBox* alphaEnabledCheck, QLabel* formatGuideLabel, const QString& container, const QString& codec)
 {
   if (!alphaEnabledCheck || !formatGuideLabel) {
     return;
   }
   const bool alphaEnabled = alphaEnabledCheck->isChecked();
   QString alphaText;
   if (!alphaEnabled) {
     alphaText = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.no_alpha_exported"), QStringLiteral("この設定では透過は書き出されません"));
   } else if (container == QStringLiteral("MOV") && codec == QStringLiteral("ProRes")) {
     alphaText = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.keep_transparency"), QStringLiteral("透過を保持します"));
   } else if (container == QStringLiteral("WebM") || codec == QStringLiteral("VP9")) {
     alphaText = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.keep_transparency"), QStringLiteral("透過を保持します"));
   } else {
     alphaText = TranslationManager::instance().tr(QStringLiteral("dialog.render_output.check_transparency_settings"), QStringLiteral("透過設定を確認してください"));
   }
   formatGuideLabel->setText(alphaText);
 }

 void updateAlphaPreflight(QCheckBox* alphaEnabledCheck, QLabel* preflightSummaryLabel, QLabel* preflightDetailsLabel, const QString& container, const QString& codec)
 {
   if (!alphaEnabledCheck || !preflightSummaryLabel || !preflightDetailsLabel) {
     return;
   }

   const bool alphaEnabled = alphaEnabledCheck->isChecked();
   if (!alphaEnabled) {
     preflightSummaryLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preflight_alpha_disabled"), QStringLiteral("Preflight: Alpha は無効です")));
     preflightDetailsLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.no_alpha_exported_period"), QStringLiteral("この設定では透過は書き出されません。")));
     return;
   }

   if (container == QStringLiteral("MOV") && codec == QStringLiteral("ProRes")) {
     preflightSummaryLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preflight_alpha_ok"), QStringLiteral("Preflight: 透過対応")));
     preflightDetailsLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.prores4444_note"), QStringLiteral("ProRes 4444 系の透過設定を確認できます。")));
   } else if (container == QStringLiteral("WebM") || codec == QStringLiteral("VP9")) {
     preflightSummaryLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preflight_alpha_ok"), QStringLiteral("Preflight: 透過対応")));
     preflightDetailsLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.webm_note"), QStringLiteral("WebM / VP9 は透過向けの候補です。")));
   } else {
     preflightSummaryLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preflight_settings"), QStringLiteral("Preflight: 設定確認")));
     preflightDetailsLabel->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_hint"), QStringLiteral("Alpha が必要なら、コンテナとコーデックを確認してください。")));
   }
 }

  void ArtifactRenderOutputSettingDialog::Impl::applyPresetToEditors(const QString& presetId)
  {
   if (presetId.isEmpty() || !formatCombo || !codecCombo) return;

   if (presetId == QStringLiteral("guide.playback")) {
     formatCombo->setCurrentText(QStringLiteral("MP4"));
     codecCombo->setCurrentText(QStringLiteral("H.264"));
     codecProfile.clear();
     if (alphaEnabledCheck) alphaEnabledCheck->setChecked(false);
     if (includeAudioCheck) includeAudioCheck->setChecked(true);
     return;
   }
   if (presetId == QStringLiteral("guide.intermediate")) {
     formatCombo->setCurrentText(QStringLiteral("MOV"));
     codecCombo->setCurrentText(QStringLiteral("ProRes"));
     codecProfile = QStringLiteral("hq");
     if (alphaEnabledCheck) alphaEnabledCheck->setChecked(false);
     return;
   }
   if (presetId == QStringLiteral("guide.alpha")) {
     formatCombo->setCurrentText(QStringLiteral("MOV"));
     codecCombo->setCurrentText(QStringLiteral("ProRes"));
     codecProfile = QStringLiteral("4444");
     if (alphaEnabledCheck) alphaEnabledCheck->setChecked(true);
     return;
   }
   if (presetId == QStringLiteral("guide.sequence")) {
     formatCombo->setCurrentText(QStringLiteral("PNG Sequence"));
     codecCombo->setCurrentText(QStringLiteral("PNG"));
     codecProfile.clear();
     if (alphaEnabledCheck) alphaEnabledCheck->setChecked(true);
     if (includeAudioCheck) includeAudioCheck->setChecked(false);
     return;
   }
   
   const auto* preset = ArtifactRenderFormatPresetManager::instance().findPresetById(presetId);
   if (!preset) return;
   
   // Format
    const QString presetContainer = preset->container.toLower();
    QString formatText;
    if (presetContainer == "png") formatText = "PNG Sequence";
    else if (presetContainer == "jpg" || presetContainer == "jpeg") formatText = "JPEG Sequence";
    else if (presetContainer == "tiff" || presetContainer == "tif") formatText = "TIFF Sequence";
    else if (presetContainer == "bmp") formatText = "BMP Sequence";
    else if (presetContainer == "exr") formatText = "EXR Sequence";
    else if (presetContainer == "html") formatText = "HTML";
    else formatText = preset->container.toUpper();

    const int formatIndex = formatCombo->findText(formatText);
    if (formatIndex >= 0) {
     formatCombo->setCurrentIndex(formatIndex);
    } else {
     formatCombo->addItem(formatText);
     formatCombo->setCurrentText(formatText);
    }

    // Codec
    const QString presetCodec = preset->codec.toLower();
    QString codecText;
   if (presetCodec == "h264") codecText = "H.264";
    else if (presetCodec == "h265") codecText = "H.265";
    else if (presetCodec == "prores") codecText = "ProRes";
    else if (presetCodec == "css") codecText = "CSS / HTML player";
    else if (presetCodec == "mjpeg" || presetCodec == "jpeg") codecText = "JPEG";
    else if (presetCodec == "pcm_s16le") codecText = "PCM 16-bit";
    else if (presetCodec == "pcm_s24le") codecText = "PCM 24-bit";
    else if (presetCodec == "mp3") codecText = "MP3";
    else if (presetCodec == "flac") codecText = "FLAC";
    else if (presetCodec == "vorbis") codecText = "Vorbis";
    else if (presetCodec == "aac") codecText = "AAC";
    else codecText = preset->codec;
    codecProfile = preset->codecProfile;

    const int codecIndex = codecCombo->findText(codecText);
    if (codecIndex >= 0) {
     codecCombo->setCurrentIndex(codecIndex);
    } else {
     codecCombo->addItem(codecText);
     codecCombo->setCurrentText(codecText);
    }
    updateHevcProfileControl();

   // 拡張子を自動更新
   if (outputPathEdit) {
    QString path = outputPathEdit->text().trimmed();
    if (!path.isEmpty()) {
     QString ext;
     if (preset->container.toLower() == QStringLiteral("html") || preset->codec.toLower() == QStringLiteral("css")) {
      ext = QStringLiteral("html");
     }
     if (preset->container.toLower() == QStringLiteral("html")) {
      ext = QStringLiteral("html");
     } else if (preset->isImageSequence) {
      ext = preset->container.toLower();
      } else if (preset->codec.toLower() == QStringLiteral("prores")) {
       ext = QStringLiteral("mov");
      } else {
       ext = preset->container.toLower();
     }
     QFileInfo info(path);
     QString newPath = info.absolutePath() + "/" + info.completeBaseName() + "." + ext;
     outputPathEdit->setText(newPath);
    }
   }
  }

QString ArtifactRenderOutputSettingDialog::Impl::normalizeBackend(const QString& backend)
{
  const QString value = backend.trimmed().toLower();
  if (value == QStringLiteral("pipe") || value == QStringLiteral("ffmpeg.exe") || value == QStringLiteral("ffmpeg")) {
     return QStringLiteral("pipe");
   }
  if (value == QStringLiteral("pipe-hw") || value == QStringLiteral("pipe-hw (nvenc)")
      || value == QStringLiteral("ffmpeg-hw") || value == QStringLiteral("hardware")
      || value == QStringLiteral("hw")) {
    return QStringLiteral("pipe-hw");
  }
  if (value == QStringLiteral("pipe-vulkan") || value == QStringLiteral("ffmpeg-vulkan")
      || value == QStringLiteral("vulkan-hw") || value == QStringLiteral("vulkan")) {
    return QStringLiteral("pipe-vulkan");
  }
  if (value == QStringLiteral("native") || value == QStringLiteral("api") || value == QStringLiteral("ffmpegapi")) {
    return QStringLiteral("native");
  }
  if (value == QStringLiteral("gpu")) {
    return QStringLiteral("gpu");
  }
  return QStringLiteral("auto");
}

QString ArtifactRenderOutputSettingDialog::Impl::normalizeRenderBackend(const QString& backend)
{
  const QString value = backend.trimmed().toLower();
  if (value == QStringLiteral("gpu") || value == QStringLiteral("diligent") || value == QStringLiteral("hardware")) {
    return QStringLiteral("gpu");
  }
  if (value == QStringLiteral("cpu") || value == QStringLiteral("software") || value == QStringLiteral("qpainter")) {
    return QStringLiteral("cpu");
  }
  if (value == QStringLiteral("external-cycles") || value == QStringLiteral("blender-cycles")) {
    return QStringLiteral("external-cycles");
  }
  if (value == QStringLiteral("external") || value == QStringLiteral("process") || value == QStringLiteral("outofprocess")) {
    return QStringLiteral("external");
  }
  return QStringLiteral("auto");
}
	
	W_OBJECT_IMPL(ArtifactRenderOutputSettingDialog)
	
 ArtifactRenderOutputSettingDialog::ArtifactRenderOutputSettingDialog(QWidget* parent /*= nullptr*/):QDialog(parent),impl_(new Impl())
 {
  applyRenderDialogPalette(*this);
    setAccessibleName(QStringLiteral("Render output settings"));
    setAccessibleDescription(QStringLiteral("Configure render format, resolution, audio, channels, and sequence output"));
    setWindowTitle(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.title"), QStringLiteral("レンダー出力の設定")));
    setMinimumSize(1040, 720);

    auto mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(14, 14, 14, 14);
    mainLayout->setSpacing(10);
    auto* headerFrame = new QFrame(this);
    headerFrame->setFrameShape(QFrame::StyledPanel);
    headerFrame->setFrameShadow(QFrame::Raised);
    headerFrame->setAutoFillBackground(true);
    QPalette headerPalette = headerFrame->palette();
    headerPalette.setColor(QPalette::Window, QColor(QStringLiteral("#20242B")));
    headerFrame->setPalette(headerPalette);
    auto* headerLayout = new QHBoxLayout(headerFrame);
    headerLayout->setContentsMargins(14, 10, 14, 10);
    auto* headerTextLayout = new QVBoxLayout();
    auto* headerTitle = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.title"), QStringLiteral("レンダー出力の設定")), headerFrame);
    QFont headerTitleFont = headerTitle->font();
    headerTitleFont.setBold(true);
    headerTitleFont.setPointSize(headerTitleFont.pointSize() + 2);
    headerTitle->setFont(headerTitleFont);
    auto* headerSubtitle = new QLabel(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.intro"), QStringLiteral("まず用途と透過を決め、必要なときだけ詳細設定を開きます。")), headerFrame);
    headerTextLayout->addWidget(headerTitle);
    headerTextLayout->addWidget(headerSubtitle);
    auto* matrixButton = new CallbackButton(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.render_matrix_dots"), QStringLiteral("レンダーマトリックス…")), headerFrame);
    matrixButton->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.matrix_tooltip"), QStringLiteral("用途別の複数出力をまとめて Render Queue に追加します")));
    matrixButton->setAccessibleName(QStringLiteral("Open render matrix"));
    matrixButton->setClickHandler([this]() {
      RenderMatrixDialog matrix(this);
      matrix.exec();
    });
    headerLayout->addLayout(headerTextLayout, 1);
    headerLayout->addWidget(matrixButton, 0, Qt::AlignVCenter);

    auto* outputSettingsGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.output_details"), QStringLiteral("出力の詳細")), this);
    auto* formLayout = new QFormLayout(outputSettingsGroup);
    formLayout->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    const auto createGuideFrame = [this](const QString& title, const QString& detail) {
      auto* frame = new QFrame(this);
      frame->setFrameShape(QFrame::StyledPanel);
      frame->setFrameShadow(QFrame::Plain);
      auto* layout = new QVBoxLayout(frame);
      layout->setContentsMargins(10, 8, 10, 8);
      layout->setSpacing(3);
      auto* titleLabel = new QLabel(title, frame);
      QFont titleFont = titleLabel->font();
      titleFont.setBold(true);
      titleLabel->setFont(titleFont);
      auto* detailLabel = new QLabel(detail, frame);
      detailLabel->setWordWrap(true);
      layout->addWidget(titleLabel);
      layout->addWidget(detailLabel);
      return frame;
    };

    auto* beginnerGuide = new QFrame(this);
    beginnerGuide->setFrameShape(QFrame::StyledPanel);
    beginnerGuide->setFrameShadow(QFrame::Raised);
    auto* beginnerLayout = new QHBoxLayout(beginnerGuide);
    beginnerLayout->setContentsMargins(10, 10, 10, 10);
    beginnerLayout->setSpacing(10);

    auto* purposeGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.step1_title"), QStringLiteral("1  何に使いますか？")), beginnerGuide);
    auto* purposeStep = new QVBoxLayout(purposeGroup);
    auto* purposeLayout = new QHBoxLayout();
    purposeStep->addLayout(purposeLayout, 1);
    impl_->playbackGuideFrame = createGuideFrame(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_playback"), QStringLiteral("再生・配布用")), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preset_mp4"), QStringLiteral("MP4 / H.264\n軽い・すぐ見られる")));
    impl_->intermediateGuideFrame = createGuideFrame(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_intermediate"), QStringLiteral("編集用の中間素材")), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.preset_prores"), QStringLiteral("ProRes / DNxHD\n高品質・再編集向け")));
    purposeLayout->addWidget(impl_->playbackGuideFrame);
    purposeLayout->addWidget(impl_->intermediateGuideFrame);

    auto* alphaGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.step2_title"), QStringLiteral("2  透明を残しますか？")), beginnerGuide);
    auto* alphaStep = new QVBoxLayout(alphaGroup);
    auto* guideAlphaLayout = new QHBoxLayout();
    alphaStep->addLayout(guideAlphaLayout, 1);
    impl_->noAlphaGuideFrame = createGuideFrame(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.not_needed"), QStringLiteral("不要")), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_general"), QStringLiteral("通常の動画・配布向け")));
    impl_->alphaGuideFrame = createGuideFrame(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.needed"), QStringLiteral("必要")), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.container_prores4444_png"), QStringLiteral("ProRes 4444 / PNG連番")));
    enum class AlphaSample { Opaque, Transparent, CleanEdge, IncorrectEdge };
    const auto insertTransparencySample = [](QFrame* card, AlphaSample kind) {
      auto* sample = new QWidget(card);
      sample->setFixedSize(64, 40);
      auto* tiles = new QGridLayout(sample);
      tiles->setContentsMargins(0, 0, 0, 0);
      tiles->setSpacing(0);
      QPalette lightTile = sample->palette();
      QPalette darkTile = lightTile;
      lightTile.setColor(QPalette::Window, QColor(QStringLiteral("#A7BBD2")));
      darkTile.setColor(QPalette::Window, QColor(QStringLiteral("#64758A")));
      if (kind != AlphaSample::Opaque) {
        QPalette subject = lightTile;
        QPalette fringe = lightTile;
        subject.setColor(QPalette::Window, QColor(QStringLiteral("#C74949")));
        fringe.setColor(QPalette::Window, QColor(QStringLiteral("#181B20")));
        for (int row = 0; row < 5; ++row) {
          for (int column = 0; column < 8; ++column) {
            auto* tile = new QWidget(sample);
            tile->setAutoFillBackground(true);
            const bool showEdge = kind == AlphaSample::CleanEdge || kind == AlphaSample::IncorrectEdge;
            const int offsetFromEdge = column - row - 1;
            if (showEdge && offsetFromEdge < 0) {
              tile->setPalette(subject);
            } else if (kind == AlphaSample::IncorrectEdge && offsetFromEdge == 0) {
              tile->setPalette(fringe);
            } else {
              tile->setPalette((row + column) % 2 == 0 ? lightTile : darkTile);
            }
            tiles->addWidget(tile, row, column);
          }
        }
      } else {
        sample->setPalette(darkTile);
        sample->setAutoFillBackground(true);
      }
      static_cast<QVBoxLayout*>(card->layout())->insertWidget(0, sample, 0, Qt::AlignHCenter);
    };
    insertTransparencySample(impl_->noAlphaGuideFrame, AlphaSample::Opaque);
    insertTransparencySample(impl_->alphaGuideFrame, AlphaSample::Transparent);
    guideAlphaLayout->addWidget(impl_->noAlphaGuideFrame);
    guideAlphaLayout->addWidget(impl_->alphaGuideFrame);

    auto* alphaModeGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.step3_title"), QStringLiteral("3  透明の計算方法")), beginnerGuide);
    auto* alphaModeStep = new QVBoxLayout(alphaModeGroup);
    auto* alphaModeLayout = new QHBoxLayout();
    alphaModeStep->addLayout(alphaModeLayout, 1);
    impl_->straightGuideFrame = createGuideFrame(
        QStringLiteral("Straight"), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.straight_note"), QStringLiteral("通常はこちら\n色と透明度を別に保持")));
    impl_->premultipliedGuideFrame = createGuideFrame(
        QStringLiteral("Premultiplied"), TranslationManager::instance().tr(QStringLiteral("dialog.render_output.matte_note"), QStringLiteral("受け渡し先の指定時のみ\n誤ると輪郭にフチ")));
    insertTransparencySample(impl_->straightGuideFrame, AlphaSample::CleanEdge);
    insertTransparencySample(impl_->premultipliedGuideFrame, AlphaSample::IncorrectEdge);
    alphaModeLayout->addWidget(impl_->straightGuideFrame);
    alphaModeLayout->addWidget(impl_->premultipliedGuideFrame);

    beginnerLayout->addWidget(purposeGroup, 2);
    beginnerLayout->addWidget(alphaGroup, 2);
    beginnerLayout->addWidget(alphaModeGroup, 2);

    impl_->recommendationLabel = new QLabel(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.recommend_playback"), QStringLiteral("おすすめ: 再生・配布用 / MP4 / H.264 / 透過なし")), this);
    QFont recommendationFont = impl_->recommendationLabel->font();
    recommendationFont.setBold(true);
    impl_->recommendationLabel->setFont(recommendationFont);
    QPalette recommendationPalette = impl_->recommendationLabel->palette();
    recommendationPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#A7BBD2")));
    impl_->recommendationLabel->setPalette(recommendationPalette);

    auto* summaryFrame = new QFrame(this);
    summaryFrame->setFrameShape(QFrame::StyledPanel);
    summaryFrame->setFrameShadow(QFrame::Raised);
    auto* summaryLayout = new QHBoxLayout(summaryFrame);
    auto* summaryTitle = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_summary"), QStringLiteral("用途サマリ")), summaryFrame);
    impl_->presetSummaryLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.unselected"), QStringLiteral("未選択")), summaryFrame);
    impl_->presetSummaryLabel->setWordWrap(true);
    impl_->formatGuideLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.purpose_detail_placeholder"), QStringLiteral("用途を選ぶと、コンテナとコーデックの意味がここに表示されます。")), summaryFrame);
    impl_->formatGuideLabel->setWordWrap(true);
    impl_->presetSummaryLabel->setFrameShape(QFrame::NoFrame);
    impl_->formatGuideLabel->setFrameShape(QFrame::NoFrame);
    summaryLayout->addWidget(summaryTitle, 0);
    summaryLayout->addWidget(impl_->presetSummaryLabel, 1);
    summaryLayout->addWidget(impl_->formatGuideLabel, 2);

    impl_->alphaEnabledCheck = new QCheckBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_yes_short"), QStringLiteral("Alphaあり")), this);
    impl_->alphaEnabledCheck->setChecked(false);
    auto* alphaDisabledLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_no_short"), QStringLiteral("Alphaなし")), this);

    auto* alphaRow = new QHBoxLayout();
    alphaRow->addWidget(impl_->alphaEnabledCheck);
    alphaRow->addWidget(alphaDisabledLabel);
    alphaRow->addStretch();

    // Output path
    impl_->outputPathEdit = new QLineEdit();
    impl_->browseButton = new QPushButton("Browse...");

    auto pathLayout = new QHBoxLayout();
    pathLayout->addWidget(impl_->outputPathEdit);
    pathLayout->addWidget(impl_->browseButton);

    formLayout->addRow("Output To:", pathLayout);

    // Format preset selection (After Effects style)
    impl_->presetCombo = new QComboBox();
    impl_->loadFormatPresets();
    impl_->presetCombo->setAccessibleName(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.step1_title"), QStringLiteral("1  何に使いますか？")));
    purposeStep->addWidget(impl_->presetCombo);

    // Format selection
    impl_->formatCombo = new QComboBox();
    impl_->formatCombo->addItems(QStringList{
      "MP4", "MOV", "AVI", "WebM", "MKV",
      "PNG Sequence", "JPEG Sequence", "TIFF Sequence", "BMP Sequence", "EXR Sequence",
      "DPX Sequence", "HDR Sequence", "TGA Sequence",
      "WAV", "MP3", "FLAC", "OGG", "M4A",
      "HTML"
    });
    formLayout->addRow("Container:", impl_->formatCombo);

    impl_->codecCombo = new QComboBox();
    impl_->codecCombo->addItems(QStringList{
      "H.264", "H.265", "ProRes", "VP9", "DNxHD",
      "PNG", "JPEG", "TIFF", "BMP", "EXR"
    });
    formLayout->addRow("Codec:", impl_->codecCombo);

    impl_->hevcProfileCombo = new QComboBox();
    impl_->hevcProfileCombo->addItem(
        TranslationManager::instance().tr(
            QStringLiteral("dialog.render_output.hevc_main"), QStringLiteral("Main (8-bit)")),
        QStringLiteral("main"));
    impl_->hevcProfileCombo->addItem(
        TranslationManager::instance().tr(
            QStringLiteral("dialog.render_output.hevc_main10"),
            QStringLiteral("Main 10 (10-bit HEVC; software encode)")),
        QStringLiteral("main10"));
    impl_->hevcProfileCombo->setToolTip(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.hevc_profile_tip"),
        QStringLiteral("Main10 writes a 10-bit HEVC stream. Render Queue currently supplies 8-bit SDR frames, so this does not add source precision or enable HDR.")));
    impl_->hevcProfileCombo->setAccessibleName(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.hevc_profile"), QStringLiteral("HEVC profile")));
    impl_->hevcProfileCombo->setAccessibleDescription(impl_->hevcProfileCombo->toolTip());
    formLayout->addRow(
        TranslationManager::instance().tr(
            QStringLiteral("dialog.render_output.hevc_profile"), QStringLiteral("HEVC profile:")),
        impl_->hevcProfileCombo);

    impl_->backendCombo = new QComboBox();
    impl_->backendCombo->addItems(QStringList{
      "auto", "pipe", "pipe-hw (NVENC)", "pipe-vulkan", "native", "gpu"
    });
    formLayout->addRow("Encoder Backend:", impl_->backendCombo);
    impl_->backendInfoLabel = new QLabel(this);
    impl_->backendInfoLabel->setWordWrap(true);
    formLayout->addRow(QString(), impl_->backendInfoLabel);
    impl_->updateBackendInfo();

    impl_->renderBackendCombo = new QComboBox();
    impl_->renderBackendCombo->addItems(QStringList{
      "auto", "cpu", "gpu", "external", "external-cycles"
    });
    formLayout->addRow("Render Backend:", impl_->renderBackendCombo);

    impl_->alphaStateCombo = new QComboBox();
    impl_->alphaStateCombo->addItem(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_straight"), QStringLiteral("Straight alpha")),
        QStringLiteral("straight"));
    impl_->alphaStateCombo->addItem(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_premultiplied"), QStringLiteral("Premultiplied alpha")),
        QStringLiteral("premultiplied"));
    impl_->alphaStateCombo->setCurrentIndex(0);
    impl_->alphaStateCombo->setAccessibleName(QStringLiteral("Alpha state"));
    impl_->alphaStateCombo->setAccessibleDescription(QStringLiteral("Choose how alpha is written to the output"));
    alphaModeStep->addWidget(impl_->alphaStateCombo);

    impl_->preflightSummaryLabel = new QLabel(QStringLiteral("Preflight: not checked yet"), this);
    impl_->preflightSummaryLabel->setTextFormat(Qt::PlainText);
    impl_->preflightSummaryLabel->setWordWrap(true);
    impl_->preflightDetailsLabel = new QLabel(QStringLiteral("Open this dialog from the render queue to see job-specific warnings and errors."), this);
    impl_->preflightDetailsLabel->setTextFormat(Qt::PlainText);
    impl_->preflightDetailsLabel->setWordWrap(true);
    formLayout->addRow("Preflight:", impl_->preflightSummaryLabel);
    formLayout->addRow(QString(), impl_->preflightDetailsLabel);

    // Resolution presets + custom width/height
    impl_->resolutionCombo = new QComboBox();
    impl_->resolutionCombo->addItem("3840 x 2160");
    impl_->resolutionCombo->addItem("1920 x 1080");
    impl_->resolutionCombo->addItem("1280 x 720");
    impl_->resolutionCombo->addItem("Custom");

    impl_->widthSpin = new ArtifactRelativeSpinBox();
    impl_->widthSpin->setRange(1, 16384);
    impl_->heightSpin = new ArtifactRelativeSpinBox();
    impl_->heightSpin->setRange(1, 16384);
    impl_->widthSpin->setValue(1920);
    impl_->heightSpin->setValue(1080);
    impl_->widthSpin->setEnabled(false);
    impl_->heightSpin->setEnabled(false);

    auto resLayout = new QHBoxLayout();
    resLayout->addWidget(impl_->resolutionCombo);
    resLayout->addWidget(new QLabel("W:"));
    resLayout->addWidget(impl_->widthSpin);
    resLayout->addWidget(new QLabel("H:"));
    resLayout->addWidget(impl_->heightSpin);
    formLayout->addRow("Resolution:", resLayout);

    // Frame rate selection
    impl_->fpsSpin = new ArtifactRelativeDoubleSpinBox();
    impl_->fpsSpin->setRange(1.0, 240.0);
    impl_->fpsSpin->setDecimals(3);
    impl_->fpsSpin->setSingleStep(0.5);
    impl_->fpsSpin->setValue(30.0);
    formLayout->addRow("Frame Rate:", impl_->fpsSpin);

    impl_->bitrateSpin = new ArtifactRelativeSpinBox();
    impl_->bitrateSpin->setRange(128, 200000);
    impl_->bitrateSpin->setSingleStep(100);
    impl_->bitrateSpin->setValue(8000);
    impl_->bitrateSpin->setSuffix(" kbps");
    formLayout->addRow("Bitrate:", impl_->bitrateSpin);

    impl_->rateControlCombo = new QComboBox();
    impl_->rateControlCombo->addItem(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.rate_control_crf"),
                                          QStringLiteral("一定品質 (CRF)")),
        QStringLiteral("crf"));
    impl_->rateControlCombo->addItem(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.rate_control_bitrate"),
                                          QStringLiteral("ビットレート指定 (CBR)")),
        QStringLiteral("bitrate"));
    impl_->rateControlCombo->setCurrentIndex(0);
    impl_->rateControlCombo->setToolTip(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.rate_control_tip"),
        QStringLiteral("CRF ignores Bitrate and keeps a constant quality. Bitrate makes the Bitrate field authoritative.")));
    impl_->rateControlCombo->setAccessibleName(QStringLiteral("Rate control"));
    impl_->rateControlCombo->setAccessibleDescription(QStringLiteral("Choose constant quality or target bitrate"));
    formLayout->addRow(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.rate_control"), QStringLiteral("Rate control:")), impl_->rateControlCombo);

    impl_->crfSpin = new ArtifactRelativeSpinBox();
    impl_->crfSpin->setRange(0, 51);
    impl_->crfSpin->setSingleStep(1);
    impl_->crfSpin->setValue(18);
    impl_->crfSpin->setToolTip(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.crf_tip"),
        QStringLiteral("Constant quality target (0-51, lower is higher quality). Used only by CRF rate control.")));
    impl_->crfSpin->setAccessibleName(QStringLiteral("CRF"));
    impl_->crfSpin->setAccessibleDescription(QStringLiteral("Constant quality target"));
    formLayout->addRow(QStringLiteral("CRF:"), impl_->crfSpin);

    QObject::connect(impl_->rateControlCombo, &QComboBox::currentIndexChanged,
                     this, [this](int) {
                       if (!impl_) return;
                       impl_->updateRateControlUi();
                     });

    // Audio settings
    impl_->includeAudioCheck = new QCheckBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.include_audio"), QStringLiteral("動画ファイルに音声を含める")));
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_handling"), QStringLiteral("音声の扱い:")), impl_->includeAudioCheck);

    impl_->outputPackageLabel = new QLabel(this);
    impl_->outputPackageLabel->setWordWrap(true);
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.output_content"), QStringLiteral("出力内容:")), impl_->outputPackageLabel);

    impl_->audioCodecCombo = new QComboBox();
    impl_->audioCodecCombo->addItem(QStringLiteral("AAC"));
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_codec"), QStringLiteral("音声コーデック:")), impl_->audioCodecCombo);

    impl_->audioChannelCombo = new QComboBox(this);
    impl_->audioChannelCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.source_compliant"), QStringLiteral("ソース準拠")), QStringLiteral("source"));
    impl_->audioChannelCombo->addItem(QStringLiteral("Mono"), QStringLiteral("mono"));
    impl_->audioChannelCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.channels_stereo"), QStringLiteral("Stereo（配布向け推奨）")), QStringLiteral("stereo"));
    impl_->audioChannelCombo->addItem(QStringLiteral("5.1"), QStringLiteral("5.1"));
    impl_->audioChannelCombo->addItem(QStringLiteral("7.1"), QStringLiteral("7.1"));
    impl_->audioChannelCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.channels_714"), QStringLiteral("7.1.4 (立体音響)")), QStringLiteral("7.1.4"));
    impl_->audioChannelCombo->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.channels_note"), QStringLiteral("ソース準拠ではチャンネル数を引き継ぎます。Mono・Stereo・5.1・7.1・7.1.4を選ぶとFFmpegで変換します。")));
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_channels"), QStringLiteral("音声チャンネル:")), impl_->audioChannelCombo);

    impl_->audioSampleRateCombo = new QComboBox(this);
    impl_->audioSampleRateCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.source_compliant"), QStringLiteral("ソース準拠")), 0);
    impl_->audioSampleRateCombo->addItem(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.sample_rate_48k"), QStringLiteral("48 kHz（映像向け推奨）")), 48000);
    impl_->audioSampleRateCombo->addItem(QStringLiteral("96 kHz"), 96000);
    impl_->audioSampleRateCombo->setCurrentIndex(1);
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.sample_rate"), QStringLiteral("サンプルレート:")), impl_->audioSampleRateCombo);

    impl_->audioBitrateSpin = new ArtifactRelativeSpinBox();
    impl_->audioBitrateSpin->setRange(32, 512);
    impl_->audioBitrateSpin->setSingleStep(32);
    impl_->audioBitrateSpin->setValue(128);
    impl_->audioBitrateSpin->setSuffix(" kbps");
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_bitrate"), QStringLiteral("音声ビットレート:")), impl_->audioBitrateSpin);

    auto* audioSourceRow = new QHBoxLayout();
    impl_->audioSourcePathEdit = new QLineEdit(this);
    impl_->audioSourcePathEdit->setAccessibleName(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_source_file"), QStringLiteral("外部音声")));
    auto* chooseAudioFile = new CallbackButton(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.browse"), QStringLiteral("参照…")), this);
    chooseAudioFile->setAutoDefault(false);
    chooseAudioFile->setClickHandler([this]() {
      const QString startDir = impl_->audioSourcePathEdit->text().trimmed();
      const QString selected = QFileDialog::getOpenFileName(
          this,
          TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_source_title"), QStringLiteral("外部音声ファイルを選択")),
          startDir,
          TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_source_filter"), QStringLiteral("音声ファイル (*.wav *.mp3 *.m4a *.aac *.flac *.ogg);;すべてのファイル (*.*)")));
      if (!selected.isEmpty()) {
        impl_->audioSourcePathEdit->setText(QDir::toNativeSeparators(selected));
      }
    });
    audioSourceRow->addWidget(impl_->audioSourcePathEdit, 1);
    audioSourceRow->addWidget(chooseAudioFile);
    formLayout->addRow(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.audio_source_file"), QStringLiteral("外部音声:")),
        audioSourceRow);

    // Multi-channel (AOV) export toggle
    impl_->multiChannelCheck = new QCheckBox(QStringLiteral("Multi-channel EXR (AOV: Depth/Normal/Velocity/ObjectID/MaterialID/Albedo/Emission/Position/UV)"), this);
    impl_->multiChannelCheck->setChecked(false);
    impl_->multiChannelCheck->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.multi_channel_note"), QStringLiteral("有効にすると Beauty RGBA に加えて Depth / Normal / Velocity / ObjectID / MaterialID / Albedo / Emission / Position / UV チャンネルを含む EXR を書き出します。コンテナは自動で EXR に切り替わります。")));
    formLayout->addRow("AOV:", impl_->multiChannelCheck);

    impl_->deepExportCheck = new QCheckBox(
        QStringLiteral("Deep EXR (Beauty + Depth, one sample per pixel)"), this);
    impl_->deepExportCheck->setChecked(false);
    impl_->deepExportCheck->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.deep_exr_tooltip"),
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.deep_exr_single_sample"), QStringLiteral("Beauty と Depth AOV から1ピクセルあたり1サンプルの Deep EXR を書き出します。ネイティブな複数可視サンプル出力ではありません。"))));
    formLayout->addRow("Deep:", impl_->deepExportCheck);

    impl_->multiChannelGroup = new QGroupBox(QStringLiteral("AOV Channels"), this);
    auto* multiChannelLayout = new QVBoxLayout(impl_->multiChannelGroup);
    impl_->beautyChannelCheck = new QCheckBox(QStringLiteral("Beauty RGB"), impl_->multiChannelGroup);
    impl_->alphaChannelCheck = new QCheckBox(QStringLiteral("Alpha"), impl_->multiChannelGroup);
    impl_->depthChannelCheck = new QCheckBox(QStringLiteral("Depth"), impl_->multiChannelGroup);
    impl_->normalChannelCheck = new QCheckBox(QStringLiteral("Normal XYZ"), impl_->multiChannelGroup);
    impl_->velocityChannelCheck = new QCheckBox(QStringLiteral("Velocity XY"), impl_->multiChannelGroup);
    impl_->objectIdChannelCheck = new QCheckBox(QStringLiteral("Object ID"), impl_->multiChannelGroup);
    impl_->materialIdChannelCheck = new QCheckBox(QStringLiteral("Material ID"), impl_->multiChannelGroup);
    impl_->albedoChannelCheck = new QCheckBox(QStringLiteral("Albedo RGB"), impl_->multiChannelGroup);
    impl_->emissionChannelCheck = new QCheckBox(QStringLiteral("Emission"), impl_->multiChannelGroup);
    impl_->positionChannelCheck = new QCheckBox(QStringLiteral("Position XYZ"), impl_->multiChannelGroup);
    impl_->uvChannelCheck = new QCheckBox(QStringLiteral("UV"), impl_->multiChannelGroup);
    multiChannelLayout->addWidget(impl_->beautyChannelCheck);
    multiChannelLayout->addWidget(impl_->alphaChannelCheck);
    multiChannelLayout->addWidget(impl_->depthChannelCheck);
    multiChannelLayout->addWidget(impl_->normalChannelCheck);
    multiChannelLayout->addWidget(impl_->velocityChannelCheck);
    multiChannelLayout->addWidget(impl_->objectIdChannelCheck);
    multiChannelLayout->addWidget(impl_->materialIdChannelCheck);
    multiChannelLayout->addWidget(impl_->albedoChannelCheck);
    multiChannelLayout->addWidget(impl_->emissionChannelCheck);
    multiChannelLayout->addWidget(impl_->positionChannelCheck);
    multiChannelLayout->addWidget(impl_->uvChannelCheck);
    formLayout->addRow(QString(), impl_->multiChannelGroup);

    // Frame padding digits
    impl_->framePaddingSpin = new QSpinBox();
    impl_->framePaddingSpin->setRange(1, 10);
    impl_->framePaddingSpin->setValue(4);
    impl_->framePaddingSpin->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.frame_digits"), QStringLiteral("画像シーケンスのフレーム番号の桁数（例: 4 → frame_0001.png）")));
    impl_->outputPathEdit->setAccessibleName(QStringLiteral("Output path"));
    impl_->outputPathEdit->setAccessibleDescription(QStringLiteral("Enter the output file or image sequence path"));
    impl_->browseButton->setAccessibleName(QStringLiteral("Browse output path"));
    impl_->browseButton->setAccessibleDescription(QStringLiteral("Choose the output path"));
    impl_->presetCombo->setAccessibleName(QStringLiteral("Output preset"));
    impl_->presetCombo->setAccessibleDescription(QStringLiteral("Choose an output format preset"));
    impl_->formatCombo->setAccessibleName(QStringLiteral("Container format"));
    impl_->formatCombo->setAccessibleDescription(QStringLiteral("Choose the output container or image sequence format"));
    impl_->codecCombo->setAccessibleName(QStringLiteral("Video codec"));
    impl_->codecCombo->setAccessibleDescription(QStringLiteral("Choose the video or image codec"));
    impl_->backendCombo->setAccessibleName(QStringLiteral("Encoder backend"));
    impl_->backendCombo->setAccessibleDescription(QStringLiteral("Choose the encoder backend"));
    impl_->renderBackendCombo->setAccessibleName(QStringLiteral("Render backend"));
    impl_->renderBackendCombo->setAccessibleDescription(QStringLiteral("Choose the render backend"));
    impl_->resolutionCombo->setAccessibleName(QStringLiteral("Output resolution"));
    impl_->resolutionCombo->setAccessibleDescription(QStringLiteral("Choose the output resolution"));
    impl_->widthSpin->setAccessibleName(QStringLiteral("Output width"));
    impl_->heightSpin->setAccessibleName(QStringLiteral("Output height"));
    impl_->fpsSpin->setAccessibleName(QStringLiteral("Output frame rate"));
    impl_->bitrateSpin->setAccessibleName(QStringLiteral("Video bitrate"));
    impl_->includeAudioCheck->setAccessibleName(QStringLiteral("Include audio"));
    impl_->includeAudioCheck->setAccessibleDescription(QStringLiteral("Include audio in the video output"));
    impl_->audioCodecCombo->setAccessibleName(QStringLiteral("Audio codec"));
    impl_->audioChannelCombo->setAccessibleName(QStringLiteral("Audio channels"));
    impl_->audioSampleRateCombo->setAccessibleName(QStringLiteral("Audio sample rate"));
    impl_->audioBitrateSpin->setAccessibleName(QStringLiteral("Audio bitrate"));
    impl_->multiChannelCheck->setAccessibleName(QStringLiteral("Multi-channel AOV export"));
    impl_->multiChannelCheck->setAccessibleDescription(QStringLiteral("Include selected auxiliary channels in the EXR output"));
    impl_->deepExportCheck->setAccessibleName(QStringLiteral("Deep EXR export"));
    impl_->deepExportCheck->setAccessibleDescription(
        QStringLiteral("Write a one-sample-per-pixel Deep EXR from Beauty and Depth AOVs"));
    impl_->framePaddingSpin->setAccessibleName(QStringLiteral("Frame padding"));
    impl_->framePaddingSpin->setAccessibleDescription(QStringLiteral("Set the number of digits for image sequence frame numbers"));
    formLayout->addRow("Frame Padding:", impl_->framePaddingSpin);

    impl_->bitDepthCombo = new QComboBox();
    impl_->bitDepthCombo->addItem(QStringLiteral("8-bit"), 8);
    impl_->bitDepthCombo->addItem(QStringLiteral("10-bit"), 10);
    impl_->bitDepthCombo->addItem(QStringLiteral("12-bit"), 12);
    impl_->bitDepthCombo->addItem(QStringLiteral("16-bit"), 16);
    impl_->bitDepthCombo->addItem(QStringLiteral("32-bit float"), 32);
    impl_->bitDepthCombo->setCurrentIndex(0);
    impl_->bitDepthCombo->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.bit_depth_tip"), QStringLiteral("Output bit depth. DPX supports 10/12/16-bit integer and 32-bit float; EXR/TIFF support 16-bit half and 32-bit float.")));
    impl_->bitDepthCombo->setAccessibleName(QStringLiteral("Bit depth"));
    impl_->bitDepthCombo->setAccessibleDescription(QStringLiteral("Choose the bit depth written to image sequence outputs"));
    formLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.bit_depth"), QStringLiteral("Bit depth:")), impl_->bitDepthCombo);

    impl_->exrCompressionCombo = new QComboBox();
    impl_->exrCompressionCombo->addItem(QStringLiteral("None"), QStringLiteral("none"));
    impl_->exrCompressionCombo->addItem(QStringLiteral("ZIP (16)"), QStringLiteral("zip"));
    impl_->exrCompressionCombo->addItem(QStringLiteral("ZIPS (16)"), QStringLiteral("zips"));
    impl_->exrCompressionCombo->addItem(QStringLiteral("PIZ (16)"), QStringLiteral("piz"));
    impl_->exrCompressionCombo->addItem(QStringLiteral("PXR24 (32)"), QStringLiteral("pxr24"));
    impl_->exrCompressionCombo->setCurrentIndex(1);
    impl_->exrCompressionCombo->setToolTip(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.exr_compression_tip"),
        QStringLiteral("EXR compression method. PIZ suits layered data, ZIP suits read speed.")));
    impl_->exrCompressionCombo->setAccessibleName(QStringLiteral("EXR compression"));
    impl_->exrCompressionCombo->setAccessibleDescription(QStringLiteral("Compression applied to EXR image sequence output"));
    formLayout->addRow(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.exr_compression"), QStringLiteral("EXR compression:")), impl_->exrCompressionCombo);

    impl_->advancedGroup = new QGroupBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.other_settings"), QStringLiteral("その他の設定")), this);
    impl_->advancedGroup->setCheckable(true);
    impl_->advancedGroup->setChecked(false);
    auto* advancedLayout = new QFormLayout(impl_->advancedGroup);
    impl_->advancedAlphaLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_yes"), QStringLiteral("Alpha: あり")), impl_->advancedGroup);
    impl_->advancedFilenameLabel = new QLabel(QStringLiteral("ProjectName_[Preset]_[Date]"), impl_->advancedGroup);
    impl_->advancedTimecodeLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.source_compliant"), QStringLiteral("ソース準拠")), impl_->advancedGroup);
    impl_->advancedTimecodeEdit = new QTimeEdit(QTime(0, 0, 0, 0), impl_->advancedGroup);
    // HH:mm:ss.ff — QTimeEdit's only sub-second unit is milliseconds, so the frames
    // field is expressed as ff/100 (e.g. 12 frames at 25fps = .12).
    impl_->advancedTimecodeEdit->setDisplayFormat(QStringLiteral("HH:mm:ss.ff"));
    // Restrict the millisecond section so the arrow keys / typing cannot move it into
    // a value that is not a whole frame at common rates.
    impl_->advancedTimecodeEdit->setToolTip(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.timecode_start_tip"), QStringLiteral("Start timecode written to the output (tmcd track)")));
    impl_->advancedDropFrameCheck = new QCheckBox(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.drop_frame"), QStringLiteral("ドロップフレーム (29.97 / 59.94)")), impl_->advancedGroup);
    impl_->advancedColorLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.auto_rec709"), QStringLiteral("自動 / Rec.709")), impl_->advancedGroup);
    impl_->advancedEncodeLabel = new QLabel(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.encode_help"), QStringLiteral("2-pass / HW 支援 / 連続書き出し")), impl_->advancedGroup);
    alphaStep->addLayout(alphaRow);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_state"), QStringLiteral("Alpha 状態:")), impl_->advancedAlphaLabel);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.filename_pattern"), QStringLiteral("ファイル名規則:")), impl_->advancedFilenameLabel);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.timecode"), QStringLiteral("タイムコード:")), impl_->advancedTimecodeLabel);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.timecode_start"), QStringLiteral("開始タイムコード:")), impl_->advancedTimecodeEdit);
    advancedLayout->addRow(QString(), impl_->advancedDropFrameCheck);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.color_metadata"), QStringLiteral("カラーメタデータ:")), impl_->advancedColorLabel);
    advancedLayout->addRow(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.encode_assist"), QStringLiteral("エンコード補助:")), impl_->advancedEncodeLabel);

    // Enable/disable audio codec and bitrate based on checkbox
    const auto updateAudioEnabled = [this]() {
        const bool on = impl_->includeAudioCheck->isChecked();
        if (impl_->audioCodecCombo) impl_->audioCodecCombo->setEnabled(on);
        if (impl_->audioChannelCombo) impl_->audioChannelCombo->setEnabled(on);
        if (impl_->audioSampleRateCombo) impl_->audioSampleRateCombo->setEnabled(on);
        if (impl_->audioBitrateSpin) impl_->audioBitrateSpin->setEnabled(on);
    };
    updateAudioEnabled();
    QObject::connect(impl_->includeAudioCheck, &QCheckBox::toggled, [updateAudioEnabled](bool) {
        updateAudioEnabled();
    });
    QObject::connect(impl_->advancedGroup, &QGroupBox::toggled, [this](bool checked) {
        if (impl_->advancedGroup) {
          impl_->advancedGroup->setFlat(!checked);
        }
    });
    // OK/Cancel buttons
    const DialogButtonRow buttons = createDialogButtonRow(this);
    impl_->buttonRow = buttons.widget;
    impl_->okButton = buttons.okButton;
    impl_->cancelButton = buttons.cancelButton;
    if (impl_->okButton) {
        impl_->okButton->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.export"), QStringLiteral("書き出し")));
        applyPrimaryRenderButtonPalette(*impl_->okButton);
        impl_->okButton->setAccessibleName(QStringLiteral("Export render output"));
        impl_->okButton->setAccessibleDescription(QStringLiteral("Apply these render output settings and export"));
    }
    if (impl_->cancelButton) {
        impl_->cancelButton->setText(TranslationManager::instance().tr(QStringLiteral("dialog.render_output.cancel"), QStringLiteral("キャンセル")));
        impl_->cancelButton->setAccessibleName(QStringLiteral("Cancel render output settings"));
        impl_->cancelButton->setAccessibleDescription(QStringLiteral("Close without applying output settings"));
    }

    mainLayout->addWidget(headerFrame);
    mainLayout->addWidget(beginnerGuide);
    auto* recommendationRow = new QHBoxLayout();
    impl_->recommendationLabel->setWordWrap(true);
    recommendationRow->addWidget(impl_->recommendationLabel, 1);
    auto* applyRecommended = new CallbackButton(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.apply_recommended"),
        QStringLiteral("Apply recommendation")), this);
    applyRecommended->setClickHandler([this]() {
        const QString presetId = impl_->recommendedGuidePresetId();
        const int index = impl_->presetCombo->findData(presetId);
        if (index < 0) {
            return;
        }
        if (impl_->presetCombo->currentIndex() == index) {
            impl_->applyPresetToEditors(presetId);
            impl_->updatePresetSummary();
            impl_->updateFormatGuide();
        } else {
            impl_->presetCombo->setCurrentIndex(index);
        }
        setAlphaState(presetId == QStringLiteral("guide.alpha")
            ? QStringLiteral("straight") : QStringLiteral("opaque"));
    });
    recommendationRow->addWidget(applyRecommended);
    impl_->transparencyWarningLabel = new QLabel(TranslationManager::instance().tr(
        QStringLiteral("dialog.render_output.guide_incompatible_alpha_warning"),
        QStringLiteral("The selected format and codec cannot preserve transparency. Apply the recommendation or turn transparency off.")), this);
    impl_->transparencyWarningLabel->setWordWrap(true);
    impl_->transparencyWarningLabel->setTextFormat(Qt::PlainText);
    QPalette warningPalette = impl_->transparencyWarningLabel->palette();
    warningPalette.setColor(QPalette::WindowText, QColor(QStringLiteral("#E8B970")));
    impl_->transparencyWarningLabel->setPalette(warningPalette);
    mainLayout->addWidget(impl_->transparencyWarningLabel);
    mainLayout->addLayout(recommendationRow);
    mainLayout->addWidget(summaryFrame);
    mainLayout->addWidget(outputSettingsGroup);
    mainLayout->addWidget(impl_->advancedGroup);
    mainLayout->addStretch();
    mainLayout->addWidget(impl_->buttonRow);
    
    setLayout(mainLayout);

    // Connections
    QObject::connect(impl_->browseButton, &QPushButton::clicked, [this]() {
        impl_->handleBrowseClicked(this);
    });

    // プリセット選択時にフォーマット・コーデックを自動設定
    QObject::connect(impl_->presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int index) {
        const QString presetId = impl_->presetCombo->itemData(index).toString();
        if (!presetId.isEmpty()) {
            impl_->applyPresetToEditors(presetId);
        }
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
    });

    QObject::connect(impl_->resolutionCombo, &QComboBox::currentTextChanged, [this](const QString&) {
        impl_->syncResolutionEditors();
    });
    QObject::connect(impl_->fpsSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), [this](double) {
        impl_->updateFrameRatePreflight();
        impl_->updateAdvancedSummary();
    });
    QObject::connect(impl_->alphaEnabledCheck, &QCheckBox::toggled, [this](bool) {
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
        impl_->updateAdvancedSummary();
        impl_->updateActionLabels();
    });
    QObject::connect(impl_->includeAudioCheck, &QCheckBox::toggled, [this](bool) {
        impl_->updatePresetSummary();
        impl_->updateAdvancedSummary();
        impl_->updateOutputPackageGuide();
    });
    QObject::connect(impl_->multiChannelCheck, &QCheckBox::toggled, [this](bool) {
        impl_->updateMultiChannelUi();
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
        impl_->updateAdvancedSummary();
        impl_->updateOutputPackageGuide();
    });
    QObject::connect(impl_->widthSpin, qOverload<int>(&QSpinBox::valueChanged), [this](int) {
        impl_->syncResolutionPreset();
    });
    QObject::connect(impl_->heightSpin, qOverload<int>(&QSpinBox::valueChanged), [this](int) {
        impl_->syncResolutionPreset();
    });
    QObject::connect(impl_->backendCombo, &QComboBox::currentTextChanged, [this](const QString&) {
        impl_->updateBackendInfo();
    });
    QObject::connect(impl_->okButton, &QPushButton::clicked, this, [this]() {
        if (impl_->hasIncompatibleTransparency(impl_->outputPathEdit->text())) {
            QMessageBox::warning(this, windowTitle(), impl_->transparencyWarningLabel->text());
            return;
        }
        if (alphaState() == QStringLiteral("alpha-only")) {
            QMessageBox::warning(this, windowTitle(), impl_->alphaStateCombo->currentText());
            impl_->alphaStateCombo->setFocus();
            return;
        }
        accept();
    });
    QObject::connect(impl_->cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    // フォーマット変更時に拡張子を自動更新
    QObject::connect(impl_->formatCombo, &QComboBox::currentTextChanged, [this](const QString& format) {
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
        impl_->updateAdvancedSummary();
        impl_->updateContainerCompatibility();
        impl_->updateOutputPackageGuide();
        if (!impl_->outputPathEdit) return;
        QString path = impl_->outputPathEdit->text().trimmed();
        if (path.isEmpty()) return;

        // フォーマットから拡張子を決定
        QString ext;
        if (format == QStringLiteral("MP4")) ext = QStringLiteral("mp4");
        else if (format == QStringLiteral("MOV")) ext = QStringLiteral("mov");
        else if (format == QStringLiteral("AVI")) ext = QStringLiteral("avi");
        else if (format == QStringLiteral("WebM")) ext = QStringLiteral("webm");
        else if (format == QStringLiteral("MKV")) ext = QStringLiteral("mkv");
        else if (format == QStringLiteral("PNG Sequence")) ext = QStringLiteral("png");
        else if (format == QStringLiteral("JPEG Sequence")) ext = QStringLiteral("jpg");
        else if (format == QStringLiteral("TIFF Sequence")) ext = QStringLiteral("tiff");
        else if (format == QStringLiteral("BMP Sequence")) ext = QStringLiteral("bmp");
        else if (format == QStringLiteral("EXR Sequence")) ext = QStringLiteral("exr");
        else if (format == QStringLiteral("DPX Sequence")) ext = QStringLiteral("dpx");
        else if (format == QStringLiteral("HDR Sequence")) ext = QStringLiteral("hdr");
        else if (format == QStringLiteral("TGA Sequence")) ext = QStringLiteral("tga");
        else ext = QStringLiteral("mp4");

        // 拡張子を置換
        QFileInfo info(path);
        QString newPath = info.absolutePath() + "/" + info.completeBaseName() + "." + ext;
        impl_->outputPathEdit->setText(newPath);
    });

    // コーデック変更時も拡張子を更新（ProRes → .mov など）
    QObject::connect(impl_->codecCombo, &QComboBox::currentTextChanged, [this](const QString& codec) {
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
        impl_->updateAdvancedSummary();
        const QString normalizedCodec = codec.trimmed().toLower();
        if (normalizedCodec == QStringLiteral("prores")) {
            const QString profile = impl_->codecProfile.trimmed().toLower();
            if (profile.isEmpty() || profile == QStringLiteral("main") ||
                profile == QStringLiteral("main10")) {
                impl_->codecProfile = QStringLiteral("hq");
            }
        } else if (normalizedCodec == QStringLiteral("h.265") ||
                   normalizedCodec == QStringLiteral("h265")) {
            const QString profile = impl_->codecProfile.trimmed().toLower();
            impl_->codecProfile = profile == QStringLiteral("main10")
                ? QStringLiteral("main10") : QStringLiteral("main");
        } else {
            impl_->codecProfile.clear();
        }
        impl_->updateHevcProfileControl();
        if (!impl_->outputPathEdit) return;
        QString path = impl_->outputPathEdit->text().trimmed();
        if (path.isEmpty()) return;

        QString ext;
        if (codec == QStringLiteral("ProRes")) ext = QStringLiteral("mov");
        else if (codec == QStringLiteral("VP9")) ext = QStringLiteral("webm");
        else if (codec == QStringLiteral("DNxHD")) ext = QStringLiteral("mov");
        else if (codec == QStringLiteral("PNG")) ext = QStringLiteral("png");
        else if (codec == QStringLiteral("JPEG")) ext = QStringLiteral("jpg");
        else if (codec == QStringLiteral("TIFF")) ext = QStringLiteral("tiff");
        else if (codec == QStringLiteral("BMP")) ext = QStringLiteral("bmp");
        else if (codec == QStringLiteral("EXR")) ext = QStringLiteral("exr");
        else if (codec == QStringLiteral("PCM 16-bit") ||
                 codec == QStringLiteral("PCM 24-bit")) ext = QStringLiteral("wav");
        else if (codec == QStringLiteral("MP3")) ext = QStringLiteral("mp3");
        else if (codec == QStringLiteral("FLAC")) ext = QStringLiteral("flac");
        else if (codec == QStringLiteral("Vorbis")) ext = QStringLiteral("ogg");
        else if (codec == QStringLiteral("AAC")) ext = QStringLiteral("m4a");
        else return; // H.264/H.265 はフォーマットに依存するためスキップ

        QFileInfo info(path);
        QString newPath = info.absolutePath() + "/" + info.completeBaseName() + "." + ext;
        impl_->outputPathEdit->setText(newPath);
        impl_->updatePresetSummary();
        impl_->updateFormatGuide();
    });

    impl_->syncResolutionPreset();
    impl_->updatePresetSummary();
    impl_->updateFormatGuide();
    impl_->updateAdvancedSummary();
    impl_->setSelectedMultiChannelChannels({
        QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B"),
        QStringLiteral("A"), QStringLiteral("Depth"),
        QStringLiteral("Normal.X"), QStringLiteral("Normal.Y"), QStringLiteral("Normal.Z"),
        QStringLiteral("Velocity.X"), QStringLiteral("Velocity.Y"),
        QStringLiteral("ObjectId"),
        QStringLiteral("MaterialId"), QStringLiteral("Albedo.R"),
        QStringLiteral("Albedo.G"), QStringLiteral("Albedo.B"),
        QStringLiteral("Emission"), QStringLiteral("Position.X"),
        QStringLiteral("Position.Y"), QStringLiteral("Position.Z"),
        QStringLiteral("UV.U"), QStringLiteral("UV.V")
    });
    impl_->updateMultiChannelUi();
    impl_->updateActionLabels();
    impl_->updateBeginnerGuide();
    impl_->updateContainerCompatibility();
    impl_->updateOutputPackageGuide();
    updateAlphaPreflight(impl_->alphaEnabledCheck, impl_->preflightSummaryLabel, impl_->preflightDetailsLabel,
                         impl_->formatCombo ? impl_->formatCombo->currentText() : QStringLiteral("MP4"),
                         impl_->codecCombo ? impl_->codecCombo->currentText() : QStringLiteral("H.264"));
    impl_->updateFrameRatePreflight();
 }

 ArtifactRenderOutputSettingDialog::~ArtifactRenderOutputSettingDialog()
 {
  delete impl_;
 }

 void ArtifactRenderOutputSettingDialog::setOutputPath(const QString& path)
 {
   if (impl_->outputPathEdit) {
     impl_->outputPathEdit->setText(path);
   }
 }

 QString ArtifactRenderOutputSettingDialog::outputPath() const
 {
   return impl_->outputPathEdit ? impl_->outputPathEdit->text() : QString();
 }

 void ArtifactRenderOutputSettingDialog::setOutputFormat(const QString& format)
 {
   Impl::ensureComboContains(impl_->formatCombo, format);
   if (!impl_->formatCombo) {
     return;
   }
   impl_->formatCombo->setCurrentIndex(std::max(0, impl_->formatCombo->findText(format)));
 }

 QString ArtifactRenderOutputSettingDialog::outputFormat() const
 {
   return impl_->formatCombo ? impl_->formatCombo->currentText() : QStringLiteral("MP4");
 }

 void ArtifactRenderOutputSettingDialog::setCodec(const QString& codec)
 {
   QString normalizedCodec = codec.trimmed();
   const QString lower = normalizedCodec.toLower();
   if (lower == QStringLiteral("prores")) {
    normalizedCodec = QStringLiteral("ProRes");
   } else if (lower == QStringLiteral("h264")) {
    normalizedCodec = QStringLiteral("H.264");
   } else if (lower == QStringLiteral("h265")) {
    normalizedCodec = QStringLiteral("H.265");
   } else if (lower == QStringLiteral("mjpeg")) {
    normalizedCodec = QStringLiteral("JPEG");
   } else if (lower == QStringLiteral("pcm_s16le") || lower == QStringLiteral("pcm16")) {
    normalizedCodec = QStringLiteral("PCM 16-bit");
   } else if (lower == QStringLiteral("pcm_s24le") || lower == QStringLiteral("pcm")) {
    normalizedCodec = QStringLiteral("PCM 24-bit");
   } else if (lower == QStringLiteral("mp3")) {
    normalizedCodec = QStringLiteral("MP3");
   } else if (lower == QStringLiteral("flac")) {
    normalizedCodec = QStringLiteral("FLAC");
   } else if (lower == QStringLiteral("vorbis") || lower == QStringLiteral("ogg")) {
    normalizedCodec = QStringLiteral("Vorbis");
   } else if (lower == QStringLiteral("aac") || lower == QStringLiteral("m4a")) {
    normalizedCodec = QStringLiteral("AAC");
   }
   if (!impl_->codecCombo) {
     return;
   }
   const int compatibleIndex = impl_->codecCombo->findText(normalizedCodec);
   if (compatibleIndex < 0) {
     return;
   }
   impl_->codecCombo->setCurrentIndex(compatibleIndex);
   if (lower == QStringLiteral("prores") && impl_->codecProfile.trimmed().isEmpty()) {
    impl_->codecProfile = QStringLiteral("hq");
   }
   impl_->updateHevcProfileControl();
 }

 QString ArtifactRenderOutputSettingDialog::codec() const
 {
   return impl_->codecCombo ? impl_->codecCombo->currentText() : QStringLiteral("H.264");
 }

 void ArtifactRenderOutputSettingDialog::setCodecProfile(const QString& profile)
 {
   if (impl_) {
    impl_->codecProfile = profile.trimmed().toLower();
    impl_->updateHevcProfileControl();
    impl_->updateBeginnerGuide();
   }
 }

 QString ArtifactRenderOutputSettingDialog::codecProfile() const
 {
   if (!impl_) {
     return {};
   }
   const QString codec = impl_->codecCombo
       ? impl_->codecCombo->currentText().trimmed().toLower() : QString();
   if ((codec == QStringLiteral("h.265") || codec == QStringLiteral("h265")) &&
       impl_->hevcProfileCombo) {
     return impl_->hevcProfileCombo->currentData().toString();
   }
   return impl_->codecProfile;
 }

void ArtifactRenderOutputSettingDialog::setEncoderBackend(const QString& backend)
{
  if (!impl_->backendCombo) {
    return;
  }
  const QString normalized = Impl::normalizeBackend(backend);
  const QString displayText = (normalized == QStringLiteral("pipe-hw"))
      ? QStringLiteral("pipe-hw (NVENC)")
      : normalized;
  const int index = impl_->backendCombo->findText(displayText);
  impl_->backendCombo->setCurrentIndex(index >= 0 ? index : 0);
}

QString ArtifactRenderOutputSettingDialog::encoderBackend() const
{
  return impl_->backendCombo ? Impl::normalizeBackend(impl_->backendCombo->currentText()) : QStringLiteral("auto");
}

void ArtifactRenderOutputSettingDialog::setRenderBackend(const QString& backend)
{
  if (!impl_->renderBackendCombo) {
    return;
  }
  const QString normalized = Impl::normalizeRenderBackend(backend);
  const int index = impl_->renderBackendCombo->findText(normalized);
  impl_->renderBackendCombo->setCurrentIndex(index >= 0 ? index : 0);
}

QString ArtifactRenderOutputSettingDialog::renderBackend() const
{
  return impl_->renderBackendCombo ? Impl::normalizeRenderBackend(impl_->renderBackendCombo->currentText()) : QStringLiteral("auto");
}

void ArtifactRenderOutputSettingDialog::setAlphaState(const QString& state)
{
  if (!impl_->alphaStateCombo) {
    return;
  }
  const QString value = state.trimmed().toLower();
  const int unsupportedIndex = impl_->alphaStateCombo->findData(QStringLiteral("alpha-only"));
  if (unsupportedIndex >= 0 && value != QStringLiteral("alpha-only")) {
    impl_->alphaStateCombo->removeItem(unsupportedIndex);
  } else if (unsupportedIndex < 0 && value == QStringLiteral("alpha-only")) {
    impl_->alphaStateCombo->addItem(
        TranslationManager::instance().tr(QStringLiteral("dialog.render_output.alpha_only"),
            QStringLiteral("Alpha only (unsupported)")),
        QStringLiteral("alpha-only"));
  }
  const int index = impl_->alphaStateCombo->findData(value);
  impl_->alphaStateCombo->setCurrentIndex(index >= 0 ? index : 0);
  if (impl_->alphaEnabledCheck) {
    ArtifactRenderJob output;
    output.codec = codec();
    output.codecProfile = codecProfile();
    output.alphaState = alphaStateFromName(value);
    impl_->alphaEnabledCheck->setChecked(alphaStateCarriesAlpha(effectiveAlphaStateForJob(output)));
  }
}

QString ArtifactRenderOutputSettingDialog::alphaState() const
{
  if (impl_->alphaEnabledCheck && !impl_->alphaEnabledCheck->isChecked()) {
    return QStringLiteral("opaque");
  }
  const QString mode = impl_->alphaStateCombo && impl_->alphaStateCombo->currentIndex() >= 0
      ? impl_->alphaStateCombo->currentData().toString()
      : QStringLiteral("auto");
  // The transparency choice takes precedence over an incompatible mode.
  if (mode == QStringLiteral("opaque") || mode == QStringLiteral("auto")) {
    return QStringLiteral("straight");
  }
  return mode;
}

void ArtifactRenderOutputSettingDialog::setMultiChannelEnabled(bool enabled)
{
  if (impl_->multiChannelCheck) {
    impl_->multiChannelCheck->setChecked(enabled);
  }
  if (impl_) {
    impl_->updateMultiChannelUi();
  }
}

bool ArtifactRenderOutputSettingDialog::multiChannelEnabled() const
{
  return impl_->multiChannelCheck ? impl_->multiChannelCheck->isChecked() : false;
}

void ArtifactRenderOutputSettingDialog::setMultiChannelChannels(const QStringList& channels)
{
  if (!impl_) {
    return;
  }
  impl_->setSelectedMultiChannelChannels(channels);
}

QStringList ArtifactRenderOutputSettingDialog::multiChannelChannels() const
{
  return impl_ ? impl_->selectedMultiChannelChannels() : QStringList{};
}

void ArtifactRenderOutputSettingDialog::setDeepExportEnabled(bool enabled)
{
  if (enabled) {
    setMultiChannelEnabled(true);
  }
  if (impl_ && impl_->deepExportCheck) {
    impl_->deepExportCheck->setChecked(enabled);
  }
}

bool ArtifactRenderOutputSettingDialog::deepExportEnabled() const
{
  return multiChannelEnabled() && impl_ && impl_->deepExportCheck &&
         impl_->deepExportCheck->isChecked();
}

void ArtifactRenderOutputSettingDialog::setFramePadding(int digits)
{
  if (impl_->framePaddingSpin) {
    impl_->framePaddingSpin->setValue(std::clamp(digits, 1, 10));
  }
}

void ArtifactRenderOutputSettingDialog::setBitDepth(int bits)
{
  if (!impl_->bitDepthCombo) {
    return;
  }
  const int index = impl_->bitDepthCombo->findData(std::clamp(bits, 8, 32));
  impl_->bitDepthCombo->setCurrentIndex(index >= 0 ? index : 0);
}

int ArtifactRenderOutputSettingDialog::bitDepth() const
{
  return impl_->bitDepthCombo ? impl_->bitDepthCombo->currentData().toInt() : 8;
}

void ArtifactRenderOutputSettingDialog::setExrCompression(const QString& compression)
{
  if (!impl_->exrCompressionCombo) {
    return;
  }
  const QString normalized = compression.trimmed().toLower();
  const int index = normalized.isEmpty()
      ? impl_->exrCompressionCombo->findData(QStringLiteral("zip"))
      : impl_->exrCompressionCombo->findData(normalized);
  impl_->exrCompressionCombo->setCurrentIndex(index >= 0 ? index : 1);
}

QString ArtifactRenderOutputSettingDialog::exrCompression() const
{
  return impl_->exrCompressionCombo
      ? impl_->exrCompressionCombo->currentData().toString()
      : QStringLiteral("zip");
}

int ArtifactRenderOutputSettingDialog::framePadding() const
{
  return impl_->framePaddingSpin ? impl_->framePaddingSpin->value() : 4;
}

void ArtifactRenderOutputSettingDialog::setStartTimeCodeFrame(long long frame, double fps)
{
  if (!impl_->advancedTimecodeEdit) {
    return;
  }
  // Use the shared TimeCode so 29.97 / 59.94 get the correct nominal rate instead of
  // assuming 24. A negative input means "no timecode"; 00:00:00.00 already is that.
  const int clamped = static_cast<int>(std::max<long long>(0, frame));
  const double rate = fps > 0.0 ? fps : 30.0;
  ArtifactCore::TimeCode timeCode(clamped, rate);
  int h = 0;
  int m = 0;
  int s = 0;
  int f = 0;
  timeCode.toHMSF(h, m, s, f);
  // QTimeEdit has no frames unit, so the frame field is carried as ff/100 ms.
  const int frameHundredths = static_cast<int>(std::lround(
      static_cast<double>(f) * 100.0 / std::max(1, static_cast<int>(std::lround(rate)))));
  impl_->advancedTimecodeEdit->setTime(QTime(h, m, s, frameHundredths));
}

long long ArtifactRenderOutputSettingDialog::startTimeCodeFrame(double fps) const
{
  if (!impl_->advancedTimecodeEdit) {
    return 0;
  }
  const QTime time = impl_->advancedTimecodeEdit->time();
  const double rate = fps > 0.0 ? fps : 30.0;
  // Rebuild an absolute frame number so 01:00:00.00 round-trips as 86400, not 0.
  const long long wholeSeconds =
      static_cast<long long>(time.hour()) * 3600 +
      static_cast<long long>(time.minute()) * 60 +
      static_cast<long long>(time.second());
  const double nominal = std::max(1.0, std::round(rate));
  const long long framesWithinSecond =
      std::llround(static_cast<double>(time.msec()) / 100.0 * nominal);
  return wholeSeconds * static_cast<long long>(std::llround(nominal)) + framesWithinSecond;
}

void ArtifactRenderOutputSettingDialog::setDropFrameEnabled(bool enabled)
{
  if (impl_->advancedDropFrameCheck) {
    impl_->advancedDropFrameCheck->setChecked(enabled);
  }
}

bool ArtifactRenderOutputSettingDialog::dropFrameEnabled() const
{
  return impl_->advancedDropFrameCheck && impl_->advancedDropFrameCheck->isChecked();
}
 void ArtifactRenderOutputSettingDialog::setResolution(int width, int height)
 {
   if (!impl_->widthSpin || !impl_->heightSpin) {
     return;
   }
   {
     const QSignalBlocker widthBlock(impl_->widthSpin);
     const QSignalBlocker heightBlock(impl_->heightSpin);
     impl_->widthSpin->setValue(std::max(1, width));
     impl_->heightSpin->setValue(std::max(1, height));
   }
   impl_->syncResolutionPreset();
 }

void ArtifactRenderOutputSettingDialog::setCompositionFrameRate(double fps)
{
  if (!impl_) {
    return;
  }
  impl_->compositionFrameRate = std::max(1.0, fps);
  impl_->updateFrameRatePreflight();
}

double ArtifactRenderOutputSettingDialog::compositionFrameRate() const
{
  return impl_ ? impl_->compositionFrameRate : 30.0;
}

 int ArtifactRenderOutputSettingDialog::outputWidth() const
 {
   return impl_->widthSpin ? impl_->widthSpin->value() : 1920;
 }

 int ArtifactRenderOutputSettingDialog::outputHeight() const
 {
   return impl_->heightSpin ? impl_->heightSpin->value() : 1080;
 }

 void ArtifactRenderOutputSettingDialog::setFrameRate(double fps)
 {
   if (impl_->fpsSpin) {
     impl_->fpsSpin->setValue(std::max(1.0, fps));
      impl_->updateFrameRatePreflight();
   }
 }

 double ArtifactRenderOutputSettingDialog::frameRate() const
 {
   return impl_->fpsSpin ? impl_->fpsSpin->value() : 30.0;
 }

 void ArtifactRenderOutputSettingDialog::setEstimatedFrameCount(int frameCount)
 {
   if (impl_) {
     impl_->estimatedFrameCount = std::max(0, frameCount);
   }
 }

 void ArtifactRenderOutputSettingDialog::setBitrateKbps(int bitrateKbps)
 {
   if (impl_->bitrateSpin) {
     impl_->bitrateSpin->setValue(std::max(128, bitrateKbps));
   }
 }

 int ArtifactRenderOutputSettingDialog::bitrateKbps() const
 {
   return impl_->bitrateSpin ? impl_->bitrateSpin->value() : 8000;
 }

 void ArtifactRenderOutputSettingDialog::setRateControlMode(const QString& mode)
 {
   if (!impl_->rateControlCombo) return;
   const QString normalized = mode.trimmed().toLower();
   const int index = impl_->rateControlCombo->findData(
       normalized == QStringLiteral("bitrate") ? QStringLiteral("bitrate") : QStringLiteral("crf"));
   impl_->rateControlCombo->setCurrentIndex(index >= 0 ? index : 0);
   impl_->updateRateControlUi();
 }

 QString ArtifactRenderOutputSettingDialog::rateControlMode() const
 {
   if (!impl_->rateControlCombo) return QStringLiteral("crf");
   return impl_->rateControlCombo->currentData().toString();
 }

 void ArtifactRenderOutputSettingDialog::setCrf(int crf)
 {
   if (impl_->crfSpin) {
     impl_->crfSpin->setValue(std::clamp(crf, 0, 51));
   }
 }

 int ArtifactRenderOutputSettingDialog::crf() const
 {
   return impl_->crfSpin ? impl_->crfSpin->value() : 18;
 }

 void ArtifactRenderOutputSettingDialog::setIncludeAudio(bool include)
 {
   if (impl_->includeAudioCheck) {
     const QSignalBlocker blocker(impl_->includeAudioCheck);
     impl_->includeAudioCheck->setChecked(include);
     if (impl_->audioCodecCombo) impl_->audioCodecCombo->setEnabled(include);
     if (impl_->audioChannelCombo) impl_->audioChannelCombo->setEnabled(include);
     if (impl_->audioSampleRateCombo) impl_->audioSampleRateCombo->setEnabled(include);
     if (impl_->audioBitrateSpin) impl_->audioBitrateSpin->setEnabled(include);
     impl_->updateOutputPackageGuide();
   }
 }

 bool ArtifactRenderOutputSettingDialog::includeAudio() const
 {
   return impl_->includeAudioCheck ? impl_->includeAudioCheck->isChecked() : false;
 }

 void ArtifactRenderOutputSettingDialog::setAudioCodec(const QString& codec)
 {
   if (!impl_->audioCodecCombo) return;
   const QString lower = codec.trimmed().toLower();
   QString display;
   if (lower == QStringLiteral("aac") || lower.isEmpty()) display = QStringLiteral("AAC");
   else if (lower == QStringLiteral("mp3")) display = QStringLiteral("MP3");
   else if (lower == QStringLiteral("flac")) display = QStringLiteral("FLAC");
   else if (lower == QStringLiteral("opus")) display = QStringLiteral("Opus");
   else if (lower == QStringLiteral("vorbis")) display = QStringLiteral("Vorbis");
   else if (lower == QStringLiteral("pcm_s24le") || lower == QStringLiteral("pcm")) display = QStringLiteral("PCM 24-bit");
   else display = codec;
   const int idx = impl_->audioCodecCombo->findText(display);
   impl_->audioCodecCombo->setCurrentIndex(idx >= 0 ? idx : 0);
 }

 QString ArtifactRenderOutputSettingDialog::audioCodec() const
 {
   if (!impl_->audioCodecCombo) return QStringLiteral("aac");
   const QString text = impl_->audioCodecCombo->currentText().toLower();
   if (text == QStringLiteral("mp3")) return QStringLiteral("mp3");
   if (text == QStringLiteral("flac")) return QStringLiteral("flac");
   if (text == QStringLiteral("opus")) return QStringLiteral("opus");
   if (text == QStringLiteral("vorbis")) return QStringLiteral("vorbis");
   if (text == QStringLiteral("pcm 24-bit")) return QStringLiteral("pcm_s24le");
   return QStringLiteral("aac");
 }

 void ArtifactRenderOutputSettingDialog::setAudioBitrateKbps(int bitrateKbps)
 {
   if (impl_->audioBitrateSpin) {
     impl_->audioBitrateSpin->setValue(std::max(32, bitrateKbps));
   }
 }

 int ArtifactRenderOutputSettingDialog::audioBitrateKbps() const
 {
   return impl_->audioBitrateSpin ? impl_->audioBitrateSpin->value() : 128;
 }

 void ArtifactRenderOutputSettingDialog::setAudioChannelMode(const QString& mode)
 {
   if (!impl_->audioChannelCombo) return;
   const int index = impl_->audioChannelCombo->findData(mode.trimmed().toLower());
   impl_->audioChannelCombo->setCurrentIndex(index >= 0 ? index : 0);
 }

 QString ArtifactRenderOutputSettingDialog::audioChannelMode() const
 {
   return impl_->audioChannelCombo
       ? impl_->audioChannelCombo->currentData().toString()
       : QStringLiteral("source");
 }

 void ArtifactRenderOutputSettingDialog::setAudioSampleRate(int sampleRate)
 {
   if (!impl_->audioSampleRateCombo) return;
   const int index = impl_->audioSampleRateCombo->findData(sampleRate);
   impl_->audioSampleRateCombo->setCurrentIndex(index >= 0 ? index : 1);
 }

 int ArtifactRenderOutputSettingDialog::audioSampleRate() const
 {
   return impl_->audioSampleRateCombo
       ? impl_->audioSampleRateCombo->currentData().toInt()
       : 48000;
 }

 void ArtifactRenderOutputSettingDialog::setAudioSourcePath(const QString& path)
 {
   if (impl_->audioSourcePathEdit) {
     impl_->audioSourcePathEdit->setText(path);
   }
 }

 QString ArtifactRenderOutputSettingDialog::audioSourcePath() const
 {
   return impl_->audioSourcePathEdit
       ? impl_->audioSourcePathEdit->text().trimmed()
       : QString();
 }

 void ArtifactRenderOutputSettingDialog::setPreflightSummary(const QString& summary)
 {
   if (impl_->preflightSummaryLabel) {
     impl_->preflightSummaryLabel->setText(summary.isEmpty()
         ? QStringLiteral("Preflight: none")
         : summary);
   }
 }

 void ArtifactRenderOutputSettingDialog::setPreflightDetails(const QStringList& details)
 {
   if (!impl_->preflightDetailsLabel) {
     return;
   }
   if (details.isEmpty()) {
     impl_->preflightDetailsLabel->setText(QStringLiteral("No preflight issues were detected."));
     return;
   }
   impl_->preflightDetailsLabel->setText(details.join(QStringLiteral("\n")));
 }

};
