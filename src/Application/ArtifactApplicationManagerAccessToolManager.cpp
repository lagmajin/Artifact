module;
#include "../../include/Application/ArtifactPuppetToolAccess.hpp"

module Artifact.Application.Manager.Access;

import Artifact.Application.Manager;
import Artifact.Tool.Manager;
import Artifact.Tool.PuppetTool;
import Artifact.Layer.Abstract;

namespace Artifact
{
void* applicationManagerOpaque()
{
  return ArtifactApplicationManager::instance();
}

void* applicationToolManagerOpaque()
{
  auto* application = ArtifactApplicationManager::instance();
  return application ? application->toolManager() : nullptr;
}

void* applicationPuppetToolOpaque()
{
  return ArtifactApplicationManager::instance()->puppetTool();
}

void* applicationBrushToolOpaque()
{
  return ArtifactApplicationManager::instance()->brushTool();
}

void* applicationMotionSketchToolOpaque()
{
  return ArtifactApplicationManager::instance()->motionSketchTool();
}
}

extern "C++" bool Artifact::applicationPuppetToolAvailable()
{
  return Artifact::applicationPuppetToolOpaque() != nullptr;
}

extern "C++" int Artifact::applicationPuppetToolModeForLayer(void* layer)
{
  auto* tool = static_cast<ArtifactPuppetTool*>(
      Artifact::applicationPuppetToolOpaque());
  auto* abstractLayer = static_cast<ArtifactAbstractLayer*>(layer);
  return tool && abstractLayer
             ? static_cast<int>(tool->deformation2DMode(abstractLayer->id()))
             : 0;
}

extern "C++" bool Artifact::applicationPuppetSetModeForLayer(
    void* layer, bool gridMode, int columns, int rows)
{
  auto* tool = static_cast<ArtifactPuppetTool*>(
      Artifact::applicationPuppetToolOpaque());
  auto* abstractLayer = static_cast<ArtifactAbstractLayer*>(layer);
  if (!tool || !abstractLayer) return false;
  const auto mode = gridMode ? Deformation2DMode::Grid : Deformation2DMode::Pins;
  return tool->setDeformation2DMode(abstractLayer->id(), mode, columns, rows);
}

extern "C++" bool Artifact::applicationPuppetRestoreLayerData(
    void* layer, const QJsonObject& state)
{
  auto* tool = static_cast<ArtifactPuppetTool*>(
      Artifact::applicationPuppetToolOpaque());
  auto* abstractLayer = static_cast<ArtifactAbstractLayer*>(layer);
  return tool && abstractLayer &&
         tool->restoreLayerData(abstractLayer->id(), state, abstractLayer);
}

extern "C++" bool Artifact::applicationPuppetProportionalEditingEnabled()
{
  auto* tool = static_cast<ArtifactPuppetTool*>(
      Artifact::applicationPuppetToolOpaque());
  return tool && tool->isProportionalEditingEnabled();
}

extern "C++" void Artifact::applicationPuppetSetProportionalEditingEnabled(
    bool enabled)
{
  if (auto* tool = static_cast<ArtifactPuppetTool*>(
          Artifact::applicationPuppetToolOpaque()))
    tool->setProportionalEditingEnabled(enabled);
}

extern "C++" float Artifact::applicationPuppetProportionalEditRadius()
{
  auto* tool = static_cast<ArtifactPuppetTool*>(
      Artifact::applicationPuppetToolOpaque());
  return tool ? tool->proportionalEditRadius() : 120.0f;
}

extern "C++" void Artifact::applicationPuppetSetProportionalEditRadius(
    float radius)
{
  if (auto* tool = static_cast<ArtifactPuppetTool*>(
          Artifact::applicationPuppetToolOpaque()))
    tool->setProportionalEditRadius(radius);
}

namespace Artifact
{
void* createApplicationToolManager()
{
  return new ArtifactToolManager();
}

void destroyApplicationToolManager(void* object)
{
  delete static_cast<ArtifactToolManager*>(object);
}
}
