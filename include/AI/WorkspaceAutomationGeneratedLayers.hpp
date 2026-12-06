#pragma once

#include <QString>
#include <QVariant>

namespace Artifact::WorkspaceAutomationGeneratedLayers {

QVariant createSolidLayer(const QString& compositionId, const QString& name,
                          const QString& colorHex, int width, int height);
QVariant createNoiseLayer(const QString& compositionId, const QString& name,
                          int width, int height, int seed, const QString& kind);

} // namespace Artifact::WorkspaceAutomationGeneratedLayers
