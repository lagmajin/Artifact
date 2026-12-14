module;
#include "Render/MpmSurfaceVertex.hpp"
#include <algorithm>
#include <utility>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <numbers>
#include <vector>
#include <QImage>
#include <QElapsedTimer>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QChar>
#include <QString>
#include <QtGlobal>
#include <QTransform>
#include <QUuid>
#include <QDebug>
#include <QLoggingCategory>
#include <opencv2/opencv.hpp>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/SwapChain.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Sampler.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Common/interface/BasicMath.hpp>

module Artifact.Render.PrimitiveRenderer2D;

import VertexBuffer;
import Core.Transform.Viewport;
import Math.Bezier;
import Render.Shader.ThickLine;
import Render.Shader.ViewerHelpers;
import Image.ImageF32x4_RGBA;
import Color.Float;
import FloatRGBA;
import Font.FreeFont;
import Text.Style;
import Text.GlyphAtlas;
import Text.GlyphLayout;
import Utils.String.UniString;
import Artifact.Render.ShaderManager;
import Artifact.Render.RenderCommandBuffer;
import Image.UploadConversion;

namespace Artifact {

namespace {
GlyphRenderMode renderModeForCodePoint(char32_t codePoint) noexcept {
    return (codePoint >= 0x1F000 && codePoint <= 0x1FAFF)
        ? GlyphRenderMode::ColorBitmap
        : GlyphRenderMode::MonochromeCoverage;
}

// QImage's key is stable across implicitly-shared copies and changes when its
// contents are modified. Use that exact source identity here instead of a
// lossy pixel sample, which can alias unrelated images.
qint64 computeImageContentKey(const QImage& image) {
    if (image.isNull()) return 0;
    return image.cacheKey();
}

qint64 computeImageContentKey(const auto& image)
{
    // ImageF32 has no content revision exposed at this API boundary. Keep the
    // bounded sample for lookup cost, but treat this as a lossy fingerprint:
    // callers needing exact identity should use the owner/version GPU cache.
    const float* data32 = image.rgba32fData();
    const std::uint8_t* data8 = image.rgba8Data();
    if (!data32 && !data8) {
        return 0;
    }

    const bool isFloat = data32 != nullptr;
    const size_t bytesPerChannel = isFloat ? sizeof(float) : sizeof(std::uint8_t);
    const size_t totalBytes = static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 4u * bytesPerChannel;
    const size_t sampleCount = std::min<size_t>(totalBytes, 4096u);
    quint64 h = qHashMulti(quint64{0x494d414745463332}, image.width(),
                           image.height(), 4, bytesPerChannel);
    if constexpr (requires { image.colorDescriptor(); }) {
        const auto descriptor = image.colorDescriptor();
        h = qHashMulti(h,
                       static_cast<int>(descriptor.storage),
                       static_cast<int>(descriptor.channelOrder),
                       static_cast<int>(descriptor.primaries),
                       static_cast<int>(descriptor.transfer),
                       static_cast<int>(descriptor.alphaMode),
                       static_cast<int>(descriptor.range),
                       descriptor.transferKnown);
    }
    const quint8* bytes = isFloat
        ? reinterpret_cast<const quint8*>(data32)
        : reinterpret_cast<const quint8*>(data8);
    if (sampleCount == totalBytes) {
        for (size_t i = 0; i < sampleCount; ++i) {
            h ^= static_cast<quint64>(bytes[i]);
            h *= 1099511628211ull;
        }
    } else if (sampleCount > 1) {
        // Spread the same bounded read budget across the whole image so a
        // change confined to a later tile is more likely to alter the key.
        const size_t span = totalBytes - 1;
        const size_t divisor = sampleCount - 1;
        const size_t wholeStep = span / divisor;
        const size_t remainder = span % divisor;
        size_t offset = 0;
        size_t stepRemainder = 0;
        for (size_t i = 0; i < sampleCount; ++i) {
            h ^= static_cast<quint64>(bytes[offset]);
            h *= 1099511628211ull;
            if (i + 1 < sampleCount) {
                offset += wholeStep;
                stepRemainder += remainder;
                if (stepRemainder >= divisor) {
                    ++offset;
                    stepRemainder -= divisor;
                }
            }
        }
    }
    return static_cast<qint64>(h);
}

qint64 stableImageTextureKey(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& sourceIdentityId,
    quint64 sourceVersion, qint64 sourceFrameContentKey) {
    if ((sourceIdentityId.isNull() || sourceVersion == 0) &&
        sourceFrameContentKey == 0) {
        return computeImageContentKey(image);
    }
    const auto descriptor = image.colorDescriptor();
    const quint64 key = qHashMulti(
          quint64{0x534f555243454944}, sourceIdentityId, sourceVersion,
        sourceFrameContentKey, image.width(), image.height(),
        static_cast<int>(descriptor.storage),
        static_cast<int>(descriptor.channelOrder),
        static_cast<int>(descriptor.primaries),
        static_cast<int>(descriptor.transfer),
        static_cast<int>(descriptor.alphaMode),
        static_cast<int>(descriptor.range), descriptor.transferKnown);
    return static_cast<qint64>(key);
}

QImage imageToQImageAdapter(const ArtifactCore::ImageF32x4_RGBA& image)
{
    return image.toQImage();
}

TextStyle textStyleFromQFont(const QFont& font)
{
    TextStyle style;
    style.fontFamily = UniString(font.family());

    const float pointSize = font.pointSizeF() > 0.0f
                                ? static_cast<float>(font.pointSizeF())
                                : (font.pixelSize() > 0
                                       ? static_cast<float>(font.pixelSize())
                                       : 12.0f);
    style.fontSize = pointSize;
    style.pixelSize = pointSize;
    style.tracking = static_cast<float>(font.letterSpacing());
    style.fontWeight = font.bold() ? FontWeight::Bold : FontWeight::Normal;
    style.fontWeightValue = font.weight();
    style.fontStyle = font.italic() ? FontStyle::Italic : FontStyle::Normal;
    style.allCaps = font.capitalization() == QFont::AllUppercase;
    style.underline = font.underline();
    style.strikethrough = font.strikeOut();
    return style;
}

ParagraphStyle paragraphStyleFromRectAndAlignment(const QRectF& rect,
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

    if ((static_cast<int>(alignment) & static_cast<int>(Qt::TextWordWrap)) != 0) {
        paragraph.wrapMode = TextWrapMode::WordWrap;
    } else {
        paragraph.wrapMode = TextWrapMode::NoWrap;
    }

    return paragraph;
}
} // namespace

Q_LOGGING_CATEGORY(primitiveRenderer2DLog, "artifact.primitiverenderer2d")

using namespace Diligent;
using namespace ArtifactCore;

class PrimitiveRenderer2D::Impl {
public:
    ISwapChain*                  pSwapChain_ = nullptr;
    RefCntAutoPtr<IRenderDevice> pDevice_;
    // Borrowed from ArtifactIRenderer for this renderer lifetime.  Glyph atlas
    // changes must update this existing resource rather than recreate a 2048²
    // texture while text is being edited.
    IDeviceContext*              pContext_ = nullptr;
    
    std::unique_ptr<GlyphAtlas>  pGlyphAtlas_;
    RefCntAutoPtr<ITexture>      pGlyphAtlasTexture_;
    struct ResolvedGlyph {
        const GlyphItem* item = nullptr;
        GlyphRect rect;
    };
    // Renderer-lifetime scratch for transformed text submission.  It avoids a
    // transient glyph list allocation for each rendered text layer.
    std::vector<ResolvedGlyph> glyphSubmissionScratch_;
    struct ResolvedGlyphFont {
        char32_t codePoint = 0;
        // The shaped glyph and the cluster text are part of the cache identity.
        // Keying on the code point alone collides whenever two different shaped
        // glyphs share one code point (a "fi" ligature against a plain "f"),
        // and it loses combining marks, whose standalone code point has no
        // glyph of its own.
        uint32_t shapedGlyphIndex = 0;
        QString clusterText;
        QFont font;
        GlyphKey key;
    };
    // Font fallback and glyph-key construction are per code point. Keep both
    // while the TextStyle is unchanged so a static text layer does not
    // re-query the font database or rebuild the UTF-8 family key every frame.
    std::optional<TextStyle> glyphFontCacheStyle_;
    std::vector<ResolvedGlyphFont> glyphFontCache_;
    // Fixed open-address index for the bounded 2048-entry font cache. The
    // vector remains the owner so returned references stay stable until the
    // existing style/capacity reset.
    static constexpr size_t kGlyphFontCacheSlotCount = 4096;
    static_assert((kGlyphFontCacheSlotCount &
                   (kGlyphFontCacheSlotCount - 1)) == 0);
    std::array<std::int16_t, kGlyphFontCacheSlotCount> glyphFontCacheSlots_{};
    // Reused by drawGlyphText().  Timeline labels are submitted every
    // present even when their static snapshot is unchanged; keep the
    // per-call code-point lookup outside the allocator hot path.
    std::vector<char32_t> glyphCodePointScratch_;
    static constexpr size_t kGlyphCodePointSlotCount = 4096;
    static_assert((kGlyphCodePointSlotCount &
                   (kGlyphCodePointSlotCount - 1)) == 0);
    std::array<std::int32_t, kGlyphCodePointSlotCount>
        glyphCodePointSlots_{};
    std::array<std::uint16_t, kGlyphCodePointSlotCount>
        glyphCodePointOccupiedSlots_{};
    size_t glyphCodePointOccupiedCount_ = 0;
    bool glyphCodePointIndexSaturated_ = false;
    bool glyphCodePointSlotsInitialized_ = false;

    // Entry point for shaped glyphs.  The whole GlyphItem takes part in the
    // cache identity so a combining mark or a ligature resolves to the atlas
    // entry it was actually shaped into.
    ResolvedGlyphFont& resolvedGlyphFont(const TextStyle& style,
                                         const GlyphItem& glyph) {
        return resolvedGlyphFontForKey(style, glyph.charCode,
                                       glyph.shapedGlyphIndex,
                                       glyph.shapedGlyphIndices,
                                       glyph.clusterText,
                                       glyph.isEmojiSequence,
                                       glyph.renderMode);
    }

    ResolvedGlyphFont& resolvedGlyphFont(const TextStyle& style,
                                         char32_t codePoint) {
        return resolvedGlyphFontForKey(style, codePoint, 0, {}, QString(),
                                       false,
                                       renderModeForCodePoint(codePoint));
    }

    ResolvedGlyphFont& resolvedGlyphFontForKey(
        const TextStyle& style,
        char32_t codePoint,
        uint32_t shapedGlyphIndex,
        const std::vector<uint32_t>& shapedGlyphIndices,
        const QString& clusterText,
        bool isEmojiSequence,
        GlyphRenderMode renderMode) {
        if (!glyphFontCacheStyle_ || *glyphFontCacheStyle_ != style) {
            glyphFontCacheStyle_ = style;
            glyphFontCache_.clear();
            glyphFontCacheSlots_.fill(-1);
        }
        constexpr size_t slotMask = kGlyphFontCacheSlotCount - 1;
        // Hash the shaped glyph and the cluster length so probe chains stay
        // short; the full cluster text is only compared once a slot matches.
        const auto initialSlotFor = [slotMask](char32_t value,
                                               uint32_t shapedGlyph,
                                               int clusterLength) {
            auto mixed = static_cast<std::uint32_t>(value) * 2654435761u;
            mixed ^= static_cast<std::uint32_t>(shapedGlyph) * 40503u;
            mixed ^= static_cast<std::uint32_t>(clusterLength) * 2246822519u;
            return static_cast<size_t>(mixed) & slotMask;
        };
        size_t slot = initialSlotFor(codePoint, shapedGlyphIndex,
                                     static_cast<int>(clusterText.size()));
        while (glyphFontCacheSlots_[slot] >= 0) {
            const size_t cachedIndex = static_cast<size_t>(
                glyphFontCacheSlots_[slot]);
            ResolvedGlyphFont& cached = glyphFontCache_[cachedIndex];
            if (cached.codePoint == codePoint &&
                cached.shapedGlyphIndex == shapedGlyphIndex &&
                cached.clusterText == clusterText) {
                return cached;
            }
            slot = (slot + 1) & slotMask;
        }
        if (glyphFontCache_.size() >= 2048) {
            glyphFontCache_.clear();
            glyphFontCacheSlots_.fill(-1);
            slot = initialSlotFor(codePoint, shapedGlyphIndex,
                                  static_cast<int>(clusterText.size()));
        }
        // Font fallback and the colour-mode decision follow the cluster text
        // rather than the bare code point, so an emoji sequence asks the font
        // manager about the whole grapheme.
        const QString glyphText = clusterText.isEmpty()
                                      ? QString::fromUcs4(&codePoint, 1)
                                      : clusterText;
        QFont font = FontManager::makeFont(style, glyphText);
        GlyphKey key;
        key.codePoint = codePoint;
        key.fontSize = style.fontSize;
        key.fontFamily = font.family().toStdString();
        key.styleFlags = (static_cast<uint32_t>(style.fontWeight) << 1) |
                         static_cast<uint32_t>(style.fontStyle);
        key.renderMode = renderMode;
        key.shapedGlyphIndex = shapedGlyphIndex;
        key.shapedGlyphIndices = shapedGlyphIndices;
        if (isEmojiSequence && !clusterText.isEmpty()) {
            key.sequenceUtf8 = clusterText.toUtf8().toStdString();
        }
        const auto cacheIndex = static_cast<std::int16_t>(
            glyphFontCache_.size());
        glyphFontCache_.push_back({codePoint, shapedGlyphIndex, clusterText,
                                   std::move(font), std::move(key)});
        glyphFontCacheSlots_[slot] = cacheIndex;
        return glyphFontCache_.back();
    }

