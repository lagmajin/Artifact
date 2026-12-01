module;
#include <functional>
#include <memory>
export module Artifact.Effects.Manager;




import Utils.Id;
import Utils.String.UniString;

import Artifact.Effect.Abstract;

export namespace Artifact
{
 using namespace ArtifactCore;

 using Creator = std::function<std::unique_ptr<ArtifactAbstractEffect>()>;

 class ArtifactGlobalEffectManager{
 private:
  class Impl;
  Impl* impl_;
 public:
  ArtifactGlobalEffectManager();
  ~ArtifactGlobalEffectManager();
  void loadPlugin() noexcept;
  void unloadAllPlugins() noexcept;
  std::unique_ptr<ArtifactAbstractEffect> factoryByID(const EffectID& id);
   
  static ArtifactGlobalEffectManager* effectManager();
 };





};
