#pragma once

#include <QString>
#include <QVariant>

namespace Artifact {

void applicationApplyBrushOption(void* tool, const QString& optionName,
                                 const QVariant& value, bool cloneTool);
void applicationRestoreBrushSettings(void* tool);

void applicationSetMotionSketchSmoothing(void* tool, float factor);
void applicationSetMotionSketchSampleRate(void* tool, float framesPerSecond);
void applicationSetMotionSketchShowWireframe(void* tool, bool enabled);
void applicationRestoreMotionSketchSettings(void* tool);

} // namespace Artifact
