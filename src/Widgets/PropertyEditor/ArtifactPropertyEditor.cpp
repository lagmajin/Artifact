module;
#include <utility>
#include <array>
#include <cstdint>
#include <vector>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QHash>
#include <QLocale>
#include <QLinearGradient>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QFrame>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QWheelEvent>
#include <QStyleOptionSlider>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QtSVG/QSvgRenderer>
#include <wobjectimpl.h>
#include <algorithm>
#include <cmath>
#include <functional>

module Artifact.Widgets.PropertyEditor;

import Utils.Path;
import Color.Float;
import Font.FreeFont;
import Artifact.Widgets.FontPicker;
import Artifact.Widgets.ObjectPicker;
import Artifact.Widgets.RelativeSpinBox;
import Artifact.Widgets.ExpressionCopilotWidget;
import Artifact.Service.Playback;
import Artifact.Service.Project;
import Artifact.Widgets.Timeline.KeyframeIconHelper;
import Time.Rational;
import FloatColorPickerDialog;
import Artifact.Widgets.Dialog.FloatColorPickerHooks;
import Widgets.Utils.CSS;
import Settings.Accessibility;
import Artifact.Layer.Text;
import Clipboard.ClipboardManager;
import Translation.Manager;

namespace {
QString propertyUiText(const QString& key, const QString& fallback) {
  return Artifact::TranslationManager::instance().tr(key, fallback);
}
}

namespace {
constexpr int kPropertyRowMinHeight = 30;
constexpr int kPropertyRowLabelMinHeight = 22;
// Keep the concrete row widget aligned with the shared property-row layout.
constexpr int kPropertyRowLabelWidth = 132;
constexpr int kPropertyRowMarginH = 8;
constexpr int kPropertyRowMarginV = 3;
constexpr int kPropertyRowSpacing = 6;
constexpr int kPropertyActionSpacing = 4;
constexpr int kPropertyNavButtonWidth = 14;
constexpr int kPropertyNavButtonHeight = 22;
constexpr int kPropertyKeyButtonSize = 22;
constexpr int kPropertyResetButtonSize = 24;
constexpr int kPropertyExprButtonWidth = 26;
constexpr int kPropertyExprButtonHeight = 24;
constexpr int kAuxButtonAreaWidth =
    kPropertyNavButtonWidth + kPropertyActionSpacing +
    kPropertyKeyButtonSize + kPropertyActionSpacing +
    kPropertyNavButtonWidth + kPropertyActionSpacing +
    kPropertyResetButtonSize + kPropertyActionSpacing +
    kPropertyExprButtonWidth + kPropertyActionSpacing +
    kPropertyKeyButtonSize;

struct PropertyRowActionGeometry {
  std::array<bool, 6> visible{};
  std::array<int, 6> slotIndices{};
  int start = 0;
  int width = 0;
};

PropertyRowActionGeometry propertyRowActionGeometry(
    const int rowWidth, const bool hovered, const bool keyVisible,
    const bool navigationVisible, const bool resetVisible,
    const bool expressionVisible, const bool favoriteVisible) {
  // An AE-style property row keeps its animation state visible, but reserves
  // no empty toolbar for secondary actions. The full action cluster expands
  // only while the row is being targeted.
  PropertyRowActionGeometry geometry;
  geometry.visible = {
      hovered && keyVisible && navigationVisible,
      keyVisible,
      hovered && keyVisible && navigationVisible,
      hovered && resetVisible,
      hovered && expressionVisible,
      hovered && favoriteVisible};
  geometry.slotIndices.fill(-1);
  int count = 0;
  for (int index = 0; index < static_cast<int>(geometry.visible.size());
       ++index) {
    if (geometry.visible[index]) {
      geometry.slotIndices[index] = count++;
    }
  }
  geometry.width = count > 0
      ? count * kPropertyKeyButtonSize +
            (count - 1) * kPropertyActionSpacing
      : 0;
  geometry.start = rowWidth - kPropertyRowMarginH - geometry.width;
  return geometry;
}
}

