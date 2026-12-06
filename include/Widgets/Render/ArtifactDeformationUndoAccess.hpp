#pragma once

#include <QJsonObject>
#include <QString>

namespace Artifact {

bool pushCompositionDeformationUndo(void* undo, const void* layer, const QJsonObject& before,
                                    const QJsonObject& after, const QString& label, void* tool);

} // namespace Artifact
