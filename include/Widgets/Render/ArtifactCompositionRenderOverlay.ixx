module;

#include <algorithm>
#include <cmath>
#include <vector>

#include <QApplication>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QMatrix4x4>
#include <QSize>
#include <QVector>
#include <vector>

export module Artifact.Widgets.CompositionRenderOverlay;

import Artifact.Render.IRenderer;
import Color.Float;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Frame.Position;
import Artifact.Widgets.PieMenu;

export namespace Artifact {

void drawVisualDensityOverlay(ArtifactIRenderer *renderer,
                              const ArtifactCompositionPtr &comp,
                              const ArtifactAbstractLayerPtr &selectedLayer,
                              const ArtifactCore::FramePosition &currentFrame);

void drawCompositionRegionOverlay(ArtifactIRenderer *renderer,
                                  const ArtifactCompositionPtr &comp);
void drawNavigationCrossOverlay(ArtifactIRenderer *renderer,
                                const ArtifactCompositionPtr &comp);

void drawAnchorCenterOverlay(ArtifactIRenderer *renderer,
                             const ArtifactAbstractLayerPtr &layer,
                             const QMatrix4x4 *cameraView = nullptr,
                             const QMatrix4x4 *cameraProj = nullptr);

void drawSelectionOverlay(ArtifactIRenderer *renderer,
                          const ArtifactAbstractLayerPtr &layer,
                          const QMatrix4x4 *cameraView = nullptr,
                          const QMatrix4x4 *cameraProj = nullptr,
                          bool includeShapeContour = true,
                          bool contourOnly = false);

// F1 (Phase D-1): shape vertex/tangent/segment emphasis drawn on top of
// drawSelectionOverlay for the selected shape layer. Thin DTO; the caller
// (RenderController) owns hit-testing and selection state.
struct ShapeVertexOverlayState {
  int hoveredVertex = -1;     // customPathVertices index, -1 = none
  int hoveredTangent = 0;     // 0 = none, 1 = in, 2 = out
  int draggingVertex = -1;
  int draggingTangent = 0;
  int hoveredSegment = -1;    // segment start index, -1 = none
  bool showSegmentInsert = false; // Shift held and segment hovered
  std::vector<int> selectedVertices; // F4 multi-selection, empty = none
  int hoveredParam = 0;       // F2: 0 = none, 1 = cornerRadius, 2 = starInner
  int draggingParam = 0;      // F2: active parameter drag, same encoding
  int hoveredOp = -1;         // F5: operator index under cursor, -1 = none
  int hoveredOpField = 0;     // F5: 1=trimStart 2=trimEnd 3=trimOffset 4=primary
  int draggingOp = -1;        // F5: active operator drag target
  int draggingOpField = 0;    // F5: same encoding as hoveredOpField
};

void drawShapeVertexOverlay(ArtifactIRenderer *renderer,
                            const ArtifactAbstractLayerPtr &layer,
                            const ShapeVertexOverlayState &state);

// Joint anchor handles for the selected layer: owner anchor on the owner
// layer and target anchor on the resolved target layer (nullptr = owner
// only). Anchor offsets are read from the owner's component.joint.* state.
struct JointAnchorOverlayState {
  int hovered = 0;   // 0 = none, 1 = owner, 2 = target
  int dragging = 0;  // same encoding
};

void drawJointAnchorOverlay(ArtifactIRenderer *renderer,
                            const ArtifactAbstractLayerPtr &ownerLayer,
                            const ArtifactAbstractLayerPtr &targetLayer,
                            const JointAnchorOverlayState &state);

// Read-only DTO for the selected Box/Circle collider modal overlay. Geometry
// stays layer-local so the renderer follows the authored parent transform.
struct ColliderEditOverlayState {
  int shape = 0;
  QRectF sourceBounds;
  QPointF offset;
  float width = 0.0f;
  float height = 0.0f;
  float radius = 0.0f;
  QString readout;
  int hoveredHandle = 0;
  int draggingHandle = 0;
};

void drawColliderEditOverlay(ArtifactIRenderer *renderer,
                             const ArtifactAbstractLayerPtr &layer,
                             const ColliderEditOverlayState &state);

enum class SelectionFrameHandle : int {
  None,
  TopLeft,
  TopRight,
  BottomLeft,
  BottomRight,
  Top,
  Bottom,
  Left,
  Right
};

struct SelectionFrameHandleFeedback {
  SelectionFrameHandle hovered = SelectionFrameHandle::None;
  SelectionFrameHandle active = SelectionFrameHandle::None;
  bool dragging = false;
};

void drawSelectionFrameOverlay(ArtifactIRenderer *renderer,
                               const ArtifactAbstractLayerPtr &layer,
                               const FloatColor &color,
                               float thickness,
                               const QMatrix4x4 *cameraView = nullptr,
                               const QMatrix4x4 *cameraProj = nullptr,
                               bool showScaleHandles = true,
                               bool showRotationHandle = true,
                               float projectedHandleSize = 0.0f,
                               SelectionFrameHandleFeedback feedback = {});

void draw3DSelectionWireframeOverlay(ArtifactIRenderer *renderer,
                                     const ArtifactAbstractLayerPtr &layer,
                                     const QMatrix4x4 *cameraView,
                                     const QMatrix4x4 *cameraProj);

void draw3DSelectionBoundsOverlay(ArtifactIRenderer *renderer,
                                  const ArtifactAbstractLayerPtr &layer,
                                  const QMatrix4x4 *cameraView,
                                  const QMatrix4x4 *cameraProj);

void drawTrackerPinOverlay(ArtifactIRenderer *renderer,
                          float x,
                          float y,
                          float size,
                          const FloatColor &fillColor,
                          const FloatColor &accentColor,
                          bool selected = false,
                          const QString &label = QString(),
                          float opacity = 1.0f);

void drawCameraSelectionOverlay(ArtifactIRenderer *renderer,
                                const ArtifactAbstractLayerPtr &layer,
                                bool isActiveCamera);

// Point-of-interest handle for a two-node camera. Drawn in world space via
// the buffered 3D gizmo path so it tracks the active scene camera exactly.
void drawCameraPoiOverlay(ArtifactIRenderer *renderer,
                          const ArtifactAbstractLayerPtr &layer,
                          const QMatrix4x4 &cameraView,
                          const QMatrix4x4 &cameraProj);

void drawSelectionSummaryOverlay(ArtifactIRenderer *renderer,
                                 const ArtifactAbstractLayerPtr &layer,
                                 int overlayW,
                                 int overlayH);

void drawViewportDropGhostOverlay(ArtifactIRenderer *renderer,
                                  const ArtifactCompositionPtr &comp,
                                  float overlayW,
                                  float overlayH,
                                  const QRectF &ghostRect,
                                  const QString &ghostTitle,
                                  const QString &ghostHint,
                                  const QString &dropCandidateLabel);

void drawViewportInfoOverlay(ArtifactIRenderer *renderer,
                             int overlayW,
                             int overlayH,
                             const QString &title,
                             const QString &detail,
                             const QSize *restoreCanvasSize = nullptr);

void drawViewportStatusChipOverlay(ArtifactIRenderer *renderer,
                                   int overlayW,
                                   int overlayH,
                                   const QString &statusText,
                                   const QSize *restoreCanvasSize = nullptr);

void drawAudioWaveformOverlay(ArtifactIRenderer *renderer,
                              const std::vector<float> &peaks,
                              const std::vector<float> &rms,
                              float overlayW,
                              float overlayH);

void drawAudioSpectrumOverlay(ArtifactIRenderer *renderer,
                              const std::vector<float> &spectrum,
                              float overlayW,
                              float overlayH);

void drawPaintLayerOnionSkinOverlay(ArtifactIRenderer *renderer,
                                    const ArtifactAbstractLayerPtr &paintLayer,
                                    const ArtifactCompositionPtr &comp,
                                    float overlayW, float overlayH,
                                    int frameCount, int opacityPercent);
void drawViewportSnapHintOverlay(ArtifactIRenderer *renderer,
                                 int overlayW,
                                 int overlayH,
                                 bool snapBypassed,
                                 const QString &snapTitle,
                                 const QString &snapDetail,
                                 int verticalCount = 0,
                                 int horizontalCount = 0,
                                 const QSize *restoreCanvasSize = nullptr);

void drawViewportCommandPaletteOverlay(ArtifactIRenderer *renderer,
                                       float overlayW,
                                       float overlayH,
                                       const QRectF &panel,
                                       const QString &queryText,
                                       const QStringList &items);

void drawViewportContextMenuOverlay(ArtifactIRenderer *renderer,
                                    float overlayW,
                                    float overlayH,
                                    const QRectF &panel,
                                    const QString &title,
                                    const QString &subtitle,
                                    const QStringList &items,
                                    const QVector<bool> &enabledItems,
                                    int selectedIndex);

void drawViewportPieMenuOverlay(ArtifactIRenderer *renderer,
                                float overlayW,
                                float overlayH,
                                const QRectF &rect,
                                const PieMenuModel &model,
                                int selectedIndex);

void drawViewportWorkCursorOverlay(ArtifactIRenderer *renderer,
                                   const QPointF &canvasPos,
                                   const QString &label = QString());

inline void drawViewportCommandPaletteOverlay(ArtifactIRenderer *renderer,
                                                     float overlayWf,
                                                     float overlayHf,
                                                     const QRectF &panel,
                                                     const QString &queryText,
                                                     const QStringList &items)
{
  if (!renderer) {
    return;
  }

  renderer->drawSolidRect(0.0f, 0.0f, overlayWf, overlayHf,
                          FloatColor{0.0f, 0.0f, 0.0f, 0.22f}, 1.0f);
  renderer->drawOverlayPanel(static_cast<float>(panel.left()),
                             static_cast<float>(panel.top()),
                             static_cast<float>(panel.width()),
                             static_cast<float>(panel.height()),
                             FloatColor{0.055f, 0.065f, 0.078f, 0.96f},
                             FloatColor{0.35f, 0.50f, 0.70f, 0.90f});

  QFont titleFont = QApplication::font();
  titleFont.setPointSizeF(std::max(10.0, static_cast<double>(titleFont.pointSizeF()) + 1.0));
  titleFont.setWeight(QFont::DemiBold);
  QFont itemFont = QApplication::font();
  itemFont.setPointSizeF(std::max(9.0, static_cast<double>(itemFont.pointSizeF())));

  renderer->drawText(panel.adjusted(14.0, 8.0, -14.0, -panel.height() + 34.0),
                     QStringLiteral("Command Palette"), titleFont,
                     FloatColor{0.90f, 0.94f, 0.98f, 1.0f},
                     Qt::AlignLeft | Qt::AlignVCenter);
  renderer->drawText(QRectF(panel.left() + 14.0, panel.top() + 30.0,
                            panel.width() - 28.0, 18.0),
                     queryText, itemFont,
                     FloatColor{0.56f, 0.64f, 0.72f, 1.0f},
                     Qt::AlignLeft | Qt::AlignVCenter);

  const int count = std::min(8, static_cast<int>(items.size()));
  for (int i = 0; i < count; ++i) {
    const QRectF row(panel.left() + 10.0, panel.top() + 54.0 + i * 30.0,
                     panel.width() - 20.0, 28.0);
    if (i == 0) {
      renderer->drawSolidRect(static_cast<float>(row.left()),
                              static_cast<float>(row.top()),
                              static_cast<float>(row.width()),
                              static_cast<float>(row.height()),
                              FloatColor{0.16f, 0.28f, 0.44f, 0.86f}, 1.0f);
    }
    renderer->drawText(row.adjusted(10.0, 0.0, -8.0, 0.0), items.at(i),
                       itemFont,
                       FloatColor{0.88f, 0.91f, 0.94f, 1.0f},
                       Qt::AlignLeft | Qt::AlignVCenter);
  }
}

inline void drawViewportContextMenuOverlay(ArtifactIRenderer *renderer,
                                                  float /*overlayW*/,
                                                  float /*overlayH*/,
                                                  const QRectF &panel,
                                                  const QString &title,
                                                  const QString &subtitle,
                                                  const QStringList &items,
                                                  const QVector<bool> &enabledItems,
                                                  int selectedIndex)
{
  if (!renderer) {
    return;
  }

  const bool hasTitle = !title.trimmed().isEmpty();
  const bool hasSubtitle = !subtitle.trimmed().isEmpty();
  const float headerH = hasTitle ? (hasSubtitle ? 54.0f : 36.0f) : 0.0f;
  renderer->drawOverlayPanel(static_cast<float>(panel.left()),
                             static_cast<float>(panel.top()),
                             static_cast<float>(panel.width()),
                             static_cast<float>(panel.height()),
                             FloatColor{0.173f, 0.188f, 0.208f, 0.98f},
                             FloatColor{0.318f, 0.349f, 0.388f, 1.0f});

  QFont itemFont = QApplication::font();
  itemFont.setPointSizeF(std::max(9.0, static_cast<double>(itemFont.pointSizeF())));
  if (hasTitle) {
    QFont titleFont = itemFont;
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() + 1.0);
    const QRectF titleRect(panel.left() + 12.0, panel.top() + 8.0,
                           panel.width() - 24.0, hasSubtitle ? 18.0 : 24.0);
    renderer->drawText(titleRect, title, titleFont,
                       FloatColor{0.94f, 0.96f, 0.98f, 1.0f},
                       Qt::AlignLeft | Qt::AlignVCenter);
    if (hasSubtitle) {
      const QRectF subtitleRect(panel.left() + 12.0, panel.top() + 26.0,
                                panel.width() - 24.0, 18.0);
      renderer->drawText(subtitleRect, subtitle, itemFont,
                         FloatColor{0.58f, 0.64f, 0.72f, 1.0f},
                         Qt::AlignLeft | Qt::AlignVCenter);
    }
    renderer->drawSolidRect(static_cast<float>(panel.left() + 10.0f),
                            static_cast<float>(panel.top() + headerH - 2.0f),
                            static_cast<float>(panel.width() - 20.0f), 1.0f,
                            FloatColor{0.20f, 0.24f, 0.29f, 0.9f}, 1.0f);
  }