    struct CachedTexture {
        RefCntAutoPtr<ITexture> pTexture;
        quint64 lastUsedAccess = 0;
        size_t estimatedBytes = 0;
        qint64 contentKey = 0;
        bool reusableVideoTexture = false;
        bool hasVideoContent = false;
        // Queue epoch of the most recent queued or in-flight packet sampling
        // this reusable slot.
        quint64 lastOutstandingVideoUseEpoch = 0;
    };
    std::unordered_map<qint64, CachedTexture> m_spriteTexCache;
    std::unordered_map<qint64, CachedTexture> m_maskTexCache;
    quint64 m_textureAccessSequence = 0;
    // Packet producers and the owner submitter share this monotonically
    // advancing epoch so video slots can detect pending readers without
    // scanning the whole command queue on each upload.
    quint64 m_videoTextureQueueEpoch = 1;
    qint64 m_lastResolvedVideoTextureCacheKey = 0;
    RefCntAutoPtr<ITextureView> m_lastResolvedVideoTextureView;
    size_t m_cachedTextureBytes = 0;
    static constexpr size_t kTextureCacheEntryLimit = 50;
    static constexpr size_t kTextureCacheByteLimit = 512ull * 1024ull * 1024ull;

    void evictOldestTexture(
        std::unordered_map<qint64, CachedTexture>& cache) {
        if (cache.empty()) return;
        auto oldest = cache.begin();
        for (auto it = std::next(oldest); it != cache.end(); ++it) {
            if (it->second.lastUsedAccess < oldest->second.lastUsedAccess) {
                oldest = it;
            }
        }
        m_cachedTextureBytes -= oldest->second.estimatedBytes;
        cache.erase(oldest);
    }

    void evictLeastRecentlyUsedTexture() {
        if (m_spriteTexCache.empty()) {
            evictOldestTexture(m_maskTexCache);
            return;
        }
        if (m_maskTexCache.empty()) {
            evictOldestTexture(m_spriteTexCache);
            return;
        }
        const auto oldestSprite = std::min_element(
            m_spriteTexCache.begin(), m_spriteTexCache.end(),
            [](const auto& a, const auto& b) {
                return a.second.lastUsedAccess < b.second.lastUsedAccess;
            });
        const auto oldestMask = std::min_element(
            m_maskTexCache.begin(), m_maskTexCache.end(),
            [](const auto& a, const auto& b) {
                return a.second.lastUsedAccess < b.second.lastUsedAccess;
            });
        if (oldestSprite->second.lastUsedAccess <=
            oldestMask->second.lastUsedAccess) {
            m_cachedTextureBytes -= oldestSprite->second.estimatedBytes;
            m_spriteTexCache.erase(oldestSprite);
        } else {
            m_cachedTextureBytes -= oldestMask->second.estimatedBytes;
            m_maskTexCache.erase(oldestMask);
        }
    }

    void cacheTexture(std::unordered_map<qint64, CachedTexture>& cache,
                      qint64 key, const RefCntAutoPtr<ITexture>& texture) {
        auto existing = cache.find(key);
        if (existing != cache.end()) {
            m_cachedTextureBytes -= existing->second.estimatedBytes;
            cache.erase(existing);
        }
        const auto& desc = texture->GetDesc();
        // The sprite and mask upload paths both create RGBA8 textures.
        const quint64 estimatedGpuBytes =
            static_cast<quint64>(desc.Width) * desc.Height * 4u;
        const size_t estimatedBytes = static_cast<size_t>(estimatedGpuBytes);
        if (cache.size() >= kTextureCacheEntryLimit) {
            evictOldestTexture(cache);
        }
        if (estimatedBytes > kTextureCacheByteLimit) {
            while (!m_spriteTexCache.empty() || !m_maskTexCache.empty()) {
                evictLeastRecentlyUsedTexture();
            }
        } else {
            while (m_cachedTextureBytes > kTextureCacheByteLimit - estimatedBytes) {
                evictLeastRecentlyUsedTexture();
            }
        }
        cache[key] = { texture, m_textureAccessSequence, estimatedBytes };
        m_cachedTextureBytes += estimatedBytes;
    }

    void markQueuedVideoTextureUse(ITextureView* view) {
        if (!view || view != m_lastResolvedVideoTextureView.RawPtr()) {
            return;
        }
        auto it = m_spriteTexCache.find(m_lastResolvedVideoTextureCacheKey);
        if (it != m_spriteTexCache.end() &&
            it->second.reusableVideoTexture &&
            it->second.pTexture.RawPtr() == view->GetTexture()) {
            it->second.lastOutstandingVideoUseEpoch = m_videoTextureQueueEpoch;
        }
    }

    void noteCommandBufferSubmitted() {
        ++m_videoTextureQueueEpoch;
        if (m_videoTextureQueueEpoch == 0) {
            m_videoTextureQueueEpoch = 1;
            for (auto& [key, texture] : m_spriteTexCache) {
                (void)key;
                texture.lastOutstandingVideoUseEpoch = 0;
            }
        }
        m_lastResolvedVideoTextureView.Release();
    }


    ViewportTransformer viewport_;
    float devicePixelRatio_ = 1.0f;

    QMatrix4x4 externalViewMatrix_;
    QMatrix4x4 externalProjMatrix_;
    bool useExternalMatrices_ = false;

    ITextureView*        m_overrideRTV = nullptr;
    RenderCommandBuffer* cmdBuf_       = nullptr;
    bool (*beforeTextureOverwrite_)(void*) = nullptr;
    void* beforeTextureOverwriteUserData_ = nullptr;

