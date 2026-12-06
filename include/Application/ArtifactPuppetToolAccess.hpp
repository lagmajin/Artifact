#pragma once

#include <QJsonObject>

namespace Artifact {

bool applicationPuppetToolAvailable();
int applicationPuppetToolModeForLayer(void* layer);
bool applicationPuppetSetModeForLayer(void* layer, bool gridMode, int columns,
                                       int rows);
bool applicationPuppetRestoreLayerData(void* layer,
                                       const QJsonObject& state);
bool applicationPuppetProportionalEditingEnabled();
void applicationPuppetSetProportionalEditingEnabled(bool enabled);
float applicationPuppetProportionalEditRadius();
void applicationPuppetSetProportionalEditRadius(float radius);

} // namespace Artifact
