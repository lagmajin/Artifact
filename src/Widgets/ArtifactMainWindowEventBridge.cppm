module;
#include "../../include/Widgets/ArtifactMainWindowEventAccess.hpp"
#include "../../include/Widgets/ArtifactToolOptionsBarOpaqueAccess.hpp"
#include "../../include/Widgets/ArtifactToolServiceOpaqueAccess.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

export module Artifact.MainWindow.EventBridge;

import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Workspace.Types;
import Artifact.Layer.Abstract;
import Artifact.Layer.Shape;
import Artifact.Layer.Text;
import Artifact.Service.Application;
import Artifact.Tool.Service;
import Tool;
import Artifact.Tool.Manager;
import Artifact.Composition.Access;
import Text.Style;
import Utils.String.UniString;

namespace {

template <typename Event>
void* subscribeWindowEvent(
    const Artifact::ArtifactMainWindowEventCallback& callback) {
  using Subscription = ArtifactCore::EventBus::Subscription;
  return new Subscription(ArtifactCore::globalEventBus().subscribe<Event>(
      [callback](const Event& event) { callback(&event); }));
}

} // namespace

extern "C++" void* Artifact::applicationSubscribeWorkspaceModeEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<WorkspaceModeChangedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeToolChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<ToolChangedEvent>(callback);
}

extern "C++" int Artifact::applicationToolChangedDiagnosticForWindow(
    const void* event) {
  if (!event) {
    return 0;
  }
  switch (static_cast<const ToolChangedEvent*>(event)->toolType) {
  case ToolType::Move:
    return 1;
  case ToolType::Rotation:
    return 2;
  case ToolType::Scale:
    return 3;
  default:
    return 0;
  }
}

extern "C++" bool Artifact::applicationSetToolServiceStateForWindow(
    int editMode, int toolType) {
  auto* application = Artifact::ApplicationService::instance();
  auto* service = application ? application->toolService() : nullptr;
  if (!service) {
    return false;
  }
  service->setEditMode(static_cast<Artifact::EditMode>(editMode));
  service->setActiveTool(static_cast<Artifact::ToolType>(toolType));
  return true;
}

extern "C++" int Artifact::applicationActiveToolTypeForWindow() {
  auto* application = Artifact::ApplicationService::instance();
  auto* service = application ? application->toolService() : nullptr;
  return service ? static_cast<int>(service->activeTool()) : -1;
}

extern "C++" void* Artifact::applicationSubscribeToolOptionChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<ToolOptionChangedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeLayerSelectionChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<LayerSelectionChangedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeLayerChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<LayerChangedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeOpenRecentProjectEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<OpenRecentProjectRequestedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeCreateCompositionEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<CreateCompositionRequestedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeImportAssetsEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<ImportAssetsRequestedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeOpenProjectEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<OpenProjectRequestedEvent>(callback);
}

extern "C++" void* Artifact::applicationSubscribeProjectChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback) {
  return subscribeWindowEvent<ProjectChangedEvent>(callback);
}

extern "C++" void Artifact::applicationDestroyEventSubscriptionForWindow(
    void* subscription) {
  delete static_cast<ArtifactCore::EventBus::Subscription*>(subscription);
}

extern "C++" void Artifact::applicationPublishLayerChangedEventForWindow(
    const void* event) {
  if (event) {
    ArtifactCore::globalEventBus().publish(
        *static_cast<const LayerChangedEvent*>(event));
  }
}

extern "C++" void Artifact::applicationSyncTextToolOptionsForWindow(
    QWidget* toolOptionsBar, void* layer) {
  if (!toolOptionsBar) {
    return;
  }
  auto* textLayer = dynamic_cast<ArtifactTextLayer*>(
      static_cast<ArtifactAbstractLayer*>(layer));
  if (!textLayer) {
    applicationToolOptionsClearTextForWindow(toolOptionsBar);
    return;
  }
  applicationToolOptionsSetTextForWindow(
      toolOptionsBar, textLayer->fontFamily().toQString(),
      static_cast<int>(std::max(1.0, static_cast<double>(textLayer->fontSize()))),
      textLayer->isBold(), textLayer->isItalic(), textLayer->isUnderline(),
      static_cast<int>(textLayer->horizontalAlignment()),
      static_cast<int>(textLayer->verticalAlignment()),
      static_cast<int>(textLayer->wrapMode()),
      static_cast<int>(textLayer->layoutMode()), true);
}