    ITextureView* getCurrentRTV() const {
        if (m_overrideRTV) return m_overrideRTV;
        return pSwapChain_ ? pSwapChain_->GetCurrentBackBufferRTV() : nullptr;
    }
    bool uploadGlyphAtlasIfNeeded() {
        if (!pGlyphAtlas_ || (!pGlyphAtlas_->isDirty() && pGlyphAtlasTexture_)) {
            return pGlyphAtlasTexture_ != nullptr;
        }
        const QImage& image = pGlyphAtlas_->atlasImage();
        if (image.isNull() || !pDevice_ || !pContext_) {
            return false;
        }

        const bool createdTexture = !pGlyphAtlasTexture_;
        if (createdTexture) {
            TextureDesc desc;
            desc.Name = "GlyphAtlasTexture";
            desc.Type = RESOURCE_DIM_TEX_2D;
            desc.Width = image.width();
            desc.Height = image.height();
            desc.MipLevels = 1;
            desc.Format = TEX_FORMAT_RGBA8_UNORM;
            desc.Usage = USAGE_DEFAULT;
            desc.BindFlags = BIND_SHADER_RESOURCE;
            pDevice_->CreateTexture(desc, nullptr, &pGlyphAtlasTexture_);
        }
        if (!pGlyphAtlasTexture_) {
            return false;
        }

        const GlyphAtlasDirtyRegion dirtyRegion = pGlyphAtlas_->dirtyRegion();
        const bool fullUpload = createdTexture || dirtyRegion.fullUpload ||
                                !dirtyRegion.isValid();
        if (!createdTexture && fullUpload && cmdBuf_ && !cmdBuf_->empty()) {
            // GlyphAtlas::clear() can relocate every glyph while earlier
            // AtlasSprite packets still carry UVs for the old atlas contents.
            // Submit those readers before replacing the full GPU image.
            if (!beforeTextureOverwrite_ ||
                !beforeTextureOverwrite_(beforeTextureOverwriteUserData_)) {
                return false;
            }
        }
        const int updateX = fullUpload ? 0 : dirtyRegion.x;
        const int updateY = fullUpload ? 0 : dirtyRegion.y;
        const int updateWidth = fullUpload ? image.width() : dirtyRegion.width;
        const int updateHeight = fullUpload ? image.height() : dirtyRegion.height;
        TextureSubResData subresource;
        subresource.pData = image.constScanLine(updateY) + updateX * 4;
        subresource.Stride = image.bytesPerLine();
        const Box updateBox(updateX, updateX + updateWidth, updateY,
                            updateY + updateHeight, 0, 1);
        pContext_->UpdateTexture(
            pGlyphAtlasTexture_, 0, 0, updateBox, subresource,
            RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        pGlyphAtlas_->clearDirty();
        return true;
    }
    ITextureView* resolveVideoFrameTexture(
        const ArtifactCore::ImageF32x4_RGBA* image, int width, int height,
        const QUuid& videoLayerId, qint64 uploadContentKey,
        const ArtifactCore::ImageUploadBuffer* preparedUpload,
        bool residentOnly,
        bool (*beforeTextureOverwrite)(void*) = nullptr,
        void* beforeTextureOverwriteUserData = nullptr);

    bool hasRenderTarget() const {
        return cmdBuf_ != nullptr && (m_overrideRTV != nullptr || pSwapChain_ != nullptr);
    }
};

ITextureView* PrimitiveRenderer2D::Impl::resolveVideoFrameTexture(
    const ArtifactCore::ImageF32x4_RGBA* image, const int width,
    const int height, const QUuid& videoLayerId,
    const qint64 uploadContentKey,
    const ArtifactCore::ImageUploadBuffer* preparedUpload,
    const bool residentOnly,
    bool (*beforeTextureOverwrite)(void*),
    void* beforeTextureOverwriteUserData) {
    m_lastResolvedVideoTextureView.Release();
    if (width <= 0 || height <= 0 || videoLayerId.isNull() || !pDevice_ ||
        !pContext_ || (!image && !preparedUpload)) {
        return nullptr;
    }

    static const bool profileVideoTexturePool = [] {
        return qEnvironmentVariableIsSet(
                   "ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") &&
               qEnvironmentVariable(
                   "ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") !=
                   QStringLiteral("0");
    }();
    static int videoTexturePoolProfileSamples = 0;
    static int preparedTexturePoolProfileSamples = 0;
    const bool profileThisUpload =
        profileVideoTexturePool &&
        (preparedUpload ? preparedTexturePoolProfileSamples++ < 2048
                        : videoTexturePoolProfileSamples++ < 24);
    QElapsedTimer profileTimer;
    if (profileThisUpload) profileTimer.start();

    ++m_textureAccessSequence;
    const qint64 cacheKey = static_cast<qint64>(qHashMulti(
        quint64{0x564944454f544558ull}, videoLayerId, width, height));
    auto it = m_spriteTexCache.find(cacheKey);
    if (it != m_spriteTexCache.end() &&
        !it->second.reusableVideoTexture) {
        it = m_spriteTexCache.end();
    }
    const bool poolHit = it != m_spriteTexCache.end();
    // Resident playback never allocates, converts, or uploads on a miss.
    // The caller keeps the existing streaming upload path as its fallback.
    if (residentOnly && (!poolHit || !it->second.hasVideoContent ||
                         it->second.contentKey != uploadContentKey)) {
        return nullptr;
    }

    // Reuse a bounded render-thread upload allocation across video frames.
    // Oversized frames use a one-shot buffer and cannot grow the retained slot.
    static thread_local ArtifactCore::ImageUploadBuffer videoUploadBuffer;
    ArtifactCore::ImageUploadBuffer oversizedUpload;
    constexpr std::size_t kVideoUploadPoolMaxBytes = 64u * 1024u * 1024u;
    const std::size_t uploadBytes =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    const bool usePooledUpload = uploadBytes <= kVideoUploadPoolMaxBytes;
    const ArtifactCore::ImageUploadBuffer* upload = preparedUpload;
    if (it == m_spriteTexCache.end() || !it->second.hasVideoContent ||
        it->second.contentKey != uploadContentKey) {
        if (!upload) {
            if (!image) return nullptr;
            ArtifactCore::ImageUploadBuffer& scratch =
                usePooledUpload ? videoUploadBuffer : oversizedUpload;
            ArtifactCore::convertImageForUploadInto(
                *image, ArtifactCore::ImageUploadTarget::Rgba8SrgbStraight,
                scratch);
            upload = &scratch;
        }
        if (!upload->isValid() || upload->width != width ||
            upload->height != height) {
            return nullptr;
        }
    }
    const qint64 convertMs = profileThisUpload
        ? profileTimer.nsecsElapsed() / 1000000
        : 0;

    qint64 createTextureMs = 0;
    if (it == m_spriteTexCache.end()) {
        TextureDesc desc;
        desc.Name = "Artifact.VideoPreviewTexturePoolSlot";
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Uint32>(width);
        desc.Height = static_cast<Uint32>(height);
        desc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        desc.MipLevels = 1;
        desc.Usage = USAGE_DEFAULT;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = CPU_ACCESS_NONE;
        RefCntAutoPtr<ITexture> texture;
        if (profileThisUpload) profileTimer.restart();
        pDevice_->CreateTexture(desc, nullptr, &texture);
        createTextureMs = profileThisUpload
            ? profileTimer.nsecsElapsed() / 1000000
            : 0;
        if (!texture) {
            return nullptr;
        }
        cacheTexture(m_spriteTexCache, cacheKey, texture);
        it = m_spriteTexCache.find(cacheKey);
        if (it == m_spriteTexCache.end()) {
            return nullptr;
        }
        it->second.reusableVideoTexture = true;
    }

    it->second.lastUsedAccess = m_textureAccessSequence;
    qint64 updateTextureMs = 0;
    if (!it->second.hasVideoContent ||
        it->second.contentKey != uploadContentKey) {
        const auto beforeOverwrite = beforeTextureOverwrite
            ? beforeTextureOverwrite
            : beforeTextureOverwrite_;
        void* const beforeOverwriteUserData = beforeTextureOverwrite
            ? beforeTextureOverwriteUserData
            : beforeTextureOverwriteUserData_;
        // A packet samples the old pixels when its command list is executed.
        // Drain only if this exact reusable slot still has a queued or
        // in-flight reader.
        if (it->second.lastOutstandingVideoUseEpoch ==
                m_videoTextureQueueEpoch) {
            if (!beforeOverwrite ||
                !beforeOverwrite(beforeOverwriteUserData)) {
                return nullptr;
            }
        }
        TextureSubResData subresource;
        subresource.pData = upload->bytes.data();
        subresource.Stride = upload->rowStride;
        const Box updateBox(0, upload->width, 0, upload->height, 0, 1);
        if (profileThisUpload) profileTimer.restart();
        pContext_->UpdateTexture(
            it->second.pTexture, 0, 0, updateBox, subresource,
            RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        updateTextureMs = profileThisUpload
            ? profileTimer.nsecsElapsed() / 1000000
            : 0;
        it->second.contentKey = uploadContentKey;
        it->second.hasVideoContent = true;
    }

    if (profileThisUpload) {
        std::fprintf(stderr,
                     "[VideoPreviewTexturePoolProfile] convertMs=%lld "
                     "createTextureMs=%lld updateTextureMs=%lld poolHit=%d "
                     "prepared=%d size=%dx%d\n",
                     static_cast<long long>(convertMs),
                     static_cast<long long>(createTextureMs),
                     static_cast<long long>(updateTextureMs), poolHit ? 1 : 0,
                     preparedUpload ? 1 : 0, width, height);
    }

    auto* view = it->second.pTexture
        ? it->second.pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        : nullptr;
    if (view) {
        m_lastResolvedVideoTextureCacheKey = cacheKey;
        m_lastResolvedVideoTextureView = view;
    }
    return view;
}

PrimitiveRenderer2D::PrimitiveRenderer2D()
    : impl_(new Impl())
{
}

PrimitiveRenderer2D::~PrimitiveRenderer2D()
{
    delete impl_;
}

void PrimitiveRenderer2D::setContext(IDeviceContext* ctx, ISwapChain* swapChain)
{
    impl_->pContext_ = ctx;
    impl_->pSwapChain_ = swapChain;
}

void PrimitiveRenderer2D::setPSOs(ShaderManager& /*shaderManager*/)
{
    // GPU resources are now owned by DiligentImmediateSubmitter — no-op here.
}

void PrimitiveRenderer2D::createBuffers(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT /*rtvFormat*/)
{
    if (!device) return;
    impl_->pDevice_ = device;
    impl_->m_spriteTexCache.reserve(Impl::kTextureCacheEntryLimit);
    impl_->m_maskTexCache.reserve(Impl::kTextureCacheEntryLimit);
    
    // Initialize GlyphAtlas
    if (!impl_->pGlyphAtlas_) {
        impl_->pGlyphAtlas_ = std::make_unique<GlyphAtlas>();
    }
    impl_->glyphSubmissionScratch_.reserve(1024);
    impl_->glyphFontCache_.reserve(1024);
}

void PrimitiveRenderer2D::destroy()
{
    impl_->m_spriteTexCache.clear();
    impl_->m_maskTexCache.clear();
    impl_->m_cachedTextureBytes = 0;
    impl_->pDevice_      = nullptr;
    impl_->pContext_     = nullptr;
    impl_->pSwapChain_   = nullptr;
    impl_->m_overrideRTV = nullptr;
    impl_->cmdBuf_       = nullptr;
}

void PrimitiveRenderer2D::setViewportSize(float w, float h)  { impl_->viewport_.SetViewportSize(w, h); }
void PrimitiveRenderer2D::setDevicePixelRatio(float dpr)     { impl_->devicePixelRatio_ = dpr > 0.0f ? dpr : 1.0f; }
void PrimitiveRenderer2D::setCanvasSize(float w, float h)    { impl_->viewport_.SetCanvasSize(w, h); }
void PrimitiveRenderer2D::setPan(float x, float y)           { impl_->viewport_.SetPan(x, y); }
void PrimitiveRenderer2D::getPan(float& x, float& y) const
{
 auto p = impl_->viewport_.GetPan();
 x = p.x;
 y = p.y;
}
void PrimitiveRenderer2D::setZoom(float zoom)                { impl_->viewport_.SetZoom(zoom); }float PrimitiveRenderer2D::getZoom() const                   { return impl_->viewport_.GetZoom(); }
void PrimitiveRenderer2D::setRotation(float degrees)         { impl_->viewport_.SetRotation(degrees); }
float PrimitiveRenderer2D::getRotation() const               { return impl_->viewport_.GetRotation(); }
void PrimitiveRenderer2D::panBy(float dx, float dy)          { impl_->viewport_.PanBy(dx, dy); }
void PrimitiveRenderer2D::resetView()                        { impl_->viewport_.ResetView(); }
void PrimitiveRenderer2D::fitToViewport(float margin)        { impl_->viewport_.FitCanvasToViewport(margin); }
void PrimitiveRenderer2D::fillToViewport(float margin)       { impl_->viewport_.FillCanvasToViewport(margin); }

void PrimitiveRenderer2D::setViewMatrix(const QMatrix4x4& view) { impl_->externalViewMatrix_ = view; }
void PrimitiveRenderer2D::setProjectionMatrix(const QMatrix4x4& proj) { impl_->externalProjMatrix_ = proj; }
void PrimitiveRenderer2D::setUseExternalMatrices(bool use) { impl_->useExternalMatrices_ = use; }

QMatrix4x4 PrimitiveRenderer2D::viewMatrix() const { return impl_->externalViewMatrix_; }
QMatrix4x4 PrimitiveRenderer2D::projectionMatrix() const { return impl_->externalProjMatrix_; }
QMatrix4x4 PrimitiveRenderer2D::getViewMatrix() const { return impl_->externalViewMatrix_; }
QMatrix4x4 PrimitiveRenderer2D::getProjectionMatrix() const { return impl_->externalProjMatrix_; }

void PrimitiveRenderer2D::zoomAroundViewportPoint(float2 viewportPos, float newZoom)
{
    impl_->viewport_.ZoomAroundViewportPoint(viewportPos, newZoom);
}

float2 PrimitiveRenderer2D::canvasToViewport(float2 pos) const
{
    return impl_->viewport_.CanvasToViewport(pos);
}

float2 PrimitiveRenderer2D::viewportToCanvas(float2 pos) const
{
    return impl_->viewport_.ViewportToCanvas(pos);
}

void PrimitiveRenderer2D::setOverrideRTV(ITextureView* rtv)
{
    impl_->m_overrideRTV = rtv;
    if (impl_->cmdBuf_) {
        impl_->cmdBuf_->setTargetRTV(impl_->getCurrentRTV());
    }
}

void PrimitiveRenderer2D::setCommandBuffer(RenderCommandBuffer* cmdBuf)
{
    impl_->cmdBuf_ = cmdBuf;
}

void PrimitiveRenderer2D::setBeforeTextureOverwriteCallback(
    bool (*callback)(void*), void* userData)
{
    impl_->beforeTextureOverwrite_ = callback;
    impl_->beforeTextureOverwriteUserData_ = userData;
}

void PrimitiveRenderer2D::noteCommandBufferSubmitted()
{
    impl_->noteCommandBufferSubmitted();
}

ITextureView* PrimitiveRenderer2D::currentRTV() const
{
    return impl_->getCurrentRTV();
}

void PrimitiveRenderer2D::clear(IDeviceContext* ctx, const FloatColor& color)
{
    if (!ctx) return;
    auto* pRTV = impl_->getCurrentRTV();
    if (!pRTV) return;

    const auto vp = impl_->viewport_.GetViewportCB();
    const float vpW = std::max(vp.screenSize.x, 1.0f);
    const float vpH = std::max(vp.screenSize.y, 1.0f);
    Viewport VP;
    VP.TopLeftX = 0.0f; VP.TopLeftY = 0.0f;
    VP.Width    = vpW;  VP.Height   = vpH;
    VP.MinDepth = 0.0f; VP.MaxDepth = 1.0f;
    ctx->SetViewports(1, &VP, static_cast<Uint32>(vpW), static_cast<Uint32>(vpH));

    float clearColor[] = { color.r(), color.g(), color.b(), color.a() };
    ctx->SetRenderTargets(1, &pRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    ctx->ClearRenderTarget(pRTV, clearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    if (impl_->cmdBuf_) {
        impl_->cmdBuf_->reset();
        impl_->cmdBuf_->setTargetRTV(pRTV);
    }
}

void PrimitiveRenderer2D::drawRectLocal(float x, float y, float w, float h, const FloatColor& color, float opacity)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    SolidRectPkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.color            = { color.r(), color.g(), color.b(), color.a() * opacity };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSolidRectTransformed(float x, float y, float w, float h, const QTransform& transform, const FloatColor& color, float opacity)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    const float a  = (float)transform.m11(), b = (float)transform.m12();
    const float c  = (float)transform.m21(), d = (float)transform.m22();
    const float tx = (float)transform.dx(),  ty = (float)transform.dy();
    const float localX = a * x + c * y + tx;
    const float localY = b * x + d * y + ty;

    SolidRectXformPkt pkt;
    pkt.mat.row0 = { 2.0f*(a*w*zoom)/screenW, 2.0f*(c*h*zoom)/screenW, 0.0f, 2.0f*((localX*zoom)+panX)/screenW-1.0f };
    pkt.mat.row1 = { -2.0f*(b*w*zoom)/screenH, -2.0f*(d*h*zoom)/screenH, 0.0f, 1.0f-2.0f*((localY*zoom)+panY)/screenH };
    pkt.mat.row2 = { 0,0,0,0 };
    pkt.mat.row3 = { 0,0,0,1 };
    pkt.color    = { color.r(), color.g(), color.b(), color.a() * opacity };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSolidRectTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const FloatColor& color, float opacity)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(x, y, 0);
        model.scale(w, h, 1.0f);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(x, y, 0);
        combined.scale(w, h, 1.0f);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    SolidRectXformPkt pkt;
    pkt.mat.row0 = { finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w() };
    pkt.mat.row1 = { finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w() };
    pkt.mat.row2 = { finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w() };
    pkt.mat.row3 = { finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w() };
    pkt.color    = { color.r(), color.g(), color.b(), color.a() * opacity };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSolidRect(float x, float y, float w, float h, const FloatColor& color, float opacity)
{
    this->drawRectLocal(x, y, w, h, color, opacity);
}

void PrimitiveRenderer2D::drawGradientRectTransformed(float x, float y, float w, float h,
                                                       const QMatrix4x4& transform,
                                                       const FloatColor& startColor,
                                                       const FloatColor& endColor,
                                                       int fillType,
                                                       float angleDegrees,
                                                       bool reverse,
                                                       float centerX,
                                                       float centerY,
                                                       float scale,
                                                       float offset,
                                                       float opacity,
                                                       bool linearColorInterpolation)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 combined = transform;
    combined.translate(x, y, 0);
    combined.scale(w, h, 1.0f);
    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * combined;
    } else {
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    GradientRectPkt pkt{};
    pkt.mat.row0 = {finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w()};
    pkt.mat.row1 = {finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w()};
    pkt.mat.row2 = {finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w()};
    pkt.mat.row3 = {finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w()};
    pkt.params.startColor = {startColor.r(), startColor.g(), startColor.b(), startColor.a()};
    pkt.params.endColor = {endColor.r(), endColor.g(), endColor.b(), endColor.a()};
    pkt.params.mode = {static_cast<float>(fillType), angleDegrees, reverse ? 1.0f : 0.0f, std::max(scale, 0.0001f)};
    pkt.params.centerOffset = {centerX, centerY, offset,
                               h > 0.0001f ? std::abs(w / h) : 1.0f};
    pkt.params.colorContract = {
        linearColorInterpolation ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
    pkt.opacity = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawLineLocal(float2 p1, float2 p2, const FloatColor& c1, const FloatColor& c2)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    LinePkt pkt;
    pkt.xform.offset     = viewportCB.offset;
    pkt.xform.scale      = { zoom, zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.p1 = p1; pkt.p2 = p2;
    pkt.c1 = { c1.r(), c1.g(), c1.b(), 1.0f };
    pkt.c2 = { c2.r(), c2.g(), c2.b(), 1.0f };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawQuadLocal(float2 p0, float2 p1, float2 p2, float2 p3, const FloatColor& color)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    QuadPkt pkt;
    pkt.xform.offset     = viewportCB.offset;
    pkt.xform.scale      = { zoom, zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.p0 = p0; pkt.p1 = p1; pkt.p2 = p2; pkt.p3 = p3;
    pkt.color = { color.r(), color.g(), color.b(), color.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawThickLineLocal(float2 p1, float2 p2, float thickness, const FloatColor& color)
{
    if (thickness <= 0.0f) return;

    // Clamp to at least 1 screen pixel so lines remain visible when zoomed out.
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float effectiveThickness = std::max(thickness, 1.0f / zoom);

    float2 d   = { p2.x - p1.x, p2.y - p1.y };
    float  len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1e-5f) return;

    float2 nd   = { d.x / len, d.y / len };
    float  half = effectiveThickness * 0.5f;
    float2 n    = { -nd.y * half, nd.x * half };

    drawQuadLocal({ p1.x + n.x, p1.y + n.y },
                  { p1.x - n.x, p1.y - n.y },
                  { p2.x + n.x, p2.y + n.y },
                  { p2.x - n.x, p2.y - n.y },
                  color);
}

void PrimitiveRenderer2D::drawArcLocal(float2 center, float radius,
                                       float startAngleDeg, float endAngleDeg,
                                       float thickness, const FloatColor& color)
{
    if (radius <= 0.0f || thickness <= 0.0f || !std::isfinite(radius) ||
        !std::isfinite(startAngleDeg) || !std::isfinite(endAngleDeg)) return;
    constexpr float kPi = 3.14159265358979323846f;
    const float span = endAngleDeg - startAngleDeg;
    if (std::abs(span) <= 1.0e-4f) return;
    const float absSpan = std::min(std::abs(span), 360.0f);
    const int segments = std::clamp(static_cast<int>(std::ceil(absSpan / 8.0f)),
                                    2, 128);
    const float step = (span < 0.0f ? -absSpan : absSpan) /
                       static_cast<float>(segments);
    const auto pointAt = [&](float angleDeg) {
        const float angle = angleDeg * kPi / 180.0f;
        return float2{center.x + std::cos(angle) * radius,
                      center.y + std::sin(angle) * radius};
    };
    float2 previous = pointAt(startAngleDeg);
    for (int i = 1; i <= segments; ++i) {
        const float2 current = pointAt(startAngleDeg + step * static_cast<float>(i));
        drawThickLineLocal(previous, current, thickness, color);
        previous = current;
    }
}

void PrimitiveRenderer2D::drawDotLineLocal(float2 p1, float2 p2, float thickness, float spacing, const FloatColor& color)
{
    if (!impl_->cmdBuf_ || thickness <= 0.0f) return;

    float2 d   = { p2.x - p1.x, p2.y - p1.y };
    float  len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1e-5f) return;

    float2 nd  = { d.x / len, d.y / len };
    float  half = thickness * 0.5f;
    float2 n   = { -nd.y * half, nd.x * half };

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float4 c = { color.r(), color.g(), color.b(), color.a() };

    DotLinePkt pkt;
    pkt.xform.offset     = viewportCB.offset;
    pkt.xform.scale      = { zoom, zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.verts[0] = { { p1.x + n.x, p1.y + n.y }, c, 0.0f, 0.0f };
    pkt.verts[1] = { { p1.x - n.x, p1.y - n.y }, c, 0.0f, 0.0f };
    pkt.verts[2] = { { p2.x + n.x, p2.y + n.y }, c, len,  0.0f };
    pkt.verts[3] = { { p2.x - n.x, p2.y - n.y }, c, len,  0.0f };
    pkt.thickness = thickness;
    pkt.spacing   = spacing;
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawDashedLineLocal(float2 p1, float2 p2, float thickness, float dashLength, float gapLength, const FloatColor& color)
{
    if (thickness <= 0.0f) {
        return;
    }
    if (dashLength <= 0.0f) {
        dashLength = thickness * 2.0f;
    }
    if (gapLength < 0.0f) {
        gapLength = 0.0f;
    }

    const float2 d = { p2.x - p1.x, p2.y - p1.y };
    const float len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1e-5f) {
        return;
    }

    const float2 nd = { d.x / len, d.y / len };
    const float step = std::max(1e-3f, dashLength + gapLength);

    for (float cur = 0.0f; cur < len; cur += step) {
        const float dashEnd = std::min(cur + dashLength, len);
        if (dashEnd <= cur + 1e-4f) {
            continue;
        }
        const float2 a = { p1.x + nd.x * cur, p1.y + nd.y * cur };
        const float2 b = { p1.x + nd.x * dashEnd, p1.y + nd.y * dashEnd };
        drawThickLineLocal(a, b, thickness, color);
    }
}

void PrimitiveRenderer2D::drawBezierLocal(float2 p0, float2 p1, float2 p2, float thickness, const FloatColor& color)
{
    const int segments = 24;
    float2 lastPos = p0;
    for (int i = 1; i <= segments; ++i) {
        float t = float(i) / float(segments);
        QPointF qp = BezierCalculator::evaluateQuadratic({ p0.x, p0.y }, { p1.x, p1.y }, { p2.x, p2.y }, t);
        float2 currentPos = { float(qp.x()), float(qp.y()) };
        drawThickLineLocal(lastPos, currentPos, thickness, color);
        lastPos = currentPos;
    }
}

void PrimitiveRenderer2D::drawBezierLocal(float2 p0, float2 p1, float2 p2, float2 p3, float thickness, const FloatColor& color)
{
    const int segments = 32;
    float2 lastPos = p0;
    for (int i = 1; i <= segments; ++i) {
        float t = float(i) / float(segments);
        QPointF qp = BezierCalculator::evaluateCubic({ p0.x, p0.y }, { p1.x, p1.y }, { p2.x, p2.y }, { p3.x, p3.y }, t);
        float2 currentPos = { float(qp.x()), float(qp.y()) };
        drawThickLineLocal(lastPos, currentPos, thickness, color);
        lastPos = currentPos;
    }
}

void PrimitiveRenderer2D::drawSolidTriangleLocal(float2 p0, float2 p1, float2 p2, const FloatColor& color)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    SolidTriPkt pkt;
    pkt.xform.offset     = viewportCB.offset;
    pkt.xform.scale      = { zoom, zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.p0 = p0; pkt.p1 = p1; pkt.p2 = p2;
    pkt.color = { color.r(), color.g(), color.b(), color.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawGradientTriangleLocal(
    float2 p0, float2 p1, float2 p2, const FloatColor& color0,
    const FloatColor& color1, const FloatColor& color2)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    GradientTriPkt pkt;
    pkt.xform.offset = viewportCB.offset;
    pkt.xform.scale = {zoom, zoom};
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.p0 = p0;
    pkt.p1 = p1;
    pkt.p2 = p2;
    pkt.c0 = {color0.r(), color0.g(), color0.b(), color0.a()};
    pkt.c1 = {color1.r(), color1.g(), color1.b(), color1.a()};
    pkt.c2 = {color2.r(), color2.g(), color2.b(), color2.a()};
    impl_->cmdBuf_->append(std::move(pkt));
}

bool PrimitiveRenderer2D::acquireMpmSurfaceBuffer(
    ArtifactArray<MpmSurfaceVertex>& vertices, std::size_t minimumCapacity) {
    if (vertices.capacity() >= minimumCapacity) return true;
    if (!impl_->cmdBuf_) return false;
    auto recycled = impl_->cmdBuf_->takeRecycledMpmSurfaceBuffer();
    if (recycled.capacity() < minimumCapacity) {
        impl_->cmdBuf_->returnRecycledMpmSurfaceBuffer(std::move(recycled));
        return false;
    }
    vertices = std::move(recycled);
    return true;
}

bool PrimitiveRenderer2D::drawMpmSurface(
    ArtifactArray<MpmSurfaceVertex>& vertices, const FloatColor& color) {
    if (!impl_->cmdBuf_ || vertices.isEmpty() || vertices.size() % 3 != 0 ||
        impl_->cmdBuf_->size() >= impl_->cmdBuf_->capacity()) {
        return false;
    }
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    MpmSurfacePkt packet;
    packet.xform.offset = viewportCB.offset;
    packet.xform.scale = {
        std::max(viewportCB.zoom, 0.001f),
        std::max(viewportCB.zoom, 0.001f)};
    packet.xform.screenSize = viewportCB.screenSize;
    packet.color = {color.r(), color.g(), color.b(), color.a()};
    packet.vertices = std::move(vertices);
    if (!impl_->cmdBuf_->tryAppend(std::move(packet))) {
        vertices = std::move(packet.vertices);
        return false;
    }
    vertices = impl_->cmdBuf_->takeRecycledMpmSurfaceBuffer();
    return true;
}

void PrimitiveRenderer2D::drawCircle(float x, float y, float radius, const FloatColor& color, float thickness, bool fill)
{
    if (radius <= 0.0f) return;

    if (fill) {
        // 最適化：ファン状の三角形で 1 回の描画
        drawSolidCircle(x, y, radius, color);
        return;
    }

    // Draw circle using 4 cubic bezier segments
    const float k = 0.552284749831f; // control point offset
    const float r = radius;

    float2 p0 = {x, y - r};
    float2 p1 = {x + r, y};
    float2 p2 = {x, y + r};
    float2 p3 = {x - r, y};

    drawBezierLocal(p0, {x + r * k, y - r}, {x + r, y - r * k}, p1, thickness, color);
    drawBezierLocal(p1, {x + r, y + r * k}, {x + r * k, y + r}, p2, thickness, color);
    drawBezierLocal(p2, {x - r * k, y + r}, {x - r, y + r * k}, p3, thickness, color);
    drawBezierLocal(p3, {x - r, y - r * k}, {x - r * k, y - r}, p0, thickness, color);
}

void PrimitiveRenderer2D::drawSolidCircle(float cx, float cy, float radius, const FloatColor& color)
{
    if (!impl_->cmdBuf_ || radius <= 0.0f) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    SolidCirclePkt pkt;
    pkt.xform.offset     = viewportCB.offset;
    pkt.xform.scale      = { zoom, zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.cx = cx; pkt.cy = cy; pkt.radius = radius;
    pkt.color = { color.r(), color.g(), color.b(), color.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawCrosshair(float x, float y, float size, const FloatColor& color)
{
    const float half = size * 0.5f;
    // 1. 背景用の太い黒線（シャドウ効果）
    FloatColor shadow = {0.0f, 0.0f, 0.0f, 0.6f};
    drawThickLineLocal({x - half, y}, {x + half, y}, 3.0f, shadow);
    drawThickLineLocal({x, y - half}, {x, y + half}, 3.0f, shadow);
    
    // 2. メインのカラー線
    drawThickLineLocal({x - half, y}, {x + half, y}, 1.0f, color);
    drawThickLineLocal({x, y - half}, {x, y + half}, 1.0f, color);
}

void PrimitiveRenderer2D::drawPoint(float x, float y, float size, const FloatColor& color)
{
    const float half = size * 0.5f;
    this->drawRectLocal(x - half, y - half, size, size, color, 1.0f);
}

void PrimitiveRenderer2D::drawCheckerboard(float x, float y, float w, float h, float tileSize, const FloatColor& c1, const FloatColor& c2)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    CheckerboardPkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.helper.param0    = tileSize;
    pkt.helper.param1    = 0.0f;
    pkt.helper.color1    = { c1.r(), c1.g(), c1.b(), c1.a() };
    pkt.helper.color2    = { c2.r(), c2.g(), c2.b(), c2.a() };
    pkt.baseColor        = { c1.r(), c1.g(), c1.b(), c1.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawGrid(float x, float y, float w, float h,
    float spacing, float thickness, const FloatColor& color)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    // Grid thickness must cover at least 1 screen pixel at the current zoom.
    const float effectiveThickness = std::max(thickness, 1.0f / zoom);

    GridPkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.helper.param0    = spacing;
    pkt.helper.param1    = effectiveThickness;
    pkt.helper._pad[0]   = w;   // canvasSize.x (grid quad width)
    pkt.helper._pad[1]   = h;   // canvasSize.y (grid quad height)
    pkt.helper.color1    = { color.r(), color.g(), color.b(), color.a() };
    pkt.helper.color2    = { x, y, 0.0f, 0.0f };   // gridOrigin.xy (quad top-left in canvas coords)
    pkt.baseColor        = { color.r(), color.g(), color.b(), color.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawRectOutlineLocal(float x, float y, float w, float h, const FloatColor& color)
{
    if (!impl_->cmdBuf_) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();

    RectOutlinePkt pkt;
    pkt.xform.offset     = { x, y };   // screen-space: no zoom
    pkt.xform.scale      = { w, h };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.color            = { color.r(), color.g(), color.b(), color.a() };
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSpriteLocal(float x, float y, float w, float h, const QImage& image, float opacity)
{
    if (primitiveRenderer2DLog().isDebugEnabled()) {
        qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: enter" << "image.isNull()=" << image.isNull()
                                          << " pDevice?" << (impl_->pDevice_ != nullptr)
                                          << " cmdBuf?" << (impl_->cmdBuf_ != nullptr)
                                          << " overrideRTV?" << (impl_->m_overrideRTV != nullptr);
    }
    if (!impl_->cmdBuf_ || image.isNull() || !impl_->pDevice_) {
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: early return" << "image.isNull()=" << image.isNull()
                                              << " pDevice?" << (impl_->pDevice_ != nullptr)
                                              << " cmdBuf?" << (impl_->cmdBuf_ != nullptr);
        }
        return;
    }

    impl_->m_textureAccessSequence++;

    qint64 cacheKey = computeImageContentKey(image);
    RefCntAutoPtr<ITexture> pTexture;

    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it != impl_->m_spriteTexCache.end()) {
        pTexture = it->second.pTexture;
        it->second.lastUsedAccess = impl_->m_textureAccessSequence;
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: cache hit for key" << cacheKey << "-> pTexture=" << (pTexture != nullptr);
        }
    } else {
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: cache miss for key" << cacheKey;
        }
        const QImage rgba = (image.format() == QImage::Format_RGBA8888)
                                ? image
                                : image.convertToFormat(QImage::Format_RGBA8888);
        const int imgW = rgba.width(), imgH = rgba.height();
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: creating texture" << imgW << "x" << imgH << " bytesPerLine=" << rgba.bytesPerLine();
        }
        if (imgW <= 0 || imgH <= 0) return;
        TextureDesc texDesc;
        texDesc.Type = RESOURCE_DIM_TEX_2D;
        texDesc.Width = static_cast<Uint32>(imgW);
        texDesc.Height = static_cast<Uint32>(imgH);
        texDesc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        texDesc.MipLevels = 1;
        texDesc.Usage = USAGE_IMMUTABLE;
        texDesc.BindFlags = BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = CPU_ACCESS_NONE;
        TextureSubResData subData;
        subData.pData = rgba.constBits();
        subData.Stride = static_cast<Uint64>(rgba.bytesPerLine());
        TextureData initData;
        initData.pSubResources = &subData;
        initData.NumSubresources = 1;
        impl_->pDevice_->CreateTexture(texDesc, &initData, &pTexture);
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: CreateTexture returned pTexture=" << (pTexture != nullptr);
        }
        if (!pTexture) {
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: texture creation failed";
        }
            return;
        }
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, pTexture);
    }

    auto* pSRV = pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) {
        if (primitiveRenderer2DLog().isDebugEnabled()) {
            qCDebug(primitiveRenderer2DLog) << "drawSpriteLocal: GetDefaultView returned null SRV";
        }
        return;
    }

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    SpritePkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.pSRV             = pSRV;
    pkt.opacity          = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(pSRV);
}

void PrimitiveRenderer2D::drawText(const QRectF &rect, const QString &text,
                                   const QFont &font, const FloatColor &color,
                                   Qt::Alignment alignment, float opacity,
                                   const FloatColor &outlineColor, float outlineThickness)
{
    if (!impl_->cmdBuf_ || text.isEmpty() || rect.width() <= 0.0 || rect.height() <= 0.0) {
        return;
    }

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    RenderSolidTransform2D xform{};
    xform.offset = {
        static_cast<float>(rect.x()) * zoom + viewportCB.offset.x,
        static_cast<float>(rect.y()) * zoom + viewportCB.offset.y
    };
    xform.scale = { zoom, zoom };
    xform.screenSize = viewportCB.screenSize;

    GlyphTextPkt pkt;
    pkt.rect             = rect;
    pkt.xform            = xform;
    pkt.text             = text;
    pkt.font             = font;
    pkt.color            = { color.r(), color.g(), color.b(), color.a() };
    pkt.outlineColor     = { outlineColor.r(), outlineColor.g(), outlineColor.b(), outlineColor.a() };
    pkt.alignment        = static_cast<int>(alignment);
    pkt.opacity          = opacity;
    pkt.outlineThickness = outlineThickness;
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawTextTransformed(const QRectF &rect, const QString &text,
                                              const QFont &font, const FloatColor &color,
                                              const QMatrix4x4 &transform,
                                              Qt::Alignment alignment, float opacity,
                                              const FloatColor &outlineColor, float outlineThickness)
{
    if (!impl_->cmdBuf_ || text.isEmpty() || rect.width() <= 0.0 || rect.height() <= 0.0) {
        return;
    }

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(static_cast<float>(rect.x()), static_cast<float>(rect.y()), 0);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(static_cast<float>(rect.x()), static_cast<float>(rect.y()), 0);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    GlyphTextXformPkt pkt;
    pkt.rect             = QRectF(0.0, 0.0, rect.width(), rect.height());
    pkt.transform.setToIdentity();
    pkt.transform        = finalMat;
    pkt.text             = text;
    pkt.font             = font;
    pkt.color            = { color.r(), color.g(), color.b(), color.a() };
    pkt.outlineColor     = { outlineColor.r(), outlineColor.g(), outlineColor.b(), outlineColor.a() };
    pkt.alignment        = static_cast<int>(alignment);
    pkt.opacity          = opacity;
    pkt.outlineThickness = outlineThickness;
    pkt.devicePixelRatio = impl_->devicePixelRatio_;
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawTextureLocal(float x, float y, float w, float h, ITextureView* pSRV, float opacity)
{
    if (!impl_->cmdBuf_ || !pSRV) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    SpritePkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.pSRV             = pSRV;
    pkt.opacity          = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(pSRV);
}

void PrimitiveRenderer2D::drawMaskedTextureLocal(float x, float y, float w, float h, ITextureView* sceneSRV, const QImage& maskImage, float opacity)
{
    if (!impl_->cmdBuf_ || !sceneSRV || maskImage.isNull() || !impl_->pDevice_) {
        return;
    }

    impl_->m_textureAccessSequence++;

    qint64 cacheKey = computeImageContentKey(maskImage);
    RefCntAutoPtr<ITexture> pMaskTexture;

    auto it = impl_->m_maskTexCache.find(cacheKey);
    if (it != impl_->m_maskTexCache.end()) {
        pMaskTexture = it->second.pTexture;
        it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    } else {
        const QImage rgba = (maskImage.format() == QImage::Format_RGBA8888)
                                ? maskImage
                                : maskImage.convertToFormat(QImage::Format_RGBA8888);
        const int imgW = rgba.width(), imgH = rgba.height();
        if (imgW <= 0 || imgH <= 0) return;
        TextureDesc texDesc;
        texDesc.Type = RESOURCE_DIM_TEX_2D;
        texDesc.Width = static_cast<Uint32>(imgW);
        texDesc.Height = static_cast<Uint32>(imgH);
        texDesc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        texDesc.MipLevels = 1;
        texDesc.Usage = USAGE_IMMUTABLE;
        texDesc.BindFlags = BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = CPU_ACCESS_NONE;
        TextureSubResData subData;
        subData.pData = rgba.constBits();
        subData.Stride = static_cast<Uint64>(rgba.bytesPerLine());
        TextureData initData;
        initData.pSubResources = &subData;
        initData.NumSubresources = 1;
        impl_->pDevice_->CreateTexture(texDesc, &initData, &pMaskTexture);
        if (!pMaskTexture) {
            return;
        }
        impl_->cacheTexture(impl_->m_maskTexCache, cacheKey, pMaskTexture);
    }

    auto* maskSRV = pMaskTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!maskSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);

    MaskedSpritePkt pkt;
    pkt.xform.offset     = { x * zoom + viewportCB.offset.x, y * zoom + viewportCB.offset.y };
    pkt.xform.scale      = { w * zoom, h * zoom };
    pkt.xform.screenSize = viewportCB.screenSize;
    pkt.sceneSRV         = sceneSRV;
    pkt.maskSRV          = maskSRV;
    pkt.opacity          = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(sceneSRV);
}

void PrimitiveRenderer2D::drawSpriteTransformed(float x, float y, float w, float h, const QTransform& transform, const QImage& image, float opacity)
{
    if (!impl_->cmdBuf_ || image.isNull() || !impl_->pDevice_) {
        return;
    }

    impl_->m_textureAccessSequence++;

    qint64 cacheKey = computeImageContentKey(image);
    RefCntAutoPtr<ITexture> pTexture;

    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it != impl_->m_spriteTexCache.end()) {
        pTexture = it->second.pTexture;
        it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    } else {
        const QImage rgba = (image.format() == QImage::Format_RGBA8888)
                                ? image
                                : image.convertToFormat(QImage::Format_RGBA8888);
        const int imgW = rgba.width(), imgH = rgba.height();
        if (imgW <= 0 || imgH <= 0) return;
        TextureDesc texDesc;
        texDesc.Type = RESOURCE_DIM_TEX_2D;
        texDesc.Width = static_cast<Uint32>(imgW);
        texDesc.Height = static_cast<Uint32>(imgH);
        texDesc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        texDesc.MipLevels = 1;
        texDesc.Usage = USAGE_IMMUTABLE;
        texDesc.BindFlags = BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = CPU_ACCESS_NONE;
        TextureSubResData subData;
        subData.pData = rgba.constBits();
        subData.Stride = static_cast<Uint64>(rgba.bytesPerLine());
        TextureData initData;
        initData.pSubResources = &subData;
        initData.NumSubresources = 1;
        impl_->pDevice_->CreateTexture(texDesc, &initData, &pTexture);
        if (!pTexture) return;
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, pTexture);
    }

    auto* pSRV = pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    const float a  = (float)transform.m11(), b  = (float)transform.m12();
    const float c  = (float)transform.m21(), d  = (float)transform.m22();
    const float tx = (float)transform.dx(),  ty = (float)transform.dy();
    const float localX = a * x + c * y + tx;
    const float localY = b * x + d * y + ty;

    SpriteXformPkt pkt;
    pkt.mat.row0 = { 2.0f*(a*w*zoom)/screenW, 2.0f*(c*h*zoom)/screenW, 0.0f, 2.0f*((localX*zoom)+panX)/screenW - 1.0f };
    pkt.mat.row1 = { -2.0f*(b*w*zoom)/screenH, -2.0f*(d*h*zoom)/screenH, 0.0f, 1.0f - 2.0f*((localY*zoom)+panY)/screenH };
    pkt.mat.row2 = { 0.0f, 0.0f, 0.0f, 0.0f };
    pkt.mat.row3 = { 0.0f, 0.0f, 0.0f, 1.0f };
    pkt.pSRV     = pSRV;
    pkt.opacity  = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, ITextureView* pSRV, float opacity)
{
    if (!impl_->cmdBuf_ || !pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(x, y, 0);
        model.scale(w, h, 1.0f);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(x, y, 0);
        combined.scale(w, h, 1.0f);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    SpriteXformPkt pkt;
    pkt.mat.row0 = { finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w() };
    pkt.mat.row1 = { finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w() };
    pkt.mat.row2 = { finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w() };
    pkt.mat.row3 = { finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w() };
    pkt.pSRV = pSRV;
    pkt.opacity = opacity;
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(pSRV);
}

bool PrimitiveRenderer2D::drawSpriteTransformedClonerGrid(
    float x, float y, float w, float h, const QMatrix4x4& baseTransform,
    const QMatrix4x4& cpuFallbackTransform,
    ITextureView* texture, float opacity, IBuffer* placementBuffer,
    std::uint32_t placementIndex, bool applyPlacementRotation,
    std::size_t placementDispatchPacketIndex)
{
    auto* placementSRV = placementBuffer
        ? placementBuffer->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE)
        : nullptr;
    if (!impl_->cmdBuf_ || !texture || !placementBuffer ||
        !placementSRV ||
        !std::isfinite(w) || !std::isfinite(h) || w <= 0.0f || h <= 0.0f) {
        return false;
    }
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const auto makeFinalMatrix = [&](const QMatrix4x4& transform,
                                     bool applyLocalSize,
                                     bool includeLocalOrigin = true) {
        QMatrix4x4 model = transform;
        if (includeLocalOrigin) {
            model.translate(x, y, 0.0f);
        }
        if (applyLocalSize) {
            model.scale(w, h, 1.0f);
        }
        if (impl_->useExternalMatrices_) {
            return impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
        }
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(viewportCB.offset.x / zoom,
                              viewportCB.offset.y / zoom, 0.0f);
        return canvasToNdc * model;
    };
    const QMatrix4x4 finalMat = makeFinalMatrix(
        baseTransform, false, !applyPlacementRotation);
    const QMatrix4x4 fallbackMat = makeFinalMatrix(cpuFallbackTransform, true);

    ClonerSpriteXformPkt packet;
    packet.mat.row0 = {finalMat.row(0).x(), finalMat.row(0).y(),
                       finalMat.row(0).z(), finalMat.row(0).w()};
    packet.mat.row1 = {finalMat.row(1).x(), finalMat.row(1).y(),
                       finalMat.row(1).z(), finalMat.row(1).w()};
    packet.mat.row2 = {finalMat.row(2).x(), finalMat.row(2).y(),
                       finalMat.row(2).z(), finalMat.row(2).w()};
    packet.mat.row3 = {finalMat.row(3).x(), finalMat.row(3).y(),
                       finalMat.row(3).z(), finalMat.row(3).w()};
    packet.fallbackMat.row0 = {fallbackMat.row(0).x(), fallbackMat.row(0).y(),
                               fallbackMat.row(0).z(), fallbackMat.row(0).w()};
    packet.fallbackMat.row1 = {fallbackMat.row(1).x(), fallbackMat.row(1).y(),
                               fallbackMat.row(1).z(), fallbackMat.row(1).w()};
    packet.fallbackMat.row2 = {fallbackMat.row(2).x(), fallbackMat.row(2).y(),
                               fallbackMat.row(2).z(), fallbackMat.row(2).w()};
    packet.fallbackMat.row3 = {fallbackMat.row(3).x(), fallbackMat.row(3).y(),
                               fallbackMat.row(3).z(), fallbackMat.row(3).w()};
    packet.pSRV = texture;
    packet.placementBuffer = placementBuffer;
    packet.placementSRV = placementSRV;
    packet.firstPlacement = placementIndex;
    packet.instanceCount = 1;
    packet.localWidth = w;
    packet.localHeight = h;
    packet.localX = applyPlacementRotation ? x : 0.0f;
    packet.localY = applyPlacementRotation ? y : 0.0f;
    packet.opacity = opacity;
    packet.placementDispatchPacketIndex = placementDispatchPacketIndex;
    if (!impl_->cmdBuf_->tryAppend(std::move(packet))) return false;
    impl_->markQueuedVideoTextureUse(texture);
    return true;
}

void PrimitiveRenderer2D::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, ITextureView* pSRV, float opacity, const QRectF& uvRect)
{
    if (!impl_->cmdBuf_ || !pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(x, y, 0);
        model.scale(w, h, 1.0f);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(x, y, 0);
        combined.scale(w, h, 1.0f);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    const QRectF clampedUv = uvRect.normalized().intersected(
        QRectF(0.0, 0.0, 1.0, 1.0));
    if (!clampedUv.isValid() || clampedUv.width() <= 0.0 ||
        clampedUv.height() <= 0.0) return;
    AtlasSpriteXformPkt pkt;
    pkt.mat.row0 = { finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w() };
    pkt.mat.row1 = { finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w() };
    pkt.mat.row2 = { finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w() };
    pkt.mat.row3 = { finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w() };
    pkt.pSRV     = pSRV;
    pkt.uvRect = {static_cast<float>(clampedUv.left()),
                  static_cast<float>(clampedUv.top()),
                  static_cast<float>(clampedUv.right()),
                  static_cast<float>(clampedUv.bottom())};
    pkt.color = {1.0f, 1.0f, 1.0f, opacity};
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(pSRV);
}

void PrimitiveRenderer2D::drawTexturedTriangleTransformed(
    float2 p0, float2 p1, float2 p2, float2 uv0, float2 uv1, float2 uv2,
    const QMatrix4x4& transform, ITextureView* texture, float opacity)
{
    if (!impl_->cmdBuf_ || !texture) return;
    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    QMatrix4x4 canvasToNdc;
    canvasToNdc.setToIdentity();
    canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
    canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
    canvasToNdc.scale(zoom, zoom, 1.0f);
    canvasToNdc.translate(viewportCB.offset.x / zoom,
                          viewportCB.offset.y / zoom, 0.0f);
    const QMatrix4x4 finalTransform = canvasToNdc * transform;
    TexturedTriangleXformPkt pkt;
    pkt.mat.row0 = {finalTransform.row(0).x(), finalTransform.row(0).y(), finalTransform.row(0).z(), finalTransform.row(0).w()};
    pkt.mat.row1 = {finalTransform.row(1).x(), finalTransform.row(1).y(), finalTransform.row(1).z(), finalTransform.row(1).w()};
    pkt.mat.row2 = {finalTransform.row(2).x(), finalTransform.row(2).y(), finalTransform.row(2).z(), finalTransform.row(2).w()};
    pkt.mat.row3 = {finalTransform.row(3).x(), finalTransform.row(3).y(), finalTransform.row(3).z(), finalTransform.row(3).w()};
    pkt.p0 = p0;
    pkt.p1 = p1;
    pkt.p2 = p2;
    pkt.uv0 = uv0;
    pkt.uv1 = uv1;
    pkt.uv2 = uv2;
    pkt.pSRV = texture;
    pkt.color = {1.0f, 1.0f, 1.0f, opacity};
    impl_->cmdBuf_->append(std::move(pkt));
    impl_->markQueuedVideoTextureUse(texture);
}

ITextureView* PrimitiveRenderer2D::textureForImage(
    const ArtifactCore::ImageF32x4_RGBA& image) {
    if (image.isEmpty() || !impl_->pDevice_) return nullptr;
    ++impl_->m_textureAccessSequence;
    const qint64 cacheKey = computeImageContentKey(image);
    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it == impl_->m_spriteTexCache.end()) {
        const auto upload = ArtifactCore::convertImageForUpload(
            image, ArtifactCore::ImageUploadTarget::Rgba8SrgbStraight);
        if (!upload.isValid()) return nullptr;
        TextureDesc desc;
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Uint32>(upload.width);
        desc.Height = static_cast<Uint32>(upload.height);
        desc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        desc.MipLevels = 1;
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        TextureSubResData subData;
        subData.pData = upload.bytes.data();
        subData.Stride = upload.rowStride;
        TextureData data;
        data.pSubResources = &subData;
        data.NumSubresources = 1;
        RefCntAutoPtr<ITexture> texture;
        impl_->pDevice_->CreateTexture(desc, &data, &texture);
        if (!texture) return nullptr;
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, texture);
        it = impl_->m_spriteTexCache.find(cacheKey);
    }
    it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    return it->second.pTexture
        ? it->second.pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        : nullptr;
}

ITextureView* PrimitiveRenderer2D::textureForImage(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& sourceIdentityId,
    quint64 sourceVersion, qint64 sourceFrameContentKey) {
    if (image.isEmpty() || !impl_->pDevice_) return nullptr;
    ++impl_->m_textureAccessSequence;
    const qint64 cacheKey = stableImageTextureKey(
        image, sourceIdentityId, sourceVersion, sourceFrameContentKey);
    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it == impl_->m_spriteTexCache.end()) {
        const auto upload = ArtifactCore::convertImageForUpload(
            image, ArtifactCore::ImageUploadTarget::Rgba8SrgbStraight);
        if (!upload.isValid()) return nullptr;
        TextureDesc desc;
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Uint32>(upload.width);
        desc.Height = static_cast<Uint32>(upload.height);
        desc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        desc.MipLevels = 1;
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        TextureSubResData subData;
        subData.pData = upload.bytes.data();
        subData.Stride = upload.rowStride;
        TextureData data;
        data.pSubResources = &subData;
        data.NumSubresources = 1;
        RefCntAutoPtr<ITexture> texture;
        impl_->pDevice_->CreateTexture(desc, &data, &texture);
        if (!texture) return nullptr;
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, texture);
        it = impl_->m_spriteTexCache.find(cacheKey);
    }
    it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    return it->second.pTexture
        ? it->second.pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        : nullptr;
}

