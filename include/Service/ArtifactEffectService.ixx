module;
#include <utility>
#include <memory>
#include <vector>

#include <wobjectdefs.h>
#include <QObject>
#include <wobjectimpl.h>
#include <QString>
#include <QStringList>
#include <QVariant>
export module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Artifact.Effects.Manager;
import Utils.Id;
import Audio.Modulation.Router;

W_REGISTER_ARGTYPE(ArtifactCore::LayerID)

namespace Artifact::EffectFactoryDetail {
  std::unique_ptr<ArtifactAbstractEffect> createColorBase(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createColorTone(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createKeying(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createLayerStyle(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createTemporal(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createMotion(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createGlow(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createTransform(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createCreative(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createBuiltinSpecial(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createRasterizer(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createDistortion(const QString& effectId);
  std::unique_ptr<ArtifactAbstractEffect> createAdvanced(const QString& effectId);
}

export namespace Artifact
{
 using namespace ArtifactCore;

 struct EffectServiceResult {
  bool success = false;
  QString message;
  QString effectId;

  static EffectServiceResult ok(const QString& id) { return {true, {}, id}; }
  static EffectServiceResult fail(const QString& msg) { return {false, msg, {}}; }
 };

 struct EffectInfo {
  EffectID id;
  QString displayName;
 };

 class ArtifactEffectService : public QObject
 {
  W_OBJECT(ArtifactEffectService)
 private:
  class Impl;
  Impl* impl_;
 public:
  explicit ArtifactEffectService(QObject* parent = nullptr);
  ~ArtifactEffectService();
  static ArtifactEffectService* instance();

  ArtifactEffectService(const ArtifactEffectService&) = delete;
  ArtifactEffectService& operator=(const ArtifactEffectService&) = delete;

  // Effect factory
  std::unique_ptr<ArtifactAbstractEffect> createEffect(const EffectID& id) const;
  std::vector<EffectInfo> availableEffects() const;
  QStringList availableEffectNames() const;

  // Layer effect operations (delegates to ProjectService)
  EffectServiceResult addEffectToLayer(const LayerID& layerId, const EffectID& effectId);
  EffectServiceResult removeEffectFromLayer(const LayerID& layerId, const QString& effectId);
  EffectServiceResult setEffectEnabled(const LayerID& layerId, const QString& effectId, bool enabled);
  EffectServiceResult moveEffect(const LayerID& layerId, const QString& effectId, int direction);
  EffectServiceResult duplicateEffect(const LayerID& layerId, const QString& effectId);
  EffectServiceResult addEffectToCurrentComposition(const EffectID& effectId);
  EffectServiceResult removeEffectFromCurrentComposition(const QString& effectId);
  EffectServiceResult setCompositionEffectEnabled(const QString& effectId, bool enabled);
  EffectServiceResult moveCompositionEffect(const QString& effectId, int direction);

  // Property operations
  EffectServiceResult setEffectProperty(const LayerID& layerId, const QString& effectId,
   const QString& propertyName, const QVariant& value);
  EffectServiceResult setCompositionEffectProperty(const QString& effectId,
   const QString& propertyName, const QVariant& value);
  EffectServiceResult setEffectModulationSnapshot(
   const LayerID& layerId, const QString& effectId,
   const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& snapshot);
  EffectServiceResult setCompositionEffectModulationSnapshot(
   const QString& effectId,
   const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& snapshot);

  // Preset operations
  bool saveEffectPreset(const ArtifactAbstractEffectPtr& effect, const QString& filePath) const;
  bool loadEffectPreset(ArtifactAbstractEffectPtr& effect, const QString& filePath) const;

 };

};
