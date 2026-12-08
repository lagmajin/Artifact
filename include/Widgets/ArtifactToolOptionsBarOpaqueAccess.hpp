#pragma once

#include <QString>
#include <QWidget>

namespace Artifact {

QWidget* applicationCreateToolOptionsBarForWindow(QWidget* parent);
void applicationToolOptionsClearTextForWindow(QWidget* toolOptionsBar);
void applicationToolOptionsSetTextForWindow(
    QWidget* toolOptionsBar, const QString& fontFamily, int fontSize,
    bool bold, bool italic, bool underline, int horizontalAlignment,
    int verticalAlignment, int wrapMode, int layoutMode, bool enabled = true);
void applicationToolOptionsClearShapeForWindow(QWidget* toolOptionsBar);
void applicationToolOptionsSetShapeForWindow(
    QWidget* toolOptionsBar, int shapeType, int width, int height,
    bool fillEnabled, bool strokeEnabled, int strokeWidth, int strokeCap,
    int strokeJoin, int strokeAlign, const QString& dashPattern,
    int cornerRadius, int starPoints, int starInnerRadiusPercent,
    int polygonSides, bool enabled = true);
void applicationToolOptionsSetPuppetForWindow(
    QWidget* toolOptionsBar, int mode, int columns, int rows,
    bool enabled = true, bool deformerEnabled = true,
    bool proportionalEnabled = false, double proportionalRadius = 120.0);
void applicationToolOptionsSyncBrushForWindow(QWidget* toolOptionsBar);
void applicationToolOptionsSyncMotionSketchForWindow(QWidget* toolOptionsBar);

} // namespace Artifact