ITextureView* PrimitiveRenderer2D::textureForVideoFrame(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& videoLayerId,
    qint64 frameContentKey,
    const ArtifactCore::ImageUploadBuffer* preparedUpload) {
    return textureForVideoFrame(image, videoLayerId, frameContentKey,
                                preparedUpload, false);
}

ITextureView* PrimitiveRenderer2D::textureForVideoFrame(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& videoLayerId,
    qint64 frameContentKey,
    const ArtifactCore::ImageUploadBuffer* preparedUpload, bool residentOnly,
    bool (*beforeTextureOverwrite)(void*),
    void* beforeTextureOverwriteUserData) {
    if (image.isEmpty() || videoLayerId.isNull() || !impl_->pDevice_ ||
        !impl_->pContext_) {
        impl_->m_lastResolvedVideoTextureView.Release();
        return nullptr;
    }
    const qint64 uploadContentKey = static_cast<qint64>(qHashMulti(
        quint64{0x564944454f46524dull}, frameContentKey,
        computeImageContentKey(image)));
    return impl_->resolveVideoFrameTexture(
        &image, image.width(), image.height(), videoLayerId, uploadContentKey,
        preparedUpload, residentOnly, beforeTextureOverwrite,
        beforeTextureOverwriteUserData);
}

ITextureView* PrimitiveRenderer2D::textureForVideoFrame(
    const int width, const int height, const QUuid& videoLayerId,
    const qint64 frameContentKey, const quint64 contentRevision,
    const ArtifactCore::ImageUploadBuffer& preparedUpload,
    const bool residentOnly,
    bool (*beforeTextureOverwrite)(void*),
    void* beforeTextureOverwriteUserData) {
    const qint64 uploadContentKey = static_cast<qint64>(qHashMulti(
        quint64{0x52414d5052455655ull}, frameContentKey, contentRevision));
    return impl_->resolveVideoFrameTexture(
        nullptr, width, height, videoLayerId, uploadContentKey, &preparedUpload,
        residentOnly, beforeTextureOverwrite, beforeTextureOverwriteUserData);
}

