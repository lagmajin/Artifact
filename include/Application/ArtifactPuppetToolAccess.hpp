#pragma once

#include <QJsonObject>

namespace Artifact {

int applicationPuppetToolModeForLayer(void* tool, void* layer);
bool applicationPuppetSetModeForLayer(void* tool, void* layer, bool gridMode,
                                       int columns, int rows);
bool applicationPuppetRestoreLayerData(void* tool, void* layer,
                                       const QJsonObject& state);
bool applicationPuppetProportionalEditingEnabled(void* tool);
void applicationPuppetSetProportionalEditingEnabled(void* tool, bool enabled);
float applicationPuppetProportionalEditRadius(void* tool);
void applicationPuppetSetProportionalEditRadius(void* tool, float radius);

} // namespace Artifact