  for (int i = 0; i < static_cast<int>(items.size()); ++i) {
    const QRectF row(panel.left() + 10.0, panel.top() + 12.0 + headerH + i * 28.0,
                     panel.width() - 20.0, 28.0);
    const bool enabled =
        i < static_cast<int>(enabledItems.size()) ? enabledItems.at(i) : true;
    if (items.at(i).trimmed().isEmpty()) {
      const float y = static_cast<float>(row.center().y());
      renderer->drawSolidRect(static_cast<float>(row.left() + 10.0f), y,
                              static_cast<float>(row.width() - 20.0f), 1.0f,
                              FloatColor{0.20f, 0.24f, 0.29f, 0.95f}, 1.0f);
      continue;
    }
    if (i == selectedIndex && enabled) {
      renderer->drawSolidRect(static_cast<float>(row.left()),
                              static_cast<float>(row.top()),
                              static_cast<float>(row.width()),
                              static_cast<float>(row.height()),
                              FloatColor{0.345f, 0.278f, 0.208f, 1.0f},
                              1.0f);
    }
    renderer->drawText(row.adjusted(10.0, 0.0, -8.0, 0.0), items.at(i),
                       itemFont,
                       enabled ? FloatColor{0.906f, 0.918f, 0.933f, 1.0f}
                               : FloatColor{0.522f, 0.561f, 0.604f, 1.0f},
                       Qt::AlignLeft | Qt::AlignVCenter);
  }
}