ITextureView* PrimitiveRenderer2D::textureForImage(const QImage& image) {
    if (image.isNull() || !impl_->pDevice_) return nullptr;
    ++impl_->m_textureAccessSequence;
    const qint64 cacheKey = computeImageContentKey(image);
    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it == impl_->m_spriteTexCache.end()) {
        const QImage rgba = image.format() == QImage::Format_RGBA8888
            ? image : image.convertToFormat(QImage::Format_RGBA8888);
        if (rgba.isNull()) return nullptr;
        TextureDesc desc;
        desc.Type = RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Uint32>(rgba.width());
        desc.Height = static_cast<Uint32>(rgba.height());
        desc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        desc.MipLevels = 1;
        desc.Usage = USAGE_IMMUTABLE;
        desc.BindFlags = BIND_SHADER_RESOURCE;
        TextureSubResData subData;
        subData.pData = rgba.constBits();
        subData.Stride = static_cast<Uint64>(rgba.bytesPerLine());
        TextureData data;
        data.pSubResources = &subData;
        data.NumSubresources = 1;
        RefCntAutoPtr<ITexture> texture;
        impl_->pDevice_->CreateTexture(desc, &data, &texture);
        if (!texture) return nullptr;
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, texture);
        it = impl_->m_spriteTexCache.find(cacheKey);
    }
    it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    return it->second.pTexture
        ? it->second.pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
        : nullptr;
}

