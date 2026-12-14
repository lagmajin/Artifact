module;
#include "MpmSurfaceVertex.hpp"
#include <utility>
#include <cstddef>
#include <cstdint>
#include <span>
#include <RenderDevice.h>
#include <DeviceContext.h>
#include <SwapChain.h>
#include <Texture.h>
#include <Buffer.h>
#include <RefCntAutoPtr.hpp>
#include <BasicMath.hpp>
#include <QImage>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTransform>
#include <QMatrix4x4>
#include <QUuid>
#include <QtGlobal>
export module Artifact.Render.PrimitiveRenderer2D;


import Image.ImageF32x4_RGBA;
import Image.UploadConversion;
import Color.Float;
import Text.Style;
import Text.GlyphAtlas;
import Text.GlyphLayout;
import Utils.String.UniString;
import Artifact.Render.ShaderManager;
import Artifact.Render.RenderCommandBuffer;
import Core.ArtifactArray;
import Artifact.Grid.System;

export namespace Artifact {

using namespace Diligent;
using namespace ArtifactCore;

class PrimitiveRenderer2D {
public:
    PrimitiveRenderer2D();
    ~PrimitiveRenderer2D();

    void createBuffers(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat);
    void setPSOs(ShaderManager& shaderManager);
    void setContext(IDeviceContext* ctx, ISwapChain* swapChain);
    void setOverrideRTV(ITextureView* rtv);
    void setCommandBuffer(RenderCommandBuffer* cmdBuf);
    void setBeforeTextureOverwriteCallback(bool (*callback)(void*),
                                           void* userData);
    void noteCommandBufferSubmitted();
    void destroy();

    void clear(IDeviceContext* ctx, const FloatColor& color);

    void setViewportSize(float w, float h);
    void setDevicePixelRatio(float dpr);
    void setCanvasSize(float w, float h);
    void setPan(float x, float y);
    void getPan(float& x, float& y) const;
    void setZoom(float zoom);
    float getZoom() const;
    void setRotation(float degrees);
    float getRotation() const;
    void panBy(float dx, float dy);
    void resetView();
    void fitToViewport(float margin);
    void fillToViewport(float margin);
    void setViewMatrix(const QMatrix4x4& view);
    void setProjectionMatrix(const QMatrix4x4& proj);
    void setUseExternalMatrices(bool use);
    QMatrix4x4 viewMatrix() const;
    QMatrix4x4 projectionMatrix() const;
    QMatrix4x4 getViewMatrix() const;
    QMatrix4x4 getProjectionMatrix() const;
    void zoomAroundViewportPoint(float2 viewportPos, float newZoom);
    float2 canvasToViewport(float2 pos) const;
    float2 viewportToCanvas(float2 pos) const;

