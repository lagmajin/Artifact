module;
#include "Render/MpmSurfaceVertex.hpp"
#include <cstdio>
#include <QElapsedTimer>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <array>
#include <limits>
#include <vector>
#include <type_traits>
#include <memory>
#include <QImage>
#include <QFont>
#include <QString>
#include <QLocale>
#include <QRectF>
#include <QMatrix4x4>
#include <QDebug>
#include <QLoggingCategory>
#include <QByteArray>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/CommandList.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/PipelineState.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Common/interface/BasicMath.hpp>
#include <utility>
#include <variant>
module Artifact.Render.DiligentImmediateSubmitter;

import Graphics.Resource.PSOAndSRB;
import FloatRGBA;
import Color.Float;
import VertexBuffer;
import Text.Style;
import Utils.String.UniString;
import Text.GlyphLayout;
import Text.ShapingBackend;
import Text.GlyphAtlas;
import Font.FreeFont;
import Artifact.Render.ShaderManager;
import Artifact.Render.TextGlyphSubmitter.Contract;
import Artifact.Render.TextGlyphPipelineAdapter;
import Artifact.Render.RenderCommandBuffer;
import Configuration.LayeredConfigStore;
import Frame.Debug;
import ArtifactCore.Utils.PerformanceProfiler;
import Graphics.ParticleData;

namespace Artifact {

using namespace Diligent;
using namespace ArtifactCore;

Q_LOGGING_CATEGORY(particleSubmitterLog, "artifact.render.particles", QtInfoMsg)

static bool mapWriteDiscard(IDeviceContext* ctx, IBuffer* buf, const void* data,
                            size_t size,
                            ArtifactCore::RenderCostStats* stats = nullptr)
{
    if (!ctx || !buf || !data || size == 0) {
        return false;
    }
    void* pData = nullptr;
    ctx->MapBuffer(buf, MAP_WRITE, MAP_FLAG_DISCARD, pData);
    if (!pData) {
        ctx->UnmapBuffer(buf, MAP_WRITE);
        return false;
    }
    std::memcpy(pData, data, size);
    ctx->UnmapBuffer(buf, MAP_WRITE);
    if (stats) {
        ++stats->bufferUpdates;
    }
    return true;
}

static void recordDrawCall(ArtifactCore::RenderCostStats* stats, bool indexed = false)
{
    if (!stats) {
        return;
    }
    ++stats->drawCalls;
    if (indexed) {
        ++stats->indexedDrawCalls;
    }
}

static void recordPipelineStateSwitch(ArtifactCore::RenderCostStats* stats)
{
    if (stats) {
        ++stats->psoSwitches;
    }
}

static void recordShaderResourceCommit(ArtifactCore::RenderCostStats* stats)
{
    if (stats) {
        ++stats->srbCommits;
    }
}

static PSOAndSRB cloneSubmitterPipeline(
    IPipelineState* sourcePso, IShaderResourceBinding* sourceSrb)
{
    PSOAndSRB owned;
    if (!sourcePso) return owned;
    sourcePso->AddRef();
    owned.pPSO = sourcePso;
    if (sourceSrb) {
        sourcePso->CreateShaderResourceBinding(&owned.pSRB, true);
    }
    return owned;
}

static PSOAndSRB cloneSubmitterPipeline(const PSOAndSRB& source)
{
    return cloneSubmitterPipeline(source.pPSO, source.pSRB);
}

// --- Solid-rect batch diagnostic switches -------------------------------------
// The batched solid-rect path is disabled by a compile-time constant because a
// swap-chain regression (clear-only frame) could not be reproduced from static
// review.  These switches make the two independent variables separable at
// runtime so the regression can finally be observed.  Resolution order is
// startup JSON > environment > default, matching the app's config layering:
//
//   Render/SolidRectBatch     in ArtifactStartup.json, or
//                             ARTIFACT_SOLIDRECT_BATCH     (default 1)
//   Render/SolidRectIndirect  in ArtifactStartup.json, or
//                             ARTIFACT_SOLIDRECT_INDIRECT  (default 0)
//   Render/SolidRectVerbose   in ArtifactStartup.json, or
//                             ARTIFACT_SOLIDRECT_VERBOSE   (default 0)
//
// The indirect path stays opt-in because it is the less proven of the two and
// isolating it first is what distinguishes the two failure modes.
static int solidRectBatchDebugFlag(const char* name, const char* configKey,
                                   const int defaultValue)
{
    // Contract (docs/technical/STARTUP_FLAGS_CONTRACT_2026-09-29.md):
    // JSON wins over the environment, and a conflict is reported once so a
    // stale env var cannot silently win forever.  System sits below User /
    // Project, so a real user setting still overrides the startup file.
    const QByteArray raw = qgetenv(name);
    const bool hasEnv = !raw.isEmpty();
    const bool hasConfig = configKey != nullptr && *configKey != '\0';
    QVariant configured;
    if (hasConfig) {
        configured = ArtifactCore::LayeredConfigStore::instance()
                         .value(QString::fromLatin1(configKey));
    }
    if (configured.isValid()) {
        if (hasEnv) {
            static bool reported = false;
            if (!reported) {
                reported = true;
                qWarning().noquote()
                    << "[StartupFlags]" << name << "is set in the environment but"
                    << configKey << "is set in ArtifactStartup.json; the JSON value wins."
                    << "Remove the environment variable to avoid confusion.";
            }
        }
        return configured.toBool() ? 1 : 0;
    }
    if (!hasEnv) {
        return defaultValue;
    }
    bool ok = false;
    const int parsed = raw.toInt(&ok);
    return ok ? (parsed != 0 ? 1 : 0) : defaultValue;
}

static QString fmtFloat(const float value)
{
    return QString::number(value, 'f', 3);
}

static QString fmtFloat2(const float2& value)
{
    return QStringLiteral("(%1, %2)").arg(fmtFloat(value.x), fmtFloat(value.y));
}

static QString fmtFloat4(const float4& value)
{
    return QStringLiteral("(%1, %2, %3, %4)")
        .arg(fmtFloat(value.x), fmtFloat(value.y), fmtFloat(value.z), fmtFloat(value.w));
}

static QString fmtRectMatrix(const RenderSolidRectTransform2D& mat)
{
    return QStringLiteral("[%1 | %2 | %3 | %4]")
        .arg(fmtFloat4(mat.row0), fmtFloat4(mat.row1), fmtFloat4(mat.row2), fmtFloat4(mat.row3));
}

static QString fmtMatrix4x4Row0(const QMatrix4x4& mat)
{
    const float* data = mat.constData();
    return QStringLiteral("[%1, %2, %3, %4]")
        .arg(fmtFloat(data[0]), fmtFloat(data[4]), fmtFloat(data[8]), fmtFloat(data[12]));
}

static FrameDebugPassRecord makeDebugPass(const QString& name, const QString& shaderName)
{
    FrameDebugPassRecord pass;
    pass.name = name;
    pass.kind = FrameDebugPassKind::Draw;
    pass.status = FrameDebugPassStatus::Success;
    pass.backend = QStringLiteral("legacy");
    pass.shaderName = shaderName;
    return pass;
}

static FrameDebugBindingRecord makeBinding(const QString& key, const QString& value,
                                           const QString& stage = QString(),
                                           const QString& note = QString())
{
    FrameDebugBindingRecord binding;
    binding.key = key;
    binding.value = value;
    binding.stage = stage;
    binding.note = note;
    return binding;
}

static TextStyle textStyleFromQFont(const QFont& font)
{
    TextStyle style;
    style.fontFamily = UniString(font.family());
    const float size = font.pointSizeF() > 0.0f
                           ? static_cast<float>(font.pointSizeF())
                           : (font.pixelSize() > 0 ? static_cast<float>(font.pixelSize())
                                                   : 12.0f);
    style.fontSize = size;
    style.pixelSize = size;
    style.tracking = static_cast<float>(font.letterSpacing());
    style.fontWeight = font.bold() ? FontWeight::Bold : FontWeight::Normal;
    style.fontWeightValue = font.weight();
    style.fontStyle = font.italic() ? FontStyle::Italic : FontStyle::Normal;
    style.allCaps = font.capitalization() == QFont::AllUppercase;
    style.underline = font.underline();
    style.strikethrough = font.strikeOut();
    return style;
}

static bool containsRtlCodepoint(const QString& text)
{
    for (const QChar ch : text) {
        const uint code = ch.unicode();
        if ((code >= 0x0590 && code <= 0x08FF) ||
            (code >= 0xFB1D && code <= 0xFDFF) ||
            (code >= 0xFE70 && code <= 0xFEFF)) {
            return true;
        }
    }
    return false;
}

static TextDirection inferredBaseDirection(const QString& text)
{
    return containsRtlCodepoint(text) ? TextDirection::RightToLeft
                                      : TextDirection::LeftToRight;
}

static std::vector<GlyphItem> shapeGlyphsForRender(const QString& text,
                                                  const TextStyle& style,
                                                  const ParagraphStyle& paragraph)
{
    HarfBuzzShapingBackend backend;
    TextShapingRequest request;
    request.text = text;
    request.style = style;
    request.paragraph = paragraph;
    request.writingMode = TextWritingMode::Horizontal;
    request.baseDirection = inferredBaseDirection(text);
    request.locale = QLocale::system().name();
    return backend.shape(request).glyphs;
}

static ParagraphStyle paragraphStyleFromRectAndAlignment(const QRectF& rect,
                                                          Qt::Alignment alignment)
{
    ParagraphStyle paragraph;
    paragraph.boxWidth = static_cast<float>(rect.width());
    paragraph.boxHeight = static_cast<float>(rect.height());

    if (alignment & Qt::AlignHCenter) {
        paragraph.horizontalAlignment = TextHorizontalAlignment::Center;
    } else if (alignment & Qt::AlignRight) {
        paragraph.horizontalAlignment = TextHorizontalAlignment::Right;
    } else {
        paragraph.horizontalAlignment = TextHorizontalAlignment::Left;
    }

    if (alignment & Qt::AlignVCenter) {
        paragraph.verticalAlignment = TextVerticalAlignment::Middle;
    } else if (alignment & Qt::AlignBottom) {
        paragraph.verticalAlignment = TextVerticalAlignment::Bottom;
    } else {
        paragraph.verticalAlignment = TextVerticalAlignment::Top;
    }

    paragraph.wrapMode = ((static_cast<int>(alignment) & static_cast<int>(Qt::TextWordWrap)) != 0)
                             ? TextWrapMode::WordWrap
                             : TextWrapMode::NoWrap;
    return paragraph;
}

static size_t resolvedGlyphFontHash(const QFont& font)
{
    size_t mixed = qHash(font.family());
    mixed ^= qHash(font.pointSizeF()) + 0x9e3779b9u +
             (mixed << 6) + (mixed >> 2);
    mixed ^= qHash(font.weight()) + 0x9e3779b9u +
             (mixed << 6) + (mixed >> 2);
    mixed ^= qHash(font.italic()) + 0x9e3779b9u +
             (mixed << 6) + (mixed >> 2);
    mixed ^= qHash(font.letterSpacing()) + 0x9e3779b9u +
             (mixed << 6) + (mixed >> 2);
    mixed ^= qHash(font.stretch()) + 0x9e3779b9u +
             (mixed << 6) + (mixed >> 2);
    return mixed;
}

const DiligentImmediateSubmitter::ResolvedGlyphFont&
DiligentImmediateSubmitter::resolvedGlyphFont(
    const QFont& font, size_t fontHash, char32_t codePoint,
    GlyphRenderMode renderMode, uint32_t shapedGlyphIndex,
    const QString& clusterText, bool isEmojiSequence)
{
    if (!m_resolvedGlyphFontSlotsInitialized_) {
        m_resolvedGlyphFontSlots_.fill(-1);
        m_resolvedGlyphFontSlotsInitialized_ = true;
    }
    constexpr size_t slotMask = kResolvedGlyphFontSlotCount - 1;
    // Hash the shaped glyph and the cluster length; the full cluster text is
    // only compared once a slot already matches.
    const auto initialSlotFor = [slotMask](size_t sourceFontHash,
                                            char32_t value,
                                            GlyphRenderMode mode,
                                            uint32_t shapedGlyph,
                                            int clusterLength) {
        size_t mixed = sourceFontHash ^
                       (static_cast<size_t>(value) * 2654435761u);
        mixed ^= static_cast<size_t>(mode) * 2246822519u;
        mixed ^= static_cast<size_t>(shapedGlyph) * 40503u;
        mixed ^= static_cast<size_t>(clusterLength) * 2246822519u;
        return mixed & slotMask;
    };
    size_t slot = initialSlotFor(fontHash, codePoint, renderMode,
                                 shapedGlyphIndex,
                                 static_cast<int>(clusterText.size()));
    while (m_resolvedGlyphFontSlots_[slot] >= 0) {
        const size_t cachedIndex = static_cast<size_t>(
            m_resolvedGlyphFontSlots_[slot]);
        const auto& cached = m_resolvedGlyphFonts_[cachedIndex];
        if (cached.sourceFont == font && cached.codePoint == codePoint &&
            cached.renderMode == renderMode &&
            cached.shapedGlyphIndex == shapedGlyphIndex &&
            cached.clusterText == clusterText) {
            return cached;
        }
        slot = (slot + 1) & slotMask;
    }

    if (m_resolvedGlyphFonts_.size() >= 2048) {
        m_resolvedGlyphFonts_.removeAll();
        m_resolvedGlyphFontSlots_.fill(-1);
        slot = initialSlotFor(fontHash, codePoint, renderMode,
                              shapedGlyphIndex,
                              static_cast<int>(clusterText.size()));
    }

    // Fallback resolution follows the cluster text, so an emoji sequence asks
    // the font manager about the whole grapheme rather than its first
    // code point.
    const QString glyphText = clusterText.isEmpty()
                                  ? QString::fromUcs4(&codePoint, 1)
                                  : clusterText;
    const TextStyle style = textStyleFromQFont(font);
    QFont resolvedFont = FontManager::makeFont(style, glyphText);
    GlyphKey key{
        codePoint,
        style.fontSize,
        static_cast<uint32_t>((style.fontWeight == FontWeight::Bold ? 0x1u : 0u) |
                              (style.fontStyle == FontStyle::Italic ? 0x2u : 0u)),
        resolvedFont.family().toStdString(),
        isEmojiSequence ? clusterText.toUtf8().toStdString() : std::string{},
        shapedGlyphIndex,
        {},
        renderMode
    };
    const auto cacheIndex = static_cast<std::int16_t>(
        m_resolvedGlyphFonts_.size());
    m_resolvedGlyphFonts_.append(ResolvedGlyphFont{
        font, codePoint, renderMode, shapedGlyphIndex, clusterText,
        std::move(resolvedFont), std::move(key)});
    m_resolvedGlyphFontSlots_[slot] = cacheIndex;
    return m_resolvedGlyphFonts_[m_resolvedGlyphFonts_.size() - 1];
}

// GlyphAtlas owns a fixed-size RGBA8888 image. Keep its GPU counterpart alive
// for the submitter lifetime, updating contents only when the atlas changed.
// This path is used by the simple text layer route as well as transformed text.
static bool updateGlyphAtlasTexture(RefCntAutoPtr<IRenderDevice> device,
                                    IDeviceContext* context,
                                    GlyphAtlas& atlas,
                                    RefCntAutoPtr<ITexture>& texture,
                                    RefCntAutoPtr<ITextureView>& srv)
{
    if ((!atlas.isDirty() && texture && srv) || !device || !context) {
        return texture && srv;
    }
    const QImage& image = atlas.atlasImage();
    if (image.isNull() || image.format() != QImage::Format_RGBA8888) {
        return false;
    }
    const bool createdTexture = !texture;
    if (createdTexture) {
        TextureDesc desc;
        desc.Name = "GlyphAtlasTexture";
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Uint32>(image.width());
        desc.Height = static_cast<Uint32>(image.height());
        desc.MipLevels = 1;
        desc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        desc.Usage = USAGE_DEFAULT;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        device->CreateTexture(desc, nullptr, &texture);
        if (!texture) {
            return false;
        }
    }
    if (!srv) {
        srv = texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
        if (!srv) {
            return false;
        }
    }
    if (!atlas.isDirty() && !createdTexture) {
        return true;
    }

    const GlyphAtlasDirtyRegion dirtyRegion = atlas.dirtyRegion();
    const bool fullUpload = createdTexture || dirtyRegion.fullUpload ||
                            !dirtyRegion.isValid();
    const int updateX = fullUpload ? 0 : dirtyRegion.x;
    const int updateY = fullUpload ? 0 : dirtyRegion.y;
    const int updateWidth = fullUpload ? image.width() : dirtyRegion.width;
    const int updateHeight = fullUpload ? image.height() : dirtyRegion.height;
    TextureSubResData subresource;
    subresource.pData = image.constScanLine(updateY) + updateX * 4;
    subresource.Stride = static_cast<Uint64>(image.bytesPerLine());
    const Box updateBox(static_cast<Uint32>(updateX),
                        static_cast<Uint32>(updateX + updateWidth),
                        static_cast<Uint32>(updateY),
                        static_cast<Uint32>(updateY + updateHeight), 0, 1);
    context->UpdateTexture(texture, 0, 0, updateBox, subresource,
                           RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                           RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    atlas.clearDirty();
    return true;
}

void DiligentImmediateSubmitter::createBuffers(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT /*rtvFormat*/)
{
    if (!device) return;
    m_device = device;
    m_glyph_submission_scratch_.reserve(2048);
    m_resolvedGlyphFonts_.reserve(2048);

    {
        BufferDesc desc;
        desc.Name           = "DIS Sprite VB";
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        desc.Size           = sizeof(SpriteVertex) * 4;
        device->CreateBuffer(desc, nullptr, &m_draw_sprite_vertex_buffer);
    }

    {
        // Sprite CB must be at least sizeof(DrawSpriteConstants) to match original
        struct DrawSpriteConstantsPad { float4x4 a, b; };
        BufferDesc desc;
        desc.Name           = "DIS SpriteCB";
        desc.Size           = sizeof(DrawSpriteConstantsPad);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_sprite_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS SpriteTransformMatrixCB";
        desc.Size           = sizeof(RenderSolidRectTransform2D);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_sprite_transform_matrix_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS ClonerSpriteCB";
        desc.Size           = 32;
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_cloner_sprite_cb_);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS SolidRectCB";
        desc.Size           = sizeof(float4);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_rect_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS SolidRectTransformCB";
        desc.Size           = sizeof(RenderSolidTransform2D);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_rect_trnsform_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS SolidRectTransformMatrixCB";
        desc.Size           = sizeof(RenderSolidRectTransform2D);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_rect_transform_matrix_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS GradientCB";
        desc.Size           = sizeof(GradientRectParams);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_gradient_cb);
    }