void PrimitiveRenderer2D::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const QImage& image, float opacity, const QRectF& uvRect)
{
    if (!impl_->cmdBuf_ || image.isNull() || !impl_->pDevice_) return;

    impl_->m_textureAccessSequence++;

    const qint64 cacheKey = computeImageContentKey(image);
    RefCntAutoPtr<ITexture> pTexture;

    auto it = impl_->m_spriteTexCache.find(cacheKey);
    if (it != impl_->m_spriteTexCache.end()) {
        pTexture = it->second.pTexture;
        it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    } else {
        const QImage rgba = (image.format() == QImage::Format_RGBA8888)
                                ? image : image.convertToFormat(QImage::Format_RGBA8888);
        const int imgW = rgba.width(), imgH = rgba.height();
        if (imgW <= 0 || imgH <= 0) return;
        TextureDesc texDesc;
        texDesc.Type = RESOURCE_DIM_TEX_2D;
        texDesc.Width = static_cast<Uint32>(imgW);
        texDesc.Height = static_cast<Uint32>(imgH);
        texDesc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        texDesc.MipLevels = 1;
        texDesc.Usage = USAGE_IMMUTABLE;
        texDesc.BindFlags = BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = CPU_ACCESS_NONE;
        TextureSubResData subData;
        subData.pData = rgba.constBits();
        subData.Stride = static_cast<Uint64>(rgba.bytesPerLine());
        TextureData initData;
        initData.pSubResources = &subData;
        initData.NumSubresources = 1;
        RefCntAutoPtr<ITexture> newTex;
        impl_->pDevice_->CreateTexture(texDesc, &initData, &newTex);
        if (!newTex) {
            return;
        }
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, newTex);
        pTexture = newTex;
    }

    auto* pSRV = pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x, panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(x, y, 0);
        model.scale(w, h, 1.0f);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(x, y, 0);
        combined.scale(w, h, 1.0f);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    const QRectF clampedUv = uvRect.normalized().intersected(QRectF(0.0, 0.0, 1.0, 1.0));
    if (!clampedUv.isValid() || clampedUv.width() <= 0.0 || clampedUv.height() <= 0.0) {
        return;
    }

    AtlasSpriteXformPkt pkt;
    pkt.mat.row0 = { finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w() };
    pkt.mat.row1 = { finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w() };
    pkt.mat.row2 = { finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w() };
    pkt.mat.row3 = { finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w() };
    pkt.pSRV     = pSRV;
    pkt.uvRect = {static_cast<float>(clampedUv.left()),
                  static_cast<float>(clampedUv.top()),
                  static_cast<float>(clampedUv.right()),
                  static_cast<float>(clampedUv.bottom())};
    pkt.color = {1.0f, 1.0f, 1.0f, opacity};
    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const ArtifactCore::ImageF32x4_RGBA& image, float opacity, const QRectF& uvRect)
{
    if (!impl_->cmdBuf_ || image.isEmpty() || !impl_->pDevice_) {
        return;
    }

    static const bool profileVideoUpload = [] {
        return qEnvironmentVariableIsSet(
                   "ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") &&
               qEnvironmentVariable(
                   "ARTIFACT_VIDEO_PREVIEW_PROFILE_UPLOAD") !=
                   QStringLiteral("0");
    }();
    static int videoUploadProfileSamples = 0;
    const bool profileThisUpload =
        profileVideoUpload && videoUploadProfileSamples++ < 384;
    QElapsedTimer videoUploadTimer;
    if (profileThisUpload) videoUploadTimer.start();

    impl_->m_textureAccessSequence++;

    const qint64 cacheKey = computeImageContentKey(image);
    const qint64 imageKeyMs = profileThisUpload
        ? videoUploadTimer.nsecsElapsed() / 1000000
        : 0;
    qint64 convertMs = 0;
    qint64 createTextureMs = 0;
    RefCntAutoPtr<ITexture> pTexture;

    auto it = impl_->m_spriteTexCache.find(cacheKey);
    const bool textureCacheHit = it != impl_->m_spriteTexCache.end();
    if (it != impl_->m_spriteTexCache.end()) {
        pTexture = it->second.pTexture;
        it->second.lastUsedAccess = impl_->m_textureAccessSequence;
    } else {
        if (profileThisUpload) videoUploadTimer.restart();
        const ArtifactCore::ImageUploadBuffer upload =
            ArtifactCore::convertImageForUpload(
                image, ArtifactCore::ImageUploadTarget::Rgba8SrgbStraight);
        convertMs = profileThisUpload
            ? videoUploadTimer.nsecsElapsed() / 1000000
            : 0;
        if (!upload.isValid()) {
            return;
        }
        const Uint32 width = static_cast<Uint32>(upload.width);
        const Uint32 height = static_cast<Uint32>(upload.height);

        TextureDesc texDesc;
        texDesc.Type = RESOURCE_DIM_TEX_2D;
        texDesc.Width = static_cast<Uint32>(width);
        texDesc.Height = static_cast<Uint32>(height);
        texDesc.Format = TEX_FORMAT_RGBA8_UNORM_SRGB;
        texDesc.MipLevels = 1;
        texDesc.Usage = USAGE_IMMUTABLE;
        texDesc.BindFlags = BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = CPU_ACCESS_NONE;

        TextureSubResData subData;
        subData.pData = upload.bytes.data();
        subData.Stride = upload.rowStride;
        TextureData initData;
        initData.pSubResources = &subData;
        initData.NumSubresources = 1;

        RefCntAutoPtr<ITexture> newTex;
        if (profileThisUpload) videoUploadTimer.restart();
        impl_->pDevice_->CreateTexture(texDesc, &initData, &newTex);
        createTextureMs = profileThisUpload
            ? videoUploadTimer.nsecsElapsed() / 1000000
            : 0;
        if (!newTex) {
            return;
        }
        impl_->cacheTexture(impl_->m_spriteTexCache, cacheKey, newTex);
        pTexture = newTex;
    }

    auto* pSRV = pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) {
        return;
    }

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float screenW = std::max(viewportCB.screenSize.x, 0.001f);
    const float screenH = std::max(viewportCB.screenSize.y, 0.001f);
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float panX = viewportCB.offset.x;
    const float panY = viewportCB.offset.y;

    QMatrix4x4 finalMat;
    if (impl_->useExternalMatrices_) {
        QMatrix4x4 model = transform;
        model.translate(x, y, 0);
        model.scale(w, h, 1.0f);
        finalMat = impl_->externalProjMatrix_ * impl_->externalViewMatrix_ * model;
    } else {
        QMatrix4x4 combined = transform;
        combined.translate(x, y, 0);
        combined.scale(w, h, 1.0f);
        QMatrix4x4 canvasToNdc;
        canvasToNdc.setToIdentity();
        canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
        canvasToNdc.scale(2.0f / screenW, -2.0f / screenH, 1.0f);
        canvasToNdc.scale(zoom, zoom, 1.0f);
        canvasToNdc.translate(panX / zoom, panY / zoom, 0.0f);
        finalMat = canvasToNdc * combined;
    }

    const QRectF clampedUv = uvRect.normalized().intersected(QRectF(0.0, 0.0, 1.0, 1.0));
    if (!clampedUv.isValid() || clampedUv.width() <= 0.0 || clampedUv.height() <= 0.0) {
        return;
    }

    AtlasSpriteXformPkt pkt;
    pkt.mat.row0 = { finalMat.row(0).x(), finalMat.row(0).y(), finalMat.row(0).z(), finalMat.row(0).w() };
    pkt.mat.row1 = { finalMat.row(1).x(), finalMat.row(1).y(), finalMat.row(1).z(), finalMat.row(1).w() };
    pkt.mat.row2 = { finalMat.row(2).x(), finalMat.row(2).y(), finalMat.row(2).z(), finalMat.row(2).w() };
    pkt.mat.row3 = { finalMat.row(3).x(), finalMat.row(3).y(), finalMat.row(3).z(), finalMat.row(3).w() };
    pkt.pSRV = pSRV;
    pkt.uvRect = {static_cast<float>(clampedUv.left()),
                  static_cast<float>(clampedUv.top()),
                  static_cast<float>(clampedUv.right()),
                  static_cast<float>(clampedUv.bottom())};
    pkt.color = {1.0f, 1.0f, 1.0f, opacity};
    if (profileThisUpload) {
        std::fprintf(stderr,
                     "[VideoPreviewUploadProfile] keyMs=%lld convertMs=%lld "
                     "createTextureMs=%lld frameSize=%dx%d cacheHit=%d\n",
                     static_cast<long long>(imageKeyMs),
                     static_cast<long long>(convertMs),
                     static_cast<long long>(createTextureMs), image.width(),
                     image.height(), textureCacheHit ? 1 : 0);
    }
    impl_->cmdBuf_->append(std::move(pkt));
}