namespace Artifact {

W_OBJECT_IMPL(ArtifactTextAnimatorColorEditor)

using namespace detail;

namespace detail {
extern ArtifactPropertyRowLayoutMode g_propertyRowLayoutMode;
extern ArtifactNumericEditorLayoutMode g_numericEditorLayoutMode;
bool artifactShouldShowPropertyResetButtonsImpl();
void artifactSetShowPropertyResetButtonsImpl(bool show);
int intToSliderPosition(int value, int min, int max);
int sliderPositionToInt(int pos, int min, int max);
QIcon loadPropertyIcon(const QString &resourceRelativePath,
                       const QString &fallbackFileName);
}

bool artifactShouldShowPropertyResetButtons() {
  return artifactShouldShowPropertyResetButtonsImpl();
}

void artifactSetShowPropertyResetButtons(bool show) {
  artifactSetShowPropertyResetButtonsImpl(show);
}

ArtifactPropertyEditorRowWidget::ArtifactPropertyEditorRowWidget(
    const QString &labelText, ArtifactAbstractPropertyEditor *editor,
    const QString &propertyName, QWidget *parent)
    : QWidget(parent), label_(new QLabel(labelText, this)),
      editor_(editor), keyframeButton_(new QPushButton(this)),
      resetButton_(new QPushButton(this)),
      expressionButton_(new QPushButton(this)),
      prevKeyBtn_(new QPushButton(this)), nextKeyBtn_(new QPushButton(this)),
      propertyName_(propertyName) {
  setObjectName(QStringLiteral("propertyRow"));
  setAccessibleName(QStringLiteral("Property row: %1").arg(labelText));
  setAccessibleDescription(QStringLiteral("Edit the %1 property").arg(propertyName));
  setFocusPolicy(Qt::StrongFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(kPropertyRowMinHeight);
  setAttribute(Qt::WA_Hover, true);
  applyPropertyFieldPalette(this, false);
  setAutoFillBackground(false);

  label_->setObjectName(QStringLiteral("propertyRowLabel"));
  label_->setAccessibleName(labelText);
  label_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  label_->setMinimumHeight(kPropertyRowLabelMinHeight);
  label_->setFixedWidth(kPropertyRowLabelWidth);
  label_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  label_->setAutoFillBackground(false);
  applyPropertyLabelPalette(label_);

  supplementaryLabel_ = new QLabel(this);
  supplementaryLabel_->setObjectName(
      QStringLiteral("propertySupplementaryLabel"));
  supplementaryLabel_->setAccessibleName(QStringLiteral("Additional property information"));
  supplementaryLabel_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  supplementaryLabel_->setAutoFillBackground(false);
  supplementaryLabel_->setVisible(false);
  supplementaryLabel_->setSizePolicy(QSizePolicy::Minimum,
                                     QSizePolicy::Fixed);
  applyPropertyLabelPalette(supplementaryLabel_, true);

  editor_->setParent(this);
  editor_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  applyPropertyFieldPalette(editor_);
  editor_->installEventFilter(this);

  const QIcon prevIcon = loadPropertyIcon(
      QStringLiteral("Studio/property_key_previous.svg"),
      QStringLiteral("Studio/property_key_previous.svg"));
  const QIcon nextIcon = loadPropertyIcon(
      QStringLiteral("Studio/property_key_next.svg"),
      QStringLiteral("Studio/property_key_next.svg"));
  const QIcon resetIcon =
      loadPropertyIcon(QStringLiteral("Studio/replay.svg"), QString());
  const QIcon expressionIcon = loadPropertyIcon(
      QStringLiteral("Studio/effectmenu_code.svg"), QString());
  const QIcon favoriteOutlineIcon = loadPropertyIcon(
      QStringLiteral("Studio/property_fav_outline.svg"), QString());

  prevKeyBtn_->setFixedSize(kPropertyNavButtonWidth, kPropertyNavButtonHeight);
  nextKeyBtn_->setFixedSize(kPropertyNavButtonWidth, kPropertyNavButtonHeight);
  prevKeyBtn_->setIcon(prevIcon);
  nextKeyBtn_->setIcon(nextIcon);
  prevKeyBtn_->setIconSize(QSize(10, 10));
  nextKeyBtn_->setIconSize(QSize(10, 10));
  prevKeyBtn_->setObjectName(QStringLiteral("propertyPrevKeyButton"));
  nextKeyBtn_->setObjectName(QStringLiteral("propertyNextKeyButton"));
  prevKeyBtn_->setToolTip(
      propertyUiText(QStringLiteral("property.keyframe.previous"), QStringLiteral("Previous keyframe: %1")).arg(propertyName));
  prevKeyBtn_->setAccessibleName(propertyUiText(QStringLiteral("property.keyframe.previous_short"), QStringLiteral("Previous keyframe")));
  prevKeyBtn_->setAccessibleDescription(
      QStringLiteral("Go to the previous keyframe for %1").arg(propertyName));
  nextKeyBtn_->setToolTip(
      propertyUiText(QStringLiteral("property.keyframe.next"), QStringLiteral("Next keyframe: %1")).arg(propertyName));
  nextKeyBtn_->setAccessibleName(propertyUiText(QStringLiteral("property.keyframe.next_short"), QStringLiteral("Next keyframe")));
  nextKeyBtn_->setAccessibleDescription(
      QStringLiteral("Go to the next keyframe for %1").arg(propertyName));
  prevKeyBtn_->setFlat(true);
  nextKeyBtn_->setFlat(true);
  prevKeyBtn_->setVisible(false);
  nextKeyBtn_->setVisible(false);
  prevKeyBtn_->setFocusPolicy(Qt::NoFocus);
  nextKeyBtn_->setFocusPolicy(Qt::NoFocus);
  applyPropertyButtonPalette(prevKeyBtn_);
  applyPropertyButtonPalette(nextKeyBtn_);

  keyframeButton_->setObjectName(QStringLiteral("propertyKeyButton"));
  keyframeButton_->setToolTip(
      propertyUiText(QStringLiteral("property.keyframe.toggle"), QStringLiteral("Toggle Keyframe: %1")).arg(propertyName));
  keyframeButton_->setAccessibleName(propertyUiText(QStringLiteral("property.keyframe.label"), QStringLiteral("Keyframe")));
  keyframeButton_->setAccessibleDescription(
      QStringLiteral("Toggle keyframe for %1").arg(propertyName));
  keyframeButton_->setFixedSize(kPropertyKeyButtonSize,
                                kPropertyKeyButtonSize);
  keyframeButton_->setCheckable(true);
  keyframeButton_->setIconSize(QSize(14, 14));
  keyframeButton_->setFlat(true);
  keyframeButton_->setFocusPolicy(Qt::NoFocus);
  applyPropertyButtonPalette(keyframeButton_);
  updateKeyframeButtonIcon();

  resetButton_->setObjectName(QStringLiteral("propertyResetButton"));
  resetButton_->setToolTip(propertyUiText(QStringLiteral("property.reset"), QStringLiteral("Reset: %1")).arg(propertyName));
  resetButton_->setAccessibleName(propertyUiText(QStringLiteral("property.reset_short"), QStringLiteral("Reset property")));
  resetButton_->setAccessibleDescription(
      QStringLiteral("Reset %1 to its default value").arg(propertyName));
  resetButton_->setFixedSize(kPropertyResetButtonSize,
                             kPropertyResetButtonSize);
  resetButton_->setIcon(resetIcon);
  resetButton_->setIconSize(QSize(14, 14));
  resetButton_->setFlat(true);
  resetButton_->setVisible(false);
  resetButton_->setFocusPolicy(Qt::NoFocus);
  applyPropertyButtonPalette(resetButton_);

  expressionButton_->setObjectName(QStringLiteral("propertyExprButton"));
  expressionButton_->setToolTip(
      propertyUiText(QStringLiteral("property.expression"), QStringLiteral("Expression: %1")).arg(propertyName));
  expressionButton_->setAccessibleName(propertyUiText(QStringLiteral("property.expression_short"), QStringLiteral("Expression")));
  expressionButton_->setAccessibleDescription(
      QStringLiteral("Edit the expression for %1").arg(propertyName));
  expressionButton_->setFixedSize(kPropertyExprButtonWidth,
                                  kPropertyExprButtonHeight);
  expressionButton_->setIcon(expressionIcon);
  expressionButton_->setIconSize(QSize(14, 14));
  expressionButton_->setFlat(true);
  expressionButton_->setVisible(false);
  expressionButton_->setFocusPolicy(Qt::NoFocus);
  applyPropertyButtonPalette(expressionButton_);

  favoriteButton_ = new QPushButton(this);
  favoriteButton_->setObjectName(QStringLiteral("propertyFavButton"));
  favoriteButton_->setToolTip(
      propertyUiText(QStringLiteral("property.favorite"), QStringLiteral("Favorite: %1")).arg(propertyName));
  favoriteButton_->setAccessibleName(propertyUiText(QStringLiteral("property.favorite_short"), QStringLiteral("Favorite property")));
  favoriteButton_->setAccessibleDescription(
      QStringLiteral("Toggle favorite state for %1").arg(propertyName));
  favoriteButton_->setFixedSize(kPropertyKeyButtonSize,
                                kPropertyKeyButtonSize);
  favoriteButton_->setCheckable(true);
  favoriteButton_->setIcon(favoriteOutlineIcon);
  favoriteButton_->setIconSize(QSize(14, 14));
  favoriteButton_->setFlat(true);
  favoriteButton_->setVisible(false);
  favoriteButton_->setFocusPolicy(Qt::NoFocus);
  applyPropertyButtonPalette(favoriteButton_);

  auto *auxContainer = new QWidget(this);
  auxContainer->setObjectName(QStringLiteral("propertyRowActionCluster"));
  auxContainer->setAccessibleName(QStringLiteral("Property row actions"));
  auxContainer->setAccessibleDescription(QStringLiteral("Keyframe, reset, expression, and favorite actions"));
  auxContainer->setFixedWidth(kAuxButtonAreaWidth);
  auxContainer->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auxContainer->setAutoFillBackground(false);
  auto *auxLayout = new QHBoxLayout(auxContainer);
  auxLayout->setContentsMargins(0, 0, 0, 0);
  auxLayout->setSpacing(kPropertyActionSpacing);
  auxLayout->addWidget(prevKeyBtn_);
  auxLayout->addWidget(keyframeButton_);
  auxLayout->addWidget(nextKeyBtn_);
  auxLayout->addWidget(resetButton_);
  auxLayout->addWidget(expressionButton_);
  auxLayout->addWidget(favoriteButton_);

  scrubTarget_ = editor_->scrubTargetWidget();
  if (!scrubTarget_) {
    scrubTarget_ = editor_;
  }
  scrubTarget_->installEventFilter(this);
  label_->setCursor(Qt::ArrowCursor);
  editor_->setCursor(Qt::ArrowCursor);
  scrubTarget_->setCursor(editor_->supportsScrub() ? Qt::SizeHorCursor
                                                   : Qt::ArrowCursor);

  // Row chrome is owner-drawn. Keep only the concrete value editor as a
  // child widget so text entry, IME and accessibility remain native.
  label_->hide();
  supplementaryLabel_->hide();
  auxContainer->hide();
  keyframeButton_->setProperty("baseVisible", true);
  keyframeButton_->hide();
  resetButton_->hide();
  expressionButton_->hide();
  favoriteButton_->hide();
  prevKeyBtn_->hide();
  nextKeyBtn_->hide();

  QObject::connect(resetButton_, &QPushButton::clicked, this, [this]() {
    if (resetHandler_) {
      resetHandler_();
    }
  });
  QObject::connect(expressionButton_, &QPushButton::clicked, this, [this]() {
    if (expressionHandler_) {
      expressionHandler_();
    }
  });
  QObject::connect(favoriteButton_, &QPushButton::toggled, this,
                   [this](const bool checked) {
                     if (favoriteButton_) {
                       favoriteButton_->setIcon(loadPropertyIcon(
                           checked
                               ? QStringLiteral("Studio/property_fav_filled.svg")
                               : QStringLiteral("Studio/property_fav_outline.svg"),
                           QString()));
                     }
                     if (favoriteHandler_) {
                       favoriteHandler_(checked);
                     }
                   });
  QObject::connect(keyframeButton_, &QPushButton::toggled, this,
                   [this](const bool checked) {
                     if (keyframeHandler_) {
                       keyframeHandler_(checked);
                     }
                     updateKeyframeButtonIcon();
                   });
  QObject::connect(prevKeyBtn_, &QPushButton::clicked, this, [this]() {
    if (navigationHandler_) {
      navigationHandler_(-1);
    }
  });
  QObject::connect(nextKeyBtn_, &QPushButton::clicked, this, [this]() {
    if (navigationHandler_) {
      navigationHandler_(1);
    }
  });
  updateRowVisualState();
  updateOwnedGeometry();
}

ArtifactPropertyEditorRowWidget::~ArtifactPropertyEditorRowWidget() = default;

std::pair<double, double>
resolveFloatSoftRange(const ArtifactCore::AbstractProperty &property,
                      const ArtifactCore::PropertyMetadata &meta,
                      const double hardMin, const double hardMax) {
  if (meta.softMin.isValid() && meta.softMax.isValid()) {
    const double softMin = meta.softMin.toDouble();
    const double softMax = meta.softMax.toDouble();
    if (softMax > softMin) {
      return {softMin, softMax};
    }
  }

  // If hard range is explicit, reuse it for slider range.
  if (meta.hardMin.isValid() && meta.hardMax.isValid() && hardMax > hardMin) {
    return {hardMin, hardMax};
  }

  // Adaptive fallback around current value.
  const double currentValue = property.getValue().toDouble();
  const double step =
      std::abs(meta.step.isValid() ? meta.step.toDouble() : 0.0);
  const double halfSpan =
      std::max({std::abs(currentValue) * 0.5, step * 50.0, 1.0});
  double softMin = currentValue - halfSpan;
  double softMax = currentValue + halfSpan;
  if (hardMax > hardMin) {
    softMin = std::clamp(softMin, hardMin, hardMax);
    softMax = std::clamp(softMax, hardMin, hardMax);
  }
  if (softMax <= softMin) {
    return {hardMin, hardMax};
  }
  return {softMin, softMax};
}

std::pair<int, int>
resolveIntSoftRange(const ArtifactCore::AbstractProperty &property,
                    const ArtifactCore::PropertyMetadata &meta,
                    const int hardMin, const int hardMax) {
  if (meta.softMin.isValid() && meta.softMax.isValid()) {
    const int softMin = meta.softMin.toInt();
    const int softMax = meta.softMax.toInt();
    if (softMax > softMin) {
      return {softMin, softMax};
    }
  }

  // If hard range is explicit, reuse it for slider range.
  if (meta.hardMin.isValid() && meta.hardMax.isValid() && hardMax > hardMin) {
    return {hardMin, hardMax};
  }
  return {hardMin, hardMax};
}

bool ArtifactIntPropertyEditor::eventFilter(QObject *watched, QEvent *event) {
  if (!slider_ || watched != slider_) {
    return ArtifactAbstractPropertyEditor::eventFilter(watched, event);
  }

  auto sliderValueForX = [this](const int x) {
    const double ratio =
        static_cast<double>(x) / static_cast<double>(std::max(1, slider_->width()));
    return static_cast<int>(std::round(std::clamp(ratio, 0.0, 1.0) *
                                       static_cast<double>(slider_->maximum())));
  };

  if (event->type() == QEvent::MouseButtonPress) {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (mouseEvent->button() == Qt::LeftButton) {
      sliderDragArmed_ = true;
      sliderDragActive_ = false;
      sliderInteracting_ = true;
      sliderDragStartPos_ = mouseEvent->pos();
      sliderDragStartValue_ = slider_->value();
      slider_->setSliderDown(true);
      return true;
    }
  }
  if (event->type() == QEvent::MouseMove && sliderDragArmed_) {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (!(mouseEvent->buttons() & Qt::LeftButton)) {
      sliderDragArmed_ = false;
      sliderDragActive_ = false;
      sliderInteracting_ = false;
      slider_->setSliderDown(false);
      return true;
    }
    if (!sliderDragActive_ &&
        (mouseEvent->pos() - sliderDragStartPos_).manhattanLength() <
            QApplication::startDragDistance()) {
      return true;
    }
    sliderDragActive_ = true;
    slider_->setValue(sliderValueForX(mouseEvent->pos().x()));
    return true;
  }
  if (event->type() == QEvent::MouseButtonRelease && sliderDragArmed_) {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (mouseEvent->button() == Qt::LeftButton) {
      if (sliderDragActive_) {
        slider_->setValue(sliderValueForX(mouseEvent->pos().x()));
      } else {
        const QSignalBlocker blocker(slider_);
        slider_->setValue(sliderDragStartValue_);
      }
      sliderDragArmed_ = false;
      const bool shouldCommit = sliderDragActive_;
      sliderDragActive_ = false;
      sliderInteracting_ = false;
      slider_->setSliderDown(false);
      if (shouldCommit) {
        commitCurrentValue();
      }
      return true;
    }
  }
  return ArtifactAbstractPropertyEditor::eventFilter(watched, event);
}

int ArtifactIntPropertyEditor::intToSliderPosition(int value, int min,
                                                   int max) const {
  return detail::intToSliderPosition(value, min, max);
}

int ArtifactIntPropertyEditor::sliderPositionToInt(int pos, int min,
                                                   int max) const {
  return detail::sliderPositionToInt(pos, min, max);
}

void ArtifactIntPropertyEditor::scrubByPixels(
    const int deltaPixels, const Qt::KeyboardModifiers modifiers) {
  if (!spinBox_) {
    return;
  }
  const int baseStep = std::max(1, spinBox_->singleStep());
  double scaledStep = static_cast<double>(baseStep);
  if (modifiers.testFlag(Qt::ShiftModifier)) {
    scaledStep *= 0.25;
  }
  if (modifiers.testFlag(Qt::ControlModifier)) {
    scaledStep *= 5.0;
  }
  const int nextValue = static_cast<int>(
      std::llround(static_cast<double>(spinBox_->value()) +
                   static_cast<double>(deltaPixels) * scaledStep));
  spinBox_->setValue(nextValue);
}

QLabel *ArtifactPropertyEditorRowWidget::label() const { return label_; }

ArtifactAbstractPropertyEditor *
ArtifactPropertyEditorRowWidget::editor() const {
  return editor_;
}

QString ArtifactPropertyEditorRowWidget::propertyName() const { return propertyName_; }

void ArtifactPropertyEditorRowWidget::setGlobalLayoutMode(
    const ArtifactPropertyRowLayoutMode mode) {
  g_propertyRowLayoutMode = mode;
}

ArtifactPropertyRowLayoutMode
ArtifactPropertyEditorRowWidget::globalLayoutMode() {
  return g_propertyRowLayoutMode;
}

void setGlobalNumericEditorLayoutMode(
    const ArtifactNumericEditorLayoutMode mode) {
  g_numericEditorLayoutMode = mode;
}

ArtifactNumericEditorLayoutMode globalNumericEditorLayoutMode() {
  return g_numericEditorLayoutMode;
}

void ArtifactPropertyEditorRowWidget::setExpressionHandler(
    ArtifactCore::ArtifactFunction<void()> handler) {
  expressionHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setExpressionReferenceDropHandler(
    ArtifactCore::ArtifactFunction<void(const QString&)> handler) {
  expressionReferenceDropHandler_ = std::move(handler);
  setAcceptDrops(static_cast<bool>(expressionReferenceDropHandler_));
}

void ArtifactPropertyEditorRowWidget::setLayerReferenceDropHandler(
    ArtifactCore::ArtifactFunction<void(const QString&)> handler) {
  layerReferenceDropHandler_ = std::move(handler);
  setAcceptDrops(static_cast<bool>(expressionReferenceDropHandler_) ||
                 static_cast<bool>(layerReferenceDropHandler_));
}

void ArtifactPropertyEditorRowWidget::setExpanded(const bool expanded) {
  if (expanded_ == expanded) {
    return;
  }
  expanded_ = expanded;
  // Reserve the additional row height for an inline editor host. The host is
  // intentionally owned by the property panel and can be attached later
  // without changing the row's public editing callbacks.
  setMinimumHeight(expanded_ ? kPropertyRowMinHeight + 180
                             : kPropertyRowMinHeight);
  setMaximumHeight(expanded_ ? QWIDGETSIZE_MAX : kPropertyRowMinHeight);
  updateOwnedGeometry();
  update();
}

bool ArtifactPropertyEditorRowWidget::isExpanded() const { return expanded_; }

void ArtifactPropertyEditorRowWidget::setInlineEditorWidget(
    QWidget* editorWidget) {
  if (inlineEditorWidget_ == editorWidget) {
    return;
  }
  if (inlineEditorWidget_) {
    inlineEditorWidget_->hide();
    inlineEditorWidget_->setParent(nullptr);
  }
  inlineEditorWidget_ = editorWidget;
  if (!inlineEditorWidget_) {
    if (expanded_) {
      setExpanded(false);
    }
    return;
  }
  inlineEditorWidget_->setParent(this);
  inlineEditorWidget_->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Expanding);
  inlineEditorWidget_->setVisible(expanded_);
  updateOwnedGeometry();
}

void ArtifactPropertyEditorRowWidget::setResetHandler(
    ArtifactCore::ArtifactFunction<void()> handler) {
  resetHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setCancelHandler(
    ArtifactCore::ArtifactFunction<void()> handler) {
  cancelHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setAuxAction(
    ArtifactCore::ArtifactFunction<void()> handler, const QString &label) {
  auxActionHandler_ = std::move(handler);
  auxActionLabel_ = label;
}

void ArtifactPropertyEditorRowWidget::setKeyframeHandler(
    KeyFrameHandler handler) {
  keyframeHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setKeyframeAnchorHandler(
    ArtifactCore::ArtifactFunction<void(ArtifactCore::KeyFrame::Anchor)> handler) {
  keyframeAnchorHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setKeyframeColorLabelHandler(
    ArtifactCore::ArtifactFunction<void(ArtifactCore::KeyFrame::ColorLabel)> handler) {
  keyframeColorLabelHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setAutomationClipMenuProvider(
    AutomationClipMenuProvider provider) {
  automationClipMenuProvider_ = std::move(provider);
}

void ArtifactPropertyEditorRowWidget::setAutomationClipActionHandler(
    ArtifactCore::ArtifactFunction<void(std::uint32_t)> handler) {
  automationClipActionHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setNavigationHandler(
    NavigationHandler handler) {
  navigationHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setSelectionHandler(
    SelectionHandler handler) {
  selectionHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::setSelectionChecked(const bool checked) {
  if (property("channelSelectionChecked").toBool() == checked) return;
  setProperty("channelSelectionChecked", checked);
  update();
}

void ArtifactPropertyEditorRowWidget::setEditorToolTip(const QString &tooltip) {
  label_->setToolTip(tooltip);
  editor_->setToolTip(tooltip);
  if (scrubTarget_) {
    scrubTarget_->setToolTip(
        editor_ && editor_->supportsScrub()
            ? tooltip +
                  QStringLiteral(
                      "\nDrag to scrub. Shift=fine, Ctrl=coarse, Esc=cancel.")
            : tooltip);
  }
  if (supplementaryLabel_) {
    supplementaryLabel_->setToolTip(tooltip);
  }
  keyframeButton_->setToolTip(
      QStringLiteral("Toggle keyframe: %1").arg(propertyName_));
  keyframeButton_->setAccessibleDescription(
      QStringLiteral("Toggle keyframe for %1").arg(propertyName_));
  prevKeyBtn_->setToolTip(
      QStringLiteral("Previous keyframe: %1").arg(propertyName_));
  prevKeyBtn_->setAccessibleDescription(
      QStringLiteral("Go to the previous keyframe for %1").arg(propertyName_));
  nextKeyBtn_->setToolTip(
      QStringLiteral("Next keyframe: %1").arg(propertyName_));
  nextKeyBtn_->setAccessibleDescription(
      QStringLiteral("Go to the next keyframe for %1").arg(propertyName_));
  resetButton_->setToolTip(QStringLiteral("Reset: %1").arg(propertyName_));
  resetButton_->setAccessibleDescription(
      QStringLiteral("Reset %1 to its default value").arg(propertyName_));
  expressionButton_->setToolTip(
      QStringLiteral("Expression: %1").arg(propertyName_));
  expressionButton_->setAccessibleDescription(
      QStringLiteral("Edit the expression for %1").arg(propertyName_));
  favoriteButton_->setAccessibleDescription(
      QStringLiteral("Toggle favorite state for %1").arg(propertyName_));
}

void ArtifactPropertyEditorRowWidget::setSupplementaryText(
    const QString &text) {
  if (!supplementaryLabel_) {
    return;
  }
  const QString trimmed = text.trimmed();
  supplementaryLabel_->setText(trimmed);
  // The row owns its chrome; the label is retained only as the state store.
  supplementaryLabel_->hide();
  update();
}

void ArtifactPropertyEditorRowWidget::setShowExpressionButton(
    const bool visible) {
  if (expressionButton_->property("baseVisible").toBool() == visible) {
    return;
  }
  expressionButton_->setProperty("baseVisible", visible);
  updateAuxControlVisibility();
  update();
}

void ArtifactPropertyEditorRowWidget::setShowResetButton(const bool visible) {
  if (resetButton_->property("baseVisible").toBool() == visible) {
    return;
  }
  resetButton_->setProperty("baseVisible", visible);
  updateAuxControlVisibility();
  update();
}

void ArtifactPropertyEditorRowWidget::setShowKeyframeButton(
    const bool visible) {
  if (keyframeButton_->property("baseVisible").toBool() == visible) {
    return;
  }
  keyframeButton_->setProperty("baseVisible", visible);
  updateKeyframeButtonIcon();
  updateAuxControlVisibility();
  update();
}

void ArtifactPropertyEditorRowWidget::setShowFavoriteButton(const bool visible) {
  if (!favoriteButton_) {
    return;
  }
  if (favoriteButton_->property("baseVisible").toBool() == visible) {
    return;
  }
  favoriteButton_->setProperty("baseVisible", visible);
  updateAuxControlVisibility();
  update();
}

void ArtifactPropertyEditorRowWidget::setFavoriteChecked(const bool checked) {
  if (!favoriteButton_) {
    return;
  }
  favoriteButton_->setChecked(checked);
  favoriteButton_->setIcon(loadPropertyIcon(
      checked ? QStringLiteral("Studio/property_fav_filled.svg")
              : QStringLiteral("Studio/property_fav_outline.svg"),
      QString()));
}

bool ArtifactPropertyEditorRowWidget::isFavoriteChecked() const {
  return favoriteButton_ && favoriteButton_->isChecked();
}

void ArtifactPropertyEditorRowWidget::setFavoriteHandler(
    ArtifactCore::ArtifactFunction<void(bool)> handler) {
  favoriteHandler_ = std::move(handler);
}

void ArtifactPropertyEditorRowWidget::updateKeyframeButtonIcon() {
  if (!keyframeButton_) {
    return;
  }
  const bool modeEnabled = keyframeModeEnabled_;
  const bool hasCurrentFrameKey = currentFrameKeyframed_;
  const bool enabled = keyframeButton_->isEnabled();
  QColor fillColor = QColor(QStringLiteral("#6E7681"));
  QColor outlineColor = QColor(QStringLiteral("#B6C0CD"));
  KeyframeIconState state = KeyframeIconState::Normal;
  if (modeEnabled) {
    fillColor = QColor(Qt::transparent);
    outlineColor = QColor(QStringLiteral("#C6A34B"));
    state = KeyframeIconState::Normal;
  }
  if (hasCurrentFrameKey) {
    fillColor = QColor(QStringLiteral("#C6A34B"));
    outlineColor = QColor(QStringLiteral("#E1C36C"));
    state = KeyframeIconState::Selected;
  }
  if (!enabled) {
    fillColor.setAlpha(110);
    outlineColor.setAlpha(130);
  }
  KeyframeIconStyle style;
  style.size = QSize(14, 14);
  style.fillColor = fillColor;
  style.outlineColor = outlineColor;
  style.state = state;
  style.layerTimePinned =
      hasCurrentFrameKey &&
      currentFrameKeyframeAnchor_ == ArtifactCore::KeyFrame::Anchor::LockToIn;
  keyframeButton_->setIcon(cachedKeyframeIcon(style));
  keyframeButton_->setToolTip(
      hasCurrentFrameKey
          ? (style.layerTimePinned
                 ? QStringLiteral("Current keyframe is pinned to layer time: %1")
                       .arg(propertyName_)
                 : QStringLiteral("Current frame has a keyframe: %1")
                       .arg(propertyName_))
          : modeEnabled
                ? QStringLiteral("Animation enabled for property: %1").arg(propertyName_)
                : QStringLiteral("Toggle keyframe at current frame: %1")
                      .arg(propertyName_));
}

void ArtifactPropertyEditorRowWidget::setKeyframeChecked(const bool checked) {
  if (currentFrameKeyframed_ == checked) {
    return;
  }
  currentFrameKeyframed_ = checked;
  const QSignalBlocker blocker(keyframeButton_);
  keyframeButton_->setChecked(checked);
  updateKeyframeButtonIcon();
  update();
}

void ArtifactPropertyEditorRowWidget::setKeyframeModeEnabled(
    const bool enabled) {
  if (keyframeModeEnabled_ == enabled) {
    return;
  }
  keyframeModeEnabled_ = enabled;
  updateKeyframeButtonIcon();
  update();
}

void ArtifactPropertyEditorRowWidget::setKeyframeAnchor(
    const ArtifactCore::KeyFrame::Anchor anchor) {
  if (currentFrameKeyframeAnchor_ == anchor) {
    return;
  }
  currentFrameKeyframeAnchor_ = anchor;
  updateKeyframeButtonIcon();
}

bool ArtifactPropertyEditorRowWidget::isKeyframeModeEnabled() const {
  return keyframeModeEnabled_;
}

void ArtifactPropertyEditorRowWidget::setKeyframeEnabled(const bool enabled) {
  if (keyframeButton_->isEnabled() == enabled) {
    return;
  }
  keyframeButton_->setEnabled(enabled);
  updateKeyframeButtonIcon();
  update();
}

void ArtifactPropertyEditorRowWidget::setNavigationEnabled(const bool enabled) {
  const bool prevBaseVisible = prevKeyBtn_->property("baseVisible").toBool();
  const bool nextBaseVisible = nextKeyBtn_->property("baseVisible").toBool();
  if (prevBaseVisible == enabled && nextBaseVisible == enabled &&
      prevKeyBtn_->isEnabled() == enabled && nextKeyBtn_->isEnabled() == enabled) {
    return;
  }
  prevKeyBtn_->setProperty("baseVisible", enabled);
  nextKeyBtn_->setProperty("baseVisible", enabled);
  prevKeyBtn_->setEnabled(enabled);
  nextKeyBtn_->setEnabled(enabled);
  const QString prevToolTip = enabled
                                  ? QStringLiteral("Previous keyframe: %1")
                                        .arg(propertyName_)
                                  : QStringLiteral("No previous keyframe available: %1")
                                        .arg(propertyName_);
  const QString nextToolTip = enabled
                                  ? QStringLiteral("Next keyframe: %1").arg(propertyName_)
                                  : QStringLiteral("No next keyframe available: %1")
                                        .arg(propertyName_);
  prevKeyBtn_->setToolTip(prevToolTip);
  nextKeyBtn_->setToolTip(nextToolTip);
  updateAuxControlVisibility();
  update();
}

void ArtifactPropertyEditorRowWidget::updateAuxControlVisibility() {
  if (!keyframeButton_ || !resetButton_ || !expressionButton_ ||
      !prevKeyBtn_ || !nextKeyBtn_) {
    return;
  }
  const bool hover = underMouse();
  const bool keyVisible = keyframeButton_->property("baseVisible").toBool();
  const bool resetVisible = resetButton_->property("baseVisible").toBool();
  const bool exprVisible = expressionButton_->property("baseVisible").toBool();
  const bool navVisible = prevKeyBtn_->property("baseVisible").toBool() &&
                          nextKeyBtn_->property("baseVisible").toBool();
  const bool favVisible =
      favoriteButton_ && favoriteButton_->property("baseVisible").toBool();

  resetButton_->setEnabled(resetVisible && hover);
  const bool expressionActive = property("expressionActive").toBool();
  expressionButton_->setEnabled(exprVisible && (hover || expressionActive));
  if (favoriteButton_) {
    favoriteButton_->setEnabled(favVisible && hover);
  }
  prevKeyBtn_->setEnabled(navVisible);
  nextKeyBtn_->setEnabled(navVisible);
}

void ArtifactPropertyEditorRowWidget::updateOwnedGeometry() {
  if (!editor_) {
    return;
  }
  const int margin = kPropertyRowMarginH;
  const int labelWidth = std::clamp(label_->minimumWidth(), 96, 240);
  const auto actions = propertyRowActionGeometry(
      width(), underMouse(), keyframeButton_->property("baseVisible").toBool(),
      prevKeyBtn_->property("baseVisible").toBool() &&
          nextKeyBtn_->property("baseVisible").toBool(),
      resetButton_->property("baseVisible").toBool(),
      expressionButton_->property("baseVisible").toBool(),
      favoriteButton_->property("baseVisible").toBool());
  const int editorLeft = margin + labelWidth + kPropertyRowSpacing;
  const int editorWidth = std::max(
      40, width() - editorLeft - actions.width - margin);
  editor_->setGeometry(editorLeft, kPropertyRowMarginV, editorWidth,
                       std::max(1, height() - 2 * kPropertyRowMarginV));
  if (inlineEditorWidget_) {
    const int inlineTop = kPropertyRowMinHeight;
    inlineEditorWidget_->setGeometry(0, inlineTop, width(),
                                     std::max(0, height() - inlineTop));
    inlineEditorWidget_->setVisible(expanded_);
    inlineEditorWidget_->raise();
  }
}

void ArtifactPropertyEditorRowWidget::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  updateOwnedGeometry();
}

void ArtifactPropertyEditorRowWidget::mousePressEvent(QMouseEvent *event) {
  if (!event || event->button() != Qt::LeftButton) {
    QWidget::mousePressEvent(event);
    return;
  }
  const bool hover = underMouse();
  const auto actions = propertyRowActionGeometry(
      width(), hover, keyframeButton_->property("baseVisible").toBool(),
      prevKeyBtn_->property("baseVisible").toBool() &&
          nextKeyBtn_->property("baseVisible").toBool(),
      resetButton_->property("baseVisible").toBool(),
      expressionButton_->property("baseVisible").toBool(),
      favoriteButton_->property("baseVisible").toBool());
  const int y = event->position().toPoint().y();
  const int x = event->position().toPoint().x();
  if (actions.width > 0 && x >= actions.start && y >= kPropertyRowMarginV &&
      y < height() - kPropertyRowMarginV) {
    const int step = kPropertyKeyButtonSize + kPropertyActionSpacing;
    const int slot = (x - actions.start) / step;
    if (slot >= 0 && slot * step < actions.width) {
      const std::array<QPushButton *, 6> buttons = {
          prevKeyBtn_, keyframeButton_, nextKeyBtn_, resetButton_,
          expressionButton_, favoriteButton_};
      for (int index = 0; index < static_cast<int>(actions.visible.size());
           ++index) {
        if (actions.visible[index] && actions.slotIndices[index] == slot &&
            buttons[index] && buttons[index]->isEnabled()) {
          buttons[index]->click();
          event->accept();
          return;
        }
      }
    }
  }
  if (selectionHandler_) {
    selectionHandler_(event->modifiers());
    event->accept();
    return;
  }
  QWidget::mousePressEvent(event);
}

void ArtifactPropertyEditorRowWidget::updateRowVisualState() {
  const bool nextHoverActive = underMouse();
  const bool nextEditorFocusActive = editor_ && editor_->hasFocus();
  if (hoverActive_ == nextHoverActive &&
      editorFocusActive_ == nextEditorFocusActive) {
    return;
  }
  hoverActive_ = nextHoverActive;
  editorFocusActive_ = nextEditorFocusActive;
  // Hover changes the visible action cluster, so the native value editor
  // must reclaim or release that space at the same time as the owner-draw.
  updateOwnedGeometry();
  update();
}

void ArtifactPropertyEditorRowWidget::enterEvent(QEnterEvent *event) {
  QWidget::enterEvent(event);
  updateAuxControlVisibility();
  updateRowVisualState();
}

void ArtifactPropertyEditorRowWidget::leaveEvent(QEvent *event) {
  QWidget::leaveEvent(event);
  updateAuxControlVisibility();
  updateRowVisualState();
}

void ArtifactPropertyEditorRowWidget::dragEnterEvent(QDragEnterEvent* event) {
  if (event && expressionReferenceDropHandler_ && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-expression-reference"))) {
    event->acceptProposedAction();
    return;
  }
  // Timeline parent-link pick-whip drag (carries a layer id). Only rows
  // that registered a layer-reference handler (joint target) accept it.
  if (event && layerReferenceDropHandler_ && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-parent-link"))) {
    event->acceptProposedAction();
    return;
  }
  QWidget::dragEnterEvent(event);
}

void ArtifactPropertyEditorRowWidget::dropEvent(QDropEvent* event) {
  if (event && expressionReferenceDropHandler_ && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-expression-reference"))) {
    const QString reference = QString::fromUtf8(
        event->mimeData()
            ->data(QStringLiteral("application/x-artifact-expression-reference")))
        .trimmed();
    if (!reference.isEmpty()) {
      expressionReferenceDropHandler_(reference);
      event->acceptProposedAction();
      return;
    }
  }
  if (event && layerReferenceDropHandler_ && event->mimeData() &&
      event->mimeData()->hasFormat(
          QStringLiteral("application/x-artifact-parent-link"))) {
    const QString droppedLayerId = QString::fromUtf8(
        event->mimeData()
            ->data(QStringLiteral("application/x-artifact-parent-link")))
        .trimmed();
    if (!droppedLayerId.isEmpty()) {
      layerReferenceDropHandler_(droppedLayerId);
      event->acceptProposedAction();
      return;
    }
  }
  QWidget::dropEvent(event);
}

void ArtifactPropertyEditorRowWidget::contextMenuEvent(
    QContextMenuEvent *event) {
  if (!event) {
    return;
  }

  QMenu menu(this);
  QAction *copyAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.copy_value"), QStringLiteral("Copy Value")));
  QAction *pasteAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.paste_value"), QStringLiteral("Paste Value")));
  QAction *resetAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.reset_value"), QStringLiteral("Reset Value")));
  QAction *auxAction = nullptr;
  if (auxActionHandler_ && !auxActionLabel_.isEmpty()) {
    auxAction = menu.addAction(auxActionLabel_);
  }
  QAction *copyNameAction =
      menu.addAction(propertyUiText(QStringLiteral("property.menu.copy_name"), QStringLiteral("Copy Property Name")));
  QMenu *anchorMenu = nullptr;
  QAction *anchorAbsoluteAction = nullptr;
  QAction *anchorLockToInAction = nullptr;
  QAction *anchorLockToOutAction = nullptr;
  QAction *anchorStretchAction = nullptr;
  QMenu *colorMenu = nullptr;
  QAction *colorNoneAction = nullptr;
  QAction *colorRedAction = nullptr;
  QAction *colorBlueAction = nullptr;
  QAction *colorYellowAction = nullptr;
  QAction *colorGreenAction = nullptr;
  QAction *colorPurpleAction = nullptr;
  QAction *colorGrayAction = nullptr;
  if (keyframeAnchorHandler_) {
    anchorMenu = menu.addMenu(propertyUiText(QStringLiteral("property.menu.keyframe_time_constraint"), QStringLiteral("Keyframe Time Constraint")));
    anchorAbsoluteAction = anchorMenu->addAction(propertyUiText(QStringLiteral("property.menu.absolute"), QStringLiteral("Absolute")));
    anchorLockToInAction = anchorMenu->addAction(propertyUiText(QStringLiteral("property.menu.pin_layer_time"), QStringLiteral("Pin to Layer Time")));
    anchorLockToOutAction = anchorMenu->addAction(propertyUiText(QStringLiteral("property.menu.lock_out"), QStringLiteral("Lock to Out Point")));
    anchorStretchAction = anchorMenu->addAction(propertyUiText(QStringLiteral("property.menu.stretch"), QStringLiteral("Stretch with Layer")));
  }
  if (keyframeColorLabelHandler_) {
    colorMenu = menu.addMenu(propertyUiText(QStringLiteral("property.menu.color_label"), QStringLiteral("Keyframe Color Label")));
    colorNoneAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.none"), QStringLiteral("None")));
    colorRedAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.red"), QStringLiteral("Red")));
    colorBlueAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.blue"), QStringLiteral("Blue")));
    colorYellowAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.yellow"), QStringLiteral("Yellow")));
    colorGreenAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.green"), QStringLiteral("Green")));
    colorPurpleAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.purple"), QStringLiteral("Purple")));
    colorGrayAction = menu.addAction(propertyUiText(QStringLiteral("property.menu.gray"), QStringLiteral("Gray")));
  }
  // Phase 2 automation clips: assign a reusable pattern to this property, or
  // remove all placements. The pattern list is provided live so Timeline-side
  // conversions appear without a rebuild.
  QMenu *clipMenu = nullptr;
  std::vector<std::pair<std::uint32_t, QAction*>> clipActions;
  QAction *clipRemoveAction = nullptr;
  if (automationClipMenuProvider_ && automationClipActionHandler_) {
    clipMenu = menu.addMenu(propertyUiText(QStringLiteral("property.menu.automation_clip"), QStringLiteral("Automation Clip")));
    const auto patterns = automationClipMenuProvider_();
    if (patterns.empty()) {
      QAction *emptyAction = clipMenu->addAction(
          propertyUiText(QStringLiteral("property.menu.no_automation_clips"), QStringLiteral("(No clips yet — convert keys in Timeline)")));
      emptyAction->setEnabled(false);
    }
    for (const auto& entry : patterns) {
      if (entry.first == 0 || entry.second.trimmed().isEmpty()) {
        continue;
      }
      QAction *assignAction = clipMenu->addAction(
          propertyUiText(QStringLiteral("property.menu.assign_automation_clip"), QStringLiteral("Assign: %1")).arg(entry.second));
      clipActions.emplace_back(entry.first, assignAction);
    }
    clipMenu->addSeparator();
    clipRemoveAction = clipMenu->addAction(
        propertyUiText(QStringLiteral("property.menu.remove_automation_clips"), QStringLiteral("Remove All Clips from This Property")));
  }

  copyAction->setEnabled(editor_ != nullptr);
  pasteAction->setEnabled(editor_ != nullptr);
  resetAction->setEnabled(resetButton_ &&
                          resetButton_->property("baseVisible").toBool());

  int menuX = event->globalPos().x();
  int menuY = event->globalPos().y();
  Accessibility::adjustContextMenuPosition(menuX, menuY,
                                            menu.sizeHint().width());
  QAction *chosen = menu.exec(QPoint(menuX, menuY));
  if (!chosen) {
    event->accept();
    return;
  }

  if (chosen == copyAction && editor_) {
    const QVariant value = editor_->value();
    ArtifactCore::ClipboardManager::instance().copyPropertyValue(
        propertyName_, value, QString());
  } else if (chosen == pasteAction && editor_) {
    auto &clipboard = ArtifactCore::ClipboardManager::instance();
    clipboard.syncFromSystemClipboard();
    if (clipboard.hasPropertyValue() &&
        (clipboard.pastePropertyPath().isEmpty() ||
         clipboard.pastePropertyPath() == propertyName_)) {
      const QVariant value = clipboard.pastePropertyValue();
      if (value.isValid()) {
        editor_->setValueFromVariant(value);
        editor_->commitCurrentValue();
      }
    } else {
      const QString clipboardText = QApplication::clipboard()->text().trimmed();
      if (!clipboardText.isEmpty()) {
        editor_->setValueFromVariant(clipboardText);
        editor_->commitCurrentValue();
      }
    }
  } else if (chosen == resetAction && resetButton_ &&
             resetButton_->property("baseVisible").toBool()) {
    resetButton_->click();
  } else if (chosen == auxAction && auxActionHandler_) {
    auxActionHandler_();
  } else if (chosen == copyNameAction) {
    QApplication::clipboard()->setText(propertyName_);
  } else if (anchorMenu &&
             (chosen == anchorAbsoluteAction || chosen == anchorLockToInAction ||
              chosen == anchorLockToOutAction || chosen == anchorStretchAction)) {
    if (keyframeAnchorHandler_) {
      const auto anchor =
          (chosen == anchorAbsoluteAction)   ? ArtifactCore::KeyFrame::Anchor::Absolute
          : (chosen == anchorLockToInAction) ? ArtifactCore::KeyFrame::Anchor::LockToIn
          : (chosen == anchorLockToOutAction) ? ArtifactCore::KeyFrame::Anchor::LockToOut
                                             : ArtifactCore::KeyFrame::Anchor::StretchWithLayer;
      keyframeAnchorHandler_(anchor);
    }
  } else if (colorMenu &&
             (chosen == colorNoneAction || chosen == colorRedAction ||
              chosen == colorBlueAction || chosen == colorYellowAction ||
              chosen == colorGreenAction || chosen == colorPurpleAction ||
              chosen == colorGrayAction)) {
    if (keyframeColorLabelHandler_) {
      const auto label =
          (chosen == colorNoneAction)    ? ArtifactCore::KeyFrame::ColorLabel::None
          : (chosen == colorRedAction)   ? ArtifactCore::KeyFrame::ColorLabel::Red
          : (chosen == colorBlueAction)  ? ArtifactCore::KeyFrame::ColorLabel::Blue
          : (chosen == colorYellowAction) ? ArtifactCore::KeyFrame::ColorLabel::Yellow
          : (chosen == colorGreenAction)  ? ArtifactCore::KeyFrame::ColorLabel::Green
          : (chosen == colorPurpleAction) ? ArtifactCore::KeyFrame::ColorLabel::Purple
                                          : ArtifactCore::KeyFrame::ColorLabel::Gray;
      keyframeColorLabelHandler_(label);
    }
  } else if (clipMenu && automationClipActionHandler_) {
    if (chosen == clipRemoveAction) {
      automationClipActionHandler_(0);
    } else {
      for (const auto& entry : clipActions) {
        if (chosen == entry.second) {
          automationClipActionHandler_(entry.first);
          break;
        }
      }
    }
  }
  event->accept();
}

void ArtifactPropertyEditorRowWidget::paintEvent(QPaintEvent *event) {
  Q_UNUSED(event);
  QPainter painter(this);
  const bool hovered = hoverActive_;
  const bool focused = editorFocusActive_;
  const bool channelSelected = property("channelSelectionChecked").toBool();

  const auto &theme = ArtifactCore::currentDCCTheme();
  const QColor accent =
      themeColor(theme.accentColor, QColor(QStringLiteral("#5E94C7")));
  const QColor text =
      themeColor(theme.textColor, QColor(QStringLiteral("#E3E7EC")));
  const QColor background =
      themeColor(theme.backgroundColor, QColor(QStringLiteral("#20242A")));
  const QColor border =
      themeColor(theme.borderColor, QColor(QStringLiteral("#404754")));

  if (hovered || focused || channelSelected) {
    const QColor selection =
        themeColor(theme.selectionColor, QColor(QStringLiteral("#3C5B76")));
    QColor fill = propertySurfaceColor(false);
    fill = channelSelected ? blendColor(fill, selection, 0.20)
                           : focused ? blendColor(fill, selection, 0.14)
                   : blendColor(fill, accent, 0.035);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRect(rect());
    if (focused || channelSelected) {
      painter.fillRect(QRect(0, 0, 2, height()),
                       blendColor(accent, selection, 0.22));
    }
  }

  // AE-like rows read as one continuous property list. A quiet baseline keeps
  // rows scannable without turning every property into a separate card.
  painter.fillRect(QRect(8, height() - 1, std::max(0, width() - 16), 1),
                   blendColor(background, border, 0.30));

  if (currentFrameKeyframed_) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawRoundedRect(QRectF(1.0, 3.0, 4.0, height() - 6.0), 2.0, 2.0);
  }

  const int margin = kPropertyRowMarginH;
  const int labelWidth = std::clamp(label_->minimumWidth(), 96, 240);
  QRect labelRect(margin, kPropertyRowMarginV, labelWidth,
                  height() - 2 * kPropertyRowMarginV);
  painter.setPen(isEnabled() ? blendColor(text, background, 0.10)
                             : blendColor(text, background, 0.55));
  QString labelText = label_->text();
  if (supplementaryLabel_ && !supplementaryLabel_->text().trimmed().isEmpty()) {
    labelText += QStringLiteral(" · %1").arg(supplementaryLabel_->text().trimmed());
  }
  painter.drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft, labelText);

  const bool keyVisible = keyframeButton_->property("baseVisible").toBool();
  const bool navVisible = prevKeyBtn_->property("baseVisible").toBool() &&
                          nextKeyBtn_->property("baseVisible").toBool();
  const auto actions = propertyRowActionGeometry(
      width(), hovered, keyVisible, navVisible,
      resetButton_->property("baseVisible").toBool(),
      expressionButton_->property("baseVisible").toBool(),
      favoriteButton_->property("baseVisible").toBool());
  const QString glyphs[6] = {QStringLiteral("‹"), QStringLiteral("◆"),
                             QStringLiteral("›"), QStringLiteral("↶"),
                             QStringLiteral("ƒx"), QStringLiteral("★")};
  // keyframe (i==1) / expression (i==4) の選択時は accent ではなく
  // テーマ由来色で区別: keyframe=amber系、expression=accent系。
  // いずれも currentDCCTheme 由来で、直書き色は fallback のみ。
  const QColor keySelected =
      themeColor(theme.accentColor, QColor(QStringLiteral("#C6A34B")));
  const int step = kPropertyKeyButtonSize + kPropertyActionSpacing;
  for (int i = 0; i < static_cast<int>(actions.visible.size()); ++i) {
    if (!actions.visible[i]) {
      continue;
    }
    const QRect actionRect(actions.start + actions.slotIndices[i] * step,
                           (height() - kPropertyKeyButtonSize) / 2,
                           kPropertyKeyButtonSize, kPropertyKeyButtonSize);
    const bool selected = (i == 1 && currentFrameKeyframed_) ||
                          (i == 4 && property("expressionActive").toBool());
    QColor chipFill = blendColor(background, accent, hovered ? 0.10 : 0.04);
    QColor chipText = text;
    if (selected) {
      if (i == 1) {
        // keyframe diamond: updateKeyframeButtonIcon() と同系の amber
        chipFill = keySelected;
        const qreal lum = 0.2126 * chipFill.redF() + 0.7152 * chipFill.greenF() +
                          0.0722 * chipFill.blueF();
        chipText = lum > 0.54 ? QColor(20, 22, 24) : QColor(246, 248, 250);
      } else {
        chipFill = accent;
        chipText = background;
      }
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(chipFill);
    painter.drawRoundedRect(actionRect, 4, 4);
    painter.setPen(chipText);
    painter.drawText(actionRect, Qt::AlignCenter, glyphs[i]);
  }
}

bool ArtifactPropertyEditorRowWidget::eventFilter(QObject *watched,
                                                  QEvent *event) {
  if (watched == editor_ &&
      (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
    updateRowVisualState();
  }
  if (!editor_ || !editor_->supportsScrub()) {
    return QWidget::eventFilter(watched, event);
  }

  switch (event->type()) {
  case QEvent::MouseButtonPress: {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (mouseEvent->button() != Qt::LeftButton) {
      break;
    }
    if (selectionHandler_ && (watched == editor_ || watched == scrubTarget_)) {
      selectionHandler_(mouseEvent->modifiers());
    }
    if (watched == scrubTarget_) {
      scrubCandidate_ = true;
      scrubbing_ = false;
      scrubStartX_ = mouseEvent->globalPosition().toPoint().x();
      scrubStartValue_ = editor_->value();
      setFocus(Qt::MouseFocusReason);
      return false;
    }
    break;
  }
  case QEvent::MouseMove: {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (watched == scrubTarget_) {
      if (!scrubCandidate_ && !scrubbing_) {
        break;
      }
      if (!mouseEvent->buttons().testFlag(Qt::LeftButton)) {
        scrubCandidate_ = false;
        break;
      }
      const int currentX = mouseEvent->globalPosition().toPoint().x();
      const int deltaPixels = currentX - scrubStartX_;
      if (!scrubbing_) {
        if (std::abs(deltaPixels) < scrubThreshold_) {
          break;
        }
        scrubbing_ = true;
        scrubTarget_->grabMouse();
        grabKeyboard();
        scrubTarget_->setCursor(Qt::SizeHorCursor);
      }
      editor_->setValueFromVariant(scrubStartValue_);
      editor_->scrubByPixels(deltaPixels, mouseEvent->modifiers());
      editor_->previewCurrentValue();
      return true;
    }
    break;
  }
  case QEvent::MouseButtonRelease: {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    if (watched == scrubTarget_ && mouseEvent->button() == Qt::LeftButton) {
      if (scrubbing_) {
        finishScrub(true);
        return true;
      }
      scrubCandidate_ = false;
    }
    break;
  }
  case QEvent::FocusOut:
  case QEvent::WindowDeactivate:
    if (scrubbing_ || scrubCandidate_) {
      finishScrub(false);
      return true;
    }
    break;
  default:
    break;
  }

  return QWidget::eventFilter(watched, event);
}

void ArtifactPropertyEditorRowWidget::keyPressEvent(QKeyEvent *event) {
  if ((scrubbing_ || scrubCandidate_) && event->key() == Qt::Key_Escape) {
    finishScrub(false);
    event->accept();
    return;
  }
  QWidget::keyPressEvent(event);
}

void ArtifactPropertyEditorRowWidget::finishScrub(const bool commitChanges) {
  if (!scrubbing_ && !scrubCandidate_) {
    return;
  }
  if (scrubbing_ && scrubTarget_) {
    scrubTarget_->releaseMouse();
    releaseKeyboard();
  }
  if (scrubTarget_) {
    scrubTarget_->setCursor(editor_ && editor_->supportsScrub()
                                ? Qt::SizeHorCursor
                                : Qt::ArrowCursor);
  }

  if (!editor_) {
    scrubCandidate_ = false;
    scrubbing_ = false;
    return;
  }

  if (commitChanges && scrubbing_) {
    editor_->commitCurrentValue();
  } else {
    editor_->setValueFromVariant(scrubStartValue_);
    editor_->previewValueFromVariant(scrubStartValue_);
    if (cancelHandler_) {
      cancelHandler_();
    }
  }
  scrubCandidate_ = false;
  scrubbing_ = false;
}

} // namespace Artifact