    void drawRectLocal(float x, float y, float w, float h, const FloatColor& color, float opacity = 1.0f);
    void drawSolidRectTransformed(float x, float y, float w, float h, const QTransform& transform, const FloatColor& color, float opacity = 1.0f);
    void drawSolidRectTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const FloatColor& color, float opacity = 1.0f);
    void drawGradientRectTransformed(float x, float y, float w, float h,
                                     const QMatrix4x4& transform,
                                     const FloatColor& startColor,
                                     const FloatColor& endColor,
                                     int fillType,
                                     float angleDegrees,
                                     bool reverse = false,
                                     float centerX = 0.5f,
                                     float centerY = 0.5f,
                                     float scale = 1.0f,
                                     float offset = 0.0f,
                                     float opacity = 1.0f,
                                     bool linearColorInterpolation = false);
    void drawRectOutlineLocal(float x, float y, float w, float h, const FloatColor& color);
    void drawLineLocal(float2 p1, float2 p2, const FloatColor& c1, const FloatColor& c2);
    // Quad vertices are expected in triangle-strip order.
    void drawQuadLocal(float2 p0, float2 p1, float2 p2, float2 p3, const FloatColor& color);
    void drawThickLineLocal(float2 p1, float2 p2, float thickness, const FloatColor& color);
    void drawArcLocal(float2 center, float radius, float startAngleDeg,
                      float endAngleDeg, float thickness,
                      const FloatColor& color);
    void drawDotLineLocal(float2 p1, float2 p2, float thickness, float spacing, const FloatColor& color);
    void drawDashedLineLocal(float2 p1, float2 p2, float thickness, float dashLength, float gapLength, const FloatColor& color);
    void drawBezierLocal(float2 p0, float2 p1, float2 p2, float thickness, const FloatColor& color);
    void drawBezierLocal(float2 p0, float2 p1, float2 p2, float2 p3, float thickness, const FloatColor& color);
    void drawSolidTriangleLocal(float2 p0, float2 p1, float2 p2, const FloatColor& color);
    void drawGradientTriangleLocal(float2 p0, float2 p1, float2 p2,
                                   const FloatColor& color0,
                                   const FloatColor& color1,
                                   const FloatColor& color2);
    bool acquireMpmSurfaceBuffer(ArtifactArray<MpmSurfaceVertex>& vertices,
                                 std::size_t minimumCapacity);
    bool drawMpmSurface(ArtifactArray<MpmSurfaceVertex>& vertices,
                        const FloatColor& color);
    void drawCircle(float x, float y, float radius, const FloatColor& color, float thickness = 1.0f, bool fill = false);
    void drawSolidCircle(float x, float y, float radius, const FloatColor& color);  // 最適化：塗り円
    void drawCrosshair(float x, float y, float size, const FloatColor& color);