// WP-3: GPU GlyphAtlas based text rendering
void PrimitiveRenderer2D::drawGlyphText(float x, float y, const UniString& text,
                                        const TextStyle& style,
                                        const FloatColor& color,
                                        float opacity)
{
    if (!impl_->pGlyphAtlas_ || text.length() == 0 || !impl_->cmdBuf_) return;

    const QString textString = text.toQString();
    const auto forEachCodePoint = [&textString](auto&& callback) {
        qsizetype index = 0;
        while (index < textString.size()) {
            const QChar first = textString.at(index++);
            uint codePoint = first.unicode();
            if (first.isHighSurrogate() && index < textString.size()) {
                const QChar second = textString.at(index);
                if (second.isLowSurrogate()) {
                    ++index;
                    codePoint = QChar::surrogateToUcs4(first.unicode(),
                                                       second.unicode());
                } else {
                    codePoint = QChar::ReplacementCharacter;
                }
            } else if (first.isLowSurrogate()) {
                codePoint = QChar::ReplacementCharacter;
            }
            callback(static_cast<char32_t>(codePoint));
        }
    };
    // Resolve each unique code point once.  The renderer-lifetime cache keeps
    // font fallback and GlyphKey construction out of the per-present path.
    auto& glyphCodePointScratch = impl_->glyphCodePointScratch_;
    auto& glyphCodePointSlots = impl_->glyphCodePointSlots_;
    if (!impl_->glyphCodePointSlotsInitialized_) {
        glyphCodePointSlots.fill(-1);
        impl_->glyphCodePointSlotsInitialized_ = true;
    }
    for (size_t i = 0; i < impl_->glyphCodePointOccupiedCount_; ++i) {
        glyphCodePointSlots[impl_->glyphCodePointOccupiedSlots_[i]] = -1;
    }
    impl_->glyphCodePointOccupiedCount_ = 0;
    impl_->glyphCodePointIndexSaturated_ = false;
    glyphCodePointScratch.clear();
    forEachCodePoint([&](const char32_t codePoint) {
        bool found = false;
        size_t slot = 0;
        bool hasFreeSlot = false;
        if (!impl_->glyphCodePointIndexSaturated_) {
            constexpr size_t slotMask = Impl::kGlyphCodePointSlotCount - 1;
            const auto mixed = static_cast<std::uint32_t>(codePoint) *
                               2654435761u;
            slot = static_cast<size_t>(mixed) & slotMask;
            while (glyphCodePointSlots[slot] >= 0) {
                const size_t cachedIndex = static_cast<size_t>(
                    glyphCodePointSlots[slot]);
                if (glyphCodePointScratch[cachedIndex] == codePoint) {
                    found = true;
                    break;
                }
                slot = (slot + 1) & slotMask;
            }
            hasFreeSlot = !found;
        } else {
            for (const char32_t cachedCodePoint : glyphCodePointScratch) {
                if (cachedCodePoint == codePoint) {
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            // Populate the renderer-lifetime font cache before retaining any
            // references into it; cache growth may reallocate its storage.
            impl_->resolvedGlyphFont(style, codePoint);
            if (hasFreeSlot) {
                const size_t cacheIndex = glyphCodePointScratch.size();
                glyphCodePointSlots[slot] = static_cast<std::int32_t>(cacheIndex);
                impl_->glyphCodePointOccupiedSlots_[
                    impl_->glyphCodePointOccupiedCount_++] =
                    static_cast<std::uint16_t>(slot);
                if (impl_->glyphCodePointOccupiedCount_ ==
                    Impl::kGlyphCodePointSlotCount) {
                    impl_->glyphCodePointIndexSaturated_ = true;
                }
            }
            glyphCodePointScratch.push_back(codePoint);
        }
    });
    for (const char32_t codePoint : glyphCodePointScratch) {
        const auto& entry = impl_->resolvedGlyphFont(style, codePoint);
        impl_->pGlyphAtlas_->acquire(entry.key, entry.font);
    }
    
    // The fixed-size atlas is an updateable GPU resource.  Never recreate it
    // merely because the editor added a previously unseen glyph.
    if (!impl_->uploadGlyphAtlasIfNeeded()) return;
    
    if (!impl_->pGlyphAtlasTexture_) return;
    auto* pSRV = impl_->pGlyphAtlasTexture_->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float atlasW = static_cast<float>(impl_->pGlyphAtlas_->width());
    const float atlasH = static_cast<float>(impl_->pGlyphAtlas_->height());
    
    float currentX = x;
    forEachCodePoint([&](const char32_t codePoint) {
        const auto& entry = impl_->resolvedGlyphFont(style, codePoint);
        GlyphRect rect = impl_->pGlyphAtlas_->acquire(entry.key, entry.font);
        if (!rect.valid) return;
        
        AtlasSpritePkt pkt;
        pkt.pSRV = pSRV;
        pkt.uvRect = { rect.u0(static_cast<int>(atlasW)), rect.v0(static_cast<int>(atlasH)), 
                       rect.u1(static_cast<int>(atlasW)), rect.v1(static_cast<int>(atlasH)) };
        pkt.color = rect.colorPreserved
                        ? float4{1.0f, 1.0f, 1.0f, -opacity}
                        : float4{color.r(), color.g(), color.b(), opacity};

        // Position & Scale setup
        const float gw = static_cast<float>(rect.width);
        const float gh = static_cast<float>(rect.height);
        const float gx = currentX + rect.bearingX;
        const float gy = y - rect.bearingY;
        
        if (impl_->useExternalMatrices_) {
            // Simplified handling for external matrices (should really use Xform variant)
            pkt.xform.offset = { gx, gy };
            pkt.xform.scale  = { gw, gh };
            pkt.xform.screenSize = viewportCB.screenSize;
        } else {
            // Standard canvas zoom & pan
            pkt.xform.offset = { (gx * zoom) + viewportCB.offset.x, (gy * zoom) + viewportCB.offset.y };
            pkt.xform.scale  = { gw * zoom, gh * zoom };
            pkt.xform.screenSize = viewportCB.screenSize;
        }
        
        impl_->cmdBuf_->append(std::move(pkt));
        currentX += rect.advance;
    });
}

void PrimitiveRenderer2D::drawGlyphTextTransformed(float x, float y, const UniString& text,
                                                    const TextStyle& style,
                                                    const FloatColor& color,
                                                    const QMatrix4x4& transform,
                                                    float opacity)
{
    if (!impl_->pGlyphAtlas_ || text.length() == 0 || !impl_->cmdBuf_) return;

    // Build the packet the GPU path (DiligentImmediateSubmitter::submitGlyphTextTransformed)
    // consumes. It owns the full shaping / atlas acquire / outline loop, so we only need to
    // translate our high-level TextStyle/FloatColor/UniString inputs into its QFont/QString/
    // float4/QRectF payload. (x,y) anchor the paragraph box origin; the box size is taken
    // from the source text length as a generous single-line width estimate so shaping has room.
    GlyphTextXformPkt pkt;
    pkt.text     = text.toQString();
    pkt.font     = QFont(QString::fromStdString(style.fontFamily));
    pkt.font.setPointSizeF(style.fontSize);
    pkt.font.setBold(style.fontWeight == FontWeight::Bold);
    pkt.font.setItalic(style.fontStyle == FontStyle::Italic);
    pkt.color    = { color.r(), color.g(), color.b(), opacity };
    pkt.opacity  = opacity;
    pkt.transform = transform;

    // Paragraph box: origin at (x,y), width sized to the text so the shaper does not wrap.
    // The submitter applies `transform` on top of the shaped glyph positions, so passing
    // canvas-space coordinates here is correct for 3D-projected / rotated text.
    QFontMetricsF fm(pkt.font);
    const qreal boxW = fm.horizontalAdvance(pkt.text) + 4.0;
    const qreal boxH = fm.height() + 2.0;
    pkt.rect = QRectF(static_cast<qreal>(x), static_cast<qreal>(y), boxW, boxH);

    // devicePixelRatio is used by the submitter to convert atlas pixels (rendered at the
    // style's font size) back to device-independent units. Mirror the value used elsewhere.
    pkt.devicePixelRatio = impl_->devicePixelRatio_ > 0.0f ? impl_->devicePixelRatio_ : 1.0f;

    impl_->cmdBuf_->append(std::move(pkt));
}

void PrimitiveRenderer2D::drawGlyphs(std::span<const GlyphItem> glyphs,
                                     const TextStyle& style,
                                     const FloatColor& color,
                                     float opacity)
{
    if (!impl_->pGlyphAtlas_ || glyphs.empty() || !impl_->cmdBuf_) return;

    for (const GlyphItem& glyph : glyphs) {
        const auto& resolved = impl_->resolvedGlyphFont(style, glyph);
        impl_->pGlyphAtlas_->acquire(resolved.key, resolved.font);
    }

    // Pre-laid-out glyph path: callers (text animators, hand-shaped runs) supply GlyphItems
    // whose basePosition/offsetPosition already encode final placement. We acquire each glyph
    // from the atlas and emit an AtlasSpritePkt — the same primitive drawGlyphText() uses —
    // so no extra GPU PSO is needed. This keeps animated text on the fast 2D path.
    if (!impl_->uploadGlyphAtlasIfNeeded()) return;
    if (!impl_->pGlyphAtlasTexture_) return;
    auto* pSRV = impl_->pGlyphAtlasTexture_->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!pSRV) return;

    const auto viewportCB = impl_->viewport_.GetViewportCB();
    const float zoom = std::max(viewportCB.zoom, 0.001f);
    const float atlasW = static_cast<float>(impl_->pGlyphAtlas_->width());
    const float atlasH = static_cast<float>(impl_->pGlyphAtlas_->height());

    for (const GlyphItem& glyph : glyphs) {
        const auto& resolved = impl_->resolvedGlyphFont(style, glyph);

        const GlyphRect rect =
            impl_->pGlyphAtlas_->acquire(resolved.key, resolved.font);
        if (!rect.valid) continue;

        // basePosition (line origin from layout) + offsetPosition (per-glyph animation offset)
        // give the final pen position in canvas space.
        const float penX = static_cast<float>(glyph.basePosition.x() + glyph.offsetPosition.x());
        const float penY = static_cast<float>(glyph.basePosition.y() + glyph.offsetPosition.y());
        const float gx = penX + rect.bearingX;
        const float gy = penY - rect.bearingY;
        const float gw = static_cast<float>(rect.width);
        const float gh = static_cast<float>(rect.height);

        AtlasSpritePkt pkt;
        pkt.pSRV = pSRV;
        pkt.uvRect = { rect.u0(static_cast<int>(atlasW)), rect.v0(static_cast<int>(atlasH)),
                       rect.u1(static_cast<int>(atlasW)), rect.v1(static_cast<int>(atlasH)) };
        // Per-glyph opacity animation folds into alpha; color comes from the run.
        const float a = std::clamp(opacity * static_cast<float>(glyph.offsetOpacity), 0.0f, 1.0f);
        pkt.color = rect.colorPreserved
                        ? float4{1.0f, 1.0f, 1.0f, -a}
                        : float4{color.r(), color.g(), color.b(), a};

        if (impl_->useExternalMatrices_) {
            pkt.xform.offset    = { gx, gy };
            pkt.xform.scale     = { gw, gh };
            pkt.xform.screenSize = viewportCB.screenSize;
        } else {
            pkt.xform.offset    = { (gx * zoom) + viewportCB.offset.x,
                                    (gy * zoom) + viewportCB.offset.y };
            pkt.xform.scale     = { gw * zoom, gh * zoom };
            pkt.xform.screenSize = viewportCB.screenSize;
        }

        impl_->cmdBuf_->append(std::move(pkt));
    }
}

void PrimitiveRenderer2D::drawGlyphsTransformed(
    std::span<const GlyphItem> glyphs,
    const TextStyle& style,
    const FloatColor& color,
    const QMatrix4x4& transform,
    const QPointF& origin,
    float opacity,
    const FloatColor& outlineColor,
    float outlineThickness,
    float blurRadius,
    bool useGlyphColorOverrides,
    bool useTwoPointFiveD,
    float twoPointFiveDCameraDistance,
    bool useTwoPointFiveDDepthOfField,
    float twoPointFiveDFocusDepth,
    float twoPointFiveDFocusRange,
    float twoPointFiveDMaxBlur)
{
    if (!impl_->pGlyphAtlas_ || glyphs.empty() || !impl_->cmdBuf_ ||
        !impl_->pDevice_) {
        return;
    }

    auto& resolvedGlyphs = impl_->glyphSubmissionScratch_;
    resolvedGlyphs.clear();
    for (const GlyphItem& glyph : glyphs) {
        if (QChar::isSpace(glyph.charCode)) {
            continue;
        }

        const auto& resolved = impl_->resolvedGlyphFont(style, glyph);
        const GlyphRect rect =
            impl_->pGlyphAtlas_->acquire(resolved.key, resolved.font);
        if (rect.valid) {
            resolvedGlyphs.push_back({&glyph, rect});
        }
    }
    if (resolvedGlyphs.empty()) {
        return;
    }
    if (useTwoPointFiveD) {
        std::stable_sort(resolvedGlyphs.begin(), resolvedGlyphs.end(),
                         [](const auto& left, const auto& right) {
            return left.item->offsetZ < right.item->offsetZ;
        });
    }

    if (!impl_->uploadGlyphAtlasIfNeeded()) {
        return;
    }

    if (!impl_->pGlyphAtlasTexture_) {
        return;
    }
    ITextureView* atlasView =
        impl_->pGlyphAtlasTexture_->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!atlasView) {
        return;
    }

    const auto viewport = impl_->viewport_.GetViewportCB();
    const float screenWidth = std::max(viewport.screenSize.x, 0.001f);
    const float screenHeight = std::max(viewport.screenSize.y, 0.001f);
    const float zoom = std::max(viewport.zoom, 0.001f);
    const float atlasWidth = static_cast<float>(impl_->pGlyphAtlas_->width());
    const float atlasHeight = static_cast<float>(impl_->pGlyphAtlas_->height());
    const float cameraDistance = std::max(1.0f, twoPointFiveDCameraDistance);

    const auto blendColor = [](const FloatColor& base,
                               const FloatRGBA& overrideColor,
                               float weight) {
        const float t = std::clamp(weight, 0.0f, 1.0f);
        return FloatColor(
            base.r() + (overrideColor.r() - base.r()) * t,
            base.g() + (overrideColor.g() - base.g()) * t,
            base.b() + (overrideColor.b() - base.b()) * t,
            base.a() + (overrideColor.a() - base.a()) * t);
    };

    const auto appendGlyphPacket =
        [&](const GlyphItem& glyph, const GlyphRect& rect,
            const FloatColor& packetColor, float xOffset, float yOffset) {
            const float width = static_cast<float>(rect.width);
            const float height = static_cast<float>(rect.height);
            if (width <= 0.0f || height <= 0.0f) {
                return;
            }

            const float penX = static_cast<float>(
                glyph.basePosition.x() + glyph.offsetPosition.x());
            const float penY = static_cast<float>(
                glyph.basePosition.y() + glyph.offsetPosition.y());
            const float left = static_cast<float>(origin.x()) + penX +
                               rect.bearingX + xOffset;
            const float top = static_cast<float>(origin.y()) + penY -
                              rect.bearingY + yOffset;
            // Per-axis scale. Both equal baseScale * offsetScale for every uniform
            // animation, so this is a no-op unless scaleX/scaleY were authored.
            const float glyphScaleX = std::max(
                0.0001f, glyph.baseScale * glyph.offsetScaleX);
            const float glyphScaleY = std::max(
                0.0001f, glyph.baseScale * glyph.offsetScaleY);
            const float depth = useTwoPointFiveD
                ? std::clamp(glyph.offsetZ, -cameraDistance * 0.95f,
                             cameraDistance * 0.95f)
                : glyph.offsetZ;
            const float perspectiveScale = useTwoPointFiveD
                ? cameraDistance / std::max(1.0f, cameraDistance - depth)
                : 1.0f;

            QMatrix4x4 model = transform;
            if (useTwoPointFiveD) {
                model.translate(static_cast<float>(origin.x()),
                                static_cast<float>(origin.y()), 0.0f);
                model.scale(perspectiveScale, perspectiveScale, 1.0f);
                model.translate(static_cast<float>(-origin.x()),
                                static_cast<float>(-origin.y()), 0.0f);
            }
            model.translate(left, top, depth);
            model.translate(width * 0.5f, height * 0.5f, 0.0f);
            if (std::abs(glyph.offsetSkew) > 0.0001f) {
                QMatrix4x4 skew;
                skew.setToIdentity();
                skew(0, 1) = std::tan(
                    glyph.offsetSkew * std::numbers::pi_v<float> / 180.0f);
                model *= skew;
            }
            model.rotate(glyph.baseRotation + glyph.offsetRotation,
                         0.0f, 0.0f, 1.0f);
            model.scale(glyphScaleX, glyphScaleY, 1.0f);
            model.translate(-width * 0.5f, -height * 0.5f, 0.0f);
            model.scale(width, height, 1.0f);

            QMatrix4x4 finalMatrix;
            if (impl_->useExternalMatrices_) {
                finalMatrix = impl_->externalProjMatrix_ *
                              impl_->externalViewMatrix_ * model;
            } else {
                QMatrix4x4 canvasToNdc;
                canvasToNdc.setToIdentity();
                canvasToNdc.translate(-1.0f, 1.0f, 0.0f);
                canvasToNdc.scale(2.0f / screenWidth,
                                  -2.0f / screenHeight, 1.0f);
                canvasToNdc.scale(zoom, zoom, 1.0f);
                canvasToNdc.translate(viewport.offset.x / zoom,
                                      viewport.offset.y / zoom, 0.0f);
                finalMatrix = canvasToNdc * model;
            }

            const float alpha = std::clamp(
                opacity * glyph.offsetOpacity * packetColor.a(), 0.0f, 1.0f);
            AtlasSpriteXformPkt packet;
            packet.mat.row0 = {finalMatrix.row(0).x(), finalMatrix.row(0).y(),
                               finalMatrix.row(0).z(), finalMatrix.row(0).w()};
            packet.mat.row1 = {finalMatrix.row(1).x(), finalMatrix.row(1).y(),
                               finalMatrix.row(1).z(), finalMatrix.row(1).w()};
            packet.mat.row2 = {finalMatrix.row(2).x(), finalMatrix.row(2).y(),
                               finalMatrix.row(2).z(), finalMatrix.row(2).w()};
            packet.mat.row3 = {finalMatrix.row(3).x(), finalMatrix.row(3).y(),
                               finalMatrix.row(3).z(), finalMatrix.row(3).w()};
            packet.pSRV = atlasView;
            packet.uvRect = {
                rect.u0(static_cast<int>(atlasWidth)),
                rect.v0(static_cast<int>(atlasHeight)),
                rect.u1(static_cast<int>(atlasWidth)),
                rect.v1(static_cast<int>(atlasHeight))};
            packet.color = {packetColor.r(), packetColor.g(), packetColor.b(),
                            alpha};
            impl_->cmdBuf_->append(std::move(packet));
        };

    constexpr float diagonal = 0.7071067811865476f;
    for (const auto& resolved : resolvedGlyphs) {
        const GlyphItem& glyph = *resolved.item;
        FloatColor fill = color;
        if (useGlyphColorOverrides && glyph.hasColorOverride) {
            fill = blendColor(fill, glyph.fillColorOverride,
                              glyph.fillColorOverrideWeight);
        }

        FloatColor stroke = outlineColor;
        if (useGlyphColorOverrides && glyph.hasStrokeOverride) {
            stroke = blendColor(stroke, glyph.strokeColorOverride,
                                glyph.strokeColorOverrideWeight);
        }
        const float strokeWidth = std::max(
            0.0f, outlineThickness + glyph.offsetStrokeWidth);
        if (strokeWidth > 0.01f && stroke.a() > 0.0f) {
            const std::array<QPointF, 8> offsets = {
                QPointF(strokeWidth, 0.0f), QPointF(-strokeWidth, 0.0f),
                QPointF(0.0f, strokeWidth), QPointF(0.0f, -strokeWidth),
                QPointF(strokeWidth * diagonal, strokeWidth * diagonal),
                QPointF(-strokeWidth * diagonal, strokeWidth * diagonal),
                QPointF(strokeWidth * diagonal, -strokeWidth * diagonal),
                QPointF(-strokeWidth * diagonal, -strokeWidth * diagonal)};
            for (const QPointF& offset : offsets) {
                appendGlyphPacket(glyph, resolved.rect, stroke,
                                  static_cast<float>(offset.x()),
                                  static_cast<float>(offset.y()));
            }
        }
        const float depth = useTwoPointFiveD
            ? std::clamp(glyph.offsetZ, -cameraDistance * 0.95f,
                         cameraDistance * 0.95f)
            : glyph.offsetZ;
        const float depthOfFieldBlur =
            useTwoPointFiveD && useTwoPointFiveDDepthOfField
            ? std::min(std::max(0.0f, twoPointFiveDMaxBlur),
                       std::abs(depth - twoPointFiveDFocusDepth) /
                           std::max(1.0f, twoPointFiveDFocusRange) *
                           std::max(0.0f, twoPointFiveDMaxBlur))
            : 0.0f;
        const float resolvedBlur =
            std::max(0.0f, blurRadius + glyph.offsetBlur + depthOfFieldBlur);
        if (resolvedBlur > 0.1f) {
            const float radius = std::min(resolvedBlur, 32.0f);
            FloatColor tapColor(fill.r(), fill.g(), fill.b(),
                                fill.a() / 9.0f);
            const std::array<QPointF, 9> blurOffsets = {
                QPointF(0.0f, 0.0f), QPointF(radius, 0.0f),
                QPointF(-radius, 0.0f), QPointF(0.0f, radius),
                QPointF(0.0f, -radius),
                QPointF(radius * diagonal, radius * diagonal),
                QPointF(-radius * diagonal, radius * diagonal),
                QPointF(radius * diagonal, -radius * diagonal),
                QPointF(-radius * diagonal, -radius * diagonal)};
            for (const QPointF& offset : blurOffsets) {
                appendGlyphPacket(glyph, resolved.rect, tapColor,
                                  static_cast<float>(offset.x()),
                                  static_cast<float>(offset.y()));
            }
        } else {
            appendGlyphPacket(glyph, resolved.rect, fill, 0.0f, 0.0f);
        }
    }
}

