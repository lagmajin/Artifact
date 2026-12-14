module;
#include <wobjectdefs.h>
#include <QObject>
#include <QString>

export module Artifact.Tool.Manager;


export namespace Artifact {

 enum class ToolType {
  Selection,
  Hand,
  Zoom,
  Rotation,
  AnchorPoint,
  Pen,
  Text,
  Shape,
  Rectangle,
  Ellipse,
  Move,
  Scale,
  // Advanced Trimming Tools
  Ripple,
  Rolling,
  Slip,
  Slide,
  // Deformation / Utility Tools
  MotionSketch,
  Puppet,
  ScrubPreview,
  // 2D Tracking
  TrackPoint,
  Brush,
  RotoBrush,
  Clone,
  Eraser,
  // 2D rig editing
  RigSelect,
  RigWeight,
  Fill,
  // Viewport camera manipulation (appended at end to keep existing values stable)
  Camera
 };

 class ArtifactToolManager : public QObject {
   W_OBJECT(ArtifactToolManager)
 private:
  class Impl;
  Impl* impl_;
 public:
  explicit ArtifactToolManager(QObject* parent = nullptr);
  ~ArtifactToolManager();

  void setActiveTool(ToolType type);
  ToolType activeTool() const;
  QString toolName(ToolType type) const;
 };

 struct ToolChangedEvent {
  ToolType toolType;
 };

}

W_REGISTER_ARGTYPE(Artifact::ToolType)