extern "C++" void Artifact::applicationSyncShapeToolOptionsForWindow(
    QWidget* toolOptionsBar, void* layer) {
  if (!toolOptionsBar) {
    return;
  }
  auto* shapeLayer = dynamic_cast<ArtifactShapeLayer*>(
      static_cast<ArtifactAbstractLayer*>(layer));
  if (!shapeLayer) {
    applicationToolOptionsClearShapeForWindow(toolOptionsBar);
    return;
  }

  QSettings shapeSettings;
  shapeSettings.setValue(QStringLiteral("shape/createType"),
                         static_cast<int>(shapeLayer->shapeType()));

  QStringList dashParts;
  for (const float value : shapeLayer->dashPattern()) {
    dashParts << QString::number(static_cast<double>(value), 'f', 1);
  }
  applicationToolOptionsSetShapeForWindow(
      toolOptionsBar, static_cast<int>(shapeLayer->shapeType()),
      std::max(1, shapeLayer->shapeWidth()),
      std::max(1, shapeLayer->shapeHeight()), shapeLayer->fillEnabled(),
      shapeLayer->strokeEnabled(),
      static_cast<int>(std::lround(std::max(0.0f, shapeLayer->strokeWidth()))),
      static_cast<int>(shapeLayer->strokeCap()),
      static_cast<int>(shapeLayer->strokeJoin()),
      static_cast<int>(shapeLayer->strokeAlign()),
      dashParts.join(QStringLiteral(",")),
      static_cast<int>(std::lround(std::max(0.0f, shapeLayer->cornerRadius()))),
      std::max(3, shapeLayer->starPoints()),
      std::clamp(static_cast<int>(
                     std::lround(shapeLayer->starInnerRadius() * 100.0f)),
                 0, 100),
      std::max(3, shapeLayer->polygonSides()), true);
}