inline void drawViewportPieMenuOverlay(ArtifactIRenderer *renderer,
                                              float overlayWf,
                                              float overlayHf,
                                              const QRectF &rect,
                                              const PieMenuModel &model,
                                              int selectedIndex)
{
  if (!renderer || model.items.empty()) {
    return;
  }

  const float prevZoom = renderer->getZoom();
  float prevPanX = 0.0f;
  float prevPanY = 0.0f;
  renderer->getPan(prevPanX, prevPanY);
  renderer->setUseExternalMatrices(false);
  renderer->setCanvasSize(overlayWf, overlayHf);
  renderer->setZoom(1.0f);
  renderer->setPan(0.0f, 0.0f);

  const QPointF center = rect.center();
  const float outerRadius = rect.width() * 0.48f;
  const float innerRadius = rect.width() * 0.19f;
  const int count = static_cast<int>(model.items.size());
  const float sectorSize = 360.0f / static_cast<float>(std::max(1, count));
  renderer->drawSolidRect(0.0f, 0.0f, overlayWf, overlayHf,
                          FloatColor{0.0f, 0.0f, 0.0f, 0.16f}, 1.0f);
  renderer->drawCircle(static_cast<float>(center.x()),
                       static_cast<float>(center.y()), outerRadius + 8.0f,
                       FloatColor{0.13f, 0.15f, 0.17f, 0.96f}, 1.0f, true);
  renderer->drawCircle(static_cast<float>(center.x()),
                       static_cast<float>(center.y()), innerRadius - 2.0f,
                       FloatColor{0.05f, 0.06f, 0.08f, 0.98f}, 1.0f, true);

  QFont labelFont = QApplication::font();
  labelFont.setPointSizeF(std::max(9.0, static_cast<double>(labelFont.pointSizeF())));
  labelFont.setWeight(QFont::DemiBold);
  for (int i = 0; i < count; ++i) {
    const auto &item = model.items[static_cast<size_t>(i)];
    const float startAngle = 90.0f - (i + 1) * sectorSize + sectorSize * 0.5f;
    const float endAngle = startAngle + sectorSize;
    const int steps = 10;
    std::vector<Detail::float2> polygon;
    polygon.reserve(static_cast<size_t>(steps + 3));
    polygon.push_back({static_cast<float>(center.x()),
                       static_cast<float>(center.y())});
    for (int s = 0; s <= steps; ++s) {
      const float t = static_cast<float>(s) / static_cast<float>(steps);
      const float ang =
          (startAngle + (endAngle - startAngle) * t) * static_cast<float>(M_PI) /
          180.0f;
      polygon.push_back({
          static_cast<float>(center.x() + std::cos(ang) * outerRadius),
          static_cast<float>(center.y() - std::sin(ang) * outerRadius)});
    }
    const bool selected = (i == selectedIndex && item.enabled);
    renderer->drawSolidPolygonLocal(
        polygon, selected ? FloatColor{0.345f, 0.278f, 0.208f, 1.0f}
                          : FloatColor{0.173f, 0.188f, 0.208f, 0.96f});

    std::vector<Detail::float2> innerEdge;
    innerEdge.reserve(static_cast<size_t>(steps + 3));
    for (int s = 0; s <= steps; ++s) {
      const float t = static_cast<float>(s) / static_cast<float>(steps);
      const float ang =
          (startAngle + (endAngle - startAngle) * t) * static_cast<float>(M_PI) /
          180.0f;
      innerEdge.push_back({
          static_cast<float>(center.x() + std::cos(ang) * innerRadius),
          static_cast<float>(center.y() - std::sin(ang) * innerRadius)});
    }
    renderer->drawSolidPolygonLocal(innerEdge,
                                    FloatColor{0.04f, 0.05f, 0.07f, 0.98f});
    if (selected) {
      const FloatColor rim{0.941f, 0.718f, 0.424f, 1.0f};
      for (int s = 1; s <= steps; ++s) {
        const auto &from = polygon[s];
        const auto &to = polygon[s + 1];
        renderer->drawSolidLine({from.x, from.y}, {to.x, to.y}, rim, 1.5f);
      }
    }

    const float midAngle =
        (startAngle + sectorSize * 0.5f) * static_cast<float>(M_PI) / 180.0f;
    const float labelRadius = (innerRadius + outerRadius) * 0.5f;
    const QPointF labelPos(center.x() + std::cos(midAngle) * labelRadius,
                           center.y() - std::sin(midAngle) * labelRadius);
    const QRectF textRect(labelPos.x() - sectorSize * 1.0f,
                          labelPos.y() - 14.0f, sectorSize * 2.0f, 28.0f);
    renderer->drawText(textRect, item.label, labelFont,
                       item.enabled ? FloatColor{0.92f, 0.95f, 0.98f, 1.0f}
                                    : FloatColor{0.55f, 0.58f, 0.62f, 1.0f},
                       Qt::AlignCenter);
    if (item.checked) {
      const float x = static_cast<float>(labelPos.x());
      const float y = static_cast<float>(textRect.bottom()) + 3.0f;
      const FloatColor check{0.647f, 0.800f, 1.0f, 1.0f};
      renderer->drawSolidLine({x - 4.0f, y}, {x - 1.0f, y + 3.0f}, check, 1.5f);
      renderer->drawSolidLine({x - 1.0f, y + 3.0f}, {x + 5.0f, y - 3.0f}, check, 1.5f);
    }
  }

  renderer->drawCircle(static_cast<float>(center.x()),
                       static_cast<float>(center.y()), innerRadius - 4.0f,
                       FloatColor{0.03f, 0.04f, 0.06f, 1.0f}, 1.0f, true);
  if (!model.title.isEmpty()) {
    QFont titleFont = labelFont;
    titleFont.setPointSizeF(std::max(10.0, static_cast<double>(labelFont.pointSizeF()) + 1.0));
    renderer->drawText(QRectF(center.x() - innerRadius, center.y() - innerRadius,
                            innerRadius * 2.0f, innerRadius * 2.0f),
                       model.title, titleFont,
                       FloatColor{0.95f, 0.97f, 0.99f, 1.0f}, Qt::AlignCenter);
  }

  renderer->setZoom(prevZoom);
  renderer->setPan(prevPanX, prevPanY);
}

