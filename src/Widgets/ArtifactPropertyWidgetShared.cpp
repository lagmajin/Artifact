module;
#include <QColor>
#include <QGroupBox>
#include <QJsonArray>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QInputDialog>
#include <QMouseEvent>
#include <QPalette>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QToolButton>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

module Artifact.Widgets.ArtifactPropertyWidget;

import Animation.Value;
import Property;
import Property.Abstract;
import Property.Group;
import Widgets.Utils.CSS;
import Memory.SharedPtr;
import Artifact.Widgets.Timeline;
import Artifact.Widgets.LayerPanelWidget;
import Artifact.Widgets.PropertyEditor;
import Artifact.Widgets.ExpressionCopilotWidget;
import Artifact.Layer.Abstract;
import Artifact.Composition.Abstract;
import Artifact.Composition.InOutPoints;
import Artifact.Layer.Text;
import Artifact.Layer.Shape;
import Artifact.Layer.InitParams;
import Artifact.Layers.Selection.Manager;
import Application.AppSettings;
import Artifact.Service.Playback;
import Time.Rational;
import Translation.Manager;
import Settings.Accessibility;
import Undo.UndoManager;
import Core.ArtifactArray;

namespace Artifact {
namespace detail {

constexpr int kPropertyLabelMinWidth = 132;
constexpr int kPropertyLabelMaxWidth = 184;
using AbstractPropertyPtr = ArtifactCore::AbstractPropertyPtr;

void restorePropertyKeyframesShared(
    const AbstractPropertyPtr &property,
    const std::vector<ArtifactCore::KeyFrame> &keyframes,
    const bool animatable) {
  if (!property) {
    return;
  }
  property->clearKeyFrames();
  for (const auto &keyframe : keyframes) {
    property->addKeyFrame(
        keyframe.time, keyframe.value, keyframe.interpolation,
        keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x, keyframe.cp2_y,
        keyframe.roving);
    property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
    property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
    property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
  }
  property->setAnimatable(animatable);
}


QColor propertyWidgetThemeColor(const QString &value, const QColor &fallback) {
  const QColor color(value);
  return color.isValid() ? color : fallback;
}

QColor propertyWidgetBlendColor(const QColor &a, const QColor &b, const qreal t) {
  const qreal clamped = std::clamp(t, 0.0, 1.0);
  return QColor::fromRgbF(a.redF() * (1.0 - clamped) + b.redF() * clamped,
                          a.greenF() * (1.0 - clamped) + b.greenF() * clamped,
                          a.blueF() * (1.0 - clamped) + b.blueF() * clamped,
                          a.alphaF() * (1.0 - clamped) + b.alphaF() * clamped);
}



bool shouldHideInspectorPropertyGroup(const QString &groupName);

ArtifactTimelineWidget *activeTimelineWidget(QWidget *root) {
  if (!root) {
    return nullptr;
  }
  const auto widgets = root->window()->findChildren<ArtifactTimelineWidget *>();
  for (auto *widget : widgets) {
    if (widget && widget->hasFocus()) {
      return widget;
    }
  }
  for (auto *widget : widgets) {
    if (widget && widget->isVisible()) {
      return widget;
    }
  }
  return widgets.isEmpty() ? nullptr : widgets.front();
}

AbstractPropertyPtr findPropertyByName(
    const std::vector<AbstractPropertyPtr> &properties, const QString &name) {
  auto it = std::find_if(
      properties.begin(), properties.end(),
      [&name](const AbstractPropertyPtr &property) {
        return property &&
               property->getName().compare(name, Qt::CaseInsensitive) == 0;
      });
  return it != properties.end() ? *it : nullptr;
}

bool boolPropertyValue(
    const std::vector<AbstractPropertyPtr> &properties,
    const QString &name, const bool fallback = false) {
  if (const auto property = findPropertyByName(properties, name)) {
    return property->getValue().toBool();
  }
  return fallback;
}

bool timelineAutoKeyEnabled() {
  if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
    return settings->timelineAutoKeyEnabled();
  }
  return false;
}

bool timelineAutoKeyAppliesToLayer(const ArtifactAbstractLayerPtr &layer) {
  if (!layer) {
    return false;
  }
  const auto *settings = ArtifactCore::ArtifactAppSettings::instance();
  if (!settings) {
    return true;
  }
  const QString scope = settings->timelineAutoKeyScopeText();
  if (scope.compare(QStringLiteral("Current Layer"), Qt::CaseInsensitive) == 0) {
    if (auto *selection = ArtifactLayerSelectionManager::instance()) {
      return selection->currentLayer() == layer;
    }
    return false;
  }
  if (scope.compare(QStringLiteral("Selected Layers"), Qt::CaseInsensitive) == 0) {
    if (auto *selection = ArtifactLayerSelectionManager::instance()) {
      return selection->isSelected(layer);
    }
    return false;
  }
  return true;
}

bool timelinePropertyAllowedByKeyingSet(const ArtifactCore::AbstractProperty &property) {
  const auto *settings = ArtifactCore::ArtifactAppSettings::instance();
  if (!settings) {
    return true;
  }

  const QString mode = settings->timelineKeyingSetModeText();
  const QString propertyName = property.getName().trimmed();

  if (mode.compare(QStringLiteral("Transform Only"), Qt::CaseInsensitive) == 0) {
    return propertyName.startsWith(QStringLiteral("transform."), Qt::CaseInsensitive) ||
           propertyName.compare(QStringLiteral("layer.opacity"), Qt::CaseInsensitive) == 0;
  }

  if (mode.compare(QStringLiteral("Custom"), Qt::CaseInsensitive) == 0) {
    const QStringList customPaths = settings->timelineCustomKeyingSetPropertyPaths();
    if (customPaths.isEmpty()) {
      return propertyName.startsWith(QStringLiteral("transform."), Qt::CaseInsensitive) ||
             propertyName.compare(QStringLiteral("layer.opacity"), Qt::CaseInsensitive) == 0;
    }
    return std::any_of(customPaths.begin(), customPaths.end(),
                       [&propertyName](const QString &path) {
                         return propertyName.compare(path.trimmed(), Qt::CaseInsensitive) == 0;
                       });
  }

  return true;
}

int intPropertyValue(
    const std::vector<AbstractPropertyPtr> &properties,
    const QString &name, const int fallback = 0) {
  if (const auto property = findPropertyByName(properties, name)) {
    return property->getValue().toInt();
  }
  return fallback;
}

bool isComponentActivationProperty(const QString &propertyName) {
  static const QStringList activationProperties = {
      QStringLiteral("physics.enabled"),
      QStringLiteral("component.script.enabled"),
      QStringLiteral("component.layout.enabled"),
      QStringLiteral("component.cloner.enabled"),
      QStringLiteral("component.collision.enabled"),
      QStringLiteral("component.joint.enabled"),
      QStringLiteral("component.crowd.enabled"),
      QStringLiteral("component.particleEmitter.enabled"),
      QStringLiteral("component.fluid.enabled"),
      QStringLiteral("component.rigidBody3D.enabled"),
      QStringLiteral("component.pyro.enabled"),
  };
  return activationProperties.contains(propertyName, Qt::CaseInsensitive);
}

std::vector<AbstractPropertyPtr> filteredGroupProperties(
    const ArtifactAbstractLayerPtr &layer, const QString &groupName,
    const std::vector<AbstractPropertyPtr> &properties) {
  const QString normalizedGroup = groupName.trimmed();
  const auto layerBool = [&layer](const QString &name, const bool fallback = false) {
    if (!layer) {
      return fallback;
    }
    const auto property = layer->getProperty(name);
    return property ? property->getValue().toBool() : fallback;
  };
  const auto layerInt = [&layer](const QString &name, const int fallback = 0) {
    if (!layer) {
      return fallback;
    }
    const auto property = layer->getProperty(name);
    return property ? property->getValue().toInt() : fallback;
  };
  const auto groupBool = [&properties, &layerBool](const QString &name,
                                                   const bool fallback = false) {
    if (const auto property = findPropertyByName(properties, name)) {
      return property->getValue().toBool();
    }
    return layerBool(name, fallback);
  };
  const auto groupInt = [&properties, &layerInt](const QString &name,
                                                 const int fallback = 0) {
    if (const auto property = findPropertyByName(properties, name)) {
      return property->getValue().toInt();
    }
    return layerInt(name, fallback);
  };

  if (normalizedGroup.compare(QStringLiteral("Physics"), Qt::CaseInsensitive) == 0 &&
      !groupBool(QStringLiteral("physics.enabled"))) {
    return {};
  }

  if (shouldHideInspectorPropertyGroup(normalizedGroup)) {
    return {};
  }

  // Component activation is controlled by the Components tab item itself.
  // Showing the same On/Off row above its settings duplicates that control.
  std::vector<AbstractPropertyPtr> visibleProperties;
  visibleProperties.reserve(properties.size());
  for (const auto &property : properties) {
    if (property && !isComponentActivationProperty(property->getName())) {
      visibleProperties.push_back(property);
    }
  }

  if (normalizedGroup.compare(QStringLiteral("Layer"), Qt::CaseInsensitive) == 0) {
    std::vector<AbstractPropertyPtr> filtered;
    filtered.reserve(visibleProperties.size());
    for (const auto &property : visibleProperties) {
      if (!property) {
        continue;
      }
      const QString name = property->getName();
      const bool isStateProperty =
          name == QStringLiteral("layer.visible") ||
          name == QStringLiteral("layer.locked") ||
          name == QStringLiteral("layer.selectionLocked") ||
          name == QStringLiteral("layer.transformLocked") ||
          name == QStringLiteral("layer.timingLocked") ||
          name == QStringLiteral("layer.guide") ||
          name == QStringLiteral("layer.solo") ||
          name == QStringLiteral("layer.shy");
      if (isStateProperty) {
        continue;
      }
      filtered.push_back(property);
    }
    return filtered;
  }

  if (normalizedGroup.compare(QStringLiteral("Layout"), Qt::CaseInsensitive) == 0 &&
      !groupBool(QStringLiteral("component.layout.enabled"))) {
    return {};
  }

  if (normalizedGroup.compare(QStringLiteral("Crowd"), Qt::CaseInsensitive) == 0 &&
      !groupBool(QStringLiteral("component.crowd.enabled"))) {
    return {};
  }

  if (normalizedGroup.compare(QStringLiteral("Particle Emitter"),
                              Qt::CaseInsensitive) == 0 &&
      !groupBool(QStringLiteral("component.particleEmitter.enabled"))) {
    return {};
  }

  if (normalizedGroup.compare(QStringLiteral("Cloner"), Qt::CaseInsensitive) == 0) {
    if (!groupBool(QStringLiteral("component.cloner.enabled"))) {
      return {};
    }
    const int mode = groupInt(QStringLiteral("component.cloner.mode"), 0);
    std::vector<AbstractPropertyPtr> filtered;
    filtered.reserve(visibleProperties.size());
    for (const auto &property : visibleProperties) {
      if (!property) {
        continue;
      }
      const QString name = property->getName();
      const bool isLinearOnly =
          name == QStringLiteral("component.cloner.cloneCount") ||
          name == QStringLiteral("component.cloner.offsetX") ||
          name == QStringLiteral("component.cloner.offsetY") ||
          name == QStringLiteral("component.cloner.offsetZ");
      const bool isGridOnly =
          name == QStringLiteral("component.cloner.columns") ||
          name == QStringLiteral("component.cloner.rows") ||
          name == QStringLiteral("component.cloner.depth") ||
          name == QStringLiteral("component.cloner.spacingX") ||
          name == QStringLiteral("component.cloner.spacingY") ||
          name == QStringLiteral("component.cloner.spacingZ");
      const bool isRadialOnly =
          name == QStringLiteral("component.cloner.radialCount") ||
          name == QStringLiteral("component.cloner.radius") ||
          name == QStringLiteral("component.cloner.startAngle") ||
          name == QStringLiteral("component.cloner.endAngle");
      const bool isRandomOnly =
          name == QStringLiteral("component.cloner.cloneCount") ||
          name == QStringLiteral("component.cloner.offsetX") ||
          name == QStringLiteral("component.cloner.offsetY") ||
          name == QStringLiteral("component.cloner.offsetZ") ||
          name == QStringLiteral("component.cloner.jitterX") ||
          name == QStringLiteral("component.cloner.jitterY") ||
          name == QStringLiteral("component.cloner.jitterZ") ||
          name == QStringLiteral("component.cloner.seed");
      const bool isSplineOnly =
          name == QStringLiteral("component.cloner.cloneCount") ||
          name == QStringLiteral("component.cloner.radius") ||
          name == QStringLiteral("component.cloner.startAngle") ||
          name == QStringLiteral("component.cloner.endAngle");

      if ((mode == 0 && (isGridOnly || isRadialOnly || isRandomOnly || isSplineOnly)) ||
          (mode == 1 && (isGridOnly || isRadialOnly || isSplineOnly)) ||
          (mode == 2 && (isGridOnly || isRadialOnly || isRandomOnly)) ||
          (mode == 3 && (isLinearOnly || isGridOnly || isRadialOnly || isSplineOnly)) ||
          (mode == 4 && (isLinearOnly || isGridOnly || isRadialOnly || isRandomOnly)) ||
          (mode == 5 && (isLinearOnly || isRadialOnly || isRandomOnly || isSplineOnly)) ||
          (mode == 6 && (isLinearOnly || isGridOnly || isRandomOnly || isSplineOnly))) {
        continue;
      }
      filtered.push_back(property);
    }
    return filtered;
  }

  if (normalizedGroup.compare(QStringLiteral("Solid"), Qt::CaseInsensitive) == 0) {
    const int fillType = groupInt(QStringLiteral("solid.fillType"),
                                 static_cast<int>(ArtifactSolidFillType::Solid));
    std::vector<AbstractPropertyPtr> filtered;
    filtered.reserve(visibleProperties.size());
    for (const auto &property : visibleProperties) {
      if (!property) {
        continue;
      }
      const QString name = property->getName();
      const bool isSolidOnly = name == QStringLiteral("solid.color");
      const bool isGradientOnly =
          name == QStringLiteral("solid.gradientStartColor") ||
          name == QStringLiteral("solid.gradientEndColor") ||
          name == QStringLiteral("solid.gradientAngleDegrees") ||
          name == QStringLiteral("solid.gradientReverse") ||
          name == QStringLiteral("solid.gradientCenterX") ||
          name == QStringLiteral("solid.gradientCenterY") ||
          name == QStringLiteral("solid.gradientScale") ||
          name == QStringLiteral("solid.gradientOffset");
      if ((fillType == static_cast<int>(ArtifactSolidFillType::Solid) &&
           isGradientOnly) ||
          (fillType != static_cast<int>(ArtifactSolidFillType::Solid) &&
           isSolidOnly)) {
        continue;
      }
      filtered.push_back(property);
    }
    return filtered;
  }

  // Shape Appearance group: hide gradient properties when fillType == Solid
  if (normalizedGroup.compare(QStringLiteral("Appearance"), Qt::CaseInsensitive) == 0) {
    const int fillType = groupInt(QStringLiteral("shape.fillType"),
                                 static_cast<int>(ArtifactSolidFillType::Solid));
    if (fillType == static_cast<int>(ArtifactSolidFillType::Solid)) {
    std::vector<AbstractPropertyPtr> filtered;
      filtered.reserve(properties.size());
      for (const auto &property : properties) {
        if (!property) {
          continue;
        }
        const QString name = property->getName();
        const bool isGradientOnly =
            name == QStringLiteral("shape.fillGradientStartColor") ||
            name == QStringLiteral("shape.fillGradientEndColor") ||
            name == QStringLiteral("shape.fillGradientAngle") ||
            name == QStringLiteral("shape.fillGradientCenterX") ||
            name == QStringLiteral("shape.fillGradientCenterY") ||
            name == QStringLiteral("shape.fillGradientRadius") ||
            name == QStringLiteral("shape.fillGradientStops");
        if (isGradientOnly) {
          continue;
        }
        filtered.push_back(property);
      }
      return filtered;
    }
  }

  if (normalizedGroup.compare(QStringLiteral("Contents"), Qt::CaseInsensitive) == 0) {
    std::vector<AbstractPropertyPtr> filtered;
    filtered.reserve(visibleProperties.size());
    for (const auto& property : visibleProperties) {
      if (!property) {
        continue;
      }
      const QStringList parts = property->getName().split(QLatin1Char('.'));
      if (parts.size() == 4 && parts[0] == QStringLiteral("shape") &&
          parts[1] == QStringLiteral("content")) {
        const QString field = parts[3];
        const QString fillTypePath = QStringLiteral("shape.content.%1.fillType")
                                         .arg(parts[2]);
        const int fillType = groupInt(fillTypePath,
            static_cast<int>(ArtifactSolidFillType::Solid));
        const bool solid = fillType == static_cast<int>(ArtifactSolidFillType::Solid);
        const bool solidOnly = field == QStringLiteral("fillColor");
        const bool gradientOnly = field == QStringLiteral("gradientStartColor") ||
            field == QStringLiteral("gradientEndColor") ||
            field == QStringLiteral("gradientAngle") ||
            field == QStringLiteral("gradientCenterX") ||
            field == QStringLiteral("gradientCenterY") ||
            field == QStringLiteral("gradientRadius") ||
            field == QStringLiteral("fillGradientStops");
        if ((solid && gradientOnly) || (!solid && solidOnly)) {
          continue;
        }
      }
      filtered.push_back(property);
    }
    return filtered;
  }

  return visibleProperties;
}

int64_t safeFrameRateScale(const double raw, const int64_t fallback = 30) {
  if (!std::isfinite(raw) || raw <= 0.0) {
    return fallback;
  }
  return std::max<int64_t>(
      1, static_cast<int64_t>(std::llround(std::clamp(raw, 1.0, 10000.0))));
}

bool sameKeyframeSequence(
    const std::vector<ArtifactCore::KeyFrame> &lhs,
    const std::vector<ArtifactCore::KeyFrame> &rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (size_t i = 0; i < lhs.size(); ++i) {
    const auto &a = lhs[i];
    const auto &b = rhs[i];
    if (a.time != b.time || a.value != b.value ||
        a.interpolation != b.interpolation || a.cp1_x != b.cp1_x ||
        a.cp1_y != b.cp1_y || a.cp2_x != b.cp2_x ||
        a.cp2_y != b.cp2_y || a.roving != b.roving ||
        a.anchor != b.anchor || a.colorLabel != b.colorLabel) {
      return false;
    }
  }
  return true;
}

int64_t playbackFrameRateValue(ArtifactPlaybackService *playback) {
  const auto frameRate = playback ? playback->frameRate() : FrameRate(30.0f);
  return safeFrameRateScale(frameRate.framerate());
}

int64_t compositionFrameRateValue(
    const ArtifactAbstractComposition *composition) {
  if (!composition) {
    return 30;
  }
  return safeFrameRateScale(composition->frameRate().framerate());
}

RationalTime currentPlaybackTime(ArtifactPlaybackService *playback) {
  const auto frame = playback ? playback->currentFrame() : FramePosition(0);
  return RationalTime(frame.framePosition(), playbackFrameRateValue(playback));
}

RationalTime currentPlaybackTime(ArtifactPlaybackService *playback,
                                 const ArtifactAbstractLayerPtr &layer) {
  if (layer) {
    if (auto *composition = static_cast<ArtifactAbstractComposition *>(
            layer->composition())) {
      return RationalTime(composition->framePosition().framePosition(),
                          compositionFrameRateValue(composition));
    }
  }
  return currentPlaybackTime(playback);
}

void applyThemeTextPalette(QWidget *widget, int shade) {
  if (!widget) {
    return;
  }
  const auto &theme = ArtifactCore::currentDCCTheme();
  QPalette pal = widget->palette();
  const QColor textColor(
      propertyWidgetThemeColor(theme.textColor, QColor(QStringLiteral("#E3E7EC"))));
  pal.setColor(QPalette::WindowText, textColor.darker(shade));
  pal.setColor(QPalette::Text, textColor.darker(shade));
  widget->setPalette(pal);
}

void applyPropertyPanelPalette(QWidget *widget, const bool elevated) {
  if (!widget) {
    return;
  }
  const auto &theme = ArtifactCore::currentDCCTheme();
  const QColor background =
      propertyWidgetThemeColor(theme.backgroundColor, QColor(QStringLiteral("#20242A")));
  const QColor surface = propertyWidgetThemeColor(theme.secondaryBackgroundColor,
                                    QColor(QStringLiteral("#2B3038")));
  const QColor text =
      propertyWidgetThemeColor(theme.textColor, QColor(QStringLiteral("#E3E7EC")));
  const QColor selection =
      propertyWidgetThemeColor(theme.selectionColor, QColor(QStringLiteral("#3C5B76")));
  const QColor border =
      propertyWidgetThemeColor(theme.borderColor, QColor(QStringLiteral("#404754")));
  const QColor accent =
      propertyWidgetThemeColor(theme.accentColor, QColor(QStringLiteral("#5E94C7")));

  widget->setAttribute(Qt::WA_StyledBackground, true);
  widget->setAutoFillBackground(true);
  QPalette pal = widget->palette();
  const QColor window =
      propertyWidgetBlendColor(background, surface, elevated ? 0.72 : 0.58);
  pal.setColor(QPalette::Window, window);
  pal.setColor(QPalette::WindowText, text);
  pal.setColor(QPalette::Base, surface);
  pal.setColor(QPalette::AlternateBase, propertyWidgetBlendColor(window, surface, 0.16));
  pal.setColor(QPalette::Text, text);
  pal.setColor(QPalette::Button, window);
  pal.setColor(QPalette::ButtonText, text);
  pal.setColor(QPalette::Highlight, selection);
  pal.setColor(QPalette::HighlightedText, background);
  pal.setColor(QPalette::Mid, border);
  pal.setColor(QPalette::Light, accent.lighter(120));
  widget->setPalette(pal);
}

void registerCurrentLayerPropertySnapshot(const ArtifactAbstractLayerPtr& layer,
                                          const QString& focusedEffectId)
{
  auto& registry = ArtifactCore::globalPropertyRegistry();
  registry.clear();

  if (!layer) {
    return;
  }

  const QString layerOwnerPath = QStringLiteral("layer:%1").arg(layer->id().toString());
  const auto layerGroups = layer->getLayerPropertyGroups();
  for (const auto& groupDef : layerGroups) {
    const QString groupName = groupDef.name().trimmed().isEmpty()
        ? QStringLiteral("Layer")
        : groupDef.name().trimmed();
    const QString ownerPath = ArtifactCore::propertyPathJoin(layerOwnerPath, groupName);
    registry.registerOwnerSnapshot(ownerPath,
                                   groupName,
                                   QStringLiteral("LayerGroup"),
                                   groupDef,
                                   true);
  }

  const auto effects = layer->getEffects();
  for (const auto& effect : effects) {
    if (!effect) {
      continue;
    }
    if (!focusedEffectId.trimmed().isEmpty() &&
        effect->effectID().toQString() != focusedEffectId.trimmed()) {
      continue;
    }

    ArtifactCore::PropertyGroup effectGroup(effect->displayName().toQString());
    for (const auto& property : effect->getProperties()) {
      effectGroup.addProperty(ArtifactCore::makeShared<ArtifactCore::AbstractProperty>(property));
    }

    const QString ownerPath = ArtifactCore::propertyPathJoin(
        layerOwnerPath,
        QStringLiteral("effect:%1").arg(effect->effectID().toQString()));
    registry.registerOwnerSnapshot(ownerPath,
                                   effect->displayName().toQString(),
                                   QStringLiteral("EffectGroup"),
                                   effectGroup,
                                   true);
  }
}

void applyPropertySearchPalette(QLineEdit *edit) {
  applyPropertyPanelPalette(edit, true);
  if (!edit) {
    return;
  }
  QFont font = edit->font();
  font.setPointSize(font.pointSize() > 0 ? std::max(font.pointSize(), 10) : 10);
  edit->setFont(font);
}

void applyPropertySectionLabel(QLabel *label, const bool prominent) {
  if (!label) {
    return;
  }
  const auto &theme = ArtifactCore::currentDCCTheme();
  const QColor text =
      propertyWidgetThemeColor(theme.textColor, QColor(QStringLiteral("#E3E7EC")));
  const QColor accent =
      propertyWidgetThemeColor(theme.accentColor, QColor(QStringLiteral("#5E94C7")));
  QPalette pal = label->palette();
  pal.setColor(QPalette::WindowText, prominent ? accent : text);
  label->setPalette(pal);
}

void applyPresentationToneLabel(QLabel *label,
                                LayerPresentationBadgeTone tone,
                                const bool prominent) {
  if (!label) {
    return;
  }
  const auto &theme = ArtifactCore::currentDCCTheme();
  const QColor text =
      propertyWidgetThemeColor(theme.textColor, QColor(QStringLiteral("#E3E7EC")));
  const QColor accent =
      propertyWidgetThemeColor(theme.accentColor, QColor(QStringLiteral("#5E94C7")));
  QColor toneColor = text;
  switch (tone) {
  case LayerPresentationBadgeTone::Container:
    toneColor = accent;
    break;
  case LayerPresentationBadgeTone::Media:
    toneColor = propertyWidgetBlendColor(text, accent, 0.22);
    break;
  case LayerPresentationBadgeTone::Motion:
    toneColor = accent.lighter(115);
    break;
  case LayerPresentationBadgeTone::Special:
    toneColor = accent.darker(110);
    break;
  case LayerPresentationBadgeTone::Neutral:
  default:
    toneColor = text;
    break;
  }
  QPalette pal = label->palette();
  pal.setColor(QPalette::WindowText, prominent ? toneColor : toneColor.darker(110));
  label->setPalette(pal);
}

void applyPropertySectionBox(QGroupBox *box) {
  if (!box) {
    return;
  }
  applyPropertyPanelPalette(box, false);
  QFont font = box->font();
  font.setPointSize(10);
  font.setWeight(QFont::DemiBold);
  box->setFont(font);
  // Sections are hierarchy bands, not individual cards. The property rows
  // provide their own quiet separators and interaction feedback.
  box->setFlat(true);
}

bool isExpandedInspectorSection(const QString &groupName) {
  return isInspectorExpandedByDefaultLayerPropertyGroup(groupName);
}

bool shouldHideInspectorPropertyGroup(const QString &groupName);

bool shouldHideInspectorPropertyGroup(const QString &groupName) {
  return isInspectorHiddenLayerPropertyGroup(groupName);
}

bool isClonerSection(const QString &groupName) {
  return isClonerLayerPropertyGroup(groupName);
}

bool isSourceReframeSection(const QString &groupName) {
  return isSourceReframeLayerPropertyGroup(groupName);
}

std::vector<AbstractPropertyPtr>
applyFavoriteFilter(
    const std::vector<AbstractPropertyPtr> &properties,
    const bool favoriteOnly) {
  if (!favoriteOnly) {
    return properties;
  }

  QSettings settings(QStringLiteral("Artifact"),
                     QStringLiteral("PropertyFavorites"));
  const auto favs = settings.value(QStringLiteral("favorites")).toStringList();
  if (favs.isEmpty()) {
    return {};
  }

  std::vector<AbstractPropertyPtr> filtered;
  filtered.reserve(properties.size());
  for (const auto &property : properties) {
    if (property && favs.contains(property->getName(), Qt::CaseInsensitive)) {
      filtered.push_back(property);
    }
  }
  return filtered;
}

void clearLayoutRecursive(QLayout *layout) {
  if (!layout) {
    return;
  }
  while (QLayoutItem *item = layout->takeAt(0)) {
    if (QLayout *childLayout = item->layout()) {
      clearLayoutRecursive(childLayout);
    }
    if (QWidget *widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
}



QString humanizePropertyLabel(QString name) {
  static const QHash<QString, QString> explicitLabels = {
      {QStringLiteral("transform.position.x"), QStringLiteral("Position X")},
      {QStringLiteral("transform.position.y"), QStringLiteral("Position Y")},
      {QStringLiteral("transform.scale.x"), QStringLiteral("Scale X")},
      {QStringLiteral("transform.scale.y"), QStringLiteral("Scale Y")},
      {QStringLiteral("transform.rotation"), QStringLiteral("Rotation")},
      {QStringLiteral("transform.anchor.x"), QStringLiteral("Anchor X")},
      {QStringLiteral("transform.anchor.y"), QStringLiteral("Anchor Y")},
      {QStringLiteral("layer.opacity"), QStringLiteral("Opacity")},
      {QStringLiteral("time.inPoint"), QStringLiteral("In Point")},
      {QStringLiteral("time.outPoint"), QStringLiteral("Out Point")},
      {QStringLiteral("time.startTime"), QStringLiteral("Start Time")}};
  if (const auto it = explicitLabels.constFind(name);
      it != explicitLabels.constEnd()) {
    return it.value();
  }

  const auto parts = name.split(QLatin1Char('.'), Qt::SkipEmptyParts);
  if (!parts.isEmpty()) {
    const bool isMaskPath =
        parts.front().compare(QStringLiteral("mask"), Qt::CaseInsensitive) == 0;
    const bool isRotoPath =
        parts.front().compare(QStringLiteral("roto"), Qt::CaseInsensitive) == 0;
    if (isMaskPath || isRotoPath) {
      const QString entryLabel =
          isRotoPath ? QStringLiteral("Roto") : QStringLiteral("Mask");
      if (parts.size() == 3 &&
          parts[2].compare(QStringLiteral("enabled"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("%1 %2 / Enabled")
            .arg(entryLabel)
            .arg(parts[1].toInt() + 1);
      }
      if (parts.size() == 5 &&
          parts[2].compare(QStringLiteral("path"), Qt::CaseInsensitive) == 0) {
        const QString pathLabel = QStringLiteral("%1 %2 / Path %3")
                                      .arg(entryLabel)
                                      .arg(parts[1].toInt() + 1)
                                      .arg(parts[3].toInt() + 1);
        const QString field = parts[4];
        if (field.compare(QStringLiteral("closed"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Closed");
        }
        if (field.compare(QStringLiteral("opacity"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Opacity");
        }
        if (field.compare(QStringLiteral("feather"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Feather");
        }
        if (field.compare(QStringLiteral("featherHorizontal"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Feather H");
        }
        if (field.compare(QStringLiteral("featherVertical"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Feather V");
        }
        if (field.compare(QStringLiteral("featherInner"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Feather Inner");
        }
        if (field.compare(QStringLiteral("featherOuter"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Feather Outer");
        }
        if (field.compare(QStringLiteral("falloff"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Falloff");
        }
        if (field.compare(QStringLiteral("expansion"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Expansion");
        }
        if (field.compare(QStringLiteral("inverted"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Inverted");
        }
        if (field.compare(QStringLiteral("mode"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Mode");
        }
        if (field.compare(QStringLiteral("name"), Qt::CaseInsensitive) == 0) {
          return pathLabel + QStringLiteral(" / Name");
        }
      }
    }
  }

  const int dot = name.lastIndexOf('.');
  if (dot >= 0 && dot + 1 < name.size()) {
    name = name.mid(dot + 1);
  }

  QString out;
  out.reserve(name.size() * 2);
  for (int i = 0; i < name.size(); ++i) {
    const QChar ch = name.at(i);
    if (ch == '_' || ch == '-') {
      out += ' ';
      continue;
    }
    if (i > 0 && ch.isUpper() && name.at(i - 1).isLetterOrNumber()) {
      out += ' ';
    }
    out += ch;
  }

  bool cap = true;
  for (int i = 0; i < out.size(); ++i) {
    if (out.at(i).isSpace()) {
      cap = true;
      continue;
    }
    if (cap) {
      out[i] = out.at(i).toUpper();
      cap = false;
    }
  }
  return out;
}

bool propertyMatchesFilter(const ArtifactCore::AbstractProperty &property,
                           const QString &filterText) {
  const QString query = filterText.trimmed();
  if (query.isEmpty()) {
    return true;
  }

  const QStringList alternatives = query.split(QLatin1Char('|'),
                                               Qt::SkipEmptyParts);
  if (alternatives.size() > 1) {
    for (const QString &alternative : alternatives) {
      if (propertyMatchesFilter(property, alternative.trimmed())) {
        return true;
      }
    }
    return false;
  }

  const QString key = property.getName();
  const QString friendly = humanizePropertyLabel(key);
  return key.contains(query, Qt::CaseInsensitive) ||
         friendly.contains(query, Qt::CaseInsensitive);
}

void notifyLayerPropertyAnimationChanged(const ArtifactAbstractLayerPtr &layer);
void notifyLayerPropertyPreviewChanged(const ArtifactAbstractLayerPtr &layer);

bool shouldHideInspectorProperty(const QString &propertyName) {
  return false;
}

void applyInspectorPropertyPresentation(
    const AbstractPropertyPtr &property) {
  if (!property) {
    return;
  }
  const QString propertyName = property->getName();
  if (propertyName.compare(QStringLiteral("transform.scale.x"),
                           Qt::CaseInsensitive) == 0 ||
      propertyName.compare(QStringLiteral("transform.scale.y"),
                           Qt::CaseInsensitive) == 0) {
    property->setUnit(QStringLiteral("%"));
  }
}

QString scaleSupplementaryText(const ArtifactAbstractLayerPtr &layer,
                               const QString &propertyName,
                               const QVariant &value) {
  if (!layer) {
    return {};
  }

  const auto sourceSize = layer->sourceSize();
  const bool isScaleX =
      propertyName.compare(QStringLiteral("transform.scale.x"),
                           Qt::CaseInsensitive) == 0;
  const bool isScaleY =
      propertyName.compare(QStringLiteral("transform.scale.y"),
                           Qt::CaseInsensitive) == 0;
  if (!isScaleX && !isScaleY) {
    return {};
  }

  const int baseSize = isScaleX ? sourceSize.width : sourceSize.height;
  if (baseSize <= 0) {
    return {};
  }

  const double scale = value.toDouble();
  const int actualSize = std::max(0, static_cast<int>(std::lround(
                                    static_cast<double>(baseSize) * scale)));
  return QStringLiteral("%1 px → %2 px")
      .arg(baseSize)
      .arg(actualSize);
}

void updateScaleSupplementaryText(
    ArtifactPropertyEditorRowWidget *row, const ArtifactAbstractLayerPtr &layer,
    const AbstractPropertyPtr &property,
    const QVariant &value) {
  if (!row || !property) {
    return;
  }
  row->setSupplementaryText(
      scaleSupplementaryText(layer, property->getName(), value));
}

std::vector<AbstractPropertyPtr>
inspectorProperties(
    const std::vector<AbstractPropertyPtr>
        &properties) {
  std::vector<AbstractPropertyPtr> filtered;
  filtered.reserve(properties.size());
  for (const auto &property : properties) {
    if (!property || shouldHideInspectorProperty(property->getName())) {
      continue;
    }
    applyInspectorPropertyPresentation(property);
    filtered.push_back(property);
  }
  return filtered;
}

QStringList loadFavoriteProperties() {
  QSettings settings(QStringLiteral("Artifact"),
                     QStringLiteral("PropertyFavorites"));
  return settings.value(QStringLiteral("favorites")).toStringList();
}

void saveFavoriteProperties(const QStringList &favorites) {
  QSettings settings(QStringLiteral("Artifact"),
                     QStringLiteral("PropertyFavorites"));
  settings.setValue(QStringLiteral("favorites"), favorites);
}

bool isFavorite(const QString &propertyPath) {
  return loadFavoriteProperties().contains(propertyPath,
                                           Qt::CaseInsensitive);
}

void toggleFavorite(const QString &propertyPath) {
  auto favs = loadFavoriteProperties();
  const int idx = favs.indexOf(propertyPath, Qt::CaseInsensitive);
  if (idx >= 0) {
    favs.removeAt(idx);
  } else {
    favs.push_back(propertyPath);
  }
  saveFavoriteProperties(favs);
}

void notifyLayerPropertyAnimationChanged(const ArtifactAbstractLayerPtr &layer) {
  if (!layer) {
    return;
  }
  // changed() 自身が同期的に LayerChangedEvent を publish する。ここで重ねて
  // publish すると 1 操作で 2 回発火し、レンダラの invalidation が二重になる。
  layer->setDirty(LayerDirtyFlag::Effect);
  layer->changed();
}

void notifyLayerPropertyPreviewChanged(const ArtifactAbstractLayerPtr &layer) {
  if (!layer) {
    return;
  }
  // notifyLayerPropertyAnimationChanged と同じ理由で changed() に一本化する。
  layer->setDirty(LayerDirtyFlag::Effect);
  layer->changed();
}

bool applyTextAnimatorMutationRequest(ArtifactTextLayer &textLayer,
                                      const QString &requestId) {
  if (requestId == QStringLiteral("removeLast")) {
    const int beforeCount = textLayer.animatorCount();
    if (beforeCount <= 0) {
      return false;
    }
    textLayer.removeAnimator(beforeCount - 1);
    return textLayer.animatorCount() == beforeCount - 1;
  }
  if (requestId.startsWith(QStringLiteral("replacePreset."))) {
    bool ok = false;
    const int presetId =
        requestId.mid(QStringLiteral("replacePreset.").size()).toInt(&ok);
    return ok && presetId >= 0 && presetId <= 7 &&
           textLayer.setLayerPropertyValue(
               QStringLiteral("text.animatorPreset"), presetId);
  }
  if (textLayer.animatorCount() >= 16) {
    return false;
  }
  if (requestId == QStringLiteral("default")) {
    const int beforeCount = textLayer.animatorCount();
    textLayer.addAnimator();
    return textLayer.animatorCount() == beforeCount + 1;
  }
  if (requestId.startsWith(QStringLiteral("property."))) {
    const QString propertyId =
        requestId.mid(QStringLiteral("property.").size());
    return textLayer.addAnimatorProperty(propertyId);
  }
  if (requestId.startsWith(QStringLiteral("preset."))) {
    bool ok = false;
    const int presetId =
        requestId.mid(QStringLiteral("preset.").size()).toInt(&ok);
    return ok && textLayer.addAnimatorPreset(presetId);
  }
  return false;
}

QString textAnimatorMutationCommandLabel(const QString &requestId) {
  if (requestId == QStringLiteral("removeLast")) {
    return QStringLiteral("Remove Text Animator");
  }
  if (requestId == QStringLiteral("replacePreset.0")) {
    return QStringLiteral("Clear Text Animators");
  }
  if (requestId.startsWith(QStringLiteral("replacePreset."))) {
    return QStringLiteral("Set Text Animator Preset");
  }
  if (requestId.startsWith(QStringLiteral("property."))) {
    return QStringLiteral("Add Text Animator %1")
        .arg(requestId.mid(QStringLiteral("property.").size()));
  }
  if (requestId.startsWith(QStringLiteral("preset."))) {
    return QStringLiteral("Add Text Animator Preset");
  }
  return QStringLiteral("Add Text Animator");
}

bool applyTextAnimatorMutationWithUndo(
    const ArtifactAbstractLayerPtr &primaryLayer,
    const QStringList &mutationLayerIds, const QString &requestId) {
  if (!primaryLayer) {
    return false;
  }

  auto *manager = UndoManager::instance();
  QStringList targetIds = mutationLayerIds;
  if (targetIds.isEmpty() || !manager) {
    targetIds = QStringList{primaryLayer->id().toQString()};
  } else if (!targetIds.contains(primaryLayer->id().toQString())) {
    targetIds.prepend(primaryLayer->id().toQString());
  }
  targetIds.removeDuplicates();
  if (manager && !manager->areLayerMutationsAllowed(targetIds)) {
    return false;
  }

  struct StackChange {
    ArtifactAbstractLayerPtr layer;
    QJsonArray before;
    QJsonArray after;
  };
  ArtifactCore::ArtifactArray<StackChange> changes;
  changes.reserve(targetIds.size());

  const auto rollback = [&changes]() {
    for (size_t index = changes.size(); index > 0; --index) {
      const auto &change = changes[index - 1];
      if (const auto textLayer =
              ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(change.layer)) {
        textLayer->restoreTextAnimatorStack(change.before);
      }
    }
  };

  for (const QString &targetId : targetIds) {
    ArtifactAbstractLayerPtr target;
    if (primaryLayer->id().toQString() == targetId) {
      target = primaryLayer;
    } else if (manager) {
      target = manager->resolveLayer(targetId);
    }
    const auto textLayer =
        ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(target);
    if (!textLayer) {
      rollback();
      return false;
    }
    const QJsonArray before = textLayer->textAnimatorStackSnapshot();
    if (!applyTextAnimatorMutationRequest(*textLayer, requestId)) {
      rollback();
      return false;
    }
    const QJsonArray after = textLayer->textAnimatorStackSnapshot();
    if (after == before) {
      textLayer->restoreTextAnimatorStack(before);
      rollback();
      return false;
    }
    changes.append(StackChange{textLayer, before, after});
  }

  const QString commandLabel = textAnimatorMutationCommandLabel(requestId);
  if (manager) {
    auto macro = std::make_unique<MacroUndoCommand>(commandLabel);
    for (const auto &change : changes) {
      macro->addChild(std::make_unique<SetTextAnimatorStackCommand>(
          change.layer, change.before, change.after, commandLabel));
    }
    if (!manager->push(std::move(macro))) {
      rollback();
      return false;
    }
  }

  for (const auto &change : changes) {
    notifyLayerPropertyAnimationChanged(change.layer);
  }
  return true;
}

void launchExpressionCopilot(
    QWidget *parent, const QString &propertyName,
    const AbstractPropertyPtr &propertyPtr,
    const QString &initialExpression,
    const ArtifactAbstractLayerPtr &layer,
    const RationalTime &currentTime,
    const std::function<void(const QString &)> &applyHandler = {},
    ArtifactPropertyEditorRowWidget *inlineRow = nullptr) {
  auto *copilot = new ArtifactExpressionCopilotWidget(parent);
  if (!inlineRow) {
    copilot->setWindowFlags(Qt::Window | Qt::WindowStaysOnTopHint | Qt::Tool);
    copilot->setWindowTitle(
        QStringLiteral("Expression Editor: %1").arg(propertyName));
  }
  copilot->setInlineMode(inlineRow != nullptr);
  copilot->setExpressionText(initialExpression);
  if (layer) {
    auto *composition =
        static_cast<ArtifactAbstractComposition *>(layer->composition());
    QStringList layerNames;
    QVariantMap layerSnapshots;
    QVariantList compositionMarkers;
    int currentLayerIndex = -1;
    if (composition) {
      if (const auto *points = composition->inOutPoints()) {
        const auto markers = points->allMarkers();
        compositionMarkers.reserve(static_cast<int>(markers.size()));
        int markerIndex = 1;
        for (const auto *marker : markers) {
          if (!marker) {
            continue;
          }
          QVariantMap item;
          item[QStringLiteral("time")] =
              static_cast<double>(marker->position().framePosition());
          item[QStringLiteral("index")] = markerIndex++;
          item[QStringLiteral("duration")] = 0.0;
          item[QStringLiteral("comment")] = marker->comment();
          item[QStringLiteral("chapter")] = marker->type() == MarkerType::Chapter;
          compositionMarkers.push_back(item);
        }
      }
      const auto layers = composition->allLayerRef();
      layerNames.reserve(layers.size());
      for (int i = 0; i < layers.size(); ++i) {
        const auto &candidate = layers.at(i);
        if (!candidate) {
          continue;
        }
        layerNames.push_back(candidate->layerName());
        QVariantMap snapshot;
        const auto readProperty = [candidate, &currentTime](const QString& path) {
          const auto property = candidate->getProperty(path);
          return property ? property->evaluateValue(currentTime) : QVariant();
        };
        snapshot[QStringLiteral("opacity")] = readProperty(QStringLiteral("layer.opacity"));
        QVariantMap transform;
        QVariantMap position;
        position[QStringLiteral("x")] = readProperty(QStringLiteral("transform.position.x"));
        position[QStringLiteral("y")] = readProperty(QStringLiteral("transform.position.y"));
        transform[QStringLiteral("position")] = position;
        QVariantMap scale;
        scale[QStringLiteral("x")] = readProperty(QStringLiteral("transform.scale.x"));
        scale[QStringLiteral("y")] = readProperty(QStringLiteral("transform.scale.y"));
        transform[QStringLiteral("scale")] = scale;
        transform[QStringLiteral("rotation")] = readProperty(QStringLiteral("transform.rotation"));
        snapshot[QStringLiteral("transform")] = transform;
        layerSnapshots[candidate->layerName()] = snapshot;
        if (candidate->id() == layer->id()) {
          currentLayerIndex = i;
        }
      }
    }
    copilot->setPreviewContext(
        composition ? composition->settings().compositionName().toQString()
                    : QString(),
        composition ? composition->settings().compositionSize() : QSize(),
        layerNames,
        currentLayerIndex,
        layer->layerName(),
        propertyPtr ? propertyPtr->getValue() : QVariant(),
        layerSnapshots,
        compositionMarkers,
        currentTime.toDouble());
    copilot->setReferenceItems(layerNames, propertyName);
  } else {
    copilot->clearPreviewContext();
  }
  if (propertyPtr && applyHandler) {
    copilot->setApplyHandler([applyHandler](const QString &expr) {
      const QString normalized = expr.trimmed().left(16384);
      applyHandler(normalized);
    });
  }
  copilot->setAttribute(Qt::WA_DeleteOnClose);
  if (inlineRow) {
    inlineRow->setInlineEditorWidget(copilot);
    inlineRow->setExpanded(true);
    copilot->show();
  } else {
    copilot->move(QCursor::pos() - QPoint(150, 200));
    copilot->show();
  }
}

ArtifactPropertyEditorRowWidget *createPropertyRow(
    QWidget *parent,
    const AbstractPropertyPtr &propertyPtr,
    const std::function<void(const QString &, const QVariant &)> &commitValue,
    const std::function<void(const QString &, const QVariant &)> &previewValue =
        {},
    const std::function<RationalTime()> &currentTimeProvider = {},
    const std::function<void(const QString &)> &keyframeChanged = {},
    const ArtifactAbstractLayerPtr &layer = {},
    const QString &contextLabel = {},
    const std::function<void(
        ArtifactPropertyEditorRowWidget *,
        const AbstractPropertyPtr &,
    const QVariant &)> &rowValueChanged = {},
    const std::function<void(
        const QString &, const AbstractPropertyPtr &, const QVariant &)> &beginValueEdit = {},
    const std::function<void(const QString &)> &cancelValueEdit = {},
    const QStringList &mutationLayerIds = {}) {
  if (!propertyPtr)
    return nullptr;
  const auto &property = *propertyPtr;

  auto *editor = createPropertyEditorWidget(property, parent);
  if (!editor) {
    return nullptr;
  }

  if (auto *colorEditor = qobject_cast<ArtifactTextAnimatorColorEditor *>(editor)) {
    if (layer) {
      if (auto *textLayer = dynamic_cast<ArtifactTextLayer *>(layer.get())) {
        colorEditor->setLayer(textLayer);
      }
    }
  }
  if (auto *animatorEditor =
          dynamic_cast<ArtifactAnimatorCountPropertyEditor *>(editor)) {
    animatorEditor->setAnimatorMutationHandler(
        [layer, mutationLayerIds](const QString &requestId) {
          return applyTextAnimatorMutationWithUndo(
              layer, mutationLayerIds, requestId);
        });
  }

  const auto meta = property.metadata();
  const QString labelText = meta.displayLabel.isEmpty()
                                ? humanizePropertyLabel(property.getName())
                                : meta.displayLabel;
  const QString propertyPath = property.getName();
  QString rowLabel = labelText;
  if (propertyPath.startsWith(QStringLiteral("orbit."))) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("celestial_orbit.") + propertyPath.mid(6), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMeshEnabled")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.enabled"), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMapPath")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.depth_map"), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMeshDepthScale")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.depth_amount"), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMeshColumns")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.mesh_columns"), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMeshRows")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.mesh_rows"), labelText);
  } else if (propertyPath == QStringLiteral("image.depthMeshInvert")) {
    rowLabel = TranslationManager::instance().tr(
        QStringLiteral("depth_displacement.invert_depth"), labelText);
  }
  auto *row = new ArtifactPropertyEditorRowWidget(rowLabel, editor,
                                                  property.getName(), parent);
  QString activeStateOverrideName;
  QString audioReactiveSource;
  if (layer) {
    const auto *composition =
        dynamic_cast<const ArtifactAbstractComposition *>(layer->compositionObject());
    if (composition && !composition->activeStateVariantId().isEmpty()) {
      const QString activeStateId = composition->activeStateVariantId();
      const auto states = composition->stateVariants();
      const auto activeState = std::find_if(
          states.cbegin(), states.cend(), [&activeStateId](const auto &state) {
            return state.stateId == activeStateId;
          });
      if (activeState != states.cend() &&
          activeState->hasOverride(layer->id(), property.getName())) {
        activeStateOverrideName = activeState->displayName.trimmed().isEmpty()
                                      ? activeState->stateId
                                      : activeState->displayName;
      }
    }
    if (composition) {
      const auto bindings = composition->audioReactiveBindings();
      const auto binding = std::find_if(
          bindings.cbegin(), bindings.cend(), [&layer, &property](const auto &item) {
            return item.enabled && item.layerId == layer->id() &&
                   item.propertyPath == property.getName();
          });
      if (binding != bindings.cend()) {
        audioReactiveSource = binding->source;
      }
    }
  }
  if (!contextLabel.isEmpty()) {
    row->setProperty("propertyScope", contextLabel);
  }

  auto *playback = ArtifactPlaybackService::instance();

  const auto restorePreviewBaseline = [propertyPtr, row, editor]() {
    if (!row || !row->property("collaborationPreviewActive").toBool()) return;
    const QVariant baseline = row->property("collaborationPreviewBaseline");
    if (propertyPtr) propertyPtr->setValue(baseline);
    editor->setValueFromVariant(baseline);
    row->setProperty("collaborationPreviewActive", false);
  };
  QStringList guardedLayerIds = mutationLayerIds;
  if (guardedLayerIds.isEmpty() && layer) {
    guardedLayerIds.append(layer->id().toQString());
  }

  const auto applyPreviewValue =
      [handler = previewValue ? previewValue : commitValue, propertyPtr,
       editor, layer,
       guardedLayerIds, cancelValueEdit, currentTimeProvider, playback,
       propertyName = property.getName(), row, rowValueChanged, beginValueEdit,
       restorePreviewBaseline](const QVariant &value) {
        if (!guardedLayerIds.isEmpty()) {
          if (auto* manager = UndoManager::instance()) {
            if (!manager->areLayerMutationsAllowed(guardedLayerIds)) {
              restorePreviewBaseline();
              if (cancelValueEdit) cancelValueEdit(propertyName);
              return;
            }
          }
        }
        if (row && !row->property("collaborationPreviewActive").toBool()) {
          row->setProperty("collaborationPreviewBaseline", propertyPtr->getValue());
          row->setProperty("collaborationPreviewActive", true);
        }
        if (beginValueEdit) {
          beginValueEdit(propertyName, propertyPtr, value);
        }
        if (propertyPtr) {
          propertyPtr->setValue(value);
          // beginValueEdit saved the track before this temporary key update,
          // so cancel and Undo can restore it while rendering sees the preview.
          if (propertyName.startsWith(QStringLiteral("text.animators.")) &&
              row && row->isKeyframeModeEnabled() &&
              (currentTimeProvider || playback)) {
            const auto now = currentTimeProvider ? currentTimeProvider()
                                                : currentPlaybackTime(playback);
            propertyPtr->addKeyFrame(now, value);
          }
        }
        if (rowValueChanged) {
          rowValueChanged(row, propertyPtr, value);
        }
        handler(propertyName, value);
        if (propertyPtr && propertyPtr->getValue() != value) {
          const QVariant canonicalValue = propertyPtr->getValue();
          editor->setValueFromVariant(canonicalValue);
          if (rowValueChanged) {
            rowValueChanged(row, propertyPtr, canonicalValue);
          }
        }
      };
  const auto applyCommitValue =
      [commitValue, propertyPtr, editor, playback, currentTimeProvider,
       propertyName = property.getName(), row, rowValueChanged,
       keyframeChanged, layer, beginValueEdit, guardedLayerIds, cancelValueEdit,
       restorePreviewBaseline](const QVariant &value) {
        if (!guardedLayerIds.isEmpty()) {
          if (auto* manager = UndoManager::instance()) {
            if (!manager->areLayerMutationsAllowed(guardedLayerIds)) {
              restorePreviewBaseline();
              if (cancelValueEdit) cancelValueEdit(propertyName);
              return;
            }
          }
        }
        if (beginValueEdit) {
          beginValueEdit(propertyName, propertyPtr, value);
        }
        if (propertyPtr) {
          propertyPtr->setValue(value);
          if (row && layer) {
            if (auto *timeline = activeTimelineWidget(row)) {
              timeline->applyValueToSelectedKeyframeArea(layer->id(), propertyName, value);
            }
          }
        }
        if (rowValueChanged) {
          rowValueChanged(row, propertyPtr, value);
        }
        const bool autoKey =
            timelineAutoKeyEnabled() && timelineAutoKeyAppliesToLayer(layer);
        const bool keyframeMode = row && row->isKeyframeModeEnabled();
        const bool allowedByKeyingSet =
            propertyPtr ? timelinePropertyAllowedByKeyingSet(*propertyPtr) : false;
        const bool shouldInsertKey =
            keyframeMode || (autoKey && allowedByKeyingSet);
        if (propertyPtr && shouldInsertKey &&
            (playback || currentTimeProvider)) {
          const auto nowTime = currentTimeProvider
                                   ? currentTimeProvider()
                                   : currentPlaybackTime(playback);
          propertyPtr->setAnimatable(true);
          propertyPtr->addKeyFrame(nowTime, value);
          if (row) {
            row->setKeyframeChecked(propertyPtr->hasKeyFrameAt(nowTime));
            row->setNavigationEnabled(true);
            if (autoKey) {
              row->setKeyframeModeEnabled(true);
            }
          }
          if (keyframeChanged) {
            keyframeChanged(propertyName);
          }
        }
        commitValue(propertyName, value);
        if (propertyPtr && propertyPtr->getValue() != value) {
          const QVariant canonicalValue = propertyPtr->getValue();
          editor->setValueFromVariant(canonicalValue);
          if (rowValueChanged) {
            rowValueChanged(row, propertyPtr, canonicalValue);
          }
        }
        if (row) row->setProperty("collaborationPreviewActive", false);
      };
  editor->setPreviewHandler(applyPreviewValue);
  editor->setCommitHandler(applyCommitValue);
  if (property.getName() == QStringLiteral("text.animatorPreset")) {
    editor->setPreviewHandler({});
    editor->setCommitHandler(
        [layer, mutationLayerIds, propertyPtr, row, editor,
         rowValueChanged](const QVariant &value) {
          bool presetIdValid = false;
          const int presetId = value.toInt(&presetIdValid);
          const QString requestId = presetIdValid
              ? QStringLiteral("replacePreset.%1").arg(presetId)
              : QString{};
          if (!requestId.isEmpty() &&
              applyTextAnimatorMutationWithUndo(
                  layer, mutationLayerIds, requestId)) {
            propertyPtr->setValue(presetId);
            if (rowValueChanged) {
              rowValueChanged(row, propertyPtr, presetId);
            }
            if (row) {
              row->setProperty("collaborationPreviewActive", false);
            }
            return;
          }
          editor->setValueFromVariant(propertyPtr->getValue());
        });
  }
  row->setCancelHandler([cancelValueEdit, propertyName = property.getName(),
                         restorePreviewBaseline]() {
    restorePreviewBaseline();
    if (cancelValueEdit) cancelValueEdit(propertyName);
  });

  QString editorTooltip = meta.tooltip;
  if (property.getName().compare(QStringLiteral("text.value"), Qt::CaseInsensitive) == 0) {
    const QString sourceTextHint =
        QStringLiteral("Source Text keyframes can be added from the timeline at the playhead, or edited from this row's menu.");
    editorTooltip = editorTooltip.isEmpty()
                        ? sourceTextHint
                        : QStringLiteral("%1\n%2").arg(editorTooltip, sourceTextHint);
    row->setSupplementaryText(
        activeStateOverrideName.isEmpty() && audioReactiveSource.isEmpty()
            ? QStringLiteral("Source Text uses timeline keyframes at the playhead. Use the row menu to edit the current text.")
            : QStringLiteral("%1%2Source Text uses timeline keyframes at the playhead.")
                  .arg(activeStateOverrideName.isEmpty()
                           ? QString()
                           : QStringLiteral("STATE · "),
                       audioReactiveSource.isEmpty()
                           ? QString()
                           : QStringLiteral("AUDIO · ")));
    row->setAuxAction(
        [layer, currentTimeProvider, playback, editor, row]() {
          const auto textProperty = layer ? layer->getProperty(QStringLiteral("text.value"))
                                          : AbstractPropertyPtr{};
          const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer);
          if (!textLayer) {
            return;
          }
          const auto nowTime = currentTimeProvider ? currentTimeProvider()
                                                   : currentPlaybackTime(playback);
          const qint64 frame = nowTime.value();
          bool ok = false;
          const QString currentText = textLayer->sourceTextAtFrame(frame);
          const auto beforeKeyframes =
              textProperty ? textProperty->getKeyFrames()
                           : std::vector<ArtifactCore::KeyFrame>{};
          const bool animatable = textProperty && textProperty->isAnimatable();
          const QString editedText = QInputDialog::getMultiLineText(
              row, QStringLiteral("Edit Source Text"),
              QStringLiteral("Source text at the playhead:"), currentText, &ok);
          if (!ok) {
            return;
          }
          auto afterKeyframes = beforeKeyframes;
          ArtifactCore::KeyFrame editedKeyframe;
          editedKeyframe.time = nowTime;
          editedKeyframe.value = editedText;
          editedKeyframe.interpolation = ArtifactCore::InterpolationType::Constant;
          auto existing = std::find_if(afterKeyframes.begin(), afterKeyframes.end(),
                                       [nowTime](const ArtifactCore::KeyFrame &keyframe) {
                                         return keyframe.time == nowTime;
                                       });
          if (existing != afterKeyframes.end()) {
            *existing = editedKeyframe;
          } else {
            afterKeyframes.push_back(editedKeyframe);
          }
          if (auto *mgr = UndoManager::instance()) {
            if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                    layer, QStringLiteral("text.value"), beforeKeyframes,
                    afterKeyframes, QStringLiteral("Edit Source Text"), animatable,
                    animatable))) {
              restorePropertyKeyframesShared(textProperty, beforeKeyframes, animatable);
              notifyLayerPropertyAnimationChanged(layer);
              return;
            }
          } else if (textLayer) {
            textLayer->setSourceTextAtFrame(frame, editedText);
          }
          editor->setValueFromVariant(editedText);
          row->setKeyframeModeEnabled(true);
          row->setKeyframeChecked(true);
          row->setNavigationEnabled(true);
        },
        QStringLiteral("Set Source Text at Playhead..."));
  }
  if (!activeStateOverrideName.isEmpty() || !audioReactiveSource.isEmpty()) {
    if (property.getName().compare(QStringLiteral("text.value"),
                                   Qt::CaseInsensitive) != 0) {
      QStringList badges;
      if (!activeStateOverrideName.isEmpty()) {
        badges.append(QStringLiteral("STATE"));
      }
      if (!audioReactiveSource.isEmpty()) {
        badges.append(QStringLiteral("AUDIO"));
      }
      row->setSupplementaryText(badges.join(QStringLiteral(" · ")));
    }
    QStringList bindingHints;
    if (!activeStateOverrideName.isEmpty()) {
      bindingHints.append(QStringLiteral("Overridden by composition state: %1")
                              .arg(activeStateOverrideName));
    }
    if (!audioReactiveSource.isEmpty()) {
      bindingHints.append(QStringLiteral("Audio reactive source: %1")
                              .arg(audioReactiveSource));
    }
    const QString bindingHint = bindingHints.join(QStringLiteral("\n"));
    editorTooltip = editorTooltip.isEmpty()
                        ? bindingHint
                        : QStringLiteral("%1\n%2").arg(editorTooltip, bindingHint);
  }
  if (!editorTooltip.isEmpty()) {
    row->setEditorToolTip(editorTooltip);
  }

  const QVariant defaultValue = property.getDefaultValue();
  // ✅
  // 設定で有効化されている場合、またはデフォルト値が存在する場合にリセットボタンを表示
  const bool showResetButton =
      Artifact::artifactShouldShowPropertyResetButtons() ||
      defaultValue.isValid();
  row->setShowResetButton(showResetButton);
  if (defaultValue.isValid()) {
    row->setResetHandler([editor, defaultValue, propertyPtr, layer]() {
      const QVariant beforeValue = propertyPtr ? propertyPtr->getValue() : QVariant{};
      const auto beforeKeyframes = propertyPtr
                                       ? propertyPtr->getKeyFrames()
                                       : std::vector<ArtifactCore::KeyFrame>{};
      const bool animatable = propertyPtr && propertyPtr->isAnimatable();
      if (layer && propertyPtr && !beforeKeyframes.empty()) {
        if (auto *mgr = UndoManager::instance()) {
          auto macro = std::make_unique<MacroUndoCommand>(
              QStringLiteral("Reset Layer Property"));
          macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
              layer, propertyPtr->getName(), beforeKeyframes,
              std::vector<ArtifactCore::KeyFrame>{},
              QStringLiteral("Reset Property Keyframes"), animatable,
              animatable));
          macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
              layer, propertyPtr->getName(), beforeValue, defaultValue,
              QStringLiteral("Reset Property Value")));
          if (!mgr->push(std::move(macro))) {
            editor->setValueFromVariant(beforeValue);
            return;
          }
        } else {
          propertyPtr->clearKeyFrames();
          propertyPtr->setValue(defaultValue);
          notifyLayerPropertyAnimationChanged(layer);
        }
      } else if (layer && propertyPtr && beforeValue != defaultValue) {
        if (auto *mgr = UndoManager::instance()) {
          if (!mgr->push(std::make_unique<SetLayerPropertyValueCommand>(
                  layer, propertyPtr->getName(), beforeValue, defaultValue,
                  QStringLiteral("Reset Property Value")))) {
            editor->setValueFromVariant(beforeValue);
            return;
          }
        } else {
          propertyPtr->setValue(defaultValue);
        }
      }
      editor->setValueFromVariant(defaultValue);
      editor->commitCurrentValue();
    });
  }

  const bool animatable = property.isAnimatable();
  row->setShowKeyframeButton(animatable);
  row->setNavigationEnabled(animatable);
  if (animatable) {
    const QString propertyName = property.getName();
    const auto track = propertyPtr->getKeyFrames();
    row->setNavigationEnabled(true);
    if (playback || currentTimeProvider) {
      const auto now = currentTimeProvider ? currentTimeProvider()
                                           : currentPlaybackTime(playback);
      row->setKeyframeChecked(propertyPtr->hasKeyFrameAt(now));
      row->setKeyframeAnchor(propertyPtr->getKeyFrameAnchorAt(now));
      row->setKeyframeModeEnabled(!track.empty());
      const QVariant animatedValue = propertyPtr->interpolateValue(now);
      if (animatedValue.isValid()) {
        editor->setValueFromVariant(animatedValue);
      }
    } else {
      row->setKeyframeChecked(!track.empty());
      row->setKeyframeAnchor(
          track.empty() ? ArtifactCore::KeyFrame::Anchor::Absolute
                        : track.front().anchor);
      row->setKeyframeModeEnabled(!track.empty());
    }

    // キーフレームトグル (◆ボタン)
    row->setKeyframeHandler(
        [propertyPtr, playback, row, editor, keyframeChanged,
         currentTimeProvider, propertyName, layer](bool checked) {
          if (!propertyPtr)
            return;
          const auto nowTime = currentTimeProvider
                                   ? currentTimeProvider()
                                   : currentPlaybackTime(playback);

          // Path keyframes live in a JSON document on a String property
          // rather than in AbstractProperty::KeyFrame objects. Capture the
          // current shape path at the playhead instead of storing editor
          // text as a normal keyframe value.
          if (propertyName == QStringLiteral("shape.path.keyframes")) {
            auto* shape = dynamic_cast<ArtifactShapeLayer*>(layer.get());
            if (!shape) return;
            const double fpsValue = playback
                                        ? playback->frameRate().framerate()
                                        : 30.0;
            const int64_t fps =
                std::max<int64_t>(1, static_cast<int64_t>(std::lround(fpsValue)));
            const int64_t frame = nowTime.toFrameCount(fps);
            const QString before = propertyPtr->getValue().toString();
            const QString after =
                checked ? shape->pathKeyframeDocumentWith(
                              frame, shape->customPathVertices())
                        : shape->pathKeyframeDocumentWithout(frame);
            if (before == after) {
              return;
            }
            if (auto* mgr = UndoManager::instance()) {
              mgr->push(std::make_unique<SetLayerPropertyValueCommand>(
                  layer, propertyName, before, after,
                  QStringLiteral("Toggle Path Keyframe")));
            }
            const auto frames = shape->pathKeyframeFrames();
            row->setKeyframeModeEnabled(!frames.empty());
            row->setKeyframeChecked(std::find(frames.begin(), frames.end(), frame) !=
                                    frames.end());
            row->setNavigationEnabled(true);
            if (keyframeChanged) {
              keyframeChanged(propertyName);
            }
            return;
          }

          const auto beforeKeyframes = propertyPtr->getKeyFrames();
          const bool beforeAnimatable = propertyPtr->isAnimatable();
          const bool hadKeyAtTime = propertyPtr->hasKeyFrameAt(nowTime);
          if (checked) {
            propertyPtr->setAnimatable(true);
            propertyPtr->addKeyFrame(nowTime, editor->value());
          } else {
            propertyPtr->removeKeyFrame(nowTime);
          }
          const bool afterAnimatable = propertyPtr->isAnimatable();
          const bool isLayerProperty =
              layer && layer->getProperty(propertyName) == propertyPtr;
          if ((checked || hadKeyAtTime) && isLayerProperty) {
            const auto afterKeyframes = propertyPtr->getKeyFrames();
            if (auto *mgr = UndoManager::instance()) {
              if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                      layer, propertyName, beforeKeyframes, afterKeyframes,
                      QStringLiteral("Toggle Keyframe"), beforeAnimatable,
                      afterAnimatable))) {
                restorePropertyKeyframesShared(propertyPtr, beforeKeyframes,
                                               beforeAnimatable);
                notifyLayerPropertyAnimationChanged(layer);
              }
            }
          }
          row->setKeyframeModeEnabled(propertyPtr->hasKeyFrames());
          row->setKeyframeChecked(propertyPtr->hasKeyFrameAt(nowTime));
          row->setKeyframeAnchor(propertyPtr->getKeyFrameAnchorAt(nowTime));
          row->setNavigationEnabled(true);
          if (keyframeChanged) {
            keyframeChanged(propertyName);
          }
        });

    row->setKeyframeAnchorHandler([propertyPtr, keyframeChanged, propertyName,
                                   layer, row](
                                      ArtifactCore::KeyFrame::Anchor anchor) {
      if (!propertyPtr) {
        return;
      }
      const auto beforeKeyframes = propertyPtr->getKeyFrames();
      const bool animatable = propertyPtr->isAnimatable();
      const bool isLayerProperty =
          layer && layer->getProperty(propertyName) == propertyPtr;
      const auto keyframes = propertyPtr->getKeyFrames();
      for (const auto &keyframe : keyframes) {
        propertyPtr->setKeyFrameAnchorAt(keyframe.time, anchor);
      }
      const auto afterKeyframes = propertyPtr->getKeyFrames();
      if (!afterKeyframes.empty()) {
        row->setKeyframeAnchor(anchor);
      }
      if (isLayerProperty &&
          !sameKeyframeSequence(beforeKeyframes, afterKeyframes)) {
        if (auto *mgr = UndoManager::instance()) {
          if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                  layer, propertyName, beforeKeyframes, afterKeyframes,
                  QStringLiteral("Set Keyframe Anchor"), animatable,
                  animatable))) {
            restorePropertyKeyframesShared(propertyPtr, beforeKeyframes, animatable);
            notifyLayerPropertyAnimationChanged(layer);
          }
        }
      }
      if (keyframeChanged) {
        keyframeChanged(propertyName);
      }
    });

    row->setKeyframeColorLabelHandler(
        [propertyPtr, keyframeChanged, propertyName, layer](
            ArtifactCore::KeyFrame::ColorLabel label) {
          if (!propertyPtr) {
            return;
          }
          const auto beforeKeyframes = propertyPtr->getKeyFrames();
          const bool animatable = propertyPtr->isAnimatable();
          const bool isLayerProperty =
              layer && layer->getProperty(propertyName) == propertyPtr;
          const auto keyframes = propertyPtr->getKeyFrames();
          for (const auto &keyframe : keyframes) {
            propertyPtr->setKeyFrameColorLabelAt(keyframe.time, label);
          }
          const auto afterKeyframes = propertyPtr->getKeyFrames();
          if (isLayerProperty &&
              !sameKeyframeSequence(beforeKeyframes, afterKeyframes)) {
            if (auto *mgr = UndoManager::instance()) {
              if (!mgr->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                      layer, propertyName, beforeKeyframes, afterKeyframes,
                      QStringLiteral("Set Keyframe Color Label"), animatable,
                      animatable))) {
                restorePropertyKeyframesShared(propertyPtr, beforeKeyframes, animatable);
                notifyLayerPropertyAnimationChanged(layer);
              }
            }
          }
          if (keyframeChanged) {
            keyframeChanged(propertyName);
          }
        });

    // Phase 2 automation clips: assign a reusable composition pattern to this
    // layer property, or remove all placements. Same pattern on another
    // property/layer is reuse; per-instance edits stay non-destructive.
    const bool isClipTargetProperty =
        layer && layer->getProperty(propertyName) == propertyPtr &&
        ArtifactCore::isAutomationClipEvaluatedPath(
            propertyName.toStdString());
    if (isClipTargetProperty) {
      row->setAutomationClipMenuProvider([layer]() {
        std::vector<std::pair<std::uint32_t, QString>> patterns;
        if (!layer) {
          return patterns;
        }
        const auto *composition = dynamic_cast<const ArtifactAbstractComposition *>(
            layer->compositionObject());
        if (!composition) {
          return patterns;
        }
        for (const auto &pattern : composition->automationClipPatterns()) {
          if (pattern.id == 0) {
            continue;
          }
          QString label = QString::fromStdString(pattern.name).trimmed();
          if (label.isEmpty()) {
            label = QStringLiteral("Clip %1").arg(pattern.id);
          }
          patterns.emplace_back(pattern.id, label);
        }
        return patterns;
      });
      row->setAutomationClipActionHandler(
          [layer, propertyName, keyframeChanged](std::uint32_t patternId) {
            if (!layer) {
              return;
            }
            const std::string target = propertyName.toStdString();
            const auto before = layer->automationClipInstances();
            auto after = before;
            if (patternId == 0) {
              std::erase_if(after,
                  [&target](const ArtifactCore::AutomationClipInstance &instance) {
                    return instance.targetPath == target;
                  });
            } else {
              const auto existing = std::find_if(after.begin(), after.end(),
                  [&](const ArtifactCore::AutomationClipInstance &instance) {
                    return instance.patternId == patternId &&
                           instance.targetPath == target;
                  });
              if (existing == after.end()) {
                ArtifactCore::AutomationClipInstance instance;
                instance.patternId = patternId;
                instance.targetPath = target;
                after.push_back(std::move(instance));
              } else {
                existing->enabled = true;
                existing->weight = 1.0f;
              }
            }
            if (ArtifactCore::automationClipInstancesEqual(before, after)) {
              return;
            }
            layer->setAutomationClipInstances(after);
            if (auto *mgr = UndoManager::instance()) {
              if (!mgr->push(std::make_unique<LayerAutomationClipInstancesCommand>(
                      layer, before, after,
                      QStringLiteral("Assign Automation Clip")))) {
                layer->setAutomationClipInstances(before);
                notifyLayerPropertyAnimationChanged(layer);
              }
            }
            notifyLayerPropertyAnimationChanged(layer);
            if (keyframeChanged) {
              keyframeChanged(propertyName);
            }
          });
    }

    // ナビゲーション (◀ ▶ボタン)
    row->setNavigationHandler([propertyPtr, playback, currentTimeProvider](
                                  int direction) {
      if (!playback || !propertyPtr)
        return;
      auto track = propertyPtr->getKeyFrames();
      if (track.empty())
        return;
      std::sort(track.begin(), track.end(),
                [](const auto &lhs, const auto &rhs) {
                  return lhs.time < rhs.time;
                });

      const auto nowTime = currentTimeProvider
                               ? currentTimeProvider()
                               : currentPlaybackTime(playback);
      const int64_t fps_val = std::max<int64_t>(1, nowTime.scale());
      if (direction > 0) {
        // 次のキーフレームへ
        for (const auto &kf : track) {
          if (kf.time > nowTime) {
            playback->goToFrame(
                FramePosition(static_cast<int>(kf.time.rescaledTo(fps_val))));
            break;
          }
        }
      } else {
        // 前のキーフレームへ
        for (auto it = track.rbegin(); it != track.rend(); ++it) {
          if (it->time < nowTime) {
            playback->goToFrame(
                FramePosition(static_cast<int>(it->time.rescaledTo(fps_val))));
            break;
          }
        }
      }
    });
  }

  const bool showExpressionButton = animatable;
  row->setShowExpressionButton(showExpressionButton);
  row->setProperty("expressionActive",
                   propertyPtr && propertyPtr->hasExpression());
  if (showExpressionButton) {
    const QString initialExpression = propertyPtr && propertyPtr->hasExpression()
        ? propertyPtr->getExpression()
        : (editor ? editor->value().toString() : QString{});
    row->setExpressionHandler(
        [parent, row, propertyName = property.getName(), propertyPtr, layer, keyframeChanged,
         initialExpression, currentTimeProvider, playback]() {
          if (row->isExpanded()) {
            row->setExpanded(false);
            return;
          }
          const auto nowTime = currentTimeProvider
                                   ? currentTimeProvider()
                                   : currentPlaybackTime(playback);
          launchExpressionCopilot(
              parent,
              propertyName,
              propertyPtr,
              initialExpression,
              layer,
              nowTime,
              [propertyPtr, layer, keyframeChanged, propertyName](
                  const QString &expression) {
                const QString beforeExpression = propertyPtr->getExpression();
                if (beforeExpression == expression) {
                  return;
                }
                const bool isLayerProperty =
                    layer && layer->getProperty(propertyName) == propertyPtr;
                if (isLayerProperty) {
                  if (auto *mgr = UndoManager::instance()) {
                    if (!mgr->push(std::make_unique<SetLayerPropertyExpressionCommand>(
                            layer, propertyName, beforeExpression, expression,
                            QStringLiteral("Edit Expression")))) {
                      return;
                    }
                  } else {
                    propertyPtr->setExpression(expression);
                  }
                } else {
                  propertyPtr->setExpression(expression);
                }
                if (keyframeChanged) {
                  keyframeChanged(propertyName);
                }
                if (layer) {
                  notifyLayerPropertyAnimationChanged(layer);
                }
              },
              row);
        });
    row->setExpressionReferenceDropHandler(
        [parent, propertyName = property.getName(), propertyPtr, layer,
         keyframeChanged, currentTimeProvider, playback](const QString& reference) {
          const auto nowTime = currentTimeProvider
                                   ? currentTimeProvider()
                                   : currentPlaybackTime(playback);
          launchExpressionCopilot(
              parent, propertyName, propertyPtr, reference, layer, nowTime,
              [propertyPtr, layer, keyframeChanged, propertyName](
                  const QString &expression) {
                const QString beforeExpression = propertyPtr->getExpression();
                if (beforeExpression == expression) {
                  return;
                }
                const bool isLayerProperty =
                    layer && layer->getProperty(propertyName) == propertyPtr;
                if (isLayerProperty) {
                  if (auto *mgr = UndoManager::instance()) {
                    if (!mgr->push(std::make_unique<SetLayerPropertyExpressionCommand>(
                            layer, propertyName, beforeExpression, expression,
                            QStringLiteral("Edit Expression")))) {
                      return;
                    }
                  } else {
                    propertyPtr->setExpression(expression);
                  }
                } else {
                  propertyPtr->setExpression(expression);
                }
                if (keyframeChanged) {
                  keyframeChanged(propertyName);
                }
                if (layer) {
                  notifyLayerPropertyAnimationChanged(layer);
                }
              });
        });
  }

  // Joint target pick-whip: the Timeline parent-link drag carries a layer
  // id, which the joint routed setter accepts directly (id-first, then
  // unique name). Registered outside the expression-button block because
  // the String target property is not animatable.
  if (layer && property.getName() ==
                   QStringLiteral("component.joint.targetLayer")) {
    row->setLayerReferenceDropHandler(
        [propertyPtr, layer, keyframeChanged](const QString& droppedLayerId) {
          if (droppedLayerId.isEmpty() ||
              droppedLayerId == layer->id().toString()) {
            return;
          }
          const QString before =
              propertyPtr ? propertyPtr->getValue().toString() : QString{};
          if (before == droppedLayerId) {
            return;
          }
          if (auto* mgr = UndoManager::instance()) {
            if (!mgr->push(std::make_unique<SetLayerPropertyValueCommand>(
                    layer, QStringLiteral("component.joint.targetLayer"),
                    QVariant(before), QVariant(droppedLayerId),
                    QStringLiteral("Set Joint Target Layer")))) {
              return;
            }
          } else {
            layer->setLayerPropertyValue(
                QStringLiteral("component.joint.targetLayer"),
                QVariant(droppedLayerId));
          }
          if (keyframeChanged) {
            keyframeChanged(QStringLiteral("component.joint.targetLayer"));
          }
        });
  }

  return row;
}

void alignPropertyRowLabels(
    const std::vector<ArtifactPropertyEditorRowWidget *> &rows,
    const int minimumLabelWidth = kPropertyLabelMinWidth,
    const int maximumLabelWidth = kPropertyLabelMaxWidth) {
  const float accelScale = Artifact::Accessibility::targetScale();
  const int minW = static_cast<int>(static_cast<float>(minimumLabelWidth) * accelScale + 0.5f);
  const int maxW = static_cast<int>(static_cast<float>(maximumLabelWidth) * accelScale + 0.5f);
  int labelWidth = minW;
  for (auto *row : rows) {
    if (!row || !row->label()) {
      continue;
    }
    labelWidth = std::max(labelWidth, row->label()->sizeHint().width());
  }
  labelWidth = std::clamp(labelWidth, minW, maxW);

  for (auto *row : rows) {
    if (!row || !row->label()) {
      continue;
    }
    row->label()->setMinimumWidth(labelWidth);
    row->label()->setMaximumWidth(labelWidth);
    row->label()->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    row->label()->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
  }
}

void addRowsFromProperties(
    QWidget *parent, QVBoxLayout *layout,
    const std::vector<AbstractPropertyPtr>
        &properties,
    const QString &filterText,
    const std::function<void(const QString &, const QVariant &)> &commitValue,
    const std::function<void(const QString &, const QVariant &)> &previewValue,
    const std::function<RationalTime()> &currentTimeProvider,
    const std::function<void(const QString &)> &keyframeChanged,
    const ArtifactAbstractLayerPtr &layer,
    bool *addedAny,
    const QString &registryScope = {},
    QMultiHash<QString, ArtifactPropertyEditorRowWidget *> *registry = nullptr,
    std::vector<ArtifactPropertyEditorRowWidget *> *collectedRows = nullptr,
    const std::function<void(ArtifactPropertyEditorRowWidget *,
                             const AbstractPropertyPtr &)>
        &decorateRow = {},
    const std::function<void(
        ArtifactPropertyEditorRowWidget *,
        const AbstractPropertyPtr &,
    const QVariant &)> &rowValueChanged = {},
    const std::function<void(
        const QString &, const AbstractPropertyPtr &, const QVariant &)> &beginValueEdit = {},
    const std::function<void(const QString &)> &cancelValueEdit = {},
    const QStringList &mutationLayerIds = {}) {
  for (const auto &ptr : properties) {
    if (!ptr || !propertyMatchesFilter(*ptr, filterText)) {
      continue;
    }
    if (auto *row =
            createPropertyRow(parent, ptr, commitValue, previewValue,
                              currentTimeProvider,
                              keyframeChanged, layer, registryScope,
                              rowValueChanged, beginValueEdit,
                              cancelValueEdit, mutationLayerIds)) {
      // Static help channels from property metadata. Runs before decorateRow
      // so dynamic state text (e.g. "Mixed") and per-case tooltips win.
      const auto meta = ptr->metadata();
      QString editorTooltip = meta.tooltip;
      if (ptr->getName() == QStringLiteral("image.depthMeshEnabled")) {
        editorTooltip = TranslationManager::instance().tr(
            QStringLiteral("depth_displacement.enabled_tooltip"),
            editorTooltip);
      } else if (ptr->getName() == QStringLiteral("image.depthMapPath")) {
        editorTooltip = TranslationManager::instance().tr(
            QStringLiteral("depth_displacement.depth_map_tooltip"),
            editorTooltip);
      }
      if (!editorTooltip.isEmpty()) {
        row->setEditorToolTip(editorTooltip);
      }
      if (!meta.inlineHelp.isEmpty()) {
        row->setSupplementaryText(meta.inlineHelp);
      }
      if (!meta.whatsThis.isEmpty()) {
        row->setWhatsThis(meta.whatsThis);
      }
      if (decorateRow) {
        decorateRow(row, ptr);
      }
      layout->addWidget(row);
      if (registry) {
        const QString key = registryScope.isEmpty()
                                ? ptr->getName()
                                : QStringLiteral("%1/%2")
                                      .arg(registryScope, ptr->getName());
        registry->insert(key, row);
      }
      if (collectedRows) {
        collectedRows->push_back(row);
      }
      if (addedAny) {
        *addedAny = true;
      }
    }
  }
}

std::vector<AbstractPropertyPtr>
prioritizedSummaryProperties(
    const std::vector<AbstractPropertyPtr>
        &properties,
    const std::unordered_set<std::string> &preferredKeys,
    const std::size_t maxCount) {
  std::vector<AbstractPropertyPtr> preferred;
  std::vector<AbstractPropertyPtr> fallback;
  preferred.reserve(properties.size());
  fallback.reserve(properties.size());

  for (const auto &property : properties) {
    if (!property) {
      continue;
    }
    const auto key = property->getName().toStdString();
    if (preferredKeys.contains(key)) {
      preferred.push_back(property);
    } else {
      fallback.push_back(property);
    }
  }

  preferred.insert(preferred.end(), fallback.begin(), fallback.end());
  if (preferred.size() > maxCount) {
    preferred.resize(maxCount);
  }
  return preferred;
}



} // namespace detail
} // namespace Artifact
