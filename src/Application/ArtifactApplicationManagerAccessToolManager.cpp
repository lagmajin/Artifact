module;
#include "../../include/Application/ArtifactApplicationManagerOpaqueAccess.hpp"

module Artifact.Application.Manager.Access;

import Artifact.Application.Manager;
import Artifact.Tool.Manager;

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

extern "C++" void* Artifact::applicationToolManagerOpaqueForWindow()
{
  return Artifact::applicationToolManagerOpaque();
}

extern "C++" void* Artifact::applicationPuppetToolOpaqueForWindow()
{
  return Artifact::applicationPuppetToolOpaque();
}

extern "C++" void* Artifact::applicationBrushToolOpaqueForWindow()
{
  return Artifact::applicationBrushToolOpaque();
}

extern "C++" void* Artifact::applicationMotionSketchToolOpaqueForWindow()
{
  return Artifact::applicationMotionSketchToolOpaque();
}

extern "C++" bool Artifact::applicationPuppetToolActiveForWindow()
{
  auto* application = ArtifactApplicationManager::instance();
  auto* toolManager = application ? application->toolManager() : nullptr;
  return toolManager && toolManager->activeTool() == ToolType::Puppet;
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