QString PrimitiveRenderer2D::glyphAtlasDebugState() const
{
    if (!impl_->pGlyphAtlas_) {
        return QStringLiteral("<no atlas>");
    }
    return impl_->pGlyphAtlas_->debugState();
}

} // namespace Artifact

namespace Artifact::Grid {

GridRenderer::GridRenderer(Artifact::PrimitiveRenderer2D* renderer)
    : renderer_(renderer) {}

void GridRenderer::setRenderer(Artifact::PrimitiveRenderer2D* renderer)
{
    renderer_ = renderer;
}

Artifact::PrimitiveRenderer2D* GridRenderer::renderer() const
{
    return renderer_;
}

void GridRenderer::draw(const GridSystem& grid,
                        const GridSystem::GridLines& lines)
{
    if (!renderer_) return;

    const auto& settings = grid.settings();
    const auto drawVertical = [&](const std::vector<float>& positions,
                                  const ArtifactCore::FloatColor& color,
                                  const GridLineStyleDef& style) {
        for (const float x : positions) {
            const auto& rect = grid.viewTransform().visibleCanvasRect;
            renderer_->drawThickLineLocal(
                {x, static_cast<float>(rect.top())},
                {x, static_cast<float>(rect.bottom())},
                std::max(0.0f, style.thickness), color);
        }
    };
    const auto drawHorizontal = [&](const std::vector<float>& positions,
                                    const ArtifactCore::FloatColor& color,
                                    const GridLineStyleDef& style) {
        for (const float y : positions) {
            const auto& rect = grid.viewTransform().visibleCanvasRect;
            renderer_->drawThickLineLocal(
                {static_cast<float>(rect.left()), y},
                {static_cast<float>(rect.right()), y},
                std::max(0.0f, style.thickness), color);
        }
    };

    if (settings.showMinor) {
        drawVertical(lines.minorVerticals, settings.minorColor, settings.minorStyle);
        drawHorizontal(lines.minorHorizontals, settings.minorColor, settings.minorStyle);
    }
    if (settings.showMajor) {
        drawVertical(lines.majorVerticals, settings.majorColor, settings.majorStyle);
        drawHorizontal(lines.majorHorizontals, settings.majorColor, settings.majorStyle);
    }
    if (settings.showAxis && lines.axisLines.size() >= 2) {
        const auto& rect = grid.viewTransform().visibleCanvasRect;
        renderer_->drawThickLineLocal(
            {lines.axisLines[0], static_cast<float>(rect.top())},
            {lines.axisLines[0], static_cast<float>(rect.bottom())},
            std::max(0.0f, settings.axisStyle.thickness), settings.axisColor);
        renderer_->drawThickLineLocal(
            {static_cast<float>(rect.left()), lines.axisLines[1]},
            {static_cast<float>(rect.right()), lines.axisLines[1]},
            std::max(0.0f, settings.axisStyle.thickness), settings.axisColor);
    }
    if (settings.showNumbers) drawLabels(grid, lines);
}

void GridRenderer::drawLabels(
    const GridSystem& grid,
    const GridSystem::GridLines& lines)
{
    if (!renderer_ || !grid.settings().showNumbers) return;
    const auto& settings = grid.settings();
    const auto& rect = grid.viewTransform().visibleCanvasRect;
    const QFont font(QStringLiteral("Sans Serif"), 9);
    const ArtifactCore::FloatColor color = settings.majorColor;
    constexpr float kLabelWidth = 72.0f;
    constexpr float kLabelHeight = 18.0f;

    for (const float x : lines.majorVerticals) {
        renderer_->drawText(QRectF(x + 3.0, rect.top() + 3.0,
                                   kLabelWidth, kLabelHeight),
                            QString::number(x, 'g', 6), font, color,
                            Qt::AlignLeft | Qt::AlignTop, 1.0f,
                            ArtifactCore::FloatColor(0.0f, 0.0f, 0.0f, 0.8f), 1.0f);
    }
    for (const float y : lines.majorHorizontals) {
        renderer_->drawText(QRectF(rect.left() + 3.0, y + 3.0,
                                   kLabelWidth, kLabelHeight),
                            QString::number(y, 'g', 6), font, color,
                            Qt::AlignLeft | Qt::AlignTop, 1.0f,
                            ArtifactCore::FloatColor(0.0f, 0.0f, 0.0f, 0.8f), 1.0f);
    }
}

} // namespace Artifact::Grid