inline void drawViewportWorkCursorOverlay(ArtifactIRenderer *renderer,
                                                 const QPointF &canvasPos,
                                                 const QString &label)
{
  if (!renderer) {
    return;
  }

  const float zoom = std::max(0.001f, renderer->getZoom());
  const float arm = std::max(18.0f, 28.0f / zoom);
  const float gap = std::max(4.0f, 8.0f / zoom);
  const float ringRadius = std::max(7.0f, 12.0f / zoom);
  const float outerRadius = ringRadius + std::max(4.0f, 6.0f / zoom);
  const float thickness = std::max(1.1f, 2.0f / zoom);

  const float x = static_cast<float>(canvasPos.x());
  const float y = static_cast<float>(canvasPos.y());

  const FloatColor accent{1.0f, 0.43f, 0.12f, 0.98f};
  const FloatColor core{0.98f, 0.99f, 1.0f, 0.96f};
  const FloatColor shadow{0.04f, 0.05f, 0.06f, 0.86f};

  auto line = [&](float x0, float y0, float x1, float y1,
                  const FloatColor &color, float lineThickness) {
    renderer->drawSolidLine({x0, y0}, {x1, y1}, color, lineThickness);
  };

  line(x - arm, y, x - gap, y, shadow, thickness + 2.0f / zoom);
  line(x + gap, y, x + arm, y, shadow, thickness + 2.0f / zoom);
  line(x, y - arm, x, y - gap, shadow, thickness + 2.0f / zoom);
  line(x, y + gap, x, y + arm, shadow, thickness + 2.0f / zoom);

  line(x - arm, y, x - gap, y, accent, thickness);
  line(x + gap, y, x + arm, y, accent, thickness);
  line(x, y - arm, x, y - gap, accent, thickness);
  line(x, y + gap, x, y + arm, accent, thickness);

  renderer->drawCircle(x, y, outerRadius, shadow, thickness + 1.0f / zoom,
                       false);
  renderer->drawCircle(x, y, ringRadius, accent, thickness, false);
  renderer->drawCircle(x, y, std::max(1.5f, 2.5f / zoom), core, 1.0f, true);

  const QString displayLabel =
      label.trimmed().isEmpty() ? QStringLiteral("Work Cursor") : label.trimmed();
  QFont font = QApplication::font();
  font.setPointSizeF(std::max(9.0, static_cast<double>(font.pointSizeF())));
  font.setWeight(QFont::DemiBold);
  const QRectF textRect(x + arm + std::max(8.0f, 12.0f / zoom),
                        y - std::max(14.0f, 20.0f / zoom),
                        std::max(110.0f, 150.0f / zoom),
                        std::max(18.0f, 22.0f / zoom));
  renderer->drawText(textRect, displayLabel, font, core,
                     Qt::AlignLeft | Qt::AlignVCenter, 1.0f, shadow, 1.0f);
}

} // namespace Artifact