    {
        struct CBViewerHelper { float a, b; float2 pad; float4 c1, c2; };
        BufferDesc desc;
        desc.Name           = "DIS ViewerHelperCB";
        desc.Size           = sizeof(CBViewerHelper);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_viewer_helper_cb);
    }

    {
        struct DotLineShaderCB { float thickness; float spacing; float2 padding; };
        BufferDesc desc;
        desc.Name           = "DIS DotLineCB";
        desc.Size           = sizeof(DotLineShaderCB);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_dot_line_cb);
    }

    {
        struct OutlineParamsCB { float outlineThickness; float padding[3]; };
        BufferDesc desc;
        desc.Name           = "DIS OutlineParamsCB";
        desc.Size           = sizeof(OutlineParamsCB);
        desc.Usage          = USAGE_DYNAMIC;
        desc.BindFlags      = BIND_UNIFORM_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device->CreateBuffer(desc, nullptr, &m_draw_outline_params_cb);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS SolidRect VB";
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.Usage          = USAGE_DYNAMIC;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        desc.Size           = sizeof(RectVertex) * 4;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_rect_vertex_buffer);

        // Immutable unit quad for the submitters whose rectangle geometry is a
        // constant (0,0)-(1,1).  Their input layout binds ATTRIB0 as a float2
        // with the RectVertex stride, so the vertex color in those payloads is
        // never read: each of them also uploads its own color constant buffer.
        // Re-uploading four identical vertices per draw is pure upload churn.
        {
            const RectVertex unitVerts[4] = {
                {{0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
                {{1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
                {{0.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
                {{1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
            };
            BufferDesc unitDesc;
            unitDesc.Name           = "DIS SolidRect Unit Quad VB";
            unitDesc.BindFlags      = BIND_VERTEX_BUFFER;
            unitDesc.Usage          = USAGE_IMMUTABLE;
            unitDesc.CPUAccessFlags = CPU_ACCESS_NONE;
            unitDesc.Size           = sizeof(unitVerts);
            BufferData unitData;
            unitData.pData    = unitVerts;
            unitData.DataSize = sizeof(unitVerts);
            device->CreateBuffer(unitDesc, &unitData, &m_draw_solid_rect_unit_quad_vb_);
        }

        desc.Name = "DIS SolidTriangle VB";
        desc.Size = sizeof(RectVertex) * 3;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_triangle_vertex_buffer);

        desc.Name = "DIS SolidCircle VB";
        desc.Size = sizeof(RectVertex) * 96;
        device->CreateBuffer(desc, nullptr, &m_draw_solid_circle_vertex_buffer);
    }

    {
        const Uint32 indices[6] = { 0, 1, 2, 2, 1, 3 };
        BufferDesc desc;
        desc.Name           = "DIS SolidRectIB";
        desc.Usage          = USAGE_IMMUTABLE;
        desc.BindFlags      = BIND_INDEX_BUFFER;
        desc.Size           = sizeof(indices);
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        desc.MiscFlags      = MISC_BUFFER_FLAG_NONE;
        BufferData initData;
        initData.pData    = indices;
        initData.DataSize = sizeof(indices);
        device->CreateBuffer(desc, &initData, &m_draw_solid_rect_index_buffer);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS ThickLine VB";
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.Usage          = USAGE_DYNAMIC;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        desc.Size           = sizeof(RectVertex) * 4;
        device->CreateBuffer(desc, nullptr, &m_draw_thick_line_vertex_buffer);
    }

    // Phase 8: run-batch VBs (line/tri/quad) + fixed CPU staging. One Map +
    // one Draw per type-run replaces hundreds of micro-draws. Capacity is
    // fixed here; overflow flushes mid-run, so the hot path never allocates.
    {
        BufferDesc batchDesc;
        batchDesc.BindFlags = BIND_VERTEX_BUFFER;
        batchDesc.Usage = USAGE_DYNAMIC;
        batchDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
        batchDesc.Name = "DIS BatchLine VB";
        batchDesc.Size = sizeof(RectVertex) * k_batch_prim_verts;
        device->CreateBuffer(batchDesc, nullptr, &m_batch_line_vb_);
        batchDesc.Name = "DIS BatchTri VB";
        device->CreateBuffer(batchDesc, nullptr, &m_batch_tri_vb_);
        batchDesc.Name = "DIS BatchQuad VB";
        device->CreateBuffer(batchDesc, nullptr, &m_batch_quad_vb_);
    }
    m_batchLineVerts_.reserve(k_batch_prim_verts);
    m_batchTriVerts_.reserve(k_batch_prim_verts);
    m_batchQuadVerts_.reserve(k_batch_prim_verts);
    m_batchSpriteVerts_.reserve(k_batch_sprite_quads * 4);
    {
        BufferDesc spriteDesc;
        spriteDesc.BindFlags = BIND_VERTEX_BUFFER;
        spriteDesc.Usage = USAGE_DYNAMIC;
        spriteDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
        spriteDesc.Name = "DIS BatchSprite VB";
        spriteDesc.Size = sizeof(SpriteVertex) * k_batch_sprite_quads * 4;
        device->CreateBuffer(spriteDesc, nullptr, &m_batch_sprite_vb_);
    }
    {
        // Degenerate-linked quad list: [0,1,2,2,1,3] per quad with
        // (prevLast, nextFirst) connectors, so the strip PSO draws N quads
        // in one call with no shader changes.
        std::vector<Uint32> indices;
        indices.reserve(static_cast<size_t>(k_batch_sprite_quads) * 8);
        for (Uint32 i = 0; i < k_batch_sprite_quads; ++i) {
            const Uint32 b = i * 4;
            if (i > 0) {
                indices.push_back(b - 1);
                indices.push_back(b);
            }
            indices.push_back(b + 0);
            indices.push_back(b + 1);
            indices.push_back(b + 2);
            indices.push_back(b + 2);
            indices.push_back(b + 1);
            indices.push_back(b + 3);
        }
        BufferDesc desc;
        desc.Name = "DIS BatchSpriteIB";
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_INDEX_BUFFER;
        desc.Size = static_cast<Uint64>(indices.size() * sizeof(Uint32));
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        desc.MiscFlags = MISC_BUFFER_FLAG_NONE;
        BufferData initData;
        initData.pData = indices.data();
        initData.DataSize = desc.Size;
        device->CreateBuffer(desc, &initData, &m_batch_sprite_ib_);
    }

    {
        BufferDesc desc;
        desc.Name           = "DIS DotLine VB";
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.Usage          = USAGE_DYNAMIC;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        desc.Size           = sizeof(DotLineVertex) * 4;
        device->CreateBuffer(desc, nullptr, &m_draw_dot_line_vertex_buffer);
    }

    // H5: Immutable unit-quad VB for opacity==1.0f sprites
    {
        const SpriteVertex unitVerts[4] = {
            {{0.0f,0.0f},{0.0f,0.0f},{1,1,1,1}},
            {{1.0f,0.0f},{1.0f,0.0f},{1,1,1,1}},
            {{0.0f,1.0f},{0.0f,1.0f},{1,1,1,1}},
            {{1.0f,1.0f},{1.0f,1.0f},{1,1,1,1}},
        };
        BufferDesc desc;
        desc.Name           = "DIS Sprite Unit Quad VB";
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.Usage          = USAGE_IMMUTABLE;
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        desc.Size           = sizeof(unitVerts);
        desc.MiscFlags      = MISC_BUFFER_FLAG_NONE;
        BufferData initData;
        initData.pData    = unitVerts;
        initData.DataSize = sizeof(unitVerts);
        device->CreateBuffer(desc, &initData, &m_sprite_unit_quad_vb_);
    }

    // Phase 3: dynamic VB for batch solid rects + immutable IB
    {
        BufferDesc desc;
        desc.Name           = "DIS BatchSolidRect VB";
        desc.BindFlags      = BIND_VERTEX_BUFFER;
        desc.Usage          = USAGE_DYNAMIC;
        desc.CPUAccessFlags = CPU_ACCESS_WRITE;
        desc.Size           = sizeof(BatchRectVertexAA) * 4 * k_batch_solid_rect_max;
        device->CreateBuffer(desc, nullptr, &m_batch_solid_rect_vb_);
    }
    {
        std::vector<Uint32> batchIdx(k_batch_solid_rect_max * 6);
        for (Uint32 i = 0; i < k_batch_solid_rect_max; ++i) {
            const Uint32 b = i * 4;
            batchIdx[i*6+0]=b;   batchIdx[i*6+1]=b+1; batchIdx[i*6+2]=b+2;
            batchIdx[i*6+3]=b+2; batchIdx[i*6+4]=b+1; batchIdx[i*6+5]=b+3;
        }
        BufferDesc desc;
        desc.Name           = "DIS BatchSolidRect IB";
        desc.Usage          = USAGE_IMMUTABLE;
        desc.BindFlags      = BIND_INDEX_BUFFER;
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        desc.Size           = sizeof(Uint32) * Uint32(batchIdx.size());
        BufferData initData;
        initData.pData    = batchIdx.data();
        initData.DataSize = desc.Size;
        device->CreateBuffer(desc, &initData, &m_batch_solid_rect_ib_);
    }
    m_batch_solid_rect_indirect_supported_ =
        (device->GetAdapterInfo().DrawCommand.CapFlags &
         DRAW_COMMAND_CAP_FLAG_DRAW_INDIRECT) != 0;
    if (m_batch_solid_rect_indirect_supported_) {
        BufferDesc desc;
        desc.Name = "DIS BatchSolidRect Indirect Args";
        desc.Usage = USAGE_DEFAULT;
        desc.BindFlags = BIND_INDIRECT_DRAW_ARGS;
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        desc.Size = sizeof(Uint32) * 5;
        device->CreateBuffer(
            desc, nullptr, &m_batch_solid_rect_indirect_args_);
        m_batch_solid_rect_indirect_supported_ =
            m_batch_solid_rect_indirect_args_ != nullptr;
    }
    m_batch_solid_rect_cpu_.resize(k_batch_solid_rect_max * 4);
}

void DiligentImmediateSubmitter::setPSOs(ShaderManager& sm)
{
    // Glyph pipelines are acquired through the dedicated glyph-only provider
    // boundary (text glyph submitter G2 migration). ShaderManager remains the
    // backing implementation during migration; draw behaviour is unchanged.
    const ArtifactTextGlyphPipelineProvider glyphProvider =
        makeArtifactTextGlyphPipelineProvider(sm);
    const auto cloneGlyphPair = [](IPipelineState* pso,
                                   IShaderResourceBinding* srb) {
        return cloneSubmitterPipeline(pso, srb);
    };

    m_draw_sprite_pso_and_srb               = cloneSubmitterPipeline(sm.spritePsoAndSrb());
    m_draw_sprite_transform_pso_and_srb     = cloneSubmitterPipeline(sm.spriteTransformPsoAndSrb());
    m_draw_cloner_sprite_transform_pso_and_srb_ =
        cloneSubmitterPipeline(sm.clonerSpriteTransformPsoAndSrb());
    m_draw_masked_sprite_pso_and_srb        = cloneSubmitterPipeline(sm.maskedSpritePsoAndSrb());
    m_draw_glyph_pso_and_srb                = cloneGlyphPair(glyphProvider.glyphPipeline,
                                                              glyphProvider.glyphBinding);
    m_draw_glyph_transform_pso_and_srb      = cloneGlyphPair(glyphProvider.transformedGlyphPipeline,
                                                              glyphProvider.transformedGlyphBinding);
    m_sprite_sampler                        = sm.spriteSampler();
    m_glyph_sampler                         = glyphProvider.atlasSampler;
    m_draw_solid_rect_pso_and_srb           = cloneSubmitterPipeline(sm.solidRectPsoAndSrb());
    m_draw_solid_rect_transform_pso_and_srb = cloneSubmitterPipeline(sm.solidRectTransformPsoAndSrb());
    m_draw_gradient_rect_pso_and_srb         = cloneSubmitterPipeline(sm.gradientRectPsoAndSrb());
    m_draw_line_pso_and_srb                 = cloneSubmitterPipeline(sm.linePsoAndSrb());
    m_draw_thick_line_pso_and_srb           = cloneSubmitterPipeline(sm.thickLinePsoAndSrb());
    m_draw_dot_line_pso_and_srb             = cloneSubmitterPipeline(sm.dotLinePsoAndSrb());
    m_draw_solid_triangle_pso_and_srb       = cloneSubmitterPipeline(sm.solidTrianglePsoAndSrb());
    m_draw_checkerboard_pso_and_srb         = cloneSubmitterPipeline(sm.checkerboardPsoAndSrb());
    m_draw_grid_pso_and_srb                 = cloneSubmitterPipeline(sm.gridPsoAndSrb());
    m_draw_rect_outline_pso_and_srb         = cloneSubmitterPipeline(sm.outlinePsoAndSrb());
    m_draw_batch_solid_rect_pso_and_srb     = cloneSubmitterPipeline(sm.batchSolidRectAAPsoAndSrb());

    // H1: Pre-bind all static CBs and samplers to their SRBs once
    {
        auto bindVar = [](IShaderResourceBinding* srb, SHADER_TYPE type, const char* name, IDeviceObject* res) {
            if (srb && res)
                if (auto* v = srb->GetVariableByName(type, name)) v->Set(res);
        };
        bindVar(m_draw_solid_rect_pso_and_srb.pSRB,           SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_solid_rect_pso_and_srb.pSRB,           SHADER_TYPE_PIXEL,  "ColorBuffer",    m_draw_solid_rect_cb);
        bindVar(m_draw_solid_rect_transform_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_transform_matrix_cb);
        bindVar(m_draw_solid_rect_transform_pso_and_srb.pSRB, SHADER_TYPE_PIXEL,  "ColorBuffer",    m_draw_solid_rect_cb);
        bindVar(m_draw_gradient_rect_pso_and_srb.pSRB,        SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_transform_matrix_cb);
        bindVar(m_draw_line_pso_and_srb.pSRB,                 SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_thick_line_pso_and_srb.pSRB,           SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_dot_line_pso_and_srb.pSRB,             SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_dot_line_pso_and_srb.pSRB,             SHADER_TYPE_PIXEL,  "DotLineCB",      m_draw_dot_line_cb);
        bindVar(m_draw_solid_triangle_pso_and_srb.pSRB,       SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_checkerboard_pso_and_srb.pSRB,         SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_checkerboard_pso_and_srb.pSRB,         SHADER_TYPE_PIXEL,  "ColorBuffer",    m_draw_solid_rect_cb);
        bindVar(m_draw_checkerboard_pso_and_srb.pSRB,         SHADER_TYPE_PIXEL,  "ViewerHelperCB", m_draw_viewer_helper_cb);
        bindVar(m_draw_grid_pso_and_srb.pSRB,                 SHADER_TYPE_VERTEX, "TransformCB",    m_draw_solid_rect_trnsform_cb);
        bindVar(m_draw_grid_pso_and_srb.pSRB,                 SHADER_TYPE_PIXEL,  "ColorBuffer",    m_draw_solid_rect_cb);
        bindVar(m_draw_grid_pso_and_srb.pSRB,                 SHADER_TYPE_PIXEL,  "ViewerHelperCB", m_draw_viewer_helper_cb);
        bindVar(m_draw_gradient_rect_pso_and_srb.pSRB,        SHADER_TYPE_PIXEL,  "GradientCB", m_draw_gradient_cb);
        bindVar(m_draw_sprite_pso_and_srb.pSRB,               SHADER_TYPE_VERTEX, "TransformCB",    m_draw_sprite_cb);
        if (m_sprite_sampler)
            bindVar(m_draw_sprite_pso_and_srb.pSRB,           SHADER_TYPE_PIXEL,  "g_sampler",      m_sprite_sampler);
        bindVar(m_draw_sprite_transform_pso_and_srb.pSRB,     SHADER_TYPE_VERTEX, "TransformCB",    m_draw_sprite_transform_matrix_cb);
        bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_transform_matrix_cb);
        bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_VERTEX, "ClonerSpriteCB", m_draw_cloner_sprite_cb_);
        if (m_sprite_sampler)
            bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_PIXEL, "g_sampler", m_sprite_sampler);
        if (m_sprite_sampler)
            bindVar(m_draw_sprite_transform_pso_and_srb.pSRB, SHADER_TYPE_PIXEL,  "g_sampler",      m_sprite_sampler);
        bindVar(m_draw_masked_sprite_pso_and_srb.pSRB,        SHADER_TYPE_VERTEX, "TransformCB",    m_draw_sprite_cb);
        if (m_sprite_sampler)
            bindVar(m_draw_masked_sprite_pso_and_srb.pSRB,    SHADER_TYPE_PIXEL,  "g_sampler",      m_sprite_sampler);
        bindVar(m_draw_glyph_pso_and_srb.pSRB,                SHADER_TYPE_VERTEX, "TransformCB",    m_draw_sprite_cb);
        bindVar(m_draw_glyph_transform_pso_and_srb.pSRB,      SHADER_TYPE_VERTEX, "TransformCB",    m_draw_sprite_transform_matrix_cb);
        ISampler* gSampler = m_glyph_sampler ? m_glyph_sampler.RawPtr()
                           : (m_sprite_sampler ? m_sprite_sampler.RawPtr() : nullptr);
        if (gSampler) {
            bindVar(m_draw_glyph_pso_and_srb.pSRB,           SHADER_TYPE_PIXEL, "g_sampler", gSampler);
            bindVar(m_draw_glyph_transform_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "g_sampler", gSampler);
        }
    }
    // H1: Cache variable pointers for per-draw texture SRV updates
    m_var_sprite_gTexture_      = m_draw_sprite_pso_and_srb.pSRB
        ? m_draw_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_spriteXform_gTexture_ = m_draw_sprite_transform_pso_and_srb.pSRB
        ? m_draw_sprite_transform_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_clonerGridOutput_ = m_draw_cloner_sprite_transform_pso_and_srb_.pSRB
        ? m_draw_cloner_sprite_transform_pso_and_srb_.pSRB->GetVariableByName(SHADER_TYPE_VERTEX, "g_ClonerGridOutput") : nullptr;
    m_var_clonerSprite_gTexture_ = m_draw_cloner_sprite_transform_pso_and_srb_.pSRB
        ? m_draw_cloner_sprite_transform_pso_and_srb_.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_maskedSprite_gScene_  = m_draw_masked_sprite_pso_and_srb.pSRB
        ? m_draw_masked_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_scene") : nullptr;
    m_var_maskedSprite_gMask_   = m_draw_masked_sprite_pso_and_srb.pSRB
        ? m_draw_masked_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_mask") : nullptr;
    m_var_glyph_gTexture_       = m_draw_glyph_pso_and_srb.pSRB
        ? m_draw_glyph_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_glyphXform_gTexture_  = m_draw_glyph_transform_pso_and_srb.pSRB
        ? m_draw_glyph_transform_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;

    m_shaderManager_ = &sm;
    m_pipelineGeneration_ = sm.pipelineGeneration();
}

void DiligentImmediateSubmitter::refreshGraphicsPipelinesIfStale()
{
    if (m_shaderManager_ == nullptr)
    {
        return;
    }
    const std::uint64_t generation = m_shaderManager_->pipelineGeneration();
    if (generation == m_pipelineGeneration_)
    {
        return;
    }
    m_pipelineGeneration_ = generation;

    bool changed = false;
    const auto refreshOne = [&](PSOAndSRB& member, const PSOAndSRB& current) {
        if (current.pPSO != nullptr && current.pPSO != member.pPSO)
        {
            member = cloneSubmitterPipeline(current);
            changed = true;
        }
    };
    refreshOne(m_draw_sprite_pso_and_srb, m_shaderManager_->spritePsoAndSrb());
    refreshOne(m_draw_sprite_transform_pso_and_srb, m_shaderManager_->spriteTransformPsoAndSrb());
    refreshOne(m_draw_masked_sprite_pso_and_srb, m_shaderManager_->maskedSpritePsoAndSrb());
    refreshOne(m_draw_glyph_pso_and_srb, m_shaderManager_->glyphQuadPsoAndSrb());
    refreshOne(m_draw_line_pso_and_srb, m_shaderManager_->linePsoAndSrb());
    refreshOne(m_draw_thick_line_pso_and_srb, m_shaderManager_->thickLinePsoAndSrb());
    refreshOne(m_draw_solid_triangle_pso_and_srb, m_shaderManager_->solidTrianglePsoAndSrb());
    refreshOne(m_draw_dot_line_pso_and_srb, m_shaderManager_->dotLinePsoAndSrb());
    refreshOne(m_draw_solid_rect_pso_and_srb, m_shaderManager_->solidRectPsoAndSrb());
    refreshOne(m_draw_solid_rect_transform_pso_and_srb, m_shaderManager_->solidRectTransformPsoAndSrb());
    refreshOne(m_draw_gradient_rect_pso_and_srb, m_shaderManager_->gradientRectPsoAndSrb());
    refreshOne(m_draw_rect_outline_pso_and_srb, m_shaderManager_->outlinePsoAndSrb());
    refreshOne(m_draw_checkerboard_pso_and_srb, m_shaderManager_->checkerboardPsoAndSrb());
    refreshOne(m_draw_grid_pso_and_srb, m_shaderManager_->gridPsoAndSrb());
    refreshOne(m_draw_batch_solid_rect_pso_and_srb, m_shaderManager_->batchSolidRectAAPsoAndSrb());
    if (m_shaderManager_->hasClonerSpriteTransformPipeline())
    {
        refreshOne(m_draw_cloner_sprite_transform_pso_and_srb_,
                   m_shaderManager_->clonerSpriteTransformPsoAndSrb());
    }
    if (!changed)
    {
        return;
    }

    // Rebind this submitter's own resources and recache variable pointers,
    // mirroring the setPSOs() pre-bind block for the refreshed pipelines.
    auto bindVar = [](IShaderResourceBinding* srb, SHADER_TYPE type, const char* name, IDeviceObject* res) {
        if (srb && res)
            if (auto* v = srb->GetVariableByName(type, name)) v->Set(res);
    };
    bindVar(m_draw_sprite_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_cb);
    if (m_sprite_sampler)
        bindVar(m_draw_sprite_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "g_sampler", m_sprite_sampler);
    bindVar(m_draw_sprite_transform_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_transform_matrix_cb);
    if (m_sprite_sampler)
        bindVar(m_draw_sprite_transform_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "g_sampler", m_sprite_sampler);
    bindVar(m_draw_masked_sprite_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_cb);
    if (m_sprite_sampler)
        bindVar(m_draw_masked_sprite_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "g_sampler", m_sprite_sampler);
    bindVar(m_draw_glyph_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_cb);
    ISampler* gSampler = m_glyph_sampler ? m_glyph_sampler.RawPtr()
                       : (m_sprite_sampler ? m_sprite_sampler.RawPtr() : nullptr);
    if (gSampler)
        bindVar(m_draw_glyph_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "g_sampler", gSampler);
    bindVar(m_draw_line_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_thick_line_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_solid_triangle_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_dot_line_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_dot_line_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "DotLineCB", m_draw_dot_line_cb);
    bindVar(m_draw_solid_rect_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_solid_rect_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ColorBuffer", m_draw_solid_rect_cb);
    bindVar(m_draw_solid_rect_transform_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_transform_matrix_cb);
    bindVar(m_draw_solid_rect_transform_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ColorBuffer", m_draw_solid_rect_cb);
    bindVar(m_draw_gradient_rect_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_transform_matrix_cb);
    bindVar(m_draw_gradient_rect_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "GradientCB", m_draw_gradient_cb);
    bindVar(m_draw_rect_outline_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_rect_outline_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ColorBuffer", m_draw_solid_rect_cb);
    bindVar(m_draw_rect_outline_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "OutlineParams", m_draw_outline_params_cb);
    bindVar(m_draw_checkerboard_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_checkerboard_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ColorBuffer", m_draw_solid_rect_cb);
    bindVar(m_draw_checkerboard_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ViewerHelperCB", m_draw_viewer_helper_cb);
    bindVar(m_draw_grid_pso_and_srb.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_solid_rect_trnsform_cb);
    bindVar(m_draw_grid_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ColorBuffer", m_draw_solid_rect_cb);
    bindVar(m_draw_grid_pso_and_srb.pSRB, SHADER_TYPE_PIXEL, "ViewerHelperCB", m_draw_viewer_helper_cb);
    bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_VERTEX, "TransformCB", m_draw_sprite_transform_matrix_cb);
    bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_VERTEX, "ClonerSpriteCB", m_draw_cloner_sprite_cb_);
    if (m_sprite_sampler)
        bindVar(m_draw_cloner_sprite_transform_pso_and_srb_.pSRB, SHADER_TYPE_PIXEL, "g_sampler", m_sprite_sampler);

    m_var_sprite_gTexture_ = m_draw_sprite_pso_and_srb.pSRB
        ? m_draw_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_spriteXform_gTexture_ = m_draw_sprite_transform_pso_and_srb.pSRB
        ? m_draw_sprite_transform_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_maskedSprite_gScene_ = m_draw_masked_sprite_pso_and_srb.pSRB
        ? m_draw_masked_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_scene") : nullptr;
    m_var_maskedSprite_gMask_ = m_draw_masked_sprite_pso_and_srb.pSRB
        ? m_draw_masked_sprite_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_mask") : nullptr;
    m_var_glyph_gTexture_ = m_draw_glyph_pso_and_srb.pSRB
        ? m_draw_glyph_pso_and_srb.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_var_clonerGridOutput_ = m_draw_cloner_sprite_transform_pso_and_srb_.pSRB
        ? m_draw_cloner_sprite_transform_pso_and_srb_.pSRB->GetVariableByName(SHADER_TYPE_VERTEX, "g_ClonerGridOutput") : nullptr;
    m_var_clonerSprite_gTexture_ = m_draw_cloner_sprite_transform_pso_and_srb_.pSRB
        ? m_draw_cloner_sprite_transform_pso_and_srb_.pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_texture") : nullptr;
    m_currentPSO_ = nullptr;
}

void DiligentImmediateSubmitter::destroy()
{
    m_draw_sprite_vertex_buffer             = nullptr;
    m_draw_solid_rect_vertex_buffer         = nullptr;
    m_draw_solid_triangle_vertex_buffer     = nullptr;
    m_draw_solid_circle_vertex_buffer       = nullptr;
    m_draw_thick_line_vertex_buffer         = nullptr;
    m_draw_dot_line_vertex_buffer         = nullptr;
    m_batch_line_vb_                        = nullptr;
    m_batch_tri_vb_                         = nullptr;
    m_batch_quad_vb_                        = nullptr;
    m_batch_sprite_vb_                      = nullptr;
    m_batch_sprite_ib_                      = nullptr;
    m_batchSpriteVerts_.clear();
    m_batchSpriteSRV_ = nullptr;
    m_batchSpriteActive_ = false;
    m_batchLineVerts_.clear();
    m_batchTriVerts_.clear();
    m_batchQuadVerts_.clear();
    m_batchLineActive_ = m_batchTriActive_ = m_batchQuadActive_ = false;
    m_batchQuadHasLast_ = false;
    m_draw_solid_rect_index_buffer          = nullptr;
    m_draw_sprite_cb                        = nullptr;
    m_draw_sprite_transform_matrix_cb       = nullptr;
    m_draw_cloner_sprite_cb_                 = nullptr;
    m_draw_solid_rect_cb                    = nullptr;
    m_draw_solid_rect_trnsform_cb           = nullptr;
    m_draw_solid_rect_transform_matrix_cb   = nullptr;
    m_draw_viewer_helper_cb                 = nullptr;
    m_draw_gradient_cb                      = nullptr;
    m_draw_dot_line_cb                      = nullptr;
    m_draw_outline_params_cb                = nullptr;
    m_sprite_sampler                        = nullptr;
    m_glyph_sampler                         = nullptr;
    m_glyph_atlas_texture                   = nullptr;
    m_glyph_atlas_srv                       = nullptr;
    m_device                                = nullptr;
    m_shaderManager_                        = nullptr;
    m_draw_sprite_pso_and_srb               = {};
    m_draw_sprite_transform_pso_and_srb     = {};
    m_draw_cloner_sprite_transform_pso_and_srb_ = {};
    m_draw_masked_sprite_pso_and_srb        = {};
    m_draw_glyph_pso_and_srb                = {};
    m_draw_glyph_transform_pso_and_srb      = {};
    m_draw_solid_rect_pso_and_srb           = {};
    m_draw_solid_rect_transform_pso_and_srb = {};
    m_draw_line_pso_and_srb                 = {};
    m_draw_thick_line_pso_and_srb           = {};
    m_draw_dot_line_pso_and_srb             = {};
    m_draw_solid_triangle_pso_and_srb       = {};
    m_draw_checkerboard_pso_and_srb         = {};
    m_draw_grid_pso_and_srb                 = {};
    m_draw_rect_outline_pso_and_srb         = {};
    m_frameCostStats_                       = nullptr;
    m_primitiveRenderer3D_                  = nullptr;
    m_deferredPrimitiveRendererOwnsState_ = false;
    m_particleRenderer_                     = nullptr;
    m_sprite_unit_quad_vb_                  = nullptr;
    m_draw_solid_rect_unit_quad_vb_        = nullptr;
    m_currentPSO_                           = nullptr;
    m_var_sprite_gTexture_                  = nullptr;
    m_var_spriteXform_gTexture_             = nullptr;
    m_var_clonerGridOutput_                  = nullptr;
    m_var_clonerSprite_gTexture_             = nullptr;
    m_var_maskedSprite_gScene_              = nullptr;
    m_var_maskedSprite_gMask_               = nullptr;
    m_var_glyph_gTexture_                   = nullptr;
    m_var_glyphXform_gTexture_              = nullptr;
    m_deferredCtx_                          = nullptr;
    m_batch_solid_rect_vb_                  = nullptr;
    m_batch_solid_rect_ib_                  = nullptr;
    m_batch_solid_rect_indirect_args_       = nullptr;
    m_batch_solid_rect_indirect_supported_  = false;
    m_draw_batch_solid_rect_pso_and_srb     = {};
    m_batch_solid_rect_cpu_.clear();
    m_batchSolidRectCount_                  = 0;
}

void DiligentImmediateSubmitter::setFrameCostStats(ArtifactCore::RenderCostStats* stats)
{
    m_frameCostStats_ = stats;
}

void DiligentImmediateSubmitter::setDeferredContext(RefCntAutoPtr<IDeviceContext> deferred)
{
    m_deferredCtx_ = std::move(deferred);
}

void DiligentImmediateSubmitter::setViewportState(
    const RenderViewportState& state)
{
    m_viewportState_ = state;
    if (m_primitiveRenderer3D_) {
        m_primitiveRenderer3D_->setViewportState(state);
    }
}

void DiligentImmediateSubmitter::setPrimitiveRenderer3D(
    PrimitiveRenderer3D* renderer, bool recorderOwnsState)
{
    m_primitiveRenderer3D_ = renderer;
    m_deferredPrimitiveRendererOwnsState_ =
        renderer != nullptr && recorderOwnsState;
    if (m_primitiveRenderer3D_) {
        m_primitiveRenderer3D_->setViewportState(m_viewportState_);
    }
}

void DiligentImmediateSubmitter::applyViewportState(
    IDeviceContext* context) const
{
    if (!context || !m_viewportState_.enabled ||
        m_viewportState_.targetWidth == 0 ||
        m_viewportState_.targetHeight == 0) {
        return;
    }

    Viewport viewport{};
    viewport.TopLeftX = m_viewportState_.x;
    viewport.TopLeftY = m_viewportState_.y;
    viewport.Width = m_viewportState_.width;
    viewport.Height = m_viewportState_.height;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    context->SetViewports(1, &viewport, m_viewportState_.targetWidth,
                          m_viewportState_.targetHeight);

    const Rect scissor{
        static_cast<Int32>(std::lround(m_viewportState_.x)),
        static_cast<Int32>(std::lround(m_viewportState_.y)),
        static_cast<Int32>(std::lround(m_viewportState_.x +
                                       m_viewportState_.width)),
        static_cast<Int32>(std::lround(m_viewportState_.y +
                                       m_viewportState_.height))};
    context->SetScissorRects(1, &scissor, m_viewportState_.targetWidth,
                             m_viewportState_.targetHeight);
}

void DiligentImmediateSubmitter::setParticleRenderer(ArtifactCore::ParticleRenderer* renderer)
{
    m_particleRenderer_ = renderer;
}

bool DiligentImmediateSubmitter::clonerSpriteGpuReady() const noexcept
{
    return m_draw_cloner_sprite_transform_pso_and_srb_.pPSO &&
           m_draw_cloner_sprite_transform_pso_and_srb_.pSRB &&
           m_var_clonerGridOutput_ && m_var_clonerSprite_gTexture_ &&
           m_draw_cloner_sprite_cb_ && m_draw_sprite_transform_matrix_cb &&
           m_sprite_unit_quad_vb_ && m_draw_solid_rect_index_buffer &&
           m_sprite_sampler;
}

void DiligentImmediateSubmitter::beginFrameDebugCapture()
{
    m_currentFrameDebugPasses_.clear();
}

void DiligentImmediateSubmitter::endFrameDebugCapture()
{
    m_currentFrameDebugPasses_.swap(m_lastFrameDebugPasses_);
}

void DiligentImmediateSubmitter::setFrameDebugCaptureEnabled(bool enabled)
{
    m_frameDebugCaptureEnabled_ = enabled;
}

std::vector<ArtifactCore::FrameDebugPassRecord> DiligentImmediateSubmitter::frameDebugPasses() const
{
    return m_lastFrameDebugPasses_;
}

void DiligentImmediateSubmitter::recordDebugPass(ArtifactCore::FrameDebugPassRecord&& pass)
{
    if (!m_frameDebugCaptureEnabled_) {
        return;
    }
    m_currentFrameDebugPasses_.push_back(std::move(pass));
}

void DiligentImmediateSubmitter::submit(RenderCommandBuffer& buf, IDeviceContext* ctx)
{
    if (!ctx) { buf.reset(); return; }
    (void)submitImpl(buf, ctx, ctx->GetDesc().ContextId, false, nullptr);
}

bool DiligentImmediateSubmitter::recordDeferred(
    RenderCommandBuffer& buf, Uint32 immediateContextId,
    RefCntAutoPtr<ICommandList>& outCommandList,
    Uint32 minimumWorkUnits)
{
    outCommandList = nullptr;
    if (!canRecordDeferred(buf, 0, minimumWorkUnits)) return false;
    return submitImpl(buf, nullptr, immediateContextId, true,
                      std::addressof(outCommandList));
}

bool DiligentImmediateSubmitter::prepareDeferredGlyphPackets(
    RenderCommandBuffer& buffer, IDeviceContext* immediateContext)
{
    auto& prepared = buffer.preparedGlyphs();
    prepared.removeAll();
    buffer.setPreparedGlyphAtlasSRV(nullptr);
    bool hasGlyphPacket = false;
    for (auto& packet : buffer.packetsMutable()) {
        if (auto* glyph = std::get_if<GlyphTextPkt>(&packet)) {
            glyph->prepared = false;
            glyph->preparedGlyphOffset = 0;
            glyph->preparedGlyphCount = 0;
            hasGlyphPacket = true;
        } else if (auto* glyph = std::get_if<GlyphTextXformPkt>(&packet)) {
            glyph->prepared = false;
            glyph->preparedGlyphOffset = 0;
            glyph->preparedGlyphCount = 0;
            hasGlyphPacket = true;
        }
    }
    if (!hasGlyphPacket) return true;

    // The owner submit path creates the atlas texture. This path only
    // updates an established texture before a recording worker is dispatched.
    if (!immediateContext || !m_device || !m_glyph_atlas_texture ||
        !m_glyph_atlas_srv || m_glyph_atlas.dirtyRegion().fullUpload) {
        return false;
    }

    const auto failPreparation = [&]() {
        prepared.removeAll();
        buffer.setPreparedGlyphAtlasSRV(nullptr);
        for (auto& packet : buffer.packetsMutable()) {
            if (auto* glyph = std::get_if<GlyphTextPkt>(&packet)) {
                glyph->prepared = false;
                glyph->preparedGlyphOffset = 0;
                glyph->preparedGlyphCount = 0;
            } else if (auto* glyph = std::get_if<GlyphTextXformPkt>(&packet)) {
                glyph->prepared = false;
                glyph->preparedGlyphOffset = 0;
                glyph->preparedGlyphCount = 0;
            }
        }
        return false;
    };

    const auto prepareText = [&](auto& packet) {
        if (packet.text.isEmpty() || packet.rect.width() <= 0.0 ||
            packet.rect.height() <= 0.0) {
            packet.prepared = true;
            return true;
        }
        const TextStyle style = textStyleFromQFont(packet.font);
        const ParagraphStyle paragraph = paragraphStyleFromRectAndAlignment(
            packet.rect, static_cast<Qt::Alignment>(packet.alignment));
        const auto glyphs = shapeGlyphsForRender(packet.text, style, paragraph);
        if (glyphs.size() > m_glyph_submission_scratch_.capacity()) {
            return false;
        }
        packet.preparedGlyphOffset = prepared.size();
        if (glyphs.empty()) {
            packet.prepared = true;
            return true;
        }

        const size_t fontHash = resolvedGlyphFontHash(packet.font);
        for (const auto& glyph : glyphs) {
            const auto& resolved = resolvedGlyphFont(
                packet.font, fontHash, glyph.charCode, glyph.renderMode,
                glyph.shapedGlyphIndex, glyph.clusterText,
                glyph.isEmojiSequence);
            const GlyphRect glyphRect =
                m_glyph_atlas.acquire(resolved.key, resolved.font);
            if (m_glyph_atlas.dirtyRegion().fullUpload ||
                prepared.size() >= RenderCommandBuffer::kPreparedGlyphCapacity) {
                return false;
            }
            if (!glyphRect.valid) continue;
            PreparedGlyphSubmission submission;
            submission.basePosition = glyph.basePosition;
            submission.offsetPosition = glyph.offsetPosition;
            submission.offsetRotation = glyph.offsetRotation;
            submission.offsetScale = glyph.offsetScale;
            submission.offsetOpacity = glyph.offsetOpacity;
            submission.rect = glyphRect;
            prepared.append(std::move(submission));
        }
        packet.preparedGlyphCount = prepared.size() -
                                    packet.preparedGlyphOffset;
        packet.prepared = true;
        return true;
    };

    for (auto& packet : buffer.packetsMutable()) {
        bool ok = true;
        if (auto* glyph = std::get_if<GlyphTextPkt>(&packet)) {
            ok = prepareText(*glyph);
        } else if (auto* glyph = std::get_if<GlyphTextXformPkt>(&packet)) {
            ok = prepareText(*glyph);
        }
        if (!ok) return failPreparation();
    }

    if (!prepared.isEmpty() &&
        !updateGlyphAtlasTexture(m_device, immediateContext, m_glyph_atlas,
                                 m_glyph_atlas_texture, m_glyph_atlas_srv)) {
        return failPreparation();
    }
    if (!prepared.isEmpty()) {
        buffer.setPreparedGlyphAtlasSRV(m_glyph_atlas_srv);
    }
    return true;
}

bool DiligentImmediateSubmitter::canRecordDeferred(
    const RenderCommandBuffer& buf,
    Uint32 additionalGizmoVertexCount,
    Uint32 minimumWorkUnits) const noexcept
{
    if (minimumWorkUnits == 0) return false;
    const Uint32 localGizmoVertexCount = m_primitiveRenderer3D_
        ? m_primitiveRenderer3D_->pendingGizmoVertexCount()
        : 0u;
    if (additionalGizmoVertexCount >
        std::numeric_limits<Uint32>::max() - localGizmoVertexCount) {
        return false;
    }
    const Uint32 gizmoVertexCount = localGizmoVertexCount +
                                    additionalGizmoVertexCount;
    if (!m_deferredCtx_ || m_frameDebugCaptureEnabled_ || m_frameCostStats_ ||
        !buf.targetRTV() ||
        (gizmoVertexCount > 0 &&
         (!m_primitiveRenderer3D_ ||
          !m_deferredPrimitiveRendererOwnsState_ ||
          !m_primitiveRenderer3D_->hasGizmoPipelineBindings()))) {
        return false;
    }
    // Accepted packets either use recorder-local state or carry retained
    // references to every external GPU resource read while recording. Packet
    // types that consult mutable renderer/cache state remain on the owner.
    // Large MPM surfaces add bounded-work units for each full primitive staging
    // buffer they require; packet count alone would keep a single expensive
    // surface on the caller even though it can generate many worker draw calls.
    // Large particle packets also account for their uploaded instance payload;
    // one UpdateBuffer can copy several megabytes before recording the draw.
    constexpr std::size_t kMaximumDeferredWorkUnits = 16;
    constexpr std::size_t kParticleVerticesPerDeferredWorkUnit = 4096;
    constexpr std::size_t kGizmoVerticesPerDeferredWorkUnit = 256;
    std::size_t deferredWorkUnits = 0;
    if (gizmoVertexCount > 0) {
        deferredWorkUnits = gizmoVertexCount /
                            kGizmoVerticesPerDeferredWorkUnit;
    }
    for (const auto& packet : buf.packets()) {
        if (!std::holds_alternative<SolidRectPkt>(packet) &&
            !std::holds_alternative<SolidRectXformPkt>(packet) &&
            !std::holds_alternative<SolidCirclePkt>(packet) &&
            !std::holds_alternative<SpritePkt>(packet) &&
            !std::holds_alternative<SpriteXformPkt>(packet) &&
            !std::holds_alternative<AtlasSpritePkt>(packet) &&
            !std::holds_alternative<AtlasSpriteXformPkt>(packet) &&
            !std::holds_alternative<ClonerGridDispatchPkt>(packet) &&
            !std::holds_alternative<ClonerSpriteXformPkt>(packet) &&
            !std::holds_alternative<TexturedTriangleXformPkt>(packet) &&
            !std::holds_alternative<MaskedSpritePkt>(packet) &&
            !std::holds_alternative<ParticlePkt>(packet) &&
            !std::holds_alternative<LinePkt>(packet) &&
            !std::holds_alternative<QuadPkt>(packet) &&
            !std::holds_alternative<GradientRectPkt>(packet) &&
            !std::holds_alternative<DotLinePkt>(packet) &&
            !std::holds_alternative<MpmSurfacePkt>(packet) &&
            !std::holds_alternative<CheckerboardPkt>(packet) &&
            !std::holds_alternative<GridPkt>(packet) &&
            !std::holds_alternative<RectOutlinePkt>(packet) &&
            !std::holds_alternative<SolidTriPkt>(packet) &&
            !std::holds_alternative<GradientTriPkt>(packet) &&
            !std::holds_alternative<GlyphTextPkt>(packet) &&
            !std::holds_alternative<GlyphTextXformPkt>(packet) &&
            !(m_primitiveRenderer3D_ &&
              m_deferredPrimitiveRendererOwnsState_ &&
              (std::holds_alternative<BillboardPkt>(packet) ||
               std::holds_alternative<CardPkt>(packet) ||
               std::holds_alternative<TexturedCardPkt>(packet) ||
               std::holds_alternative<ShapeTrianglesPkt>(packet)))) {
            return false;
        }
        if (const auto* glyph = std::get_if<GlyphTextPkt>(&packet);
            glyph && (!glyph->prepared ||
                      glyph->preparedGlyphOffset >
                          buf.preparedGlyphs().size() ||
                      glyph->preparedGlyphCount >
                          buf.preparedGlyphs().size() -
                              glyph->preparedGlyphOffset ||
                      (glyph->preparedGlyphCount > 0 &&
                       !buf.preparedGlyphAtlasSRV()))) {
            return false;
        }
        if (const auto* glyph = std::get_if<GlyphTextXformPkt>(&packet);
            glyph && (!glyph->prepared ||
                      glyph->preparedGlyphOffset >
                          buf.preparedGlyphs().size() ||
                      glyph->preparedGlyphCount >
                          buf.preparedGlyphs().size() -
                              glyph->preparedGlyphOffset ||
                      (glyph->preparedGlyphCount > 0 &&
                       !buf.preparedGlyphAtlasSRV()))) {
            return false;
        }
        if (const auto* shape = std::get_if<ShapeTrianglesPkt>(&packet);
            shape && shape->vertices.size() >
                         PrimitiveRenderer3D::kInitialShapeVertexCapacity) {
            // The recorder's shape VB is created with this fixed capacity at
            // initialization. Larger geometry stays on the owner path rather
            // than creating a GPU buffer from the recording worker.
            return false;
        }
        std::size_t packetWorkUnits = 1;
        if (const auto* surface = std::get_if<MpmSurfacePkt>(&packet)) {
            packetWorkUnits += surface->vertices.size() / k_batch_prim_verts;
        }
        if (const auto* particle = std::get_if<ParticlePkt>(&packet)) {
            if (!m_particleRenderer_) return false;
            const ParticleRenderOptions additive{};
            ParticleRenderOptions alpha = additive;
            alpha.blend = ParticleBlendPolicy::Alpha;
            if (particle->data.options != additive &&
                particle->data.options != alpha) {
                return false;
            }
            packetWorkUnits +=
                particle->data.particles.size() /
                kParticleVerticesPerDeferredWorkUnit;
        }
        deferredWorkUnits = std::min(
            kMaximumDeferredWorkUnits, deferredWorkUnits + packetWorkUnits);
    }
    return deferredWorkUnits >= static_cast<std::size_t>(minimumWorkUnits);
}

void DiligentImmediateSubmitter::finishDeferredFrame()
{
    if (m_deferredCtx_) m_deferredCtx_->FinishFrame();
}

bool DiligentImmediateSubmitter::submitImpl(
    RenderCommandBuffer& buf, IDeviceContext* ctx, Uint32 immediateContextId,
    bool recordOnly, RefCntAutoPtr<ICommandList>* outCommandList)
{
    refreshGraphicsPipelinesIfStale();
    ArtifactCore::ScopedPerformanceTimer _profSubmit2D("Submit2DAndGizmo3D");
    if (!recordOnly && !ctx) { buf.reset(); return false; }
    const auto gizmoVertexCount = m_primitiveRenderer3D_
        ? m_primitiveRenderer3D_->pendingGizmoVertexCount()
        : 0u;
    if (buf.empty() && gizmoVertexCount == 0) { buf.reset(); return false; }
    auto* pRTV = buf.targetRTV();
    if (!pRTV) {
        buf.reset();
        if (gizmoVertexCount > 0 && m_primitiveRenderer3D_ && ctx) {
            m_primitiveRenderer3D_->flushGizmo3DWithContext(ctx);
        }
        return false;
    }

    // Tiny serial viewport batches do not amortize command-list handoff.
    // Keep those small batches on the immediate stream; eligible packet types
    // record on recordCtx in packet order.
    constexpr std::size_t kMinimumDeferredPackets = 16;
    const auto packetCount = buf.packets().size();
    const bool meetsDeferredWorkThreshold =
        packetCount >= kMinimumDeferredPackets ||
        gizmoVertexCount >= kMinimumDeferredPackets - packetCount;
    const bool useDeferredCtx = recordOnly || (m_deferredCtx_ && meetsDeferredWorkThreshold);
    static const bool profileSubmitStages =
        qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
        qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") != QStringLiteral("0");
    static thread_local unsigned int submitStageSamples = 0;
    const bool sampleSubmitStages = profileSubmitStages && submitStageSamples < 4096;
    QElapsedTimer submitStageTimer;
    if (sampleSubmitStages) submitStageTimer.start();
    qint64 finishListNs = 0, executeNs = 0, finishFrameNs = 0;


    // Phase 7a: record into deferred context, then execute on immediate
    IDeviceContext* recordCtx = ctx;
    if (useDeferredCtx) {
        m_deferredCtx_->Begin(immediateContextId);
        recordCtx = m_deferredCtx_.RawPtr();
    }
    recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D");
    recordCtx->SetRenderTargets(1, &pRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION); // H2
    applyViewportState(recordCtx);
    m_currentPSO_ = nullptr; // H3: reset PSO dedup state per submit
    m_batchSolidRectCount_ = 0;
    // The transformed-rectangle batch produced a clear-only frame on the
    // swap-chain path in an earlier iteration, and the regression could not be
    // reproduced from static review.  Batching is therefore now runtime
    // switchable so the two candidate causes (the AA batched PSO itself, and the
    // DrawIndexedIndirect fallback used for runs of 64+ rects) can be isolated
    // without rebuilding.  Set ARTIFACT_SOLIDRECT_BATCH=0 to fall back to the
    // proven per-packet submitter.
    // Startup flags are resolved once (JSON > env > default, per
    // docs/technical/STARTUP_FLAGS_CONTRACT_2026-09-29.md); re-reading the
    // config store on every submit would put a QString + QVariant lookup on the
    // per-frame path.
    static const bool batchEnabled = solidRectBatchDebugFlag(
        "ARTIFACT_SOLIDRECT_BATCH", "Render/SolidRectBatch", 1) != 0;
    static const bool indirectEnabled = solidRectBatchDebugFlag(
        "ARTIFACT_SOLIDRECT_INDIRECT", "Render/SolidRectIndirect", 0) != 0;
    static const bool verboseEnabled = solidRectBatchDebugFlag(
        "ARTIFACT_SOLIDRECT_VERBOSE", "Render/SolidRectVerbose", 0) != 0;
    // One log per submit keeps the diagnostic available without turning a
    // per-frame path into a log source; the AGENTS.md hot-path rule requires the
    // verbose branch to be opt-in and not evaluated unconditionally.
    int solidRectBatchLogBudget = verboseEnabled ? 1 : 0;
    const auto solidRectBatchVerbose = [&]() {
        return solidRectBatchLogBudget > 0 && (solidRectBatchLogBudget--, true);
    };
    const bool batchReady = batchEnabled
                         && m_batch_solid_rect_vb_ && m_batch_solid_rect_ib_
                         && m_draw_batch_solid_rect_pso_and_srb.pPSO
                         && !m_batch_solid_rect_cpu_.empty();

    // A batchReady=false fallback that is actually caused by a missing resource
    // (rather than the switch being off) is the failure mode that silently keeps
    // the proven path alive forever.  Report it once so it is not invisible.
    if (batchEnabled && !batchReady && solidRectBatchVerbose()) {
        qWarning().noquote()
            << "[SolidRectBatch] batchEnabled but not ready:"
            << " vb=" << (m_batch_solid_rect_vb_ ? "ok" : "null")
            << " ib=" << (m_batch_solid_rect_ib_ ? "ok" : "null")
            << " pso=" << (m_draw_batch_solid_rect_pso_and_srb.pPSO ? "ok" : "null")
            << " cpu=" << (m_batch_solid_rect_cpu_.empty() ? "empty" : "ok");
    }

    // Flush all accumulated SolidRectPkts as a single batched draw call
    auto flushSolidRectBatch = [&]() {
        if (m_batchSolidRectCount_ == 0) return;
        if (solidRectBatchVerbose()) {
            // One-shot per submit so a regression is observable without turning
            // the hot path into a log source.  The vertex range actually written
            // is the thing worth checking: a zero/small count here with a
            // clear-only frame means the draw is fine but the batch never filled.
            qWarning().noquote()
                << "[SolidRectBatch] flush count=" << m_batchSolidRectCount_
                << " indirect=" << (indirectEnabled ? 1 : 0)
                << " indirectSupported=" << (m_batch_solid_rect_indirect_supported_ ? 1 : 0)
                << " vbSize=" << m_batch_solid_rect_vb_->GetDesc().Size
                << " ibSize=" << m_batch_solid_rect_ib_->GetDesc().Size
                << " pso=" << (m_draw_batch_solid_rect_pso_and_srb.pPSO ? "ok" : "null");
        }
        if (!mapWriteDiscard(recordCtx, m_batch_solid_rect_vb_,
                m_batch_solid_rect_cpu_.data(),
                sizeof(BatchRectVertexAA) * Uint32(m_batchSolidRectCount_) * 4,
                m_frameCostStats_)) {
            // Do not draw stale GPU data at this batch's position in the stream.
            m_batchSolidRectCount_ = 0;
            return;
        }
        recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.SolidRect");
        if (m_currentPSO_ != m_draw_batch_solid_rect_pso_and_srb.pPSO) {
            recordPipelineStateSwitch(m_frameCostStats_);
            recordCtx->SetPipelineState(m_draw_batch_solid_rect_pso_and_srb.pPSO);
            m_currentPSO_ = m_draw_batch_solid_rect_pso_and_srb.pPSO;
        }
        IBuffer* pBufs[] = { m_batch_solid_rect_vb_.RawPtr() };
        Uint64   offs[]  = { 0 };
        recordCtx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
        recordCtx->SetIndexBuffer(m_batch_solid_rect_ib_, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        recordShaderResourceCommit(m_frameCostStats_);
        recordCtx->CommitShaderResources(m_draw_batch_solid_rect_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        recordDrawCall(m_frameCostStats_, true);
        if (indirectEnabled && m_batch_solid_rect_indirect_supported_ &&
            m_batch_solid_rect_indirect_args_ &&
            m_batchSolidRectCount_ >= 64) {
            const Uint32 args[5] = {
                Uint32(m_batchSolidRectCount_) * 6u, 1u, 0u, 0u, 0u
            };
            recordCtx->UpdateBuffer(
                m_batch_solid_rect_indirect_args_, 0, sizeof(args), args,
                RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
            if (m_frameCostStats_) {
                ++m_frameCostStats_->bufferUpdates;
            }
            DrawIndexedIndirectAttribs da{
                VT_UINT32, m_batch_solid_rect_indirect_args_, DRAW_FLAG_NONE,
                1, 0, sizeof(args), RESOURCE_STATE_TRANSITION_MODE_TRANSITION};
            recordCtx->DrawIndexedIndirect(da);
        } else {
            DrawIndexedAttribs da(
                Uint32(m_batchSolidRectCount_) * 6, VT_UINT32, DRAW_FLAG_NONE);
            recordCtx->DrawIndexed(da);
        }
        m_batchSolidRectCount_ = 0;
        recordCtx->EndDebugGroup();
    };

    auto flushLineBatch = [&]() {
        if (m_batchLineVerts_.empty()) return;
        if (!pRTV || !m_draw_line_pso_and_srb.pPSO || !m_batch_line_vb_) {
            m_batchLineVerts_.clear();
            m_batchLineActive_ = false;
            return;
        }
        if (!mapWriteDiscard(recordCtx, m_batch_line_vb_, m_batchLineVerts_.data(),
                             sizeof(RectVertex) * m_batchLineVerts_.size(), m_frameCostStats_) ||
            !mapWriteDiscard(recordCtx, m_draw_solid_rect_trnsform_cb, &m_batchLineXform_,
                             sizeof(m_batchLineXform_), m_frameCostStats_)) {
            m_batchLineVerts_.clear();
            m_batchLineActive_ = false;
            return;
        }
        if (m_currentPSO_ != m_draw_line_pso_and_srb.pPSO) {
            recordPipelineStateSwitch(m_frameCostStats_);
            recordCtx->SetPipelineState(m_draw_line_pso_and_srb.pPSO);
            m_currentPSO_ = m_draw_line_pso_and_srb.pPSO;
        }
        IBuffer* pBufs[] = { m_batch_line_vb_ };
        Uint64 offs[] = { 0 };
        recordCtx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
        recordShaderResourceCommit(m_frameCostStats_);
        recordCtx->CommitShaderResources(m_draw_line_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DrawAttribs drawAttrs;
        drawAttrs.NumVertices = static_cast<Uint32>(m_batchLineVerts_.size());
        drawAttrs.Flags = DRAW_FLAG_NONE;
        recordDrawCall(m_frameCostStats_);
        recordCtx->Draw(drawAttrs);
        m_batchLineVerts_.clear();
        m_batchLineActive_ = false;
    };
    auto flushTriBatch = [&]() {
        if (m_batchTriVerts_.empty()) return;
        if (!pRTV || !m_draw_solid_triangle_pso_and_srb.pPSO || !m_batch_tri_vb_) {
            m_batchTriVerts_.clear();
            m_batchTriActive_ = false;
            return;
        }
        if (!mapWriteDiscard(recordCtx, m_batch_tri_vb_, m_batchTriVerts_.data(),
                             sizeof(RectVertex) * m_batchTriVerts_.size(), m_frameCostStats_) ||
            !mapWriteDiscard(recordCtx, m_draw_solid_rect_trnsform_cb, &m_batchTriXform_,
                             sizeof(m_batchTriXform_), m_frameCostStats_)) {
            m_batchTriVerts_.clear();
            m_batchTriActive_ = false;
            return;
        }
        if (m_currentPSO_ != m_draw_solid_triangle_pso_and_srb.pPSO) {
            recordPipelineStateSwitch(m_frameCostStats_);
            recordCtx->SetPipelineState(m_draw_solid_triangle_pso_and_srb.pPSO);
            m_currentPSO_ = m_draw_solid_triangle_pso_and_srb.pPSO;
        }
        IBuffer* pBufs[] = { m_batch_tri_vb_ };
        Uint64 offs[] = { 0 };
        recordCtx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
        recordShaderResourceCommit(m_frameCostStats_);
        recordCtx->CommitShaderResources(m_draw_solid_triangle_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DrawAttribs drawAttrs;
        drawAttrs.NumVertices = static_cast<Uint32>(m_batchTriVerts_.size());
        drawAttrs.Flags = DRAW_FLAG_NONE;
        recordDrawCall(m_frameCostStats_);
        recordCtx->Draw(drawAttrs);
        m_batchTriVerts_.clear();
        m_batchTriActive_ = false;
    };
    auto flushQuadBatch = [&]() {
        if (m_batchQuadVerts_.empty()) return;
        if (!pRTV || !m_draw_thick_line_pso_and_srb.pPSO || !m_batch_quad_vb_) {
            m_batchQuadVerts_.clear();
            m_batchQuadActive_ = false;
            m_batchQuadHasLast_ = false;
            return;
        }
        if (!mapWriteDiscard(recordCtx, m_batch_quad_vb_, m_batchQuadVerts_.data(),
                             sizeof(RectVertex) * m_batchQuadVerts_.size(), m_frameCostStats_) ||
            !mapWriteDiscard(recordCtx, m_draw_solid_rect_trnsform_cb, &m_batchQuadXform_,
                             sizeof(m_batchQuadXform_), m_frameCostStats_)) {
            m_batchQuadVerts_.clear();
            m_batchQuadActive_ = false;
            m_batchQuadHasLast_ = false;
            return;
        }
        if (m_currentPSO_ != m_draw_thick_line_pso_and_srb.pPSO) {
            recordPipelineStateSwitch(m_frameCostStats_);
            recordCtx->SetPipelineState(m_draw_thick_line_pso_and_srb.pPSO);
            m_currentPSO_ = m_draw_thick_line_pso_and_srb.pPSO;
        }
        IBuffer* pBufs[] = { m_batch_quad_vb_ };
        Uint64 offs[] = { 0 };
        recordCtx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
        recordShaderResourceCommit(m_frameCostStats_);
        recordCtx->CommitShaderResources(m_draw_thick_line_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DrawAttribs drawAttrs;
        drawAttrs.NumVertices = static_cast<Uint32>(m_batchQuadVerts_.size());
        drawAttrs.Flags = DRAW_FLAG_NONE;
        recordDrawCall(m_frameCostStats_);
        recordCtx->Draw(drawAttrs);
        m_batchQuadVerts_.clear();
        m_batchQuadActive_ = false;
        m_batchQuadHasLast_ = false;
    };
    auto flushPrimBatches = [&]() {
        flushLineBatch();
        flushTriBatch();
        flushQuadBatch();
    };
    // AtlasSprite runs share one atlas texture: positions bake to pixels
    // (exact for unit quads) and ride the EXISTING sprite PSO through the
    // degenerate index buffer above. One Map + one DrawIndexed per run.
    auto flushSpriteBatch = [&]() {
        if (m_batchSpriteVerts_.empty()) return;
        const size_t quads = m_batchSpriteVerts_.size() / 4;
        if (!pRTV || !m_draw_sprite_pso_and_srb.pPSO || !m_draw_sprite_pso_and_srb.pSRB ||
            !m_batch_sprite_vb_ || !m_batch_sprite_ib_ || !m_draw_sprite_cb ||
            !m_var_sprite_gTexture_ || !m_sprite_sampler || !m_batchSpriteSRV_ || quads == 0) {
            m_batchSpriteVerts_.clear();
            m_batchSpriteActive_ = false;
            m_batchSpriteSRV_ = nullptr;
            return;
        }
        if (!mapWriteDiscard(recordCtx, m_batch_sprite_vb_, m_batchSpriteVerts_.data(),
                             sizeof(SpriteVertex) * m_batchSpriteVerts_.size(), m_frameCostStats_)) {
            m_batchSpriteVerts_.clear();
            m_batchSpriteActive_ = false;
            m_batchSpriteSRV_ = nullptr;
            return;
        }
        const RenderSolidTransform2D identityXform{{0.0f, 0.0f}, {1.0f, 1.0f}, m_batchSpriteXform_.screenSize};
        if (!mapWriteDiscard(recordCtx, m_draw_sprite_cb, &identityXform,
                             sizeof(identityXform), m_frameCostStats_)) {
            m_batchSpriteVerts_.clear();
            m_batchSpriteActive_ = false;
            m_batchSpriteSRV_ = nullptr;
            return;
        }
        recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.SpriteBatch");
        if (m_currentPSO_ != m_draw_sprite_pso_and_srb.pPSO) {
            recordPipelineStateSwitch(m_frameCostStats_);
            recordCtx->SetPipelineState(m_draw_sprite_pso_and_srb.pPSO);
            m_currentPSO_ = m_draw_sprite_pso_and_srb.pPSO;
        }
        m_var_sprite_gTexture_->Set(m_batchSpriteSRV_);
        recordShaderResourceCommit(m_frameCostStats_);
        recordCtx->CommitShaderResources(m_draw_sprite_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        IBuffer* pBufs[] = { m_batch_sprite_vb_ };
        Uint64 offs[] = { 0 };
        recordCtx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
        recordCtx->SetIndexBuffer(m_batch_sprite_ib_, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        const Uint32 indexCount = static_cast<Uint32>(quads * 6 + (quads - 1) * 2);
        DrawIndexedAttribs drawAttrs(indexCount, VT_UINT32, DRAW_FLAG_NONE);
        recordDrawCall(m_frameCostStats_, true);
        recordCtx->DrawIndexed(drawAttrs);
        recordCtx->EndDebugGroup();
        m_batchSpriteVerts_.clear();
        m_batchSpriteActive_ = false;
        m_batchSpriteSRV_ = nullptr;
    };
    auto xformsEqual = [](const RenderSolidTransform2D& a,
                          const RenderSolidTransform2D& b) {
        return a.offset.x == b.offset.x && a.offset.y == b.offset.y &&
               a.scale.x == b.scale.x && a.scale.y == b.scale.y &&
               a.screenSize.x == b.screenSize.x && a.screenSize.y == b.screenSize.y;
    };

    for (auto& pkt : buf.packetsMutable()) {
        std::visit([&](auto& p) {
            using T = std::decay_t<decltype(p)>;
            // Only keep one primitive/sprite batch category pending at a time.
            // Otherwise the end-of-buffer flush order (line, triangle, quad,
            // sprite) can differ from packet order when these categories are
            // interleaved.
            if constexpr (std::is_same_v<T, LinePkt>) {
                flushTriBatch();
                flushQuadBatch();
                flushSpriteBatch();
            } else if constexpr (std::is_same_v<T, QuadPkt>) {
                flushLineBatch();
                flushTriBatch();
                flushSpriteBatch();
            } else if constexpr (std::is_same_v<T, SolidTriPkt> ||
                                 std::is_same_v<T, GradientTriPkt>) {
                flushLineBatch();
                flushQuadBatch();
                flushSpriteBatch();
            } else if constexpr (std::is_same_v<T, AtlasSpritePkt>) {
                flushPrimBatches();
            } else {
                flushPrimBatches();
                flushSpriteBatch();
            }
            if constexpr (std::is_same_v<T, SolidRectPkt>) {
                if (batchReady) {
                    // Overflow: flush before adding a new rect
                    if (m_batchSolidRectCount_ >= static_cast<int>(k_batch_solid_rect_max))
                        flushSolidRectBatch();
                    const auto& x = p.xform;
                    const float invW = 2.0f / x.screenSize.x;
                    const float invH = 2.0f / x.screenSize.y;
                    auto* v = &m_batch_solid_rect_cpu_[m_batchSolidRectCount_ * 4];
                    for (int i = 0; i < 4; ++i) {
                        const float u  = float(i & 1);
                        const float vv = float(i >> 1);
                        const float wx = u  * x.scale.x + x.offset.x;
                        const float wy = vv * x.scale.y + x.offset.y;
                        v[i].pos.x = wx * invW - 1.0f;
                        v[i].pos.y = -(wy * invH - 1.0f);
                        v[i].color = p.color;
                        v[i].uv    = {u, vv};
                    }
                    ++m_batchSolidRectCount_;
                } else {
                    recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.SolidRect");
                    submitSolidRect(p, recordCtx, pRTV);
                    recordCtx->EndDebugGroup();
                }
            } else if constexpr (std::is_same_v<T, SolidRectXformPkt>) {
                if (batchReady) {
                    if (m_batchSolidRectCount_ >=
                        static_cast<int>(k_batch_solid_rect_max)) {
                        flushSolidRectBatch();
                    }
                    auto* v =
                        &m_batch_solid_rect_cpu_[m_batchSolidRectCount_ * 4];
                    for (int i = 0; i < 4; ++i) {
                        const float u = float(i & 1);
                        const float vv = float(i >> 1);
                        const float clipX =
                            p.mat.row0.x * u + p.mat.row0.y * vv +
                            p.mat.row0.w;
                        const float clipY =
                            p.mat.row1.x * u + p.mat.row1.y * vv +
                            p.mat.row1.w;
                        const float clipW =
                            p.mat.row3.x * u + p.mat.row3.y * vv +
                            p.mat.row3.w;
                        const float inverseW =
                            std::abs(clipW) > 0.000001f ? 1.0f / clipW : 1.0f;
                        v[i].pos = {clipX * inverseW, clipY * inverseW};
                        v[i].color = p.color;
                        v[i].uv = {u, vv};
                    }
                    ++m_batchSolidRectCount_;
                } else {
                    recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.SolidRect");
                    submitSolidRectXform(p, recordCtx, pRTV);
                    recordCtx->EndDebugGroup();
                }
            } else {
                flushSolidRectBatch(); // flush before switching to a different draw type
                if constexpr      (std::is_same_v<T, GradientRectPkt>)    submitGradientRect(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, LinePkt>) {
                    if (!m_batchLineActive_ || !xformsEqual(m_batchLineXform_, p.xform) ||
                        m_batchLineVerts_.size() + 2 > k_batch_prim_verts) {
                        flushLineBatch();
                        m_batchLineXform_ = p.xform;
                        m_batchLineActive_ = true;
                    }
                    m_batchLineVerts_.push_back(RectVertex{p.p1, p.c1});
                    m_batchLineVerts_.push_back(RectVertex{p.p2, p.c2});
                }
                else if constexpr (std::is_same_v<T, QuadPkt>) {
                    if (!m_batchQuadActive_ || !xformsEqual(m_batchQuadXform_, p.xform) ||
                        m_batchQuadVerts_.size() + 6 > k_batch_prim_verts) {
                        flushQuadBatch();
                        m_batchQuadXform_ = p.xform;
                        m_batchQuadActive_ = true;
                        m_batchQuadHasLast_ = false;
                    }
                    const RectVertex q[4] = {{p.p0, p.color}, {p.p1, p.color},
                                             {p.p2, p.color}, {p.p3, p.color}};
                    if (m_batchQuadHasLast_) {
                        m_batchQuadVerts_.push_back(m_batchQuadLast_);
                        m_batchQuadVerts_.push_back(q[0]);
                    }
                    for (int i = 0; i < 4; ++i) m_batchQuadVerts_.push_back(q[i]);
                    m_batchQuadLast_ = q[3];
                    m_batchQuadHasLast_ = true;
                }
                else if constexpr (std::is_same_v<T, DotLinePkt>)         submitDotLine(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, MpmSurfacePkt>) {
                    if (p.vertices.isEmpty() || p.vertices.size() % 3 != 0) return;
                    if (!m_batchTriActive_ ||
                        !xformsEqual(m_batchTriXform_, p.xform)) {
                        flushTriBatch();
                        m_batchTriXform_ = p.xform;
                        m_batchTriActive_ = true;
                    }
                    for (std::size_t index = 0;
                         index < p.vertices.size(); index += 3) {
                        if (m_batchTriVerts_.size() + 3 > k_batch_prim_verts) {
                            flushTriBatch();
                            m_batchTriXform_ = p.xform;
                            m_batchTriActive_ = true;
                        }
                        for (std::size_t corner = 0; corner < 3; ++corner) {
                            const auto& vertex = p.vertices[index + corner];
                            m_batchTriVerts_.push_back(RectVertex{
                                {vertex.x, vertex.y},
                                {p.color.x * vertex.r, p.color.y * vertex.g,
                                 p.color.z * vertex.b,
                                 vertex.a * p.color.w}});
                        }
                    }
                }
                else if constexpr (std::is_same_v<T, SolidTriPkt> ||
                                   std::is_same_v<T, GradientTriPkt>) {
                    if (!m_batchTriActive_ || !xformsEqual(m_batchTriXform_, p.xform) ||
                        m_batchTriVerts_.size() + 3 > k_batch_prim_verts) {
                        flushTriBatch();
                        m_batchTriXform_ = p.xform;
                        m_batchTriActive_ = true;
                    }
                    if constexpr (std::is_same_v<T, SolidTriPkt>) {
                        m_batchTriVerts_.push_back(RectVertex{p.p0, p.color});
                        m_batchTriVerts_.push_back(RectVertex{p.p1, p.color});
                        m_batchTriVerts_.push_back(RectVertex{p.p2, p.color});
                    } else {
                        m_batchTriVerts_.push_back(RectVertex{p.p0, p.c0});
                        m_batchTriVerts_.push_back(RectVertex{p.p1, p.c1});
                        m_batchTriVerts_.push_back(RectVertex{p.p2, p.c2});
                    }
                }
                else if constexpr (std::is_same_v<T, SolidCirclePkt>)     submitSolidCircle(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, CheckerboardPkt>)    submitCheckerboard(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, GridPkt>)            submitGrid(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, RectOutlinePkt>)     submitRectOutline(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, SpritePkt>)          { recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.Sprite"); submitSprite(p, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, SpriteXformPkt>)     { recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.Sprite"); submitSpriteXform(p, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, ClonerGridDispatchPkt>) {
                    recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.ClonerGridDispatch");
                    submitClonerGridDispatch(p, recordCtx);
                    recordCtx->EndDebugGroup();
                }
                else if constexpr (std::is_same_v<T, ClonerSpriteXformPkt>) {
                    const auto& packets = buf.packets();
                    const auto* dispatch = p.placementDispatchPacketIndex < packets.size()
                        ? std::get_if<ClonerGridDispatchPkt>(
                              &packets[p.placementDispatchPacketIndex])
                        : nullptr;
                    recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.ClonerSprite");
                    submitClonerSpriteXform(p, recordCtx, pRTV,
                        dispatch && dispatch->recordingSucceeded);
                    recordCtx->EndDebugGroup();
                }
                else if constexpr (std::is_same_v<T, AtlasSpritePkt>) {
                    const bool sameTex = m_batchSpriteSRV_ == p.pSRV;
                    const bool sameScreen = m_batchSpriteXform_.screenSize.x == p.xform.screenSize.x &&
                                            m_batchSpriteXform_.screenSize.y == p.xform.screenSize.y;
                    if (!m_batchSpriteActive_ || !sameTex || !sameScreen ||
                        m_batchSpriteVerts_.size() + 4 > static_cast<size_t>(k_batch_sprite_quads) * 4) {
                        flushSpriteBatch();
                        m_batchSpriteXform_ = p.xform;
                        m_batchSpriteSRV_ = p.pSRV;
                        m_batchSpriteActive_ = true;
                    }
                    const float2 base[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
                    const float2 uvs[4] = {{p.uvRect.x, p.uvRect.y}, {p.uvRect.z, p.uvRect.y},
                                           {p.uvRect.x, p.uvRect.w}, {p.uvRect.z, p.uvRect.w}};
                    for (int i = 0; i < 4; ++i) {
                        SpriteVertex v;
                        v.position = {p.xform.offset.x + base[i].x * p.xform.scale.x,
                                      p.xform.offset.y + base[i].y * p.xform.scale.y};
                        v.uv = uvs[i];
                        v.color = p.color;
                        m_batchSpriteVerts_.push_back(v);
                    }
                }
                else if constexpr (std::is_same_v<T, AtlasSpriteXformPkt>){ recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.Sprite"); submitAtlasSpriteXform(p, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, TexturedTriangleXformPkt>){ recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.TexturedTriangle"); submitTexturedTriangleXform(p, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, MaskedSpritePkt>)    { recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.Sprite"); submitMaskedSprite(p, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, BillboardPkt>)       submitBillboard(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, BillboardImagePkt>)  submitBillboardImage(p, recordCtx, pRTV);
                else if constexpr (std::is_same_v<T, CardPkt>) {
                    if (m_primitiveRenderer3D_) {
                        m_primitiveRenderer3D_->drawCardQuadWithContext(
                            recordCtx, pRTV, p.depthDSV, p.localRect,
                            p.modelMatrix, p.viewMatrix, p.projectionMatrix,
                            FloatColor{p.tint.x, p.tint.y, p.tint.z, p.tint.w},
                            p.opacity, p.writeDepth);
                    }
                }
                else if constexpr (std::is_same_v<T, TexturedCardPkt>) {
                    if (m_primitiveRenderer3D_) {
                        m_primitiveRenderer3D_->drawTexturedCardQuadWithContext(
                            recordCtx, pRTV, p.depthDSV, p.localRect,
                            p.modelMatrix, p.viewMatrix, p.projectionMatrix,
                            p.pSRV, p.opacity);
                    }
                }
                else if constexpr (std::is_same_v<T, ShapeTrianglesPkt>) {
                    if (m_primitiveRenderer3D_) {
                        m_primitiveRenderer3D_->drawShapeTrianglesWithContext(
                            recordCtx, pRTV, p.depthDSV, p.vertices,
                            p.modelMatrix, p.viewMatrix, p.projectionMatrix,
                            FloatColor{p.tint.x, p.tint.y, p.tint.z, p.tint.w},
                            p.opacity, p.writeDepth);
                    }
                }
                else if constexpr (std::is_same_v<T, ParticlePkt>)        submitParticles(p, recordCtx, pRTV, p.depthDSV);
                else if constexpr (std::is_same_v<T, GlyphTextPkt>)       { recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.GlyphText"); submitGlyphText(p, buf, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
                else if constexpr (std::is_same_v<T, GlyphTextXformPkt>)  { recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.GlyphText"); submitGlyphTextTransformed(p, buf, recordCtx, pRTV); recordCtx->EndDebugGroup(); }
            }
        }, pkt);
    }
    flushPrimBatches();
    flushSpriteBatch();
    flushSolidRectBatch(); // flush any remaining
    if (gizmoVertexCount > 0 && m_primitiveRenderer3D_) {
        recordCtx->BeginDebugGroup("DiligentImmediateSubmitter.Submit2D.Gizmo3D");
        m_primitiveRenderer3D_->flushGizmo3DWithContext(recordCtx, pRTV);
        recordCtx->EndDebugGroup();
        m_currentPSO_ = nullptr;
    }
    recordCtx->EndDebugGroup();
    const auto recordNs = sampleSubmitStages ? submitStageTimer.nsecsElapsed() : 0;
    if (useDeferredCtx) {
        RefCntAutoPtr<ICommandList> pCmdList;
        m_deferredCtx_->FinishCommandList(&pCmdList);
        const auto listFinishedNs = sampleSubmitStages ? submitStageTimer.nsecsElapsed() : 0;
        if (recordOnly) {
            *outCommandList = std::move(pCmdList);
            if (sampleSubmitStages) {
                std::fprintf(stderr,
                    "[VideoPreviewSubmitStageProfile] deferred=1 packets=%llu recordMs=%.3f finishListMs=%.3f executeMs=async finishFrameMs=async\n",
                    static_cast<unsigned long long>(buf.packets().size()),
                    recordNs / 1.0e6,
                    (listFinishedNs - recordNs) / 1.0e6);
                ++submitStageSamples;
            }
            return outCommandList->RawPtr() != nullptr;
        }
        ICommandList* raw = pCmdList.RawPtr();
        ctx->ExecuteCommandLists(1, &raw);
        const auto executedNs = sampleSubmitStages ? submitStageTimer.nsecsElapsed() : 0;
        m_deferredCtx_->FinishFrame();
        if (sampleSubmitStages) {
            finishListNs = listFinishedNs - recordNs;
            executeNs = executedNs - listFinishedNs;
            finishFrameNs = submitStageTimer.nsecsElapsed() - executedNs;
        }
    }
    if (sampleSubmitStages) {
        std::fprintf(stderr,
            "[VideoPreviewSubmitStageProfile] deferred=%d packets=%llu recordMs=%.3f finishListMs=%.3f executeMs=%.3f finishFrameMs=%.3f\n",
            useDeferredCtx ? 1 : 0, static_cast<unsigned long long>(buf.packets().size()),
            recordNs / 1.0e6, finishListNs / 1.0e6, executeNs / 1.0e6, finishFrameNs / 1.0e6);
        ++submitStageSamples;
    }
    buf.reset();
    return true;
}

void DiligentImmediateSubmitter::submitBillboard(const BillboardPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!ctx || !pRTV || !m_primitiveRenderer3D_) {
        return;
    }
    FloatRGBA tint{p.tint.x, p.tint.y, p.tint.z, p.tint.w};
    // The 3D renderer binds its own PSO outside the 2D submitter cache.
    m_currentPSO_ = nullptr;
    m_primitiveRenderer3D_->drawBillboardQuadWithContext(
        ctx, pRTV, p.center, p.size, p.pSRV, tint, p.opacity, p.rollDegrees);
}

void DiligentImmediateSubmitter::submitBillboardImage(
    BillboardImagePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!ctx || !pRTV || !m_primitiveRenderer3D_) {
        return;
    }
    FloatRGBA tint{p.tint.x, p.tint.y, p.tint.z, p.tint.w};
    // The 3D renderer binds its own PSO outside the 2D submitter cache.
    m_currentPSO_ = nullptr;
    m_primitiveRenderer3D_->drawBillboardImageWithContext(
        ctx, pRTV, p.center, p.size, p.image, tint, p.retainedTexture,
        p.opacity, p.rollDegrees);
}

void DiligentImmediateSubmitter::submitParticles(const ParticlePkt& p, IDeviceContext* ctx, ITextureView* pRTV, ITextureView* pDSV)
{
    if (!ctx || !pRTV || !m_particleRenderer_ || p.data.particles.empty()) {
        qWarning() << "[ParticleRenderer] submitParticles skipped"
                   << "ctx=" << (ctx != nullptr)
                   << "rtv=" << (pRTV != nullptr)
                   << "renderer=" << (m_particleRenderer_ != nullptr)
                   << "count=" << p.data.particles.size();
        return;
    }
    const QMatrix4x4 particleViewRows = p.viewMatrix.transposed();
    const QMatrix4x4 particleProjRows = p.projMatrix.transposed();
    m_particleRenderer_->setModelMatrix(p.data.modelMatrix.data());
    m_particleRenderer_->setViewMatrix(particleViewRows.constData());
    m_particleRenderer_->setProjectionMatrix(particleProjRows.constData());
    m_particleRenderer_->setFrameCostStats(m_frameCostStats_);
    m_particleRenderer_->updateBuffer(ctx, p.data);
    // The packet retains its own atlas view, so a worker-thread submit never
    // touches the renderer's GUI-thread registry.
    m_particleRenderer_->setCurrentTexture(p.retainedParticleTexture.RawPtr());
    const size_t uploadedCount = m_particleRenderer_->lastUploadedParticleCount();
    if (uploadedCount == 0) {
        qWarning() << "[ParticleRenderer] submitParticles skipped: uploaded count is zero"
                   << "requested=" << p.data.particles.size()
                   << "state=" << m_particleRenderer_->debugStateText();
        m_particleRenderer_->setFrameCostStats(nullptr);
        return;
    }
    // prepare() binds compute/graphics PSOs outside this submitter's cache.
    // Invalidate before it runs, including its failure paths, so subsequent
    // packets rebind their PSO instead of drawing with the particle shader.
    m_currentPSO_ = nullptr;
    m_particleRenderer_->prepare(ctx);
    if (!m_particleRenderer_->isPrepared()) {
        // An async pipeline build in flight is a normal transient (covered
        // by the layer CPU fallback), not a per-frame warning.
        const bool waitingForPipeline =
            m_particleRenderer_->debugState() ==
            ArtifactCore::ParticleRenderer::DebugState::PrepareWaitingPipeline;
        if (waitingForPipeline) {
            qCDebug(particleSubmitterLog)
                << "[ParticleRenderer] submitParticles waiting for async build"
                << "requested=" << p.data.particles.size()
                << "uploaded=" << uploadedCount
                << "state=" << m_particleRenderer_->debugStateText();
        } else {
            qWarning() << "[ParticleRenderer] submitParticles skipped: prepare failed"
                       << "requested=" << p.data.particles.size()
                       << "uploaded=" << uploadedCount
                       << "state=" << m_particleRenderer_->debugStateText();
        }
        m_particleRenderer_->setFrameCostStats(nullptr);
        return;
    }
    ctx->SetRenderTargets(1, &pRTV, pDSV, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    applyViewportState(ctx);
    m_particleRenderer_->draw(ctx, uploadedCount);
    ctx->SetRenderTargets(1, &pRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    applyViewportState(ctx);
    qCDebug(particleSubmitterLog) << "[ParticleRenderer] submitParticles drawn"
             << "requested=" << p.data.particles.size()
             << "uploaded=" << uploadedCount
             << "state=" << m_particleRenderer_->debugStateText();
    m_particleRenderer_->setFrameCostStats(nullptr);
}

void DiligentImmediateSubmitter::submitSolidRect(const SolidRectPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_solid_rect_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_unit_quad_vb_ || !m_draw_solid_rect_cb ||
        !m_draw_solid_rect_trnsform_cb   || !m_draw_solid_rect_index_buffer) return;

    if (!mapWriteDiscard(ctx, m_draw_solid_rect_cb, &p.color,
                         sizeof(p.color), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_solid_rect_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_solid_rect_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_solid_rect_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_rect_unit_quad_vb_.RawPtr() };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_solid_rect_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitSolidRectXform(const SolidRectXformPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_solid_rect_transform_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_unit_quad_vb_ || !m_draw_solid_rect_cb ||
        !m_draw_solid_rect_transform_matrix_cb || !m_draw_solid_rect_index_buffer) return;

    if (m_frameDebugCaptureEnabled_) {
        FrameDebugPassRecord debugPass = makeDebugPass(QStringLiteral("Solid Rect Xform"), QStringLiteral("solidRectTransform"));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("color"), fmtFloat4(p.color), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("transform"), fmtRectMatrix(p.mat), QStringLiteral("vertex")));
        recordDebugPass(std::move(debugPass));
    }

    if (!mapWriteDiscard(ctx, m_draw_solid_rect_cb, &p.color,
                         sizeof(p.color), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_solid_rect_transform_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_solid_rect_transform_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_solid_rect_transform_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_rect_unit_quad_vb_.RawPtr() };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_solid_rect_transform_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitGradientRect(const GradientRectPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_gradient_rect_pso_and_srb.pPSO || !m_draw_solid_rect_unit_quad_vb_ ||
        !m_draw_gradient_cb || !m_draw_solid_rect_transform_matrix_cb || !m_draw_solid_rect_index_buffer) {
        return;
    }

    auto gradientParams = p.params;
    gradientParams.startColor.w *= p.opacity;
    gradientParams.endColor.w *= p.opacity;
    if (!mapWriteDiscard(ctx, m_draw_solid_rect_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_gradient_cb, &gradientParams,
                         sizeof(gradientParams), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_gradient_rect_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_gradient_rect_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_gradient_rect_pso_and_srb.pPSO;
    }
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_gradient_rect_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { m_draw_solid_rect_unit_quad_vb_.RawPtr() };
    Uint64 offs[] = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitLine(const LinePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_line_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_vertex_buffer || !m_draw_solid_rect_trnsform_cb) return;

    RectVertex vertices[2] = {
        { p.p1, p.c1 },
        { p.p2, p.c2 },
    };
    if (!mapWriteDiscard(ctx, m_draw_solid_rect_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_line_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_line_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_line_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_rect_vertex_buffer };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_line_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 2;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitQuad(const QuadPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_thick_line_pso_and_srb.pPSO) return;
    if (!m_draw_thick_line_vertex_buffer || !m_draw_solid_rect_trnsform_cb) return;

    RectVertex vertices[4] = {
        { p.p0, p.color }, { p.p1, p.color },
        { p.p2, p.color }, { p.p3, p.color },
    };
    if (!mapWriteDiscard(ctx, m_draw_thick_line_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_thick_line_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_thick_line_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_thick_line_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_thick_line_vertex_buffer };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_thick_line_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitDotLine(const DotLinePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_dot_line_pso_and_srb.pPSO) return;
    if (!m_draw_dot_line_vertex_buffer || !m_draw_solid_rect_trnsform_cb || !m_draw_dot_line_cb) return;

    DotLineVertex vertices[4];
    for (int i = 0; i < 4; ++i) {
        vertices[i].position = p.verts[i].pos;
        vertices[i].color    = p.verts[i].color;
        vertices[i].dist     = p.verts[i].dist;
    }
    struct DotLineShaderCB { float thickness; float spacing; float2 padding; };
    DotLineShaderCB cb = { p.thickness, p.spacing, {0.0f, 0.0f} };
    if (!mapWriteDiscard(ctx, m_draw_dot_line_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_dot_line_cb, &cb, sizeof(cb),
                         m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_dot_line_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_dot_line_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_dot_line_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_dot_line_vertex_buffer };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_dot_line_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitSolidTri(const SolidTriPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_solid_triangle_pso_and_srb.pPSO) return;
    if (!m_draw_solid_triangle_vertex_buffer || !m_draw_solid_rect_trnsform_cb) return;

    RectVertex vertices[3] = {
        { p.p0, p.color }, { p.p1, p.color }, { p.p2, p.color },
    };
    if (!mapWriteDiscard(ctx, m_draw_solid_triangle_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_solid_triangle_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_solid_triangle_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_solid_triangle_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_triangle_vertex_buffer };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_solid_triangle_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 3;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitSolidCircle(const SolidCirclePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_solid_triangle_pso_and_srb.pPSO) return;
    if (!m_draw_solid_circle_vertex_buffer || !m_draw_solid_rect_trnsform_cb) return;

    constexpr int segments = 32;
    constexpr int vertexCount = segments * 3;
    std::array<RectVertex, vertexCount> vertices{};

    const float4 c = p.color;
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * 3.14159265358979323846f * i / segments;
        const float a1 = 2.0f * 3.14159265358979323846f * (i + 1) / segments;
        vertices[i * 3 + 0] = {{ p.cx,                               p.cy                              }, c};
        vertices[i * 3 + 1] = {{ p.cx + p.radius * std::cos(a0),     p.cy + p.radius * std::sin(a0)    }, c};
        vertices[i * 3 + 2] = {{ p.cx + p.radius * std::cos(a1),     p.cy + p.radius * std::sin(a1)    }, c};
    }

    if (!mapWriteDiscard(ctx, m_draw_solid_circle_vertex_buffer, vertices.data(),
                         sizeof(RectVertex) * vertexCount, m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_solid_triangle_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_solid_triangle_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_solid_triangle_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_circle_vertex_buffer };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_solid_triangle_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = static_cast<Uint32>(vertexCount);
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitCheckerboard(const CheckerboardPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_checkerboard_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_unit_quad_vb_ || !m_draw_solid_rect_cb ||
        !m_draw_viewer_helper_cb         || !m_draw_solid_rect_trnsform_cb) return;

    if (m_frameDebugCaptureEnabled_) {
        FrameDebugPassRecord debugPass = makeDebugPass(QStringLiteral("Checkerboard"), QStringLiteral("checkerboard"));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("offset"), fmtFloat2(p.xform.offset), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("scale"), fmtFloat2(p.xform.scale), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("screenSize"), fmtFloat2(p.xform.screenSize), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("tileSize"), fmtFloat(p.helper.param0), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("thickness"), fmtFloat(p.helper.param1), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("color1"), fmtFloat4(p.helper.color1), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("color2"), fmtFloat4(p.helper.color2), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("baseColor"), fmtFloat4(p.baseColor), QStringLiteral("pixel")));
        recordDebugPass(std::move(debugPass));
    }

    struct CBViewerHelper { float tileSize; float thickness; float2 padding; float4 color1; float4 color2; };
    CBViewerHelper cb;
    cb.tileSize  = p.helper.param0;
    cb.thickness = p.helper.param1;
    cb.padding   = {0.0f, 0.0f};
    cb.color1    = p.helper.color1;
    cb.color2    = p.helper.color2;
    if (!mapWriteDiscard(ctx, m_draw_viewer_helper_cb, &cb, sizeof(cb),
                         m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_cb, &p.baseColor,
                         sizeof(p.baseColor), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_checkerboard_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_checkerboard_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_checkerboard_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_rect_unit_quad_vb_.RawPtr() };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_checkerboard_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitGrid(const GridPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_grid_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_unit_quad_vb_ || !m_draw_solid_rect_cb ||
        !m_draw_viewer_helper_cb         || !m_draw_solid_rect_trnsform_cb) return;

    if (m_frameDebugCaptureEnabled_) {
        FrameDebugPassRecord debugPass = makeDebugPass(QStringLiteral("Grid"), QStringLiteral("grid"));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("offset"), fmtFloat2(p.xform.offset), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("scale"), fmtFloat2(p.xform.scale), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("screenSize"), fmtFloat2(p.xform.screenSize), QStringLiteral("vertex")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("spacing"), fmtFloat(p.helper.param0), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("thickness"), fmtFloat(p.helper.param1), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("lineColor"), fmtFloat4(p.helper.color1), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("baseColor"), fmtFloat4(p.baseColor), QStringLiteral("pixel")));
        recordDebugPass(std::move(debugPass));
    }

    struct CBViewerHelper { float spacing; float thickness; float2 padding; float4 color1; float4 color2; };
    CBViewerHelper cb;
    cb.spacing   = p.helper.param0;
    cb.thickness = p.helper.param1;
    cb.padding   = { p.helper._pad[0], p.helper._pad[1] };
    cb.color1    = p.helper.color1;
    cb.color2    = p.helper.color2;
    if (!mapWriteDiscard(ctx, m_draw_viewer_helper_cb, &cb, sizeof(cb),
                         m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_cb, &p.baseColor,
                         sizeof(p.baseColor), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_solid_rect_trnsform_cb, &p.xform,
                         sizeof(p.xform), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_grid_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_grid_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_grid_pso_and_srb.pPSO;
    }
    IBuffer* pBufs[] = { m_draw_solid_rect_unit_quad_vb_.RawPtr() };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_grid_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitRectOutline(const RectOutlinePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !m_draw_solid_rect_pso_and_srb.pPSO) return;
    if (!m_draw_solid_rect_vertex_buffer || !m_draw_solid_rect_cb ||
        !m_draw_solid_rect_trnsform_cb || !m_draw_solid_rect_index_buffer) return;

    const float w = p.xform.scale.x;
    const float h = p.xform.scale.y;
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }

    const float thickness = std::max(1.0f, std::min({1.0f, w * 0.5f, h * 0.5f}));
    const float left = p.xform.offset.x;
    const float top = p.xform.offset.y;

    auto emitStrip = [&](float x, float y, float rw, float rh) {
        if (rw <= 0.0f || rh <= 0.0f) {
            return;
        }
        SolidRectPkt strip{};
        strip.xform = p.xform;
        strip.xform.offset = { x, y };
        strip.xform.scale = { rw, rh };
        strip.color = p.color;
        submitSolidRect(strip, ctx, pRTV);
    };

    emitStrip(left, top, w, thickness);
    if (h > thickness) {
        emitStrip(left, top + h - thickness, w, thickness);
    }

    const float innerH = h - thickness * 2.0f;
    if (innerH > 0.0f) {
        emitStrip(left, top + thickness, thickness, innerH);
        if (w > thickness) {
            emitStrip(left + w - thickness, top + thickness, thickness, innerH);
        }
    }
}

void DiligentImmediateSubmitter::submitSprite(const SpritePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.pSRV || !m_draw_sprite_pso_and_srb.pPSO || !m_draw_sprite_pso_and_srb.pSRB) return;
    if (!m_draw_sprite_vertex_buffer || !m_draw_sprite_cb || !m_var_sprite_gTexture_ || !m_sprite_sampler) return;

    IBuffer* vb;
    if (p.opacity == 1.0f && m_sprite_unit_quad_vb_) {
        vb = m_sprite_unit_quad_vb_;
    } else {
        SpriteVertex vertices[4] = {
            {{0.0f,0.0f},{0.0f,0.0f},{1,1,1,p.opacity}},
            {{1.0f,0.0f},{1.0f,0.0f},{1,1,1,p.opacity}},
            {{0.0f,1.0f},{0.0f,1.0f},{1,1,1,p.opacity}},
            {{1.0f,1.0f},{1.0f,1.0f},{1,1,1,p.opacity}},
        };
        if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                             sizeof(vertices), m_frameCostStats_)) {
            return;
        }
        vb = m_draw_sprite_vertex_buffer;
    }
    if (!mapWriteDiscard(ctx, m_draw_sprite_cb, &p.xform, sizeof(p.xform),
                         m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_sprite_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_sprite_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_sprite_pso_and_srb.pPSO;
    }
    if (m_var_sprite_gTexture_) m_var_sprite_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_sprite_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { vb };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitSpriteXform(const SpriteXformPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.pSRV || !m_draw_sprite_transform_pso_and_srb.pPSO || !m_draw_sprite_transform_pso_and_srb.pSRB) {
        qWarning() << "[DiligentImmediateSubmitter] submitSpriteXform skipped: missing RTV/SRV/PSO/SRB";
        return;
    }
    if (!m_draw_sprite_vertex_buffer || !m_draw_sprite_transform_matrix_cb || !m_var_spriteXform_gTexture_ || !m_sprite_sampler) {
        qWarning() << "[DiligentImmediateSubmitter] submitSpriteXform skipped: missing VB/CB/textureVar/sampler"
                   << "vb=" << (m_draw_sprite_vertex_buffer != nullptr)
                   << "cb=" << (m_draw_sprite_transform_matrix_cb != nullptr)
                   << "textureVar=" << (m_var_spriteXform_gTexture_ != nullptr)
                   << "sampler=" << (m_sprite_sampler != nullptr);
        return;
    }

    if (m_frameDebugCaptureEnabled_) {
        FrameDebugPassRecord debugPass = makeDebugPass(QStringLiteral("Sprite Xform"), QStringLiteral("spriteTransform"));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("opacity"), fmtFloat(p.opacity), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("texture"), p.pSRV ? QStringLiteral("bound") : QStringLiteral("null")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("transform"), fmtRectMatrix(p.mat), QStringLiteral("vertex")));
        recordDebugPass(std::move(debugPass));
    }

    IBuffer* vb;
    if (p.opacity == 1.0f && m_sprite_unit_quad_vb_) {
        vb = m_sprite_unit_quad_vb_;
    } else {
        SpriteVertex vertices[4] = {
            {{0,0},{0,0},{1,1,1,p.opacity}}, {{1,0},{1,0},{1,1,1,p.opacity}},
            {{0,1},{0,1},{1,1,1,p.opacity}}, {{1,1},{1,1},{1,1,1,p.opacity}},
        };
        if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                             sizeof(vertices), m_frameCostStats_)) {
            return;
        }
        vb = m_draw_sprite_vertex_buffer;
    }
    if (!mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_sprite_transform_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_sprite_transform_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_sprite_transform_pso_and_srb.pPSO;
    }
    if (m_var_spriteXform_gTexture_) m_var_spriteXform_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_sprite_transform_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { vb };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitClonerGridDispatch(
    ClonerGridDispatchPkt& p, IDeviceContext* ctx)
{
    p.recordingSucceeded = false;
    if (!ctx || !p.pPSO || !p.pSRB || !p.paramsBuffer ||
        !p.outputBuffer || p.params.candidateCount == 0) {
        return;
    }

    void* mapped = nullptr;
    ctx->MapBuffer(p.paramsBuffer, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
    if (!mapped) {
        ctx->UnmapBuffer(p.paramsBuffer, MAP_WRITE);
        return;
    }
    std::memcpy(mapped, &p.params, sizeof(p.params));
    ctx->UnmapBuffer(p.paramsBuffer, MAP_WRITE);

    if (m_currentPSO_ != p.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(p.pPSO);
        m_currentPSO_ = p.pPSO;
    }
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(
        p.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    DispatchComputeAttribs dispatchAttribs;
    dispatchAttribs.ThreadGroupCountX = (p.params.candidateCount + 63u) / 64u;
    dispatchAttribs.ThreadGroupCountY = 1;
    dispatchAttribs.ThreadGroupCountZ = 1;
    ctx->DispatchCompute(dispatchAttribs);
    p.recordingSucceeded = true;
}

void DiligentImmediateSubmitter::submitClonerSpriteXform(
    const ClonerSpriteXformPkt& p, IDeviceContext* ctx, ITextureView* pRTV,
    bool placementDispatchSucceeded)
{
    auto& pipeline = m_draw_cloner_sprite_transform_pso_and_srb_;
    if (!ctx || !pRTV || !p.pSRV) {
        return;
    }

    const auto submitCpuFallback = [&]() {
        SpriteXformPkt fallback;
        fallback.mat = p.fallbackMat;
        fallback.pSRV = p.pSRV;
        fallback.retainedSRV = p.retainedSRV;
        fallback.opacity = p.opacity;
        submitSpriteXform(fallback, ctx, pRTV);
    };
    if (!placementDispatchSucceeded) {
        submitCpuFallback();
        return;
    }
    bool placementStorageValid = false;
    if (p.placementBuffer && p.placementSRV && p.instanceCount != 0) {
        const auto& placementDesc = p.placementBuffer->GetDesc();
        placementStorageValid =
            placementDesc.Mode == BUFFER_MODE_STRUCTURED &&
            placementDesc.ElementByteStride != 0 &&
            (placementDesc.BindFlags & BIND_SHADER_RESOURCE) != 0 &&
            static_cast<Uint64>(p.firstPlacement) + p.instanceCount <=
                placementDesc.Size / placementDesc.ElementByteStride;
    }
    if (!placementStorageValid ||
        !pipeline.pPSO || !pipeline.pSRB || !m_sprite_unit_quad_vb_ ||
        !m_draw_sprite_transform_matrix_cb || !m_draw_cloner_sprite_cb_ ||
        !m_sprite_sampler || !m_var_clonerGridOutput_ ||
        !m_var_clonerSprite_gTexture_) {
        submitCpuFallback();
        return;
    }

    struct ClonerSpriteConstants {
        Uint32 firstPlacement;
        float localWidth;
        float localHeight;
        float opacity;
        float localX;
        float localY;
        float padding[2];
    };
    static_assert(sizeof(ClonerSpriteConstants) == 32);
    static_assert(offsetof(ClonerSpriteConstants, firstPlacement) == 0);
    static_assert(offsetof(ClonerSpriteConstants, localWidth) == 4);
    static_assert(offsetof(ClonerSpriteConstants, localHeight) == 8);
    static_assert(offsetof(ClonerSpriteConstants, opacity) == 12);
    static_assert(offsetof(ClonerSpriteConstants, localX) == 16);
    static_assert(offsetof(ClonerSpriteConstants, localY) == 20);
    const ClonerSpriteConstants constants{
        p.firstPlacement, p.localWidth, p.localHeight, p.opacity,
        p.localX, p.localY, {0.0f, 0.0f}};
    if (!mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_cloner_sprite_cb_, &constants,
                         sizeof(constants), m_frameCostStats_)) {
        submitCpuFallback();
        return;
    }

    if (m_currentPSO_ != pipeline.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(pipeline.pPSO);
        m_currentPSO_ = pipeline.pPSO;
    }
    m_var_clonerGridOutput_->Set(p.placementSRV);
    m_var_clonerSprite_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(pipeline.pSRB,
                               RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* buffers[] = {m_sprite_unit_quad_vb_.RawPtr()};
    Uint64 offsets[] = {0};
    ctx->SetVertexBuffers(0, 1, buffers, offsets,
                          RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                          SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0,
                        RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    drawAttrs.NumInstances = p.instanceCount;
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitAtlasSprite(const AtlasSpritePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.pSRV || !m_draw_sprite_pso_and_srb.pPSO || !m_draw_sprite_pso_and_srb.pSRB) return;
    if (!m_draw_sprite_vertex_buffer || !m_draw_sprite_cb || !m_var_sprite_gTexture_ || !m_sprite_sampler) return;

    SpriteVertex vertices[4] = {
        {{0.0f,0.0f}, {p.uvRect.x, p.uvRect.y}, p.color},
        {{1.0f,0.0f}, {p.uvRect.z, p.uvRect.y}, p.color},
        {{0.0f,1.0f}, {p.uvRect.x, p.uvRect.w}, p.color},
        {{1.0f,1.0f}, {p.uvRect.z, p.uvRect.w}, p.color},
    };
    if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_)) {
        return;
    }
    IBuffer* vb = m_draw_sprite_vertex_buffer;
    if (!mapWriteDiscard(ctx, m_draw_sprite_cb, &p.xform, sizeof(p.xform),
                         m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_sprite_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_sprite_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_sprite_pso_and_srb.pPSO;
    }
    if (m_var_sprite_gTexture_) m_var_sprite_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_sprite_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { vb };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitAtlasSpriteXform(const AtlasSpriteXformPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.pSRV || !m_draw_sprite_transform_pso_and_srb.pPSO || !m_draw_sprite_transform_pso_and_srb.pSRB) return;
    if (!m_draw_sprite_vertex_buffer || !m_draw_sprite_transform_matrix_cb || !m_var_spriteXform_gTexture_ || !m_sprite_sampler) return;

    SpriteVertex vertices[4] = {
        {{0,0}, {p.uvRect.x, p.uvRect.y}, p.color},
        {{1,0}, {p.uvRect.z, p.uvRect.y}, p.color},
        {{0,1}, {p.uvRect.x, p.uvRect.w}, p.color},
        {{1,1}, {p.uvRect.z, p.uvRect.w}, p.color},
    };
    if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_)) {
        return;
    }
    IBuffer* vb = m_draw_sprite_vertex_buffer;
    if (!mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_sprite_transform_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_sprite_transform_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_sprite_transform_pso_and_srb.pPSO;
    }
    if (m_var_spriteXform_gTexture_) m_var_spriteXform_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_sprite_transform_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { vb };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawIndexedAttribs drawAttrs(6, VT_UINT32, DRAW_FLAG_NONE);
    recordDrawCall(m_frameCostStats_, true);
    ctx->DrawIndexed(drawAttrs);
}

void DiligentImmediateSubmitter::submitTexturedTriangleXform(
    const TexturedTriangleXformPkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.pSRV || !m_draw_sprite_transform_pso_and_srb.pPSO ||
        !m_draw_sprite_transform_pso_and_srb.pSRB ||
        !m_draw_sprite_vertex_buffer || !m_draw_sprite_transform_matrix_cb ||
        !m_var_spriteXform_gTexture_ || !m_sprite_sampler) return;

    SpriteVertex vertices[3] = {
        {{p.p0.x, p.p0.y}, {p.uv0.x, p.uv0.y}, p.color},
        {{p.p1.x, p.p1.y}, {p.uv1.x, p.uv1.y}, p.color},
        {{p.p2.x, p.p2.y}, {p.uv2.x, p.uv2.y}, p.color},
    };
    if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                         sizeof(vertices), m_frameCostStats_) ||
        !mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb, &p.mat,
                         sizeof(p.mat), m_frameCostStats_)) {
        return;
    }
    if (m_currentPSO_ != m_draw_sprite_transform_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_sprite_transform_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_sprite_transform_pso_and_srb.pPSO;
    }
    m_var_spriteXform_gTexture_->Set(p.pSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_sprite_transform_pso_and_srb.pSRB,
                               RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* buffers[] = {m_draw_sprite_vertex_buffer};
    Uint64 offsets[] = {0};
    ctx->SetVertexBuffers(0, 1, buffers, offsets,
                          RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                          SET_VERTEX_BUFFERS_FLAG_RESET);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 3;
    drawAttrs.Flags = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_, true);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitMaskedSprite(const MaskedSpritePkt& p, IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !p.sceneSRV || !p.maskSRV || !m_draw_masked_sprite_pso_and_srb.pPSO) return;
    if (!m_draw_sprite_vertex_buffer || !m_draw_sprite_cb) return;

    IBuffer* vb;
    if (p.opacity == 1.0f && m_sprite_unit_quad_vb_) {
        vb = m_sprite_unit_quad_vb_;
    } else {
        SpriteVertex vertices[4] = {
            {{0,0},{0,0},{1,1,1,p.opacity}}, {{1,0},{1,0},{1,1,1,p.opacity}},
            {{0,1},{0,1},{1,1,1,p.opacity}}, {{1,1},{1,1},{1,1,1,p.opacity}},
        };
        if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                             sizeof(vertices), m_frameCostStats_)) {
            return;
        }
        vb = m_draw_sprite_vertex_buffer;
    }
    if (!mapWriteDiscard(ctx, m_draw_sprite_cb, &p.xform, sizeof(p.xform),
                         m_frameCostStats_)) {
        return;
    }

    if (m_currentPSO_ != m_draw_masked_sprite_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_masked_sprite_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_masked_sprite_pso_and_srb.pPSO;
    }
    if (m_var_maskedSprite_gScene_) m_var_maskedSprite_gScene_->Set(p.sceneSRV);
    if (m_var_maskedSprite_gMask_)  m_var_maskedSprite_gMask_->Set(p.maskSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_masked_sprite_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { vb };
    Uint64   offs[]  = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 4;
    drawAttrs.Flags       = DRAW_FLAG_NONE;
    recordDrawCall(m_frameCostStats_);
    ctx->Draw(drawAttrs);
}

void DiligentImmediateSubmitter::submitGlyphText(
    const GlyphTextPkt& p, const RenderCommandBuffer& buffer,
    IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !ctx || !m_draw_glyph_pso_and_srb.pPSO || !m_draw_glyph_pso_and_srb.pSRB || !m_device) {
        return;
    }
    if (p.text.isEmpty() || p.rect.width() <= 0.0 || p.rect.height() <= 0.0) {
        return;
    }

    const float zoom = std::max(0.001f, p.xform.scale.x);
    auto& drawGlyphs = m_glyph_submission_scratch_;
    drawGlyphs.clear();
    ITextureView* glyphAtlasSRV = m_glyph_atlas_srv.RawPtr();
    if (p.prepared) {
        const auto& prepared = buffer.preparedGlyphs();
        if (p.preparedGlyphCount == 0) return;
        if (p.preparedGlyphOffset > prepared.size() ||
            p.preparedGlyphCount > prepared.size() - p.preparedGlyphOffset ||
            p.preparedGlyphCount > drawGlyphs.capacity() ||
            !buffer.preparedGlyphAtlasSRV()) {
            return;
        }
        for (size_t index = 0; index < p.preparedGlyphCount; ++index) {
            const auto& source = prepared[p.preparedGlyphOffset + index];
            drawGlyphs.push_back({source.basePosition, source.offsetPosition,
                                  source.offsetRotation, source.offsetScale,
                                  source.offsetOpacity, source.rect});
        }
        glyphAtlasSRV = buffer.preparedGlyphAtlasSRV();
    } else {
        const TextStyle style = textStyleFromQFont(p.font);
        const ParagraphStyle paragraph =
            paragraphStyleFromRectAndAlignment(
                p.rect, static_cast<Qt::Alignment>(p.alignment));
        const auto glyphs = shapeGlyphsForRender(p.text, style, paragraph);
        if (glyphs.empty()) return;

        const size_t fontHash = resolvedGlyphFontHash(p.font);
        for (const auto& glyph : glyphs) {
            const auto& resolved = resolvedGlyphFont(
                p.font, fontHash, glyph.charCode, glyph.renderMode,
                glyph.shapedGlyphIndex, glyph.clusterText,
                glyph.isEmojiSequence);
            const GlyphRect glyphRect =
                m_glyph_atlas.acquire(resolved.key, resolved.font);
            if (glyphRect.valid) {
                drawGlyphs.push_back({glyph.basePosition, glyph.offsetPosition,
                                      glyph.offsetRotation, glyph.offsetScale,
                                      glyph.offsetOpacity, glyphRect});
            }
        }

        if (!updateGlyphAtlasTexture(m_device, ctx, m_glyph_atlas,
                                     m_glyph_atlas_texture, m_glyph_atlas_srv)) {
            return;
        }
        glyphAtlasSRV = m_glyph_atlas_srv.RawPtr();
    }

    if (m_currentPSO_ != m_draw_glyph_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_glyph_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_glyph_pso_and_srb.pPSO;
    }
    if (m_var_glyph_gTexture_) m_var_glyph_gTexture_->Set(glyphAtlasSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_glyph_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { m_draw_sprite_vertex_buffer };
    Uint64 offs[] = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    // ---- Outline pass (8-direction offset): drawn first, behind the fill ----
    if (p.outlineThickness > 0.0f && p.outlineColor.w > 0.0f) {
        const float th = p.outlineThickness;
        // Diagonal directions use th * ~0.707 for uniform perceived thickness
        constexpr float K = 0.7071067811865476f;
        const float2 dirs[8] = {
            { th,    0.0f }, { -th,   0.0f },
            { 0.0f,  th   }, { 0.0f, -th   },
            { th*K,  th*K }, { -th*K, th*K },
            { th*K, -th*K }, { -th*K,-th*K },
        };
        for (const auto& glyph : drawGlyphs) {
            const float left = static_cast<float>(glyph.basePosition.x() + glyph.offsetPosition.x()) + glyph.rect.bearingX;
            const float top  = static_cast<float>(glyph.basePosition.y() + glyph.offsetPosition.y()) - glyph.rect.bearingY;
            const float w = std::max(0.0f, static_cast<float>(glyph.rect.width));
            const float h = std::max(0.0f, static_cast<float>(glyph.rect.height));
            if (w <= 0.0f || h <= 0.0f) continue;

            const float alpha = std::clamp(p.opacity * glyph.offsetOpacity, 0.0f, 1.0f);
            const float4 oc  = { p.outlineColor.x * alpha, p.outlineColor.y * alpha,
                                  p.outlineColor.z * alpha, p.outlineColor.w * alpha };
            const float angle = glyph.offsetRotation * 0.017453292519943295f;
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            const auto rotated = [c, s](const float x, const float y) {
                const float dx = x - 0.5f;
                const float dy = y - 0.5f;
                return float2{0.5f + c * dx - s * dy, 0.5f + s * dx + c * dy};
            };
            const float2 p00 = rotated(0.0f, 0.0f);
            const float2 p10 = rotated(1.0f, 0.0f);
            const float2 p01 = rotated(0.0f, 1.0f);
            const float2 p11 = rotated(1.0f, 1.0f);
            SpriteVertex ov[4] = {
                {p00, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, oc},
                {p10, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, oc},
                {p01, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, oc},
                {p11, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, oc},
            };
            if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, ov,
                                 sizeof(ov), m_frameCostStats_)) {
                return;
            }
            for (const auto& d : dirs) {
                RenderSolidTransform2D ox{};
                ox.offset = { (left + d.x) * zoom + p.xform.offset.x,
                               (top  + d.y) * zoom + p.xform.offset.y };
                const float glyphScale = std::max(0.0001f, glyph.offsetScale);
                ox.scale     = { w * zoom * glyphScale, h * zoom * glyphScale };
                ox.screenSize = p.xform.screenSize;
                if (!mapWriteDiscard(ctx, m_draw_sprite_cb, &ox, sizeof(ox),
                                     m_frameCostStats_)) {
                    return;
                }
                recordDrawCall(m_frameCostStats_, true);
                ctx->DrawIndexed(DrawIndexedAttribs(6, VT_UINT32, DRAW_FLAG_NONE));
            }
        }
    }
    // ---- Fill pass (original) ----
    for (const auto& glyph : drawGlyphs) {
        const float left = static_cast<float>(glyph.basePosition.x() + glyph.offsetPosition.x()) + glyph.rect.bearingX;
        const float top = static_cast<float>(glyph.basePosition.y() + glyph.offsetPosition.y()) - glyph.rect.bearingY;
        const float w = std::max(0.0f, static_cast<float>(glyph.rect.width));
        const float h = std::max(0.0f, static_cast<float>(glyph.rect.height));
        if (w <= 0.0f || h <= 0.0f) {
            continue;
        }

        const float alpha = std::clamp(p.opacity * glyph.offsetOpacity, 0.0f, 1.0f);
        const float4 color = glyph.rect.colorPreserved
            ? float4{1.0f, 1.0f, 1.0f, -alpha}
            : float4{p.color.x * alpha, p.color.y * alpha, p.color.z * alpha, p.color.w * alpha};
        const float angle = glyph.offsetRotation * 0.017453292519943295f;
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        const auto rotated = [c, s](const float x, const float y) {
            const float dx = x - 0.5f;
            const float dy = y - 0.5f;
            return float2{0.5f + c * dx - s * dy, 0.5f + s * dx + c * dy};
        };
        const float2 p00 = rotated(0.0f, 0.0f);
        const float2 p10 = rotated(1.0f, 0.0f);
        const float2 p01 = rotated(0.0f, 1.0f);
        const float2 p11 = rotated(1.0f, 1.0f);
        SpriteVertex vertices[4] = {
            {p00, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, color},
            {p10, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, color},
            {p01, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, color},
            {p11, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, color},
        };

        RenderSolidTransform2D glyphXform{};
        glyphXform.offset = { left * zoom + p.xform.offset.x, top * zoom + p.xform.offset.y };
        const float glyphScale = std::max(0.0001f, glyph.offsetScale);
        glyphXform.scale = { w * zoom * glyphScale, h * zoom * glyphScale };
        glyphXform.screenSize = p.xform.screenSize;

        if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                             sizeof(vertices), m_frameCostStats_) ||
            !mapWriteDiscard(ctx, m_draw_sprite_cb, &glyphXform,
                             sizeof(glyphXform), m_frameCostStats_)) {
            return;
        }
        recordDrawCall(m_frameCostStats_, true);
        ctx->DrawIndexed(DrawIndexedAttribs(6, VT_UINT32, DRAW_FLAG_NONE));
    }
}

void DiligentImmediateSubmitter::submitGlyphTextTransformed(
    const GlyphTextXformPkt& p, const RenderCommandBuffer& buffer,
    IDeviceContext* ctx, ITextureView* pRTV)
{
    if (!pRTV || !ctx || !m_draw_glyph_transform_pso_and_srb.pPSO || !m_draw_glyph_transform_pso_and_srb.pSRB || !m_device) {
        return;
    }
    if (p.text.isEmpty() || p.rect.width() <= 0.0 || p.rect.height() <= 0.0) {
        return;
    }

    if (m_frameDebugCaptureEnabled_) {
        FrameDebugPassRecord debugPass = makeDebugPass(QStringLiteral("Glyph Text Xform"), QStringLiteral("glyphTransform"));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("text"), p.text.left(64)));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("rect"),
            QStringLiteral("(%1, %2, %3, %4)")
                .arg(QString::number(p.rect.x(), 'f', 2))
                .arg(QString::number(p.rect.y(), 'f', 2))
                .arg(QString::number(p.rect.width(), 'f', 2))
                .arg(QString::number(p.rect.height(), 'f', 2))));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("opacity"), fmtFloat(p.opacity), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("outlineThickness"), fmtFloat(p.outlineThickness), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("color"), fmtFloat4(p.color), QStringLiteral("pixel")));
        debugPass.debugBindings.push_back(makeBinding(QStringLiteral("transform"), fmtMatrix4x4Row0(p.transform),
                                                      QStringLiteral("vertex"),
                                                      QStringLiteral("row0 only preview")));
        recordDebugPass(std::move(debugPass));
    }

    auto& drawGlyphs = m_glyph_submission_scratch_;
    drawGlyphs.clear();
    ITextureView* glyphAtlasSRV = m_glyph_atlas_srv.RawPtr();
    if (p.prepared) {
        const auto& prepared = buffer.preparedGlyphs();
        if (p.preparedGlyphCount == 0) return;
        if (p.preparedGlyphOffset > prepared.size() ||
            p.preparedGlyphCount > prepared.size() - p.preparedGlyphOffset ||
            p.preparedGlyphCount > drawGlyphs.capacity() ||
            !buffer.preparedGlyphAtlasSRV()) {
            return;
        }
        for (size_t index = 0; index < p.preparedGlyphCount; ++index) {
            const auto& source = prepared[p.preparedGlyphOffset + index];
            drawGlyphs.push_back({source.basePosition, source.offsetPosition,
                                  source.offsetRotation, source.offsetScale,
                                  source.offsetOpacity, source.rect});
        }
        glyphAtlasSRV = buffer.preparedGlyphAtlasSRV();
    } else {
        const TextStyle style = textStyleFromQFont(p.font);
        const ParagraphStyle paragraph =
            paragraphStyleFromRectAndAlignment(
                p.rect, static_cast<Qt::Alignment>(p.alignment));
        const auto glyphs = shapeGlyphsForRender(p.text, style, paragraph);
        if (glyphs.empty()) return;

        const size_t fontHash = resolvedGlyphFontHash(p.font);
        for (const auto& glyph : glyphs) {
            const auto& resolved = resolvedGlyphFont(
                p.font, fontHash, glyph.charCode, glyph.renderMode,
                glyph.shapedGlyphIndex, glyph.clusterText,
                glyph.isEmojiSequence);
            const GlyphRect glyphRect =
                m_glyph_atlas.acquire(resolved.key, resolved.font);
            if (glyphRect.valid) {
                drawGlyphs.push_back({glyph.basePosition, glyph.offsetPosition,
                                      glyph.offsetRotation, glyph.offsetScale,
                                      glyph.offsetOpacity, glyphRect});
            }
        }

        if (!updateGlyphAtlasTexture(m_device, ctx, m_glyph_atlas,
                                     m_glyph_atlas_texture, m_glyph_atlas_srv)) {
            return;
        }
        glyphAtlasSRV = m_glyph_atlas_srv.RawPtr();
    }

    if (m_currentPSO_ != m_draw_glyph_transform_pso_and_srb.pPSO) {
        recordPipelineStateSwitch(m_frameCostStats_);
        ctx->SetPipelineState(m_draw_glyph_transform_pso_and_srb.pPSO);
        m_currentPSO_ = m_draw_glyph_transform_pso_and_srb.pPSO;
    }
    if (m_var_glyphXform_gTexture_) m_var_glyphXform_gTexture_->Set(glyphAtlasSRV);
    recordShaderResourceCommit(m_frameCostStats_);
    ctx->CommitShaderResources(m_draw_glyph_transform_pso_and_srb.pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    IBuffer* pBufs[] = { m_draw_sprite_vertex_buffer };
    Uint64 offs[] = { 0 };
    ctx->SetVertexBuffers(0, 1, pBufs, offs, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, SET_VERTEX_BUFFERS_FLAG_RESET);
    ctx->SetIndexBuffer(m_draw_solid_rect_index_buffer, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    // ---- Outline pass (8-direction offset) for transformed text ----
    const float invDpr = (p.devicePixelRatio > 0.0f) ? (1.0f / p.devicePixelRatio) : 1.0f;
    if (p.outlineThickness > 0.0f && p.outlineColor.w > 0.0f) {
        const float th = p.outlineThickness;
        constexpr float K = 0.7071067811865476f;
        const float2 dirs[8] = {
            { th,    0.0f }, { -th,   0.0f },
            { 0.0f,  th   }, { 0.0f, -th   },
            { th*K,  th*K }, { -th*K, th*K },
            { th*K, -th*K }, { -th*K,-th*K },
        };
        for (const auto& glyph : drawGlyphs) {
            const float left = static_cast<float>(glyph.basePosition.x() + glyph.offsetPosition.x()) + glyph.rect.bearingX * invDpr;
            const float top  = static_cast<float>(glyph.basePosition.y() + glyph.offsetPosition.y()) - glyph.rect.bearingY * invDpr;
            const float w = std::max(0.0f, static_cast<float>(glyph.rect.width)  * invDpr);
            const float h = std::max(0.0f, static_cast<float>(glyph.rect.height) * invDpr);
            if (w <= 0.0f || h <= 0.0f) continue;

            const float alpha = std::clamp(p.opacity * glyph.offsetOpacity, 0.0f, 1.0f);
            const float4 oc = { p.outlineColor.x * alpha, p.outlineColor.y * alpha,
                                 p.outlineColor.z * alpha, p.outlineColor.w * alpha };
            SpriteVertex ov[4] = {
                {{0.0f, 0.0f}, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, oc},
                {{1.0f, 0.0f}, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, oc},
                {{0.0f, 1.0f}, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, oc},
                {{1.0f, 1.0f}, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, oc},
            };
            if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, ov,
                                 sizeof(ov), m_frameCostStats_)) {
                return;
            }
            for (const auto& d : dirs) {
                QMatrix4x4 om = p.transform;
                const float glyphScale = std::max(0.0001f, glyph.offsetScale);
                om.translate(left + d.x + w * 0.5f, top + d.y + h * 0.5f, 0.0f);
                om.rotate(glyph.offsetRotation, 0.0f, 0.0f, 1.0f);
                om.scale(w * glyphScale, h * glyphScale, 1.0f);
                om.translate(-0.5f, -0.5f, 0.0f);
                RenderSolidRectTransform2D omat;
                omat.row0 = { om.row(0).x(), om.row(0).y(), om.row(0).z(), om.row(0).w() };
                omat.row1 = { om.row(1).x(), om.row(1).y(), om.row(1).z(), om.row(1).w() };
                omat.row2 = { om.row(2).x(), om.row(2).y(), om.row(2).z(), om.row(2).w() };
                omat.row3 = { om.row(3).x(), om.row(3).y(), om.row(3).z(), om.row(3).w() };
                if (!mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb,
                                     &omat, sizeof(omat), m_frameCostStats_)) {
                    return;
                }
                recordDrawCall(m_frameCostStats_, true);
                ctx->DrawIndexed(DrawIndexedAttribs(6, VT_UINT32, DRAW_FLAG_NONE));
            }
        }
    }
    // ---- Fill pass (original) ----
    for (const auto& glyph : drawGlyphs) {
        const float left = static_cast<float>(glyph.basePosition.x() + glyph.offsetPosition.x()) + glyph.rect.bearingX * invDpr;
        const float top = static_cast<float>(glyph.basePosition.y() + glyph.offsetPosition.y()) - glyph.rect.bearingY * invDpr;
        const float w = std::max(0.0f, static_cast<float>(glyph.rect.width)  * invDpr);
        const float h = std::max(0.0f, static_cast<float>(glyph.rect.height) * invDpr);
        if (w <= 0.0f || h <= 0.0f) {
            continue;
        }

        const float alpha = std::clamp(p.opacity * glyph.offsetOpacity, 0.0f, 1.0f);
        const float4 color = glyph.rect.colorPreserved
            ? float4{1.0f, 1.0f, 1.0f, -alpha}
            : float4{p.color.x * alpha, p.color.y * alpha, p.color.z * alpha, p.color.w * alpha};
        SpriteVertex vertices[4] = {
            {{0.0f, 0.0f}, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, color},
            {{1.0f, 0.0f}, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v0(m_glyph_atlas.height())}, color},
            {{0.0f, 1.0f}, {glyph.rect.u0(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, color},
            {{1.0f, 1.0f}, {glyph.rect.u1(m_glyph_atlas.width()), glyph.rect.v1(m_glyph_atlas.height())}, color},
        };

        QMatrix4x4 glyphMat = p.transform;
        const float glyphScale = std::max(0.0001f, glyph.offsetScale);
        glyphMat.translate(left + w * 0.5f, top + h * 0.5f, 0.0f);
        glyphMat.rotate(glyph.offsetRotation, 0.0f, 0.0f, 1.0f);
        glyphMat.scale(w * glyphScale, h * glyphScale, 1.0f);
        glyphMat.translate(-0.5f, -0.5f, 0.0f);

        // Pack rows explicitly: QMatrix4x4 data() is column-major, shader expects row-major
        RenderSolidRectTransform2D mat;
        mat.row0 = { glyphMat.row(0).x(), glyphMat.row(0).y(), glyphMat.row(0).z(), glyphMat.row(0).w() };
        mat.row1 = { glyphMat.row(1).x(), glyphMat.row(1).y(), glyphMat.row(1).z(), glyphMat.row(1).w() };
        mat.row2 = { glyphMat.row(2).x(), glyphMat.row(2).y(), glyphMat.row(2).z(), glyphMat.row(2).w() };
        mat.row3 = { glyphMat.row(3).x(), glyphMat.row(3).y(), glyphMat.row(3).z(), glyphMat.row(3).w() };
        if (!mapWriteDiscard(ctx, m_draw_sprite_vertex_buffer, vertices,
                             sizeof(vertices), m_frameCostStats_) ||
            !mapWriteDiscard(ctx, m_draw_sprite_transform_matrix_cb, &mat,
                             sizeof(mat), m_frameCostStats_)) {
            return;
        }
        recordDrawCall(m_frameCostStats_, true);
        ctx->DrawIndexed(DrawIndexedAttribs(6, VT_UINT32, DRAW_FLAG_NONE));
    }
}

} // namespace Artifact
