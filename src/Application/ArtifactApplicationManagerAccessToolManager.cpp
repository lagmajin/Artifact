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

void* createApplicationToolManager()
{
  return new ArtifactToolManager();
}

void destroyApplicationToolManager(void* object)
{
  delete static_cast<ArtifactToolManager*>(object);
}
}