extern "C++" bool Artifact::applicationApplyLayerToolOptionForWindow(
    const void* opaqueEvent, void* opaqueLayer) {
  if (!opaqueEvent) {
    return false;
  }
  const auto& event = *static_cast<const ToolOptionChangedEvent*>(opaqueEvent);
  const QString& toolName = event.toolName;
  const QString& optionName = event.optionName;
  const QVariant& value = event.value;

  if (toolName == QStringLiteral("シェイプ") &&
      optionName == QStringLiteral("shapeType")) {
    QSettings shapeSettings;
    shapeSettings.setValue(QStringLiteral("shape/createType"), value.toInt());
  }

  auto* layer = static_cast<ArtifactAbstractLayer*>(opaqueLayer);
  if (toolName == QStringLiteral("テキスト")) {
    auto* textLayer = dynamic_cast<ArtifactTextLayer*>(layer);
    if (!textLayer) {
      return true;
    }

    bool changed = false;
    if (optionName == QStringLiteral("font")) {
      const QString family = value.toString().trimmed();
      if (!family.isEmpty() && textLayer->fontFamily().toQString() != family) {
        textLayer->setFontFamily(ArtifactCore::UniString::fromQString(family));
        changed = true;
      }
    } else if (optionName == QStringLiteral("fontSize")) {
      const float fontSize = std::max(1.0, static_cast<double>(value.toFloat()));
      if (std::abs(textLayer->fontSize() - fontSize) > 0.001f) {
        textLayer->setFontSize(fontSize);
        changed = true;
      }
    } else if (optionName == QStringLiteral("bold")) {
      const bool enabled = value.toBool();
      if (textLayer->isBold() != enabled) {
        textLayer->setBold(enabled);
        changed = true;
      }
    } else if (optionName == QStringLiteral("italic")) {
      const bool enabled = value.toBool();
      if (textLayer->isItalic() != enabled) {
        textLayer->setItalic(enabled);
        changed = true;
      }
    } else if (optionName == QStringLiteral("underline")) {
      const bool enabled = value.toBool();
      if (textLayer->isUnderline() != enabled) {
        textLayer->setUnderline(enabled);
        changed = true;
      }
    } else if (optionName == QStringLiteral("horizontalAlignment")) {
      const auto alignment =
          static_cast<ArtifactCore::TextHorizontalAlignment>(value.toInt());
      if (textLayer->horizontalAlignment() != alignment) {
        textLayer->setHorizontalAlignment(alignment);
        changed = true;
      }
    } else if (optionName == QStringLiteral("verticalAlignment")) {
      const auto alignment =
          static_cast<ArtifactCore::TextVerticalAlignment>(value.toInt());
      if (textLayer->verticalAlignment() != alignment) {
        textLayer->setVerticalAlignment(alignment);
        changed = true;
      }
    } else if (optionName == QStringLiteral("wrapMode")) {
      const auto wrapMode = static_cast<ArtifactCore::TextWrapMode>(value.toInt());
      if (textLayer->wrapMode() != wrapMode) {
        textLayer->setWrapMode(wrapMode);
        changed = true;
      }
    } else if (optionName == QStringLiteral("layoutMode")) {
      const auto layoutMode = static_cast<TextLayoutMode>(value.toInt());
      if (textLayer->layoutMode() != layoutMode) {
        textLayer->setLayoutMode(layoutMode);
        changed = true;
      }
    }
    if (!changed) {
      return true;
    }

    textLayer->setDirty(LayerDirtyFlag::Property);
    textLayer->addDirtyReason(LayerDirtyReason::UserEdit);
    textLayer->changed();
    if (auto* composition = static_cast<ArtifactAbstractCompositionAccess*>(
            textLayer->composition())) {
      const LayerChangedEvent changedEvent{
          composition->id().toString(), textLayer->id().toString(),
          LayerChangedEvent::ChangeType::Modified};
      applicationPublishLayerChangedEventForWindow(&changedEvent);
    }
    return true;
  }

  if (toolName != QStringLiteral("シェイプ")) {
    return false;
  }
  auto* shapeLayer = dynamic_cast<ArtifactShapeLayer*>(layer);
  if (!shapeLayer) {
    return true;
  }

  bool changed = false;
  if (optionName == QStringLiteral("shapeType")) {
    const auto shapeType = static_cast<Artifact::ShapeType>(value.toInt());
    if (shapeLayer->shapeType() != shapeType) {
      shapeLayer->setShapeType(shapeType);
      changed = true;
    }
  } else if (optionName == QStringLiteral("shapeWidth")) {
    const int width = std::max(1, value.toInt());
    if (shapeLayer->shapeWidth() != width) {
      shapeLayer->setSize(width, shapeLayer->shapeHeight());
      changed = true;
    }
  } else if (optionName == QStringLiteral("shapeHeight")) {
    const int height = std::max(1, value.toInt());
    if (shapeLayer->shapeHeight() != height) {
      shapeLayer->setSize(shapeLayer->shapeWidth(), height);
      changed = true;
    }
  } else if (optionName == QStringLiteral("fillEnabled")) {
    const bool enabled = value.toBool();
    if (shapeLayer->fillEnabled() != enabled) {
      shapeLayer->setFillEnabled(enabled);
      changed = true;
    }
  } else if (optionName == QStringLiteral("strokeEnabled")) {
    const bool enabled = value.toBool();
    if (shapeLayer->strokeEnabled() != enabled) {
      shapeLayer->setStrokeEnabled(enabled);
      changed = true;
    }
  } else if (optionName == QStringLiteral("strokeWidth")) {
    const float strokeWidth = std::max(0.0f, value.toFloat());
    if (std::abs(shapeLayer->strokeWidth() - strokeWidth) > 0.001f) {
      shapeLayer->setStrokeWidth(strokeWidth);
      changed = true;
    }
  } else if (optionName == QStringLiteral("strokeCap")) {
    const auto cap = static_cast<Artifact::StrokeCap>(value.toInt());
    if (shapeLayer->strokeCap() != cap) {
      shapeLayer->setStrokeCap(cap);
      changed = true;
    }
  } else if (optionName == QStringLiteral("strokeJoin")) {
    const auto join = static_cast<Artifact::StrokeJoin>(value.toInt());
    if (shapeLayer->strokeJoin() != join) {
      shapeLayer->setStrokeJoin(join);
      changed = true;
    }
  } else if (optionName == QStringLiteral("strokeAlign")) {
    const auto align = static_cast<Artifact::StrokeAlign>(value.toInt());
    if (shapeLayer->strokeAlign() != align) {
      shapeLayer->setStrokeAlign(align);
      changed = true;
    }
  } else if (optionName == QStringLiteral("dashPattern")) {
    const QString text = value.toString();
    std::vector<float> pattern;
    const auto parts = text.split(QStringLiteral(","), Qt::SkipEmptyParts);
    for (const auto& part : parts) {
      bool ok = false;
      const float patternValue = part.trimmed().toFloat(&ok);
      if (ok && patternValue > 0.0f) {
        pattern.push_back(patternValue);
      }
    }
    shapeLayer->setDashPattern(pattern);
    changed = true;
  } else if (optionName == QStringLiteral("shapePrimary")) {
    switch (shapeLayer->shapeType()) {
    case Artifact::ShapeType::Rect:
    case Artifact::ShapeType::Square:
    case Artifact::ShapeType::Diamond: {
      const float radius = std::max(0.0f, value.toFloat());
      if (std::abs(shapeLayer->cornerRadius() - radius) > 0.001f) {
        shapeLayer->setCornerRadius(radius);
        changed = true;
      }
      break;
    }
    case Artifact::ShapeType::Star: {
      const int points = std::max(3, value.toInt());
      if (shapeLayer->starPoints() != points) {
        shapeLayer->setStarPoints(points);
        changed = true;
      }
      break;
    }
    case Artifact::ShapeType::Polygon: {
      const int sides = std::max(3, value.toInt());
      if (shapeLayer->polygonSides() != sides) {
        shapeLayer->setPolygonSides(sides);
        changed = true;
      }
      break;
    }
    case Artifact::ShapeType::Gear: {
      const int teeth = std::clamp(value.toInt(), 3, 64);
      if (shapeLayer->polygonSides() != teeth) {
        shapeLayer->setPolygonSides(teeth);
        changed = true;
      }
      break;
    }
    default:
      break;
    }
  } else if (optionName == QStringLiteral("shapeSecondary") &&
             (shapeLayer->shapeType() == Artifact::ShapeType::Star ||
              shapeLayer->shapeType() == Artifact::ShapeType::Arrow ||
              shapeLayer->shapeType() == Artifact::ShapeType::Heart ||
              shapeLayer->shapeType() == Artifact::ShapeType::Gear ||
              shapeLayer->shapeType() == Artifact::ShapeType::Cross)) {
    const float innerRadius = std::clamp(value.toFloat() / 100.0f, 0.0f, 1.0f);
    if (std::abs(shapeLayer->starInnerRadius() - innerRadius) > 0.001f) {
      shapeLayer->setStarInnerRadius(innerRadius);
      changed = true;
    }
  }

  if (changed) {
    shapeLayer->setDirty(LayerDirtyFlag::Property);
    shapeLayer->addDirtyReason(LayerDirtyReason::UserEdit);
    if (auto* composition = static_cast<ArtifactAbstractCompositionAccess*>(
            shapeLayer->composition())) {
      const LayerChangedEvent changedEvent{
          composition->id().toString(), shapeLayer->id().toString(),
          LayerChangedEvent::ChangeType::Modified};
      applicationPublishLayerChangedEventForWindow(&changedEvent);
    }
  }
  return true;
}
