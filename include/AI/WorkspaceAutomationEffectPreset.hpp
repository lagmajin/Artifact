#pragma once

#include <QString>

namespace Artifact::WorkspaceAutomationEffectPreset {

bool loadLayerEffectPreset(const QString& layerId, const QString& effectId,
                           const QString& filePath, QString& effectName);

} // namespace Artifact::WorkspaceAutomationEffectPreset