    void drawSolidRect(float x, float y, float w, float h, const FloatColor& color, float opacity = 1.0f);
    void drawPoint(float x, float y, float size, const FloatColor& color);
    void drawCheckerboard(float x, float y, float w, float h, float tileSize, const FloatColor& c1, const FloatColor& c2);
    void drawGrid(float x, float y, float w, float h, float spacing, float thickness, const FloatColor& color);
    void drawSpriteLocal(float x, float y, float w, float h, const QImage& image, float opacity = 1.0f);
    void drawText(const QRectF& rect, const QString& text, const QFont& font,
                  const FloatColor& color,
                  Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignTop,
                  float opacity = 1.0f,
                  const FloatColor& outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                  float outlineThickness = 0.0f);
    void drawTextTransformed(const QRectF& rect, const QString& text, const QFont& font,
                             const FloatColor& color, const QMatrix4x4& transform,
                             Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignTop,
                             float opacity = 1.0f,
                             const FloatColor& outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                             float outlineThickness = 0.0f);
    void drawSpriteTransformed(float x, float y, float w, float h, const QTransform& transform, const QImage& image, float opacity = 1.0f);
    void drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const QImage& image, float opacity = 1.0f, const QRectF& uvRect = QRectF(0.0, 0.0, 1.0, 1.0));
    void drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const ArtifactCore::ImageF32x4_RGBA& image, float opacity = 1.0f, const QRectF& uvRect = QRectF(0.0, 0.0, 1.0, 1.0));
    void drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, ITextureView* texture, float opacity = 1.0f);
    void drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, ITextureView* texture, float opacity, const QRectF& uvRect);
    bool drawSpriteTransformedClonerGrid(
        float x, float y, float w, float h, const QMatrix4x4& baseTransform,
        const QMatrix4x4& cpuFallbackTransform,
        ITextureView* texture, float opacity, IBuffer* placementBuffer,
        std::uint32_t placementIndex, bool applyPlacementRotation,
        std::size_t placementDispatchPacketIndex);
    void drawTexturedTriangleTransformed(float2 p0, float2 p1, float2 p2,
                                         float2 uv0, float2 uv1, float2 uv2,
                                         const QMatrix4x4& transform,
                                         ITextureView* texture,
                                         float opacity = 1.0f);
    ITextureView* textureForImage(const ArtifactCore::ImageF32x4_RGBA& image);
    ITextureView* textureForImage(
        const ArtifactCore::ImageF32x4_RGBA& image,
        const QUuid& sourceIdentityId, quint64 sourceVersion,
        qint64 sourceFrameContentKey);
    ITextureView* textureForVideoFrame(
        const ArtifactCore::ImageF32x4_RGBA& image,
        const QUuid& videoLayerId, qint64 frameContentKey,
        const ArtifactCore::ImageUploadBuffer* preparedUpload = nullptr);
    ITextureView* textureForVideoFrame(
        const ArtifactCore::ImageF32x4_RGBA& image,
        const QUuid& videoLayerId, qint64 frameContentKey,
        const ArtifactCore::ImageUploadBuffer* preparedUpload,
        bool residentOnly,
        bool (*beforeTextureOverwrite)(void*) = nullptr,
        void* beforeTextureOverwriteUserData = nullptr);
    ITextureView* textureForVideoFrame(
        int width, int height, const QUuid& videoLayerId,
        qint64 frameContentKey, quint64 contentRevision,
        const ArtifactCore::ImageUploadBuffer& preparedUpload,
        bool residentOnly,
        bool (*beforeTextureOverwrite)(void*) = nullptr,
        void* beforeTextureOverwriteUserData = nullptr);
    ITextureView* textureForImage(const QImage& image);
    void drawTextureLocal(float x, float y, float w, float h, ITextureView* pSRV, float opacity = 1.0f);
    void drawMaskedTextureLocal(float x, float y, float w, float h, ITextureView* sceneSRV, const QImage& maskImage, float opacity = 1.0f);

    // GPU glyph atlas based text rendering (WP-3)
    void drawGlyphText(float x, float y, const ArtifactCore::UniString& text,
                       const ArtifactCore::TextStyle& style,
                       const FloatColor& color,
                       float opacity = 1.0f);
    
    void drawGlyphTextTransformed(float x, float y, const ArtifactCore::UniString& text,
                                  const ArtifactCore::TextStyle& style,
                                  const FloatColor& color,
                                  const QMatrix4x4& transform,
                                  float opacity = 1.0f);
    
    void drawGlyphs(std::span<const ArtifactCore::GlyphItem> glyphs,
                    const ArtifactCore::TextStyle& style,
                    const FloatColor& color,
                    float opacity = 1.0f);
    void drawGlyphsTransformed(
        std::span<const ArtifactCore::GlyphItem> glyphs,
        const ArtifactCore::TextStyle& style,
        const FloatColor& color,
        const QMatrix4x4& transform,
        const QPointF& origin,
        float opacity = 1.0f,
        const FloatColor& outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
        float outlineThickness = 0.0f,
        float blurRadius = 0.0f,
        bool useGlyphColorOverrides = true,
        bool useTwoPointFiveD = false,
        float twoPointFiveDCameraDistance = 1000.0f,
        bool useTwoPointFiveDDepthOfField = false,
        float twoPointFiveDFocusDepth = 0.0f,
        float twoPointFiveDFocusRange = 250.0f,
        float twoPointFiveDMaxBlur = 12.0f);
    QString glyphAtlasDebugState() const;

    // Returns the currently active render target view (override or swapchain back-buffer).
    // Used by direct-draw code paths (e.g. particle renderer) that bypass the command buffer.
    ITextureView* currentRTV() const;

private:
    class Impl;
    Impl* impl_;
};

namespace Grid {

/** Draws a generated grid through the 2D render path. */
class GridRenderer {
public:
    explicit GridRenderer(PrimitiveRenderer2D* renderer = nullptr);

    void setRenderer(PrimitiveRenderer2D* renderer);
    PrimitiveRenderer2D* renderer() const;
    void draw(const GridSystem& grid,
              const GridSystem::GridLines& lines);
    void drawLabels(const GridSystem& grid,
                    const GridSystem::GridLines& lines);

private:
    PrimitiveRenderer2D* renderer_ = nullptr;
};

} // namespace Grid

}
