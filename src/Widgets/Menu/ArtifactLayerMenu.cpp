module;
#include <utility>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QFile>
#include <QInputDialog>
#include <QList>
#include <QKeySequence>
#include <QDialog>
#include <QLineEdit>
#include <QMenu>
#include <QDockWidget>
#include <QWidget>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <QMatrix4x4>
#include <QMessageBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <functional>
#include <memory>
#include <atomic>
#include <QPair>
#include <QStatusBar>
#include <QThread>
#include <QUrl>
#include <QtSVG/QSvgRenderer>
#include <QTimer>
#include <QThreadPool>
#include <QRunnable>
#include <QSet>
#include <QPointF>
#include <QRectF>
#include <QUuid>
#include <QVariant>
#include <cmath>
#include <numbers>
#include <wobjectimpl.h>

#include "../../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
module Artifact.Menu.Layer;
import File.TypeDetector;
import Memory.SharedPtr;
import Translation.Manager;

import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Service.Project;
import Artifact.Service.ActiveContext;
import Utils.Path;
import Utils.Id;
import Utils.String.UniString;
import MeshImporter;
import Artifact.Application.Manager;
import Artifact.Tool.Manager;
import Artifact.Layers.Selection.Manager;
import Artifact.Layer.InitParams;
import Artifact.Layer.Abstract;
import Artifact.Layers.Abstract._2D;
import Artifact.Layer.Factory;
import Artifact.Layer.Composition;
import Artifact.Layer.ParametricComposition;
import Composition.ParametricComposition;
import Artifact.Layer.Shape;
import Artifact.Layer.Video;
import Artifact.Layer.Text;
import Artifact.Layer.Audio;
import Artifact.Layer.Camera;
import Math.Vec;
import Artifact.Layer.Light;
import Artifact.Layers.Model3D;
import Artifact.Layer.Particle;
import Artifact.Layer.Paint;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Procedural3D;
import Artifact.Layer.ParametricComposition;
import Artifact.Layer.Switch;
import Artifact.Layer.Svg;
import Artifact.Widgets.CompositionLayerUndoCommands;
import Artifact.Widgets.CompositionEditUndoCommands;
import Layer.Blend;
import Color.Float;
import Artifact.Project.Manager;
import Artifact.Project.PresetManager;
import Artifact.Mask.LayerMask;
import Artifact.Mask.Path;
import Artifact.Animation.LayerEffectEnvelope;
import Artifact.Widgets.ProjectManagerWidget;
import Artifact.Widgets.ArtifactPropertyWidget;
import Artifact.Widgets.QuickLayerCreationDialog;
import Artifact.Composition.Abstract;
import Artifact.Menu.LayerTransformFieldUndoCommands;
import Artifact.Widgets.PrecomposeDialog;
import Artifact.Widgets.CreatePlaneLayerDialog;
import Artifact.Widgets.QuickLayerCreationDialog;
import Artifact.Widgets.CreateCameraLayerDialog;
import Artifact.Widgets.CreateLightLayerDialog;
import Artifact.Widgets.AppDialogs;
import Artifact.Tool.CameraTracker;
import Tracking.MotionTracker;
import Geometry.LayerAlignment;
import Undo.UndoManager;
import Artifact.Service.Playback;
import ArtifactCore.Control.External;
import UI.ShortcutBindings;
import Time.Rational;
import Frame.Position;
import Frame.Range;
import ImageProcessing.ProceduralTexture;
import Container.Debug;
import Artifact.Project.Items;
import Artifact.Composition.InitParams;

namespace Artifact {
using namespace ArtifactCore;

namespace {

bool applyLayerMenuUndoCommand(std::unique_ptr<UndoCommand> command)
{
    if (!command) {
        return false;
    }
    if (auto* manager = UndoManager::instance()) {
        return manager->push(std::move(command));
    }
    command->redo();
    return command->lastOperationSucceeded();
}

// QAction does not expose QWidget accessibility properties. Keep its visible
// label as the accessible action name and provide a standard Qt status hint
// for the longer operation description. This is intentionally applied when
// the menu opens so dynamically populated submenus follow the same contract.
void synchronizeLayerMenuActionHints(QMenu* menu)
{
    if (!menu) {
        return;
    }

    for (QAction* action : menu->actions()) {
        if (!action || action->isSeparator()) {
            continue;
        }

        if (action->statusTip().isEmpty()) {
            const QString hint = action->toolTip().isEmpty()
                                     ? action->text().remove(QLatin1Char('&'))
                                     : action->toolTip();
            action->setStatusTip(hint);
        }

        synchronizeLayerMenuActionHints(action->menu());
    }
}

class SetLayerEffectEnvelopeCommand final : public UndoCommand {
public:
    SetLayerEffectEnvelopeCommand(ArtifactAbstractLayerPtr layer,
                                  LayerEffectEnvelope before,
                                  LayerEffectEnvelope after)
        : layer_(std::move(layer)), before_(before), after_(after) {}

    void undo() override { lastOperationSucceeded_ = apply(before_); }

    void redo() override { lastOperationSucceeded_ = apply(after_); }

    bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

    QString label() const override { return QStringLiteral("Set Layer Envelope"); }

private:
    bool apply(const LayerEffectEnvelope& envelope) {
        const auto layer = layer_.lock();
        if (!layer) {
            return false;
        }
        layer->setEffectEnvelope(envelope);
        const auto& actual = layer->effectEnvelope();
        if (actual.enabled != envelope.enabled || actual.entry != envelope.entry ||
            actual.exit != envelope.exit || actual.timing != envelope.timing ||
            actual.curve != envelope.curve ||
            actual.durationFrames != envelope.durationFrames ||
            std::abs(actual.effectStart - envelope.effectStart) > 0.000001f ||
            std::abs(actual.effectEnd - envelope.effectEnd) > 0.000001f) {
            return false;
        }
        layer->changed();
        if (auto* manager = UndoManager::instance()) {
            manager->notifyAnythingChanged();
        }
        return true;
    }
    ArtifactAbstractLayerWeak layer_;
    LayerEffectEnvelope before_;
    LayerEffectEnvelope after_;
    bool lastOperationSucceeded_ = true;
};

LayerMask quickLayerMask(const QuickLayerCreationOptions& options) {
    MaskPath path;
    constexpr float kEllipseHandle = 0.55228475f;
    const float width = static_cast<float>(options.solidParams.width());
    const float height = static_cast<float>(options.solidParams.height());
    const QPointF center(width * 0.5f, height * 0.5f);

    if (options.maskShape == QuickLayerMaskShape::Ellipse) {
        const float rx = width * 0.5f;
        const float ry = height * 0.5f;
        const QPointF points[] = {
            {center.x() + rx, center.y()}, {center.x(), center.y() + ry},
            {center.x() - rx, center.y()}, {center.x(), center.y() - ry}};
        const QPointF tangents[] = {
            {0.0, kEllipseHandle * ry}, {-kEllipseHandle * rx, 0.0},
            {0.0, -kEllipseHandle * ry}, {kEllipseHandle * rx, 0.0}};
        for (int i = 0; i < 4; ++i) {
            MaskVertex vertex;
            vertex.position = points[i];
            vertex.inTangent = -tangents[i];
            vertex.outTangent = tangents[i];
            path.addVertex(vertex);
        }
    } else {
        const QPointF corners[] = {{0.0, 0.0}, {width, 0.0},
                                   {width, height}, {0.0, height}};
        for (const QPointF& corner : corners) {
            path.addVertex({corner, {}, {}});
        }
    }
    path.setClosed(true);
    path.setFeather({options.maskFeather});

    LayerMask mask;
    mask.addMaskPath(path);
    return mask;
}

enum class LayerCreationDurationMode {
    Default,
    ToCompEnd,
    WorkArea,
    MatchSelected,
    SourceDuration,
    CustomFrames,
    Infinite
};

LayerCreationPlacementMode& layerCreationPlacementMode()
{
    static LayerCreationPlacementMode mode = LayerCreationPlacementMode::CompositionStart;
    return mode;
}

bool placeAtCurrentFrameRequested()
{
    const bool preferPlayhead =
        layerCreationPlacementMode() == LayerCreationPlacementMode::Playhead;
    const bool altPressed = (QApplication::keyboardModifiers() & Qt::AltModifier) != 0;
    return preferPlayhead ^ altPressed;
}

bool placeAtCurrentFrameRequested(const LayerCreationPlacementMode mode)
{
    return mode == LayerCreationPlacementMode::Playhead;
}

bool startHiddenRequested()
{
    if (auto* service = ArtifactProjectService::instance()) {
        return service->defaultNewLayerHidden();
    }
    return false;
}

ArtifactPropertyWidget* activePropertyWidget(QWidget* root)
{
    if (!root) {
        return nullptr;
    }

    const auto widgets = root->findChildren<ArtifactPropertyWidget*>();
    for (auto* widget : widgets) {
        if (widget && widget->isVisible() && widget->hasActiveExpressionTarget()) {
            return widget;
        }
    }
    return nullptr;
}

QDockWidget* findDockByTitle(QWidget* window, const QString& title)
{
    if (!window) {
        return nullptr;
    }
    const auto docks = window->findChildren<QDockWidget*>();
    for (QDockWidget* dock : docks) {
        if (dock && dock->windowTitle() == title) {
            return dock;
        }
    }
    return nullptr;
}

void setDockVisible(QWidget* window, const QString& title, bool visible)
{
    auto* dock = findDockByTitle(window, title);
    if (!dock) {
        return;
    }
    dock->setVisible(visible);
    if (visible) {
        dock->raise();
    }
}

void activateDock(QWidget* window, const QString& title)
{
    auto* dock = findDockByTitle(window, title);
    if (!dock) {
        return;
    }
    dock->setVisible(true);
    dock->raise();
    dock->activateWindow();
}

QSet<QString> currentLayerNames()
{
    QSet<QString> names;
    if (auto* service = ArtifactProjectService::instance()) {
        if (auto comp = service->currentComposition().lock()) {
            for (const auto& layer : comp->allLayer()) {
                if (!layer) {
                    continue;
                }
                const QString name = layer->layerName().trimmed();
                if (!name.isEmpty()) {
                    names.insert(name);
                }
            }
        }
    }
    return names;
}

QString makeUniqueSequentialName(QString baseName, const QSet<QString>& occupied)
{
    baseName = baseName.trimmed();
    if (baseName.isEmpty()) {
        baseName = QStringLiteral("Layer 1");
    }
    if (!occupied.contains(baseName)) {
        return baseName;
    }

    QString prefix = baseName;
    int startNumber = 2;
    int end = baseName.size();
    while (end > 0 && baseName.at(end - 1).isDigit()) {
        --end;
    }
    if (end < baseName.size()) {
        int start = end;
        while (start > 0 && baseName.at(start - 1).isSpace()) {
            --start;
        }
        bool ok = false;
        const int current = baseName.mid(end).toInt(&ok);
        if (ok) {
            prefix = baseName.left(start);
            startNumber = current + 1;
        }
    }
    if (prefix == baseName && !prefix.endsWith(QLatin1Char(' '))) {
        prefix += QLatin1Char(' ');
    }
    for (int index = startNumber; index < 10000; ++index) {
        const QString candidate = prefix + QString::number(index);
        if (!occupied.contains(candidate)) {
            return candidate;
        }
    }
    return baseName;
}

QString uniqueLayerName(const QString& baseName)
{
    return makeUniqueSequentialName(baseName, currentLayerNames());
}

ArtifactAbstractLayerPtr addDebugSolidBlendLayer(
    const CompositionID& compositionId, const QString& name, const QSize& size,
    const FloatColor& color, const LAYER_BLEND_TYPE blendMode, const float opacity)
{
    auto& manager = ArtifactProjectManager::getInstance();
    ArtifactSolidLayerInitParams params(name);
    params.setWidth(std::max(1, size.width()));
    params.setHeight(std::max(1, size.height()));
    params.setColor(color);
    auto result = manager.addLayerToComposition(
        compositionId, static_cast<ArtifactLayerInitParams&>(params));
    if (!result.success || !result.layer) {
        return {};
    }
    result.layer->setBlendMode(blendMode);
    result.layer->setOpacity(std::clamp(opacity, 0.0f, 1.0f));
    return result.layer;
}

ArtifactAbstractLayerPtr addDebugBindlessPlaneLayer(
    const CompositionID& compositionId, const QString& name, const QSize& size,
    const FloatColor& startColor, const FloatColor& endColor,
    const float opacity)
{
    auto& manager = ArtifactProjectManager::getInstance();
    ArtifactSolidLayerInitParams params(name);
    params.setWidth(std::max(1, size.width()));
    params.setHeight(std::max(1, size.height()));
    params.setFillType(ArtifactSolidFillType::LinearGradient);
    params.setGradientStartColor(startColor);
    params.setGradientEndColor(endColor);
    params.setGradientAngleDegrees(35.0f);
    auto result = manager.addLayerToComposition(
        compositionId, static_cast<ArtifactLayerInitParams&>(params));
    if (!result.success || !result.layer) {
        return {};
    }
    result.layer->setLayerName(name);
    result.layer->setOpacity(std::clamp(opacity, 0.0f, 1.0f));
    return result.layer;
}

struct RadialTransformSnapshot {
    ArtifactAbstractLayerWeak layer;
    float beforeX = 0.0f;
    float beforeY = 0.0f;
    float beforeScaleX = 1.0f;
    float beforeScaleY = 1.0f;
    float afterX = 0.0f;
    float afterY = 0.0f;
    float afterScaleX = 1.0f;
    float afterScaleY = 1.0f;
};

class RadialTransformLayersCommand final : public UndoCommand {
public:
    RadialTransformLayersCommand(
        const RationalTime& time, std::vector<RadialTransformSnapshot> snapshots)
        : time_(time), snapshots_(std::move(snapshots))
    {
    }

    void undo() override { lastOperationSucceeded_ = apply(true); }

    void redo() override
    {
        lastOperationSucceeded_ = apply(false);
    }

    bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

    QString label() const override
    {
        return QStringLiteral("Radial Transform Layers");
    }

private:
    bool apply(const bool before)
    {
        bool succeeded = true;
        for (const auto& snapshot : snapshots_) {
            const auto layer = snapshot.layer.lock();
            if (!layer) {
                succeeded = false;
                continue;
            }
            auto& transform = layer->transform3D();
            transform.setPosition(
                time_,
                before ? snapshot.beforeX : snapshot.afterX,
                before ? snapshot.beforeY : snapshot.afterY);
            transform.setScale(
                time_,
                before ? snapshot.beforeScaleX : snapshot.afterScaleX,
                before ? snapshot.beforeScaleY : snapshot.afterScaleY);
            layer->changed();
        }
        if (auto* manager = UndoManager::instance()) {
            manager->notifyAnythingChanged();
        }
        return succeeded;
    }

    RationalTime time_;
    std::vector<RadialTransformSnapshot> snapshots_;
    bool lastOperationSucceeded_ = true;
};

void restoreAlignmentSnapshotState(
    const ArtifactCompositionPtr& composition,
    const std::vector<AlignLayerSnapshot>& snapshots)
{
    if (!composition) {
        return;
    }
    const RationalTime time(0, 30000);
    for (const auto& snapshot : snapshots) {
        const auto layer = composition->layerById(
            ArtifactCore::LayerID(snapshot.layerId));
        if (!layer) {
            continue;
        }
        auto& transform = layer->transform3D();
        transform.setPosition(time, snapshot.beforeX, snapshot.beforeY);
        transform.setScale(time, snapshot.beforeScaleX, snapshot.beforeScaleY);
        layer->changed();
    }
    if (auto* manager = UndoManager::instance()) {
        manager->notifyAnythingChanged();
    }
}

class AddLayerMaskCommand final : public UndoCommand {
public:
    AddLayerMaskCommand(ArtifactCore::SharedPtr<ArtifactAbstractLayer> layer,
                        LayerMask mask, int index)
        : layer_(std::move(layer)), mask_(std::move(mask)), index_(index) {}

    void undo() override { lastOperationSucceeded_ = undoApply(); }

    void redo() override { lastOperationSucceeded_ = redoApply(); }

    bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

    QString label() const override {
        return QStringLiteral("Create Text Mask");
    }

private:
    bool undoApply() {
        if (!layer_ || index_ < 0 || index_ >= layer_->maskCount()) {
            return false;
        }
        layer_->removeMask(index_);
        if (layer_->maskCount() == index_) {
            layer_->setDirty(LayerDirtyFlag::Mask);
            layer_->changed();
            return true;
        }
        return false;
    }

    bool redoApply() {
        if (!layer_) {
            return false;
        }
        layer_->addMask(mask_);
        if (layer_->maskCount() != index_ + 1) {
            return false;
        }
        layer_->setDirty(LayerDirtyFlag::Mask);
        layer_->changed();
        return true;
    }

    ArtifactCore::SharedPtr<ArtifactAbstractLayer> layer_;
    LayerMask mask_;
    int index_ = 0;
    bool lastOperationSucceeded_ = true;
};

class SetParametricDefinitionCommand final : public UndoCommand {
public:
    SetParametricDefinitionCommand(
        ArtifactAbstractLayerWeak layer,
        ArtifactCore::SharedPtr<const ParametricCompositionDefinition> before,
        ArtifactCore::SharedPtr<const ParametricCompositionDefinition> after,
        QString label)
        : layer_(std::move(layer)),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(label))
    {
    }

    void undo() override { lastOperationSucceeded_ = apply(before_); }

    void redo() override
    {
        lastOperationSucceeded_ = apply(after_);
    }

    bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }

    QString label() const override
    {
        return label_;
    }

private:
    bool apply(const ArtifactCore::SharedPtr<const ParametricCompositionDefinition>& definition)
    {
        const auto layer = ArtifactCore::dynamicPointerCast<ArtifactParametricCompositionLayer>(
            layer_.lock());
        if (!layer) {
            return false;
        }
        layer->setDefinition(definition);
        const auto actual = layer->definition();
        if (static_cast<bool>(actual) != static_cast<bool>(definition) ||
            (actual && definition &&
             actual->definitionId() != definition->definitionId())) {
            return false;
        }
        if (auto* manager = UndoManager::instance()) {
            manager->notifyAnythingChanged();
        }
        return true;
    }

    ArtifactAbstractLayerWeak layer_;
    ArtifactCore::SharedPtr<const ParametricCompositionDefinition> before_;
    ArtifactCore::SharedPtr<const ParametricCompositionDefinition> after_;
    QString label_;
    bool lastOperationSucceeded_ = true;
};

QStringList transformFieldBlendModeChoices()
{
    return {
        QStringLiteral("normal"),
        QStringLiteral("additive"),
        QStringLiteral("multiply"),
        QStringLiteral("screen"),
    };
}

QString transformFieldBlendModeLabel(const QString& blendMode)
{
    const QString normalized = blendMode.trimmed().toLower();
    if (normalized == QStringLiteral("additive")) {
        return QStringLiteral("Additive");
    }
    if (normalized == QStringLiteral("multiply")) {
        return QStringLiteral("Multiply");
    }
    if (normalized == QStringLiteral("screen")) {
        return QStringLiteral("Screen");
    }
    return QStringLiteral("Normal");
}

QString transformFieldStrengthLabel(qreal strength)
{
    return QStringLiteral("x%1").arg(QString::number(strength, 'f', 1));
}

void clearLiveFieldListActions(QMenu* menu, QVector<QAction*>& actions)
{
    if (!menu) {
        actions.clear();
        return;
    }
    for (auto* action : actions) {
        if (!action) {
            continue;
        }
        menu->removeAction(action);
        delete action;
    }
    actions.clear();
}

std::optional<CompositionTransformField> chooseTransformField(
    QWidget* parent, const ArtifactCompositionPtr& composition,
    const QString& title)
{
    if (!composition) {
        return std::nullopt;
    }
    const auto fields = composition->transformFields();
    if (fields.isEmpty()) {
        QMessageBox::information(
            parent, title, TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_live_field"), QStringLiteral("このコンポジションにライブFieldはありません。")));
        return std::nullopt;
    }

    QStringList choices;
    choices.reserve(fields.size());
    const QString activeFieldId = composition->activeTransformFieldId();
    int activeIndex = -1;
    for (const auto& field : fields) {
        const QString displayName = field.displayName.trimmed().isEmpty()
                                        ? QStringLiteral("Radial Transform Field")
                                        : field.displayName.trimmed();
        const QString shapeLabel = field.shape == QStringLiteral("box")
                                       ? QStringLiteral("box")
                                       : field.shape == QStringLiteral("linear")
                                             ? QStringLiteral("linear")
                                             : QStringLiteral("radial");
        const QString state = QStringLiteral("%1 / %2 / %3 / %4")
                                  .arg(field.enabled ? TranslationManager::instance().tr(QStringLiteral("menu.layer.enabled"), QStringLiteral("有効"))
                                                     : TranslationManager::instance().tr(QStringLiteral("menu.layer.disabled"), QStringLiteral("無効")),
                                       field.fieldId == activeFieldId
                                           ? QStringLiteral("active")
                                           : QStringLiteral("inactive"),
                                       shapeLabel,
                                       QStringLiteral("%1 %2%3")
                                           .arg(transformFieldBlendModeLabel(field.blendMode),
                                                transformFieldStrengthLabel(field.strength),
                                                field.invert ? QStringLiteral(" inv")
                                                             : QString()));
        if (activeIndex < 0 && field.fieldId == activeFieldId) {
            activeIndex = choices.size();
        }
        choices.append(QStringLiteral("%1. %2 — %3")
                           .arg(QString::number(choices.size() + 1), displayName,
                                state));
    }
    bool accepted = false;
    const int initialIndex =
        activeIndex >= 0 ? activeIndex : 0;
    const int maxIndex = fields.isEmpty() ? 0 : fields.size() - 1;
    const QString choice = QInputDialog::getItem(
        parent, title, QStringLiteral("Field"), choices,
        std::clamp(initialIndex, 0, maxIndex), false,
        &accepted);
    if (!accepted) {
        return std::nullopt;
    }
    const int index = choices.indexOf(choice);
    if (index < 0 || index >= fields.size()) {
        return std::nullopt;
    }
    return fields.at(index);
}

std::optional<CompositionTransformField> activeOrChosenTransformField(
    QWidget* parent, const ArtifactCompositionPtr& composition,
    const QString& title)
{
    if (!composition) {
        return std::nullopt;
    }
    const QString activeFieldId = composition->activeTransformFieldId().trimmed();
    if (!activeFieldId.isEmpty()) {
        for (const auto& field : composition->transformFields()) {
            if (field.fieldId == activeFieldId) {
                return field;
            }
        }
    }
    return chooseTransformField(parent, composition, title);
}

std::optional<QPair<QVector<CompositionTransformField>, int>>
reorderedTransformFieldsForMove(const ArtifactCompositionPtr& composition,
                               const QString& fieldId, int direction)
{
    if (!composition || fieldId.isEmpty() || direction == 0) {
        return std::nullopt;
    }

    auto fields = composition->transformFields();
    const int index = std::find_if(
        fields.begin(), fields.end(),
        [&fieldId](const CompositionTransformField& field) {
            return field.fieldId == fieldId;
        }) - fields.begin();
    if (index < 0 || index >= fields.size()) {
        return std::nullopt;
    }

    const int targetIndex = index + direction;
    if (targetIndex < 0 || targetIndex >= fields.size()) {
        return std::nullopt;
    }

    std::swap(fields[index], fields[targetIndex]);
    return QPair<QVector<CompositionTransformField>, int>{std::move(fields), targetIndex};
}

ArtifactCore::SharedPtr<ArtifactParametricCompositionLayer> currentSelectedParametricLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return {};
    }
    auto composition = service->currentComposition().lock();
    if (!composition) {
        return {};
    }
    auto* selection = ArtifactLayerSelectionManager::instance();
    if (!selection) {
        return {};
    }
    return ArtifactCore::dynamicPointerCast<ArtifactParametricCompositionLayer>(
        selection->currentLayer());
}

} // namespace

W_OBJECT_IMPL(ArtifactLayerMenu)

class ArtifactLayerMenu::Impl {
public:
    Impl(ArtifactLayerMenu* menu);
    ~Impl() = default;

    ArtifactLayerMenu* menu_ = nullptr;
    QWidget* mainWindow_ = nullptr;
    ArtifactCore::LayerID selectedLayerId_;
    std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

    QMenu* createMenu = nullptr;
    QMenu* create2DMenu = nullptr;
    QMenu* createUtilityMenu = nullptr;
    QMenu* createParticleMenu = nullptr;
    QMenu* createAudioMenu = nullptr;
    QMenu* createShapeMenu = nullptr;
    QMenu* createLineMenu = nullptr;
    QMenu* create3DMenu = nullptr;
    QMenu* createPlacementMenu = nullptr;
    QMenu* switchMenu = nullptr;
    QMenu* selectMenu = nullptr;
    QMenu* proxyMenu = nullptr;
    QMenu* maskMenu = nullptr;
    QMenu* debugMenu = nullptr;
    QActionGroup* proxyQualityGroup = nullptr;

    QAction* createSolidAction = nullptr;
    QAction* createRigAction = nullptr;
    QAction* createQuickLayerAction = nullptr;
    QAction* createNullAction = nullptr;
    QAction* createConstructionAction = nullptr;
    QAction* createAdjustAction = nullptr;
    QAction* createTextAction = nullptr;
    QAction* createParticleAction = nullptr;
    QAction* createMpmSandAction = nullptr;
    QAction* createParticle3DAction = nullptr;
    QAction* createPaintAction = nullptr;
    QAction* createFormParticleAction = nullptr;
    QAction* createTerrainAction = nullptr;
    QAction* createPathTubeAction = nullptr;
    QAction* createTextExtrudeAction = nullptr;
    QAction* createCameraAction = nullptr;
    QAction* createLightAction = nullptr;
    QAction* createAudioAction = nullptr;
    QAction* createSpatialAudioAction = nullptr;
    QAction* createSvgAction = nullptr;
    QAction* createGaussianSplatAction = nullptr;
    QAction* createModel3DAction = nullptr;
    QAction* createPlane3DAction = nullptr;
    QAction* exportModel3DUsdAction = nullptr;
    QAction* createBox3DAction = nullptr;
    QAction* createSphere3DAction = nullptr;
    QAction* createCylinder3DAction = nullptr;
    QAction* createCone3DAction = nullptr;
    QAction* createTorus3DAction = nullptr;
    QAction* createCapsule3DAction = nullptr;
    QAction* createPyramid3DAction = nullptr;
    QAction* placementAtCompStartAction = nullptr;
    QAction* placementAtPlayheadAction = nullptr;
    QAction* startHiddenAction = nullptr;
    QAction* cycleLayerForwardAction = nullptr;
    QAction* cycleLayerReverseAction = nullptr;
    QAction* cycleShapeForwardAction = nullptr;
    QAction* cycleShapeReverseAction = nullptr;
    QAction* createShapeRectAction = nullptr;
    QAction* createShapeSquareAction = nullptr;
    QAction* createShapePolygonAction = nullptr;
    QAction* createShapeTriangleAction = nullptr;
    QAction* createShapeEllipseAction = nullptr;
    QAction* createShapeStarAction = nullptr;
    QAction* createShapeBlockArrowAction = nullptr;
    QAction* createShapeHeartAction = nullptr;
    QAction* createShapeDiamondAction = nullptr;
    QAction* createShapeGearAction = nullptr;
    QAction* createShapeCrossAction = nullptr;
    QAction* createShapeLineAction = nullptr;
    QAction* createShapeDashedLineAction = nullptr;
    QAction* createShapeBezierCurveAction = nullptr;
    QAction* createShapeArcAction = nullptr;
    QAction* createShapeArrowAction = nullptr;
    QAction* createShapeDoubleArrowAction = nullptr;
    QAction* trackCameraAction = nullptr;
    QAction* createMotionTrackerAction = nullptr;

    QAction* duplicateLayerAction = nullptr;
    QAction* renameLayerAction = nullptr;
    QAction* deleteLayerAction = nullptr;

    QAction* toggleVisibleAction = nullptr;
    QAction* toggleLockAction = nullptr;
    QAction* toggleSoloAction = nullptr;
    QAction* toggleShyAction = nullptr;
    QAction* soloOnlyAction = nullptr;
    QMenu* cacheMenu = nullptr;
    QAction* cacheDefaultAction = nullptr;
    QAction* cacheEnabledAction = nullptr;
    QAction* cacheDisabledAction = nullptr;
    QAction* proxyNoneAction = nullptr;
    QAction* proxyQuarterAction = nullptr;
    QAction* proxyEighthAction = nullptr;
    QAction* proxyHalfAction = nullptr;
    QAction* proxyFullAction = nullptr;
    QAction* generateProxyAction = nullptr;
    QAction* revealProxyAction = nullptr;
    QAction* clearProxyAction = nullptr;
    QAction* generateSelectedProxyAction = nullptr;
    QAction* clearSelectedProxyAction = nullptr;
    QAction* newMaskAction = nullptr;
    QAction* saveMaskPresetAction = nullptr;
    QAction* loadMaskPresetAction = nullptr;
    QAction* createMaskFromTextAction = nullptr;
    QAction* convertShapeToMaskAction = nullptr;
    QAction* linkShapeToMaskAction = nullptr;
    QAction* convertMaskToShapeAction = nullptr;
    QAction* convertLineToBezierPathAction = nullptr;
    QAction* restoreBezierPathToLineAction = nullptr;
    QAction* importSvgIntoShapeAction = nullptr;
    QAction* createShapesFromVectorAction = nullptr;

    QAction* selectParentAction = nullptr;
    QAction* clearParentAction = nullptr;
    QAction* openInspectorAction = nullptr;
    QAction* openPropertiesAction = nullptr;
    QAction* applyLipSyncAction = nullptr;

    QAction* addDebugBlendLayersAction = nullptr;
    QAction* addDebugBindlessPlanesAction = nullptr;
    QAction* addDebugBillboardLayerAction = nullptr;
    QAction* addDebugParticleLayerAction = nullptr;

    QAction* precomposeAction = nullptr;
    QAction* addCompositionLayerAction = nullptr;
    QAction* unprecomposeAction = nullptr;
    QAction* groupSelectionAction = nullptr;
    QAction* ungroupAction = nullptr;
    QAction* splitAction = nullptr;

    QMenu* arrangeMenu = nullptr;
    QAction* bringToFrontAction = nullptr;
    QAction* bringForwardAction = nullptr;
    QAction* sendBackwardAction = nullptr;
    QAction* sendToBackAction = nullptr;
    QMenu* alignMenu = nullptr;
    QAction* alignLeftAction = nullptr;
    QAction* alignHCenterAction = nullptr;
    QAction* alignRightAction = nullptr;
    QAction* alignTopAction = nullptr;
    QAction* alignVCenterAction = nullptr;
    QAction* alignBottomAction = nullptr;
    QMenu* distributeMenu = nullptr;
    QAction* distributeHCenterAction = nullptr;
    QAction* distributeVCenterAction = nullptr;
    QAction* distributeSpacingAction = nullptr;
    QAction* resolveLayoutCollisionsAction = nullptr;
    QAction* radialTransformAction = nullptr;
    QAction* createLiveRadialFieldAction = nullptr;
    QAction* createLiveBoxFieldAction = nullptr;
    QAction* createLiveLinearFieldAction = nullptr;
    QAction* createLiveNoiseFieldAction = nullptr;
    QAction* createLiveSolidFieldAction = nullptr;
    QMenu* liveFieldMenu = nullptr;
    QAction* selectLiveRadialFieldAction = nullptr;
    QAction* activatePreviousLiveRadialFieldAction = nullptr;
    QAction* activateNextLiveRadialFieldAction = nullptr;
    QAction* editLiveRadialFieldAction = nullptr;
    QAction* toggleLiveRadialFieldAction = nullptr;
    QAction* moveActiveLiveRadialFieldUpAction = nullptr;
    QAction* moveActiveLiveRadialFieldDownAction = nullptr;
    QAction* moveLiveRadialFieldUpAction = nullptr;
    QAction* moveLiveRadialFieldDownAction = nullptr;
    QAction* removeLiveRadialFieldAction = nullptr;
    QVector<QAction*> liveFieldListActions_;
    QAction* addParametricParameterAction = nullptr;
    QAction* publishParametricParameterAction = nullptr;
    QAction* editParametricControlAction = nullptr;
    QAction* unpublishParametricControlAction = nullptr;
    QAction* controllerLearnAction = nullptr;

    void handleCreateSolid();
    void handleCreateRig();
    void handleCreateQuickLayer();
    void handleCreateNull();
    void handleCreateConstruction();
    void handleCreateAdjust();
    void handleCreateText();
    void handleCreateParticle();
    void handleCreateMpmSand();
    void handleCreateParticle3D();
    void handleCreatePaint();
    void handleCreateFormParticle();
    void handleCreateProcedural3D(Procedural3DLayerKind kind);
    void handleCreateCamera();
    void handleCreateLight();
    void handleCreateAudio(bool spatial = false);
    void handleCreateSvg();
    void handleCreateGaussianSplat();
    void handleCreateModel3D();
    void handleCreatePlane3D();
    void handleExportModel3DUsd();
    void handleCreateBox3D();
    void handleCreateSphere3D();
    void handleCreateCylinder3D();
    void handleCreateCone3D();
    void handleCreateTorus3D();
    void handleCreateCapsule3D();
    void handleCreatePyramid3D();
    void handleCycleLayerCreation(bool reverse);
    void handleCycleShapeCreation(bool reverse);
    void handleCreateShape(ShapeType type, const QString& nameBase);
    void handleCreateDashedLine();
    void handleCreateBezierCurve();
    void handleCreateArc();
    void handleCreateArrow();
    void handleCreateDoubleArrow();
    void handleCreateMotionTracker();

    void handleDuplicateLayer();
    void handleRenameLayer();
    void handleDeleteLayer();

    void handleToggleVisible();
    void handleToggleLock();
    void handleToggleSolo();
    void handleToggleShy();
    void handleSetLayerCachePolicy(int policy);
    void handleSoloOnlySelected();
    void handleSetProxyQuality(ProxyQuality quality);
    void handleGenerateProxy();
    void handleRevealProxy();
    void handleClearProxy();
    void handleGenerateSelectedProxies();
    void handleClearSelectedProxies();
    void handleSaveMaskPreset();
    void handleLoadMaskPreset();
    void handleCreateMaskFromText();
    void handleNewMask();
    void handleConvertShapeToMask();
    void handleLinkShapeToMask();
    void handleConvertMaskToShape();
    void handleConvertLineToBezierPath();
    void handleRestoreBezierPathToLine();
    void handleImportSvgIntoShape();
    void handleCreateShapesFromVectorLayer();

    void handleSelectParent();
    void handleClearParent();
    void handleOpenInspector();
    void handleOpenProperties();
    void handleApplyLipSyncToSwitchLayer();

    void handlePrecompose();
    void handleAddCompositionLayer();
    void handleUnprecompose();
    void handleGroupSelection();
    void handleUngroup();
    void handleSplitLayer();
    void handleTrackCamera();

    void handleBringToFront();
    void handleBringForward();
    void handleSendBackward();
    void handleSendToBack();
    void handleAlign(ArtifactCore::AlignType type);
    void handleDistribute(ArtifactCore::DistributeType type);
    void handleDistributeSpacing();
    void handleResolveLayoutCollisions();
    void handleRadialTransform();
    void handleCreateLiveTransformField(const QString& shape);
    void handleSelectLiveRadialField();
    void handleActivateLiveRadialField(int direction);
    void handleActivateLiveFieldById(const QString& fieldId);
    void handleEditLiveRadialField();
    void handleToggleLiveRadialField();
    void handleMoveActiveLiveRadialField(int direction);
    void handleMoveLiveRadialField(int direction);
    void handleRemoveLiveRadialField();
    void handleAddParametricParameter();
    void handlePublishParametricParameter();
    void handleEditParametricControl();
    void handleUnpublishParametricControl();
    void handleControllerLearn();

    bool hasCurrentComposition() const;
    bool ensureCurrentComposition();
    bool hasSelectedLayer() const;
    QStringList selectedVideoSourcePathsInCurrentComposition() const;
    void requestRefreshEnabledState();
    void refreshEnabledState();
};

ArtifactLayerMenu::Impl::Impl(ArtifactLayerMenu* menu) : menu_(menu)
{
    createMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new"), QStringLiteral("新規(&N)")), menu);
    createMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_add.svg")));
    createMenu->setAccessibleName(QStringLiteral("New Layer"));
    createMenu->setAccessibleDescription(QStringLiteral("Create a new layer of the chosen type"));
    createSolidAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_solid"), QStringLiteral("平面(&Y)...")), createMenu);
    createSolidAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateSolid));
    createSolidAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_palette.svg")));
    createRigAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_rig"), QStringLiteral("リグレイヤー(&G)")), createMenu);
    createRigAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_rect.svg")));
    createRigAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_2d_tooltip"), QStringLiteral("2D平面と初期ボーンを作成します")));
    createQuickLayerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.quick_create"), QStringLiteral("クイックレイヤー作成...")), createMenu);
    createQuickLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_add.svg")));
    createQuickLayerAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.quick_create_tooltip"), QStringLiteral("平面、マスク、入場・退場をまとめて作成します")));

    createNullAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_null"), QStringLiteral("ヌルオブジェクト(&N)")), createMenu);
    createNullAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateNull));
    createNullAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_aspect_ratio.svg")));

    createConstructionAction = new QAction("Construction Layer", createMenu);
    createConstructionAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_grid_on.svg")));
    createConstructionAction->setToolTip(QStringLiteral("Create a construction layer (editor-only by default)"));

    createAdjustAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_adjustment"), QStringLiteral("調整レイヤー(&A)")), createMenu);
    createAdjustAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateAdjust));
    createAdjustAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_blur_on.svg")));

    createTextAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_text"), QStringLiteral("テキスト(&T)")), createMenu);
    createTextAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateText));
    createTextAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_title.svg")));

    createParticleAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_particle_2d"), QStringLiteral("2D パーティクル(&P)")), createMenu);
    createParticleAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    createParticleAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_particle_2d_tooltip"), QStringLiteral("コンポジション平面で動作する2Dパーティクルレイヤーを追加します")));
    createMpmSandAction = new QAction(TranslationManager::instance().tr(
        QStringLiteral("menu.layer.new_mpm_sand"), QStringLiteral("MPM砂シミュレーション (2D)")), createMenu);
    createMpmSandAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_mpm_sand.svg")));
    createMpmSandAction->setToolTip(TranslationManager::instance().tr(
        QStringLiteral("menu.layer.new_mpm_sand_tooltip"),
        QStringLiteral("Material Point Methodによる粒状体シミュレーションを追加します")));
    createParticle3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_particle_3d"), QStringLiteral("3D パーティクル")), createMenu);
    createParticle3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    createParticle3DAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_particle_3d_tooltip"), QStringLiteral("3Dカメラと深度を使うパーティクルレイヤーを追加します")));
    createPaintAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_paint"), QStringLiteral("ペイントレイヤー(&R)...")), createMenu);
    createPaintAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_paint.svg")));
    createPaintAction->setToolTip(QStringLiteral("Create a frame-by-frame Paint Layer for brush work."));
    createFormParticleAction = new QAction("Form Particle(&F)", createMenu);
    createFormParticleAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    createFormParticleAction->setToolTip(QStringLiteral("Grid / point-cloud particle layer inspired by Trapcode Form"));
    createTerrainAction = new QAction("Terrain (Mir)", createMenu);
    createTerrainAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createTerrainAction->setToolTip(QStringLiteral("Animated procedural height-field surface"));
    createPathTubeAction = new QAction("Path Tube (Tao)", createMenu);
    createPathTubeAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createPathTubeAction->setToolTip(QStringLiteral("Procedural tube or ribbon along an animated path"));
    createTextExtrudeAction = new QAction("Text 3D (Extrude)", createMenu);
    createTextExtrudeAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createTextExtrudeAction->setToolTip(QStringLiteral("Extruded 3D text with bevel (Fusion Text3D equivalent)"));

    createCameraAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_camera"), QStringLiteral("カメラ(&C)")), createMenu);
    createCameraAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_videocam.svg")));

    createLightAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_light"), QStringLiteral("ライト(&L)")), createMenu);
    createLightAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_wb_sunny.svg")));

    createSpatialAudioAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_audio_3d"), QStringLiteral("3Dオーディオ...")), createMenu);
    createSpatialAudioAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_audiotrack.svg")));
    createAudioAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_audio_dots"), QStringLiteral("オーディオ(&U)...")), createMenu);
    createAudioAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_audiotrack.svg")));

    createSvgAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_svg_shape"), QStringLiteral("SVG シェイプレイヤー(&V)...")), createMenu);
    createSvgAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_svg_layer.svg")));
    createGaussianSplatAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_gaussian_splat"), QStringLiteral("Gaussian Splat レイヤー(&G)...")), createMenu);
    createGaussianSplatAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createGaussianSplatAction->setToolTip(QStringLiteral("Import a 3D Gaussian splat .ply file as a layer"));
    createModel3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_model"), QStringLiteral("3Dモデルレイヤー(&3)...")), createMenu);
    createModel3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createModel3DAction->setToolTip(QStringLiteral("Import a 3D model as a layer"));
    createPlane3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_plane"), QStringLiteral("3D平面レイヤー(&P)")), createMenu);
    createPlane3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_square.svg")));
    createPlane3DAction->setToolTip(QStringLiteral("Create a fixed plane as a 3D layer"));
    exportModel3DUsdAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.export_3d_model_usd"), QStringLiteral("USDを書き出し(&U)...")), createMenu);
    exportModel3DUsdAction->setToolTip(QStringLiteral("Write the source USD composition of the selected 3D layer"));
    createBox3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_box"), QStringLiteral("3D Boxレイヤー(&B)")), createMenu);
    createBox3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createBox3DAction->setToolTip(QStringLiteral("Create a fixed box as a 3D layer"));
    createSphere3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_sphere"), QStringLiteral("3D Sphereレイヤー(&S)")), createMenu);
    createSphere3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createSphere3DAction->setToolTip(QStringLiteral("Create a fixed sphere as a 3D layer"));
    createCylinder3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_cylinder"), QStringLiteral("3D Cylinderレイヤー(&Y)")), createMenu);
    createCylinder3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createCylinder3DAction->setToolTip(QStringLiteral("Create a fixed cylinder as a 3D layer"));
    createCone3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_cone"), QStringLiteral("3D Coneレイヤー(&N)")), createMenu);
    createCone3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createCone3DAction->setToolTip(QStringLiteral("Create a fixed cone as a 3D layer"));
    createTorus3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_torus"), QStringLiteral("3D Torusレイヤー(&T)")), createMenu);
    createTorus3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createTorus3DAction->setToolTip(QStringLiteral("Create a fixed torus as a 3D layer"));
    createCapsule3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_capsule"), QStringLiteral("3D Capsuleレイヤー(&A)")), createMenu);
    createCapsule3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createCapsule3DAction->setToolTip(QStringLiteral("Create a fixed capsule as a 3D layer"));
    createPyramid3DAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d_pyramid"), QStringLiteral("3D Pyramidレイヤー(&R)")), createMenu);
    createPyramid3DAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    createPyramid3DAction->setToolTip(QStringLiteral("Create a fixed pyramid as a 3D layer"));
    createPlacementMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_position"), QStringLiteral("作成位置(&O)")), createMenu);
    createPlacementMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    createPlacementMenu->setAccessibleName(QStringLiteral("New Layer Placement"));
    createPlacementMenu->setAccessibleDescription(QStringLiteral("Choose where new layers are placed in time"));
    auto* placementGroup = new QActionGroup(createPlacementMenu);
    placementGroup->setExclusive(true);
    placementAtCompStartAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.at_composition_start"), QStringLiteral("コンポジション開始")), createPlacementMenu);
    placementAtCompStartAction->setCheckable(true);
    placementAtCompStartAction->setChecked(true);
    placementAtCompStartAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_at_start_tooltip"), QStringLiteral("新規レイヤーをコンポジション開始に配置します")));
    placementAtPlayheadAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.at_playhead"), QStringLiteral("再生ヘッド")), createPlacementMenu);
    placementAtPlayheadAction->setCheckable(true);
    placementAtPlayheadAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_at_playhead_tooltip"), QStringLiteral("新規レイヤーを再生ヘッドに配置します")));
    placementGroup->addAction(placementAtCompStartAction);
    placementGroup->addAction(placementAtPlayheadAction);
    createPlacementMenu->addAction(placementAtCompStartAction);
    createPlacementMenu->addAction(placementAtPlayheadAction);
    startHiddenAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.add_hidden"), QStringLiteral("非表示のまま追加")), createPlacementMenu);
    startHiddenAction->setCheckable(true);
    startHiddenAction->setChecked(startHiddenRequested());
    startHiddenAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_hidden_tooltip"), QStringLiteral("新規レイヤーを表示オフのまま追加します")));
    createPlacementMenu->addAction(startHiddenAction);
    cycleLayerForwardAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_layers_sequentially"), QStringLiteral("レイヤーを次々作成")), createMenu);
    cycleLayerForwardAction->setToolTip(QStringLiteral("Cycle common layer creation presets"));
    cycleLayerForwardAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateLayerCycleForward));
    cycleLayerReverseAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_layers_reverse"), QStringLiteral("レイヤーを逆順で次々作成")), createMenu);
    cycleLayerReverseAction->setToolTip(QStringLiteral("Cycle common layer creation presets in reverse"));
    cycleLayerReverseAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateLayerCycleReverse));

    createShapeMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_shape"), QStringLiteral("シェイプ(&S)")), createMenu);
    createShapeMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_rect.svg")));
    createShapeMenu->setAccessibleName(QStringLiteral("New Shape Layer"));
    createShapeMenu->setAccessibleDescription(QStringLiteral("Create a shape layer of the chosen type"));
    cycleShapeForwardAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_shapes_sequentially"), QStringLiteral("シェイプを次々作成")), createShapeMenu);
    cycleShapeForwardAction->setToolTip(QStringLiteral("Cycle shape presets"));
    cycleShapeForwardAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateShapeCycleForward));
    cycleShapeReverseAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_shapes_reverse"), QStringLiteral("シェイプを逆順で次々作成")), createShapeMenu);
    cycleShapeReverseAction->setToolTip(QStringLiteral("Cycle shape presets in reverse"));
    cycleShapeReverseAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerCreateShapeCycleReverse));
    createShapeRectAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.rectangle"), QStringLiteral("四角形")), createShapeMenu);
    createShapeRectAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_rect.svg")));
    createShapeSquareAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.square"), QStringLiteral("正方形")), createShapeMenu);
    createShapeSquareAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_square.svg")));
    createShapePolygonAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.polygon"), QStringLiteral("多角形")), createShapeMenu);
    createShapePolygonAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_polygon.svg")));
    createShapeTriangleAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.triangle"), QStringLiteral("三角形")), createShapeMenu);
    createShapeTriangleAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_triangle.svg")));
    createShapeEllipseAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.ellipse"), QStringLiteral("楕円")), createShapeMenu);
    createShapeEllipseAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_ellipse.svg")));
    createShapeStarAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.polygon_star"), QStringLiteral("星形")), createShapeMenu);
    createShapeStarAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_star.svg")));
    createShapeBlockArrowAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.block_arrow"), QStringLiteral("Block Arrow")), createShapeMenu);
    createShapeHeartAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.heart"), QStringLiteral("Heart")), createShapeMenu);
    createShapeDiamondAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.diamond"), QStringLiteral("Diamond")), createShapeMenu);
    createShapeGearAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.gear"), QStringLiteral("Gear")), createShapeMenu);
    createShapeCrossAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.cross"), QStringLiteral("Cross")), createShapeMenu);
    createShapeLineAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.line"), QStringLiteral("ライン")), createShapeMenu);
    createShapeLineAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    createShapeDashedLineAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.dashed"), QStringLiteral("破線")), createShapeMenu);
    createShapeDashedLineAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    createShapeBezierCurveAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.bezier_curve"), QStringLiteral("ベジェ曲線")), createShapeMenu);
    createShapeBezierCurveAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_pen.svg")));
    createShapeArcAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.arc"), QStringLiteral("円弧")), createShapeMenu);
    createShapeArcAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_pen.svg")));
    createShapeArrowAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.arrow"), QStringLiteral("矢印")), createShapeMenu);
    createShapeArrowAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    createShapeDoubleArrowAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.double_arrow"), QStringLiteral("双方向矢印")), createShapeMenu);
    createShapeDoubleArrowAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    createLineMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.line"), QStringLiteral("ライン")), createShapeMenu);
    createLineMenu->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    createLineMenu->setAccessibleName(QStringLiteral("Line Shapes"));
    createLineMenu->setAccessibleDescription(QStringLiteral("Create a line-based shape layer"));
    createLineMenu->addAction(createShapeLineAction);
    createLineMenu->addAction(createShapeDashedLineAction);
    createLineMenu->addSeparator();
    createLineMenu->addAction(createShapeBezierCurveAction);
    createLineMenu->addAction(createShapeArcAction);
    createLineMenu->addSeparator();
    createLineMenu->addAction(createShapeArrowAction);
    createLineMenu->addAction(createShapeDoubleArrowAction);
    createShapeMenu->addAction(createShapeRectAction);
    createShapeMenu->addAction(createShapeSquareAction);
    createShapeMenu->addAction(createShapePolygonAction);
    createShapeMenu->addAction(createShapeTriangleAction);
    createShapeMenu->addAction(createShapeEllipseAction);
    createShapeMenu->addAction(createShapeStarAction);
    createShapeMenu->addAction(createShapeBlockArrowAction);
    createShapeMenu->addAction(createShapeHeartAction);
    createShapeMenu->addAction(createShapeDiamondAction);
    createShapeMenu->addAction(createShapeGearAction);
    createShapeMenu->addAction(createShapeCrossAction);
    createShapeMenu->addMenu(createLineMenu);
    createShapeMenu->addSeparator();
    createShapeMenu->addAction(cycleShapeForwardAction);
    createShapeMenu->addAction(cycleShapeReverseAction);

    create2DMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_2d"), QStringLiteral("2Dレイヤー(&2)")), createMenu);
    create2DMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_shape_rect.svg")));
    create2DMenu->setAccessibleName(QStringLiteral("New 2D Layer"));
    create2DMenu->setAccessibleDescription(QStringLiteral("Create a 2D shape, text, paint, SVG, or material simulation layer"));
    create2DMenu->addMenu(createShapeMenu);
    create2DMenu->addAction(createTextAction);
    create2DMenu->addAction(createAdjustAction);
    create2DMenu->addAction(createPaintAction);
    create2DMenu->addAction(createMpmSandAction);
    create2DMenu->addAction(createSvgAction);
    create2DMenu->addAction(createGaussianSplatAction);

    createUtilityMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.utility_layers"), QStringLiteral("補助レイヤー(&U)")), createMenu);
    createUtilityMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    createUtilityMenu->setAccessibleName(QStringLiteral("Utility Layers"));
    createUtilityMenu->setAccessibleDescription(QStringLiteral("Create null, rig, construction, or quick-setup layers"));
    createUtilityMenu->addAction(createNullAction);
    createUtilityMenu->addAction(createRigAction);
    createUtilityMenu->addAction(createConstructionAction);
    createUtilityMenu->addSeparator();
    createUtilityMenu->addAction(createQuickLayerAction);

    createParticleMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_particle"), QStringLiteral("パーティクル(&P)")), createMenu);
    createParticleMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    createParticleMenu->setAccessibleName(QStringLiteral("New Particle Layer"));
    createParticleMenu->setAccessibleDescription(QStringLiteral("Create a 2D, form, or 3D particle layer"));
    createParticleMenu->addAction(createParticleAction);
    createParticleMenu->addAction(createFormParticleAction);
    createParticleMenu->addAction(createParticle3DAction);

    createAudioMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_audio"), QStringLiteral("オーディオ(&A)")), createMenu);
    createAudioMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_audiotrack.svg")));
    createAudioMenu->setAccessibleName(QStringLiteral("New Audio Layer"));
    createAudioMenu->setAccessibleDescription(QStringLiteral("Create an audio or 3D audio layer"));
    createAudioMenu->addAction(createAudioAction);
    createAudioMenu->addAction(createSpatialAudioAction);

    trackCameraAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.camera_tracking_3d"), QStringLiteral("3Dカメラトラッキング(&T)")), menu);
    trackCameraAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_videocam.svg")));
    createMotionTrackerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.create_motion_tracker"), QStringLiteral("モーショントラッカーを作成(&M)")), menu);

    createMenu->addAction(createSolidAction);
    createMenu->addSeparator();
    createMenu->addMenu(create2DMenu);
    createMenu->addMenu(createUtilityMenu);
    createMenu->addMenu(createParticleMenu);
    createMenu->addMenu(createAudioMenu);
    create3DMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_3d"), QStringLiteral("3Dレイヤー(&3)")), createMenu);
    create3DMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_model3d.svg")));
    create3DMenu->setAccessibleName(QStringLiteral("New 3D Layer"));
    create3DMenu->setAccessibleDescription(QStringLiteral("Create a 3D model or primitive layer"));
    create3DMenu->addAction(createModel3DAction);
    create3DMenu->addAction(exportModel3DUsdAction);
    create3DMenu->addSeparator();
    create3DMenu->addAction(createPlane3DAction);
    create3DMenu->addAction(createBox3DAction);
    create3DMenu->addAction(createSphere3DAction);
    create3DMenu->addAction(createCylinder3DAction);
    create3DMenu->addAction(createCone3DAction);
    create3DMenu->addAction(createTorus3DAction);
    create3DMenu->addAction(createCapsule3DAction);
    create3DMenu->addAction(createPyramid3DAction);
    create3DMenu->addSeparator();
    create3DMenu->addAction(createTerrainAction);
    create3DMenu->addAction(createPathTubeAction);
    create3DMenu->addAction(createTextExtrudeAction);
    createMenu->addMenu(create3DMenu);
    createMenu->addSeparator();
    createMenu->addMenu(createPlacementMenu);
    createMenu->addAction(cycleLayerForwardAction);
    createMenu->addAction(cycleLayerReverseAction);

    duplicateLayerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.duplicate"), QStringLiteral("レイヤーを複製(&D)")), menu);
    duplicateLayerAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerDuplicate));
    duplicateLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_content_copy.svg")));
    renameLayerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.rename_dots"), QStringLiteral("レイヤー名を変更(&R)...")), menu);
    renameLayerAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerRename));
    renameLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_rename.svg")));
    deleteLayerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.delete_accel"), QStringLiteral("削除(&X)")), menu);
    deleteLayerAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerDelete));
    deleteLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_delete.svg")));

    switchMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_switch"), QStringLiteral("スイッチ(&S)")), menu);
    switchMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    switchMenu->setAccessibleName(QStringLiteral("Layer Switches"));
    switchMenu->setAccessibleDescription(QStringLiteral("Toggle layer visibility, lock, solo, shy, and cache states"));
    toggleVisibleAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_visibility"), QStringLiteral("表示/非表示を切替")), switchMenu);
    toggleVisibleAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_visibility.svg")));
    toggleLockAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_lock"), QStringLiteral("ロックを切替")), switchMenu);
    toggleLockAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_lock.svg")));
    toggleSoloAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_solo"), QStringLiteral("ソロを切替")), switchMenu);
    toggleSoloAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_headset.svg")));
    toggleShyAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_shy"), QStringLiteral("シャイを切替")), switchMenu);
    toggleShyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_shy.svg")));
    soloOnlyAction = new QAction("Smart Solo", switchMenu);
    soloOnlyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_solo_only.svg")));
    soloOnlyAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.solo_with_dependencies_tooltip"), QStringLiteral("選択レイヤーと必要な Parent / Matte をまとめてソロ表示します")));
    cacheMenu = new QMenu("Cache Policy", switchMenu);
    cacheMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    cacheMenu->setAccessibleName(QStringLiteral("Layer Cache Policy"));
    cacheMenu->setAccessibleDescription(QStringLiteral("Choose the frame cache policy for the selected layer"));
    cacheDefaultAction = new QAction("Default", cacheMenu);
    cacheEnabledAction = new QAction("Enabled", cacheMenu);
    cacheDisabledAction = new QAction("Disabled", cacheMenu);
    for (auto *action : {cacheDefaultAction, cacheEnabledAction, cacheDisabledAction}) {
        action->setCheckable(true);
        cacheMenu->addAction(action);
    }
    switchMenu->addAction(toggleVisibleAction);
    switchMenu->addAction(toggleLockAction);
    switchMenu->addAction(toggleSoloAction);
    switchMenu->addAction(toggleShyAction);
    switchMenu->addSeparator();
    switchMenu->addMenu(cacheMenu);
    switchMenu->addSeparator();
    switchMenu->addAction(soloOnlyAction);

    selectMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.select"), QStringLiteral("選択(&E)")), menu);
    selectMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_select_all.svg")));
    selectMenu->setAccessibleName(QStringLiteral("Layer Selection"));
    selectMenu->setAccessibleDescription(QStringLiteral("Select the parent layer or clear parenting"));
    selectParentAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.select_parent"), QStringLiteral("親を選択")), selectMenu);
    selectParentAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_parent_select.svg")));
    clearParentAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.unparent"), QStringLiteral("親を解除")), selectMenu);
    clearParentAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_parent_clear.svg")));
    selectMenu->addAction(selectParentAction);
    selectMenu->addAction(clearParentAction);

    proxyMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_quality"), QStringLiteral("Proxy 画質(&Q)")), menu);
    proxyMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_half.svg")));
    proxyMenu->setAccessibleName(QStringLiteral("Proxy Quality"));
    proxyMenu->setAccessibleDescription(QStringLiteral("Manage proxy resolution and proxy files for layers"));
    debugMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_layers"), QStringLiteral("デバッグレイヤー(&D)")), menu);
    debugMenu->setIcon(QIcon(resolveIconPath("Studio/testmenu_layer_composite.svg")));
    proxyQualityGroup = new QActionGroup(menu);
    proxyQualityGroup->setExclusive(true);
    proxyNoneAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.disabled"), QStringLiteral("無効")));
    proxyNoneAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_full.svg")));
    proxyQuarterAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_quarter"), QStringLiteral("1/4 画質")));
    proxyQuarterAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_quarter.svg")));
    proxyEighthAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_eighth"), QStringLiteral("1/8 画質")));
    proxyEighthAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_eighth.svg")));
    proxyHalfAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_half"), QStringLiteral("1/2 画質")));
    proxyHalfAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_half.svg")));
    proxyFullAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_full"), QStringLiteral("フル画質")));
    proxyFullAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_resolution_full.svg")));
    generateProxyAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_create"), QStringLiteral("プロキシを生成")));
    generateProxyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_replay.svg")));
    generateSelectedProxyAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_create_selected"), QStringLiteral("選択レイヤーのプロキシを生成")));
    generateSelectedProxyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_replay.svg")));
    proxyMenu->addSeparator();
    revealProxyAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_show"), QStringLiteral("プロキシを表示")));
    revealProxyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_folder_open.svg")));
    clearProxyAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_delete"), QStringLiteral("プロキシを削除")));
    clearProxyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_delete.svg")));
    clearSelectedProxyAction = proxyMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.proxy_delete_selected"), QStringLiteral("選択レイヤーのプロキシを削除")));
    clearSelectedProxyAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_delete.svg")));

    maskMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.mask_and_shape"), QStringLiteral("マスクとシェイプ")), menu);
    maskMenu->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    maskMenu->setAccessibleName(QStringLiteral("Mask and Shape"));
    maskMenu->setAccessibleDescription(QStringLiteral("Convert between masks, shapes, and vector paths"));
    newMaskAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.new_mask"), QStringLiteral("新規マスク")));
    newMaskAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    saveMaskPresetAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.save_mask_preset"), QStringLiteral("マスクをプリセットとして保存...")));
    saveMaskPresetAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_save.svg")));
    loadMaskPresetAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.mask_preset_apply_dots"), QStringLiteral("マスクプリセットを適用...")));
    loadMaskPresetAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_folder_open.svg")));
    maskMenu->addSeparator();
    createMaskFromTextAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.text_to_mask_path"), QStringLiteral("テキストからマスクパスを作成")));
    createMaskFromTextAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    convertShapeToMaskAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.shape_to_mask"), QStringLiteral("シェイプをマスクに変換")));
    convertShapeToMaskAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    linkShapeToMaskAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.link_shape_to_mask_live"), QStringLiteral("シェイプをマスクにリンク（live）")));
    linkShapeToMaskAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    convertMaskToShapeAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.mask_to_shape"), QStringLiteral("マスクをシェイプに変換")));
    convertMaskToShapeAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    convertLineToBezierPathAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.line_to_bezier"), QStringLiteral("ラインをベジェパスに変換")));
    convertLineToBezierPathAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    restoreBezierPathToLineAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.bezier_to_line"), QStringLiteral("ベジェパスを直線に戻す")));
    restoreBezierPathToLineAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    maskMenu->addSeparator();
    importSvgIntoShapeAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import_dots"), QStringLiteral("SVGをシェイプに取り込み...")));
    importSvgIntoShapeAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_folder_open.svg")));
    createShapesFromVectorAction = maskMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_layer_to_shape"), QStringLiteral("ベクターレイヤーからシェイプを作成")));
    createShapesFromVectorAction->setIcon(QIcon(resolveIconPath("Studio/toolbar_tool_shape.svg")));
    for (auto *action : {proxyNoneAction, proxyQuarterAction, proxyEighthAction, proxyHalfAction, proxyFullAction}) {
        action->setCheckable(true);
        proxyQualityGroup->addAction(action);
    }

    arrangeMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.arrange"), QStringLiteral("配置(&A)")), menu);
    arrangeMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_arrange.svg")));
    arrangeMenu->setAccessibleName(QStringLiteral("Arrange Layers"));
    arrangeMenu->setAccessibleDescription(QStringLiteral("Change layer stacking order and apply warp fields"));
    bringToFrontAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.bring_to_front"), QStringLiteral("最前面へ(&F)")), arrangeMenu);
    bringToFrontAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerBringToFront));
    bringToFrontAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_bring_to_front.svg")));
    bringForwardAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.bring_forward"), QStringLiteral("1つ前面へ(&W)")), arrangeMenu);
    bringForwardAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerBringForward));
    sendBackwardAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.send_backward"), QStringLiteral("1つ背面へ(&B)")), arrangeMenu);
    sendBackwardAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerSendBackward));
    sendToBackAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.send_to_back"), QStringLiteral("最背面へ(&K)")), arrangeMenu);
    sendToBackAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerSendToBack));
    sendToBackAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_send_to_back.svg")));
    arrangeMenu->addAction(bringToFrontAction);
    arrangeMenu->addAction(bringForwardAction);
    arrangeMenu->addAction(sendBackwardAction);
    arrangeMenu->addAction(sendToBackAction);
    arrangeMenu->addSeparator();
    radialTransformAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp_dots"), QStringLiteral("放射状変形...")), arrangeMenu);
    radialTransformAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_arrange.svg")));
    radialTransformAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp_apply_tooltip"), QStringLiteral("選択中心からの距離に応じて、複数レイヤーの位置とスケールを一度だけ変更します")));
    arrangeMenu->addAction(radialTransformAction);
    createLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_radial_field_create"), QStringLiteral("ライブ放射状Fieldを作成...")), arrangeMenu);
    createLiveRadialFieldAction->setIcon(
        QIcon(resolveIconPath("Studio/layermenu_arrange.svg")));
    createLiveRadialFieldAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp_tooltip"), QStringLiteral("元のTransformを保ったまま、選択レイヤーへ放射状変形を適用します")));
    arrangeMenu->addAction(createLiveRadialFieldAction);
    createLiveBoxFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_box_field_create"), QStringLiteral("ライブBox Fieldを作成...")), arrangeMenu);
    createLiveBoxFieldAction->setIcon(
        QIcon(resolveIconPath("Studio/layermenu_arrange.svg")));
    createLiveBoxFieldAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.box_warp_tooltip"), QStringLiteral("元のTransformを保ったまま、選択レイヤーへ矩形範囲の変形を適用します")));
    arrangeMenu->addAction(createLiveBoxFieldAction);
    createLiveLinearFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_linear_field_create"), QStringLiteral("ライブLinear Fieldを作成...")), arrangeMenu);
    createLiveLinearFieldAction->setIcon(
        QIcon(resolveIconPath("Studio/layermenu_arrange.svg")));
    createLiveLinearFieldAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.directional_warp_tooltip"), QStringLiteral("元のTransformを保ったまま、選択レイヤーへ方向付きField変形を適用します")));
    arrangeMenu->addAction(createLiveLinearFieldAction);
    createLiveNoiseFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_noise_field_create"), QStringLiteral("ライブNoise Fieldを作成...")), arrangeMenu);
    createLiveNoiseFieldAction->setIcon(createLiveRadialFieldAction->icon());
    createLiveNoiseFieldAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_noise_field_tooltip"), QStringLiteral("決定的なノイズ影響を持つ live field を作成")));
    arrangeMenu->addAction(createLiveNoiseFieldAction);
    createLiveSolidFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_solid_field_create"), QStringLiteral("ライブSolid Fieldを作成...")), arrangeMenu);
    createLiveSolidFieldAction->setIcon(createLiveRadialFieldAction->icon());
    createLiveSolidFieldAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_solid_field_tooltip"), QStringLiteral("一定の影響を持つ live field を作成")));
    arrangeMenu->addAction(createLiveSolidFieldAction);
    liveFieldMenu = new QMenu("Live Fields", arrangeMenu);
    liveFieldMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    liveFieldMenu->setAccessibleName(QStringLiteral("Live Fields"));
    liveFieldMenu->setAccessibleDescription(QStringLiteral("Manage live warp fields on the selected layers"));
    arrangeMenu->addMenu(liveFieldMenu);
    selectLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_select_dots"), QStringLiteral("ライブFieldを選択...")), arrangeMenu);
    arrangeMenu->addAction(selectLiveRadialFieldAction);
    activatePreviousLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.activate_previous_field"), QStringLiteral("前のFieldをアクティブ")), arrangeMenu);
    activateNextLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.activate_next_field"), QStringLiteral("次のFieldをアクティブ")), arrangeMenu);
    editLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit_dots"), QStringLiteral("ライブFieldを編集...")), arrangeMenu);
    toggleLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_toggle_dots"), QStringLiteral("ライブFieldを有効/無効...")), arrangeMenu);
    moveActiveLiveRadialFieldUpAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.field_move_up"), QStringLiteral("アクティブFieldを上へ")), arrangeMenu);
    moveActiveLiveRadialFieldDownAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.field_move_down"), QStringLiteral("アクティブFieldを下へ")), arrangeMenu);
    moveLiveRadialFieldUpAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_up"), QStringLiteral("ライブFieldを上へ...")), arrangeMenu);
    moveLiveRadialFieldDownAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_down"), QStringLiteral("ライブFieldを下へ...")), arrangeMenu);
    removeLiveRadialFieldAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_delete_dots"), QStringLiteral("ライブFieldを削除...")), arrangeMenu);
    liveFieldMenu->addAction(editLiveRadialFieldAction);
    liveFieldMenu->addAction(toggleLiveRadialFieldAction);
    liveFieldMenu->addSeparator();
    liveFieldMenu->addAction(moveActiveLiveRadialFieldUpAction);
    liveFieldMenu->addAction(moveActiveLiveRadialFieldDownAction);
    liveFieldMenu->addSeparator();
    liveFieldMenu->addAction(removeLiveRadialFieldAction);
    liveFieldMenu->addSeparator();
    arrangeMenu->addAction(editLiveRadialFieldAction);
    arrangeMenu->addAction(toggleLiveRadialFieldAction);
    arrangeMenu->addAction(moveActiveLiveRadialFieldUpAction);
    arrangeMenu->addAction(moveActiveLiveRadialFieldDownAction);
    arrangeMenu->addAction(moveLiveRadialFieldUpAction);
    arrangeMenu->addAction(moveLiveRadialFieldDownAction);
    arrangeMenu->addAction(removeLiveRadialFieldAction);
    arrangeMenu->addSeparator();
    addParametricParameterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.parameter_add_parametric"), QStringLiteral("Parametric Parameterを追加...")), arrangeMenu);
    publishParametricParameterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.parameter_publish"), QStringLiteral("ParameterをPublished Controlにする...")), arrangeMenu);
    editParametricControlAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.published_edit_dots"), QStringLiteral("Published Controlを編集...")), arrangeMenu);
    unpublishParametricControlAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.published_release_dots"), QStringLiteral("Published Controlを解除...")), arrangeMenu);
    controllerLearnAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.controller_learn_apply"), QStringLiteral("Controller Learn を現在Propertyへ適用")), arrangeMenu);
    arrangeMenu->addAction(addParametricParameterAction);
    arrangeMenu->addAction(publishParametricParameterAction);
    arrangeMenu->addAction(editParametricControlAction);
    arrangeMenu->addAction(unpublishParametricControlAction);
    arrangeMenu->addSeparator();
    arrangeMenu->addAction(controllerLearnAction);

    alignMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.align"), QStringLiteral("整列(&L)")), menu);
    alignMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_align.svg")));
    alignMenu->setAccessibleName(QStringLiteral("Align Layers"));
    alignMenu->setAccessibleDescription(QStringLiteral("Align the selected layers to an edge or center"));
    alignLeftAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_left"), QStringLiteral("左端を揃える")), alignMenu);
    alignLeftAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignLeft));
    alignLeftAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_left.svg")));
    alignHCenterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_horizontal_center"), QStringLiteral("水平中央を揃える")), alignMenu);
    alignHCenterAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignHCenter));
    alignHCenterAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_hcenter.svg")));
    alignRightAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_right"), QStringLiteral("右端を揃える")), alignMenu);
    alignRightAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignRight));
    alignRightAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_right.svg")));
    alignMenu->addSeparator();
    alignTopAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_top"), QStringLiteral("上端を揃える")), alignMenu);
    alignTopAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignTop));
    alignTopAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_top.svg")));
    alignVCenterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_vertical_center"), QStringLiteral("垂直中央を揃える")), alignMenu);
    alignVCenterAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignVCenter));
    alignVCenterAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_vcenter.svg")));
    alignBottomAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.align_bottom"), QStringLiteral("下端を揃える")), alignMenu);
    alignBottomAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerAlignBottom));
    alignBottomAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_align_bottom.svg")));
    alignMenu->addAction(alignLeftAction);
    alignMenu->addAction(alignHCenterAction);
    alignMenu->addAction(alignRightAction);
    alignMenu->addAction(alignTopAction);
    alignMenu->addAction(alignVCenterAction);
    alignMenu->addAction(alignBottomAction);

    distributeMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.layer.distribute"), QStringLiteral("分布(&D)")), menu);
    distributeMenu->setIcon(QIcon(resolveIconPath("Studio/layermenu_distribute.svg")));
    distributeMenu->setAccessibleName(QStringLiteral("Distribute Layers"));
    distributeMenu->setAccessibleDescription(QStringLiteral("Evenly distribute the selected layers"));
    distributeHCenterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.distribute_horizontal_center"), QStringLiteral("水平中央を分布")), distributeMenu);
    distributeHCenterAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerDistributeHCenter));
    distributeVCenterAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.distribute_vertical_center"), QStringLiteral("垂直中央を分布")), distributeMenu);
    distributeVCenterAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerDistributeVCenter));
    distributeSpacingAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.distribute_evenly"), QStringLiteral("等間隔に配置")), distributeMenu);
    distributeSpacingAction->setShortcut(
        ShortcutBindings::instance().shortcut(ShortcutId::LayerDistributeSpacing));
    // The submenu is attached to the Layer menu further down, so without these
    // it opened empty: the three actions existed, carried default shortcuts and
    // were dispatched by handleDistribute()/handleDistributeSpacing(), but were
    // never added to any visible menu, making both the entries and the
    // LayerDistribute* shortcuts dead.
    distributeMenu->addAction(distributeHCenterAction);
    distributeMenu->addAction(distributeVCenterAction);
    distributeMenu->addAction(distributeSpacingAction);
    resolveLayoutCollisionsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.auto_avoid_collisions"), QStringLiteral("衝突を自動回避")), menu);

    openInspectorAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.open_inspector"), QStringLiteral("Inspector を開く")), menu);
    openInspectorAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_inspector.svg")));
    openPropertiesAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.open_properties"), QStringLiteral("Properties を開く")), menu);
    openPropertiesAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_settings.svg")));
    applyLipSyncAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.apply_lipsync"), QStringLiteral("Lip Sync を Switch Layer に適用")), menu);

    debugMenu->setAccessibleName(QStringLiteral("Debug Layers"));
    debugMenu->setAccessibleDescription(QStringLiteral("Add diagnostic test layers for developers"));
    addDebugBlendLayersAction = new QAction("Debug Blend Test Layers...", debugMenu);
    addDebugBlendLayersAction->setIcon(QIcon(resolveIconPath("Studio/testmenu_layer_composite.svg")));
    addDebugBlendLayersAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_composite_tooltip"), QStringLiteral("Debug 用の合成テストレイヤーをまとめて追加します")));
    debugMenu->addAction(addDebugBlendLayersAction);

    addDebugBindlessPlanesAction = new QAction("Debug Bindless Sprite Planes...", debugMenu);
    addDebugBindlessPlanesAction->setIcon(QIcon(resolveIconPath("Studio/testmenu_layer_composite.svg")));
    addDebugBindlessPlanesAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.bindless_test_tooltip"), QStringLiteral("Bindless sprite batch の検証用にテクスチャ平面だけを追加します")));
    debugMenu->addAction(addDebugBindlessPlanesAction);

    addDebugBillboardLayerAction = new QAction("Debug Billboard Layer...", debugMenu);
    addDebugBillboardLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    addDebugBillboardLayerAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.billboard_test_tooltip"), QStringLiteral("ビルボード描画の検証用に、見やすい粒子レイヤーを追加します")));
    debugMenu->addAction(addDebugBillboardLayerAction);

    addDebugParticleLayerAction = new QAction("Debug Particle Layer...", debugMenu);
    addDebugParticleLayerAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_particle.svg")));
    addDebugParticleLayerAction->setToolTip(
        TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_particle_tooltip"), QStringLiteral("独立したデバッグ用パーティクルレイヤーを追加します")));
    debugMenu->addAction(addDebugParticleLayerAction);

    precomposeAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.precompose_dots"), QStringLiteral("プリコンポーズ(&P)...")), menu);
    precomposeAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_view_comfy.svg")));
    unprecomposeAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.unprecompose"), QStringLiteral("プリコンポーズを解除")), menu);
    addCompositionLayerAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.add_composition_dots"), QStringLiteral("コンポジションをレイヤーとして追加...")), menu);
    unprecomposeAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_ungroup.svg")));
    groupSelectionAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.group_dots"), QStringLiteral("グループ化(&G)...")), menu);
    groupSelectionAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_group.svg")));
    ungroupAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.ungroup_accel"), QStringLiteral("グループ解除(&U)")), menu);
    ungroupAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_ungroup.svg")));
    splitAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.layer.split"), QStringLiteral("レイヤー分割(&L)")), menu);
    splitAction->setIcon(QIcon(resolveIconPath("Studio/layermenu_content_cut.svg")));

    menu->addMenu(createMenu);
    menu->addAction(trackCameraAction);
    menu->addAction(createMotionTrackerAction);
    menu->addSeparator();
    menu->addAction(duplicateLayerAction);
    menu->addAction(renameLayerAction);
    menu->addAction(deleteLayerAction);
    menu->addSeparator();
    menu->addMenu(switchMenu);
    menu->addMenu(selectMenu);
    menu->addMenu(proxyMenu);
    menu->addMenu(maskMenu);
    menu->addMenu(debugMenu);
    menu->addSeparator();
    menu->addMenu(arrangeMenu);
    menu->addMenu(alignMenu);
    menu->addMenu(distributeMenu);
    menu->addAction(resolveLayoutCollisionsAction);
    menu->addSeparator();
    menu->addAction(openInspectorAction);
    menu->addAction(openPropertiesAction);
    menu->addAction(applyLipSyncAction);
    menu->addSeparator();
    menu->addAction(precomposeAction);
    menu->addAction(addCompositionLayerAction);
    menu->addAction(unprecomposeAction);
    menu->addAction(groupSelectionAction);
    menu->addAction(ungroupAction);
    menu->addAction(splitAction);

    auto dispatchAction = [this](QAction* action) {
        if (!action) {
            return;
        }
        const QString actionData = action->data().toString();
        if (actionData.startsWith(QStringLiteral("live-field:activate:"))) {
            handleActivateLiveFieldById(actionData.mid(QStringLiteral("live-field:activate:").size()));
            return;
        }
        if (action == createSolidAction) { handleCreateSolid(); return; }
        if (action == createRigAction) { handleCreateRig(); return; }
        if (action == createQuickLayerAction) { handleCreateQuickLayer(); return; }
        if (action == createNullAction) { handleCreateNull(); return; }
        if (action == createConstructionAction) { handleCreateConstruction(); return; }
        if (action == createAdjustAction) { handleCreateAdjust(); return; }
        if (action == createTextAction) { handleCreateText(); return; }
        if (action == createParticleAction) { handleCreateParticle(); return; }
        if (action == createMpmSandAction) { handleCreateMpmSand(); return; }
        if (action == createParticle3DAction) { handleCreateParticle3D(); return; }
        if (action == createPaintAction) { handleCreatePaint(); return; }
        if (action == createFormParticleAction) { handleCreateFormParticle(); return; }
        if (action == createTerrainAction) { handleCreateProcedural3D(Procedural3DLayerKind::Terrain); return; }
        if (action == createPathTubeAction) { handleCreateProcedural3D(Procedural3DLayerKind::PathTube); return; }
        if (action == createTextExtrudeAction) { handleCreateProcedural3D(Procedural3DLayerKind::TextExtrude); return; }
        if (action == createCameraAction) { handleCreateCamera(); return; }
        if (action == createLightAction) { handleCreateLight(); return; }
        if (action == createSpatialAudioAction) { handleCreateAudio(true); return; }
        if (action == createAudioAction) { handleCreateAudio(); return; }
        if (action == createSvgAction) { handleCreateSvg(); return; }
        if (action == createGaussianSplatAction) { handleCreateGaussianSplat(); return; }
        if (action == createModel3DAction) { handleCreateModel3D(); return; }
        if (action == exportModel3DUsdAction) { handleExportModel3DUsd(); return; }
        if (action == createPlane3DAction) { handleCreatePlane3D(); return; }
        if (action == createBox3DAction) { handleCreateBox3D(); return; }
        if (action == createSphere3DAction) { handleCreateSphere3D(); return; }
        if (action == createCylinder3DAction) { handleCreateCylinder3D(); return; }
        if (action == createCone3DAction) { handleCreateCone3D(); return; }
        if (action == createTorus3DAction) { handleCreateTorus3D(); return; }
        if (action == createCapsule3DAction) { handleCreateCapsule3D(); return; }
        if (action == createPyramid3DAction) { handleCreatePyramid3D(); return; }
        if (action == placementAtCompStartAction) {
            layerCreationPlacementMode() = LayerCreationPlacementMode::CompositionStart;
            placementAtCompStartAction->setChecked(true);
            placementAtPlayheadAction->setChecked(false);
            return;
        }
        if (action == placementAtPlayheadAction) {
            layerCreationPlacementMode() = LayerCreationPlacementMode::Playhead;
            placementAtCompStartAction->setChecked(false);
            placementAtPlayheadAction->setChecked(true);
            return;
        }
        if (action == startHiddenAction) {
            if (auto* service = ArtifactProjectService::instance()) {
                service->setDefaultNewLayerHidden(startHiddenAction->isChecked());
            }
            return;
        }
        if (action == cycleLayerForwardAction) { handleCycleLayerCreation(false); return; }
        if (action == cycleLayerReverseAction) { handleCycleLayerCreation(true); return; }
        if (action == createShapeRectAction) { handleCreateShape(ShapeType::Rect, QStringLiteral("Shape 1")); return; }
        if (action == createShapeSquareAction) { handleCreateShape(ShapeType::Square, QStringLiteral("Square 1")); return; }
        if (action == createShapePolygonAction) { handleCreateShape(ShapeType::Polygon, QStringLiteral("Polygon 1")); return; }
        if (action == createShapeTriangleAction) { handleCreateShape(ShapeType::Triangle, QStringLiteral("Triangle 1")); return; }
        if (action == createShapeEllipseAction) { handleCreateShape(ShapeType::Ellipse, QStringLiteral("Ellipse 1")); return; }
        if (action == createShapeStarAction) { handleCreateShape(ShapeType::Star, QStringLiteral("Star 1")); return; }
        if (action == createShapeBlockArrowAction) { handleCreateShape(ShapeType::Arrow, QStringLiteral("Arrow 1")); return; }
        if (action == createShapeHeartAction) { handleCreateShape(ShapeType::Heart, QStringLiteral("Heart 1")); return; }
        if (action == createShapeDiamondAction) { handleCreateShape(ShapeType::Diamond, QStringLiteral("Diamond 1")); return; }
        if (action == createShapeGearAction) { handleCreateShape(ShapeType::Gear, QStringLiteral("Gear 1")); return; }
        if (action == createShapeCrossAction) { handleCreateShape(ShapeType::Cross, QStringLiteral("Cross 1")); return; }
        if (action == createShapeLineAction) { handleCreateShape(ShapeType::Line, QStringLiteral("Line 1")); return; }
        if (action == createShapeDashedLineAction) { handleCreateDashedLine(); return; }
        if (action == createShapeBezierCurveAction) { handleCreateBezierCurve(); return; }
        if (action == createShapeArcAction) { handleCreateArc(); return; }
        if (action == createShapeArrowAction) { handleCreateArrow(); return; }
        if (action == createShapeDoubleArrowAction) { handleCreateDoubleArrow(); return; }
        if (action == cycleShapeForwardAction) { handleCycleShapeCreation(false); return; }
        if (action == cycleShapeReverseAction) { handleCycleShapeCreation(true); return; }
        if (action == duplicateLayerAction) { handleDuplicateLayer(); return; }
        if (action == renameLayerAction) { handleRenameLayer(); return; }
        if (action == deleteLayerAction) { handleDeleteLayer(); return; }
        if (action == toggleVisibleAction) { handleToggleVisible(); return; }
        if (action == toggleLockAction) { handleToggleLock(); return; }
        if (action == toggleSoloAction) { handleToggleSolo(); return; }
        if (action == toggleShyAction) { handleToggleShy(); return; }
        if (action == cacheDefaultAction) { handleSetLayerCachePolicy(0); return; }
        if (action == cacheEnabledAction) { handleSetLayerCachePolicy(1); return; }
        if (action == cacheDisabledAction) { handleSetLayerCachePolicy(2); return; }
        if (action == soloOnlyAction) { handleSoloOnlySelected(); return; }
        if (action == selectParentAction) { handleSelectParent(); return; }
        if (action == clearParentAction) { handleClearParent(); return; }
        if (action == proxyNoneAction) { handleSetProxyQuality(ProxyQuality::None); return; }
        if (action == proxyQuarterAction) { handleSetProxyQuality(ProxyQuality::Quarter); return; }
        if (action == proxyEighthAction) { handleSetProxyQuality(ProxyQuality::Eighth); return; }
        if (action == proxyHalfAction) { handleSetProxyQuality(ProxyQuality::Half); return; }
        if (action == proxyFullAction) { handleSetProxyQuality(ProxyQuality::Full); return; }
        if (action == generateProxyAction) { handleGenerateProxy(); return; }
        if (action == generateSelectedProxyAction) { handleGenerateSelectedProxies(); return; }
        if (action == revealProxyAction) { handleRevealProxy(); return; }
        if (action == clearProxyAction) { handleClearProxy(); return; }
        if (action == clearSelectedProxyAction) { handleClearSelectedProxies(); return; }
        if (action == newMaskAction) { handleNewMask(); return; }
        if (action == saveMaskPresetAction) { handleSaveMaskPreset(); return; }
        if (action == loadMaskPresetAction) { handleLoadMaskPreset(); return; }
        if (action == createMaskFromTextAction) { handleCreateMaskFromText(); return; }
        if (action == convertShapeToMaskAction) { handleConvertShapeToMask(); return; }
        if (action == linkShapeToMaskAction) { handleLinkShapeToMask(); return; }
        if (action == convertMaskToShapeAction) { handleConvertMaskToShape(); return; }
        if (action == convertLineToBezierPathAction) { handleConvertLineToBezierPath(); return; }
        if (action == restoreBezierPathToLineAction) { handleRestoreBezierPathToLine(); return; }
        if (action == importSvgIntoShapeAction) { handleImportSvgIntoShape(); return; }
        if (action == createShapesFromVectorAction) { handleCreateShapesFromVectorLayer(); return; }
        if (action == openInspectorAction) { handleOpenInspector(); return; }
        if (action == openPropertiesAction) { handleOpenProperties(); return; }
        if (action == applyLipSyncAction) { handleApplyLipSyncToSwitchLayer(); return; }
        if (action == addDebugBlendLayersAction) {
            auto* projectService = ArtifactProjectService::instance();
            if (!projectService) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_service_unavailable"), QStringLiteral("ProjectService が利用できません。")));
                return;
            }
            auto comp = projectService->currentComposition().lock();
            if (!comp) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.open_composition_first"), QStringLiteral("先にコンポジションを開いてください。")));
                return;
            }

            const QSize compSize = comp->effectiveCompositionSize().isValid()
                                       ? comp->effectiveCompositionSize()
                                       : QSize(1920, 1080);
            const CompositionID compositionId = comp->id();

            ArtifactAbstractLayerPtr lastCreatedLayer;
            lastCreatedLayer = addDebugSolidBlendLayer(
                compositionId, QStringLiteral("Debug Base Plate"), compSize,
                FloatColor(0.32f, 0.32f, 0.36f, 1.0f), LAYER_BLEND_TYPE::BLEND_NORMAL,
                1.0f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_base_failed"), QStringLiteral("デバッグ用ベースレイヤーの追加に失敗しました。")));
                return;
            }

            lastCreatedLayer = addDebugSolidBlendLayer(
                compositionId, QStringLiteral("Debug Multiply Plate"), compSize,
                FloatColor(0.78f, 0.42f, 0.18f, 1.0f), LAYER_BLEND_TYPE::BLEND_MULTIPLY,
                0.58f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.multiply_test_failed"), QStringLiteral("Multiply テストレイヤーの追加に失敗しました。")));
                return;
            }

            lastCreatedLayer = addDebugSolidBlendLayer(
                compositionId, QStringLiteral("Debug Screen Plate"), compSize,
                FloatColor(0.18f, 0.72f, 0.98f, 1.0f), LAYER_BLEND_TYPE::BLEND_SCREEN,
                0.52f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.screen_test_failed"), QStringLiteral("Screen テストレイヤーの追加に失敗しました。")));
                return;
            }

            projectService->selectLayer(lastCreatedLayer->id());
            QMessageBox::information(
                menu_->window(), "Debug Layers",
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_blend_message"),
                    TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_blend_added"), QStringLiteral("Debug blend test layers を追加しました。\n\n- Debug Base Plate\n- Debug Multiply Plate\n- Debug Screen Plate\n\nタイムライン上で並び替えたり、不透明度を変えて合成検証できます。"))));
            return;
        }
        if (action == addDebugBindlessPlanesAction) {
            auto* projectService = ArtifactProjectService::instance();
            if (!projectService) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_service_unavailable"), QStringLiteral("ProjectService が利用できません。")));
                return;
            }
            auto comp = projectService->currentComposition().lock();
            if (!comp) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.open_composition_first"), QStringLiteral("先にコンポジションを開いてください。")));
                return;
            }

            const QSize compSize = comp->effectiveCompositionSize().isValid()
                                       ? comp->effectiveCompositionSize()
                                       : QSize(1920, 1080);
            const QSize planeSize(std::max(64, compSize.width() / 2),
                                  std::max(64, compSize.height() / 2));
            const CompositionID compositionId = comp->id();

            ArtifactAbstractLayerPtr lastCreatedLayer;
            lastCreatedLayer = addDebugBindlessPlaneLayer(
                compositionId, uniqueLayerName(QStringLiteral("Debug Bindless Plane A")),
                planeSize, FloatColor(0.95f, 0.18f, 0.34f, 1.0f),
                FloatColor(0.12f, 0.18f, 0.70f, 1.0f), 0.88f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.bindless_test_a_failed"), QStringLiteral("Bindless テスト平面 A の追加に失敗しました。")));
                return;
            }

            lastCreatedLayer = addDebugBindlessPlaneLayer(
                compositionId, uniqueLayerName(QStringLiteral("Debug Bindless Plane B")),
                planeSize, FloatColor(0.10f, 0.75f, 0.60f, 1.0f),
                FloatColor(0.92f, 0.74f, 0.18f, 1.0f), 0.72f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.bindless_test_b_failed"), QStringLiteral("Bindless テスト平面 B の追加に失敗しました。")));
                return;
            }

            lastCreatedLayer = addDebugBindlessPlaneLayer(
                compositionId, uniqueLayerName(QStringLiteral("Debug Bindless Plane C")),
                planeSize, FloatColor(0.72f, 0.28f, 0.92f, 1.0f),
                FloatColor(0.16f, 0.64f, 0.95f, 1.0f), 0.58f);
            if (!lastCreatedLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.bindless_test_c_failed"), QStringLiteral("Bindless テスト平面 C の追加に失敗しました。")));
                return;
            }

            projectService->selectLayer(lastCreatedLayer->id());
            QMessageBox::information(
                menu_->window(), "Debug Layers",
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_bindless_message"),
                    TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_bindless_added"), QStringLiteral("Debug Bindless Sprite Planes を追加しました。\n\ngradient solid planes だけで構成されるため、composition 描画では SpriteXform packet の bindless batch を検証できます。"))));
            return;
        }
        if (action == addDebugBillboardLayerAction) {
            auto* service = ArtifactProjectService::instance();
            if (!service) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_service_unavailable"), QStringLiteral("ProjectService が利用できません。")));
                return;
            }
            const auto comp = service->currentComposition().lock();
            if (!comp) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.open_composition_first"), QStringLiteral("先にコンポジションを開いてください。")));
                return;
            }

            ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Debug Billboard Particle")),
                                           LayerType::Particle);
            service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

            const auto created = ArtifactLayerSelectionManager::instance()
                                     ? ArtifactLayerSelectionManager::instance()->currentLayer()
                                     : ArtifactAbstractLayerPtr{};
            const auto particleLayer = ArtifactCore::dynamicPointerCast<ArtifactParticleLayer>(created);
            if (!particleLayer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.particle_create_failed"), QStringLiteral("Particle レイヤーの生成に失敗しました。")));
                return;
            }

            particleLayer->setLayerName(QStringLiteral("Debug Billboard Particle"));
            particleLayer->loadPreset(QStringLiteral("sparkles"));
            particleLayer->setOpacity(1.0f);
            particleLayer->changed();
            service->selectLayer(particleLayer->id());

            QMessageBox::information(
                menu_->window(), "Debug Layers",
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_billboard_message"),
                    TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_billboard_added"), QStringLiteral("Debug Billboard Particle を追加しました。\n\nsparkles プリセットを使うので、ビルボード描画の見え方を確認しやすいはずです。"))));
            return;
        }
        if (action == addDebugParticleLayerAction) {
            auto* service = ArtifactProjectService::instance();
            if (!service) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_service_unavailable"), QStringLiteral("ProjectService が利用できません。")));
                return;
            }
            if (!ensureCurrentComposition()) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.create_composition_first"), QStringLiteral("先にコンポジションを作成してください。")));
                return;
            }

            auto comp = service->currentComposition().lock();
            if (!comp) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_current_composition"), QStringLiteral("現在のコンポジションを取得できません。")));
                return;
            }

            auto layer = createParticleDebugLayer();
            if (!layer) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_particle_failed"), QStringLiteral("デバッグ用パーティクルレイヤーの生成に失敗しました。")));
                return;
            }

            layer->setLayerName(uniqueLayerName(QStringLiteral("Debug Particle Layer")));
            layer->loadPreset(QStringLiteral("sparkles"));
            layer->setOpacity(1.0f);
            if (placeAtCurrentFrameRequested() && !layer->isTimingLocked()) {
                const qint64 activeFrame = comp->framePosition().framePosition();
                const qint64 duration =
                    std::max<qint64>(1, layer->outPoint().framePosition() -
                                            layer->inPoint().framePosition());
                layer->setInPoint(FramePosition(activeFrame));
                layer->setOutPoint(FramePosition(activeFrame + duration));
                layer->setStartTime(FramePosition(activeFrame));
            }

            if (!applyLayerMenuUndoCommand(std::make_unique<AddLayerCommand>(
                    comp, layer, true))) {
                QMessageBox::warning(menu_->window(), "Debug Layers",
                                     TranslationManager::instance().tr(QStringLiteral("dialog.layer.add_failed"), QStringLiteral("レイヤーの追加に失敗しました。")));
                return;
            }

            service->selectLayer(layer->id());
            QMessageBox::information(
                menu_->window(), "Debug Layers",
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.debug_particle_message"),
                    TranslationManager::instance().tr(QStringLiteral("menu.layer.debug_particle_added"), QStringLiteral("Debug Particle Layer を追加しました。\n\n通常の ParticleLayer とは独立したデバッグ用レイヤーです。"))));
            return;
        }
        if (action == precomposeAction) { handlePrecompose(); return; }
        if (action == addCompositionLayerAction) { handleAddCompositionLayer(); return; }
        if (action == unprecomposeAction) { handleUnprecompose(); return; }
        if (action == groupSelectionAction) { handleGroupSelection(); return; }
        if (action == ungroupAction) { handleUngroup(); return; }
        if (action == splitAction) { handleSplitLayer(); return; }
        if (action == bringToFrontAction) { handleBringToFront(); return; }
        if (action == bringForwardAction) { handleBringForward(); return; }
        if (action == sendBackwardAction) { handleSendBackward(); return; }
        if (action == sendToBackAction) { handleSendToBack(); return; }
        if (action == radialTransformAction) { handleRadialTransform(); return; }
        if (action == createLiveRadialFieldAction) { handleCreateLiveTransformField(QStringLiteral("radial")); return; }
        if (action == createLiveBoxFieldAction) { handleCreateLiveTransformField(QStringLiteral("box")); return; }
        if (action == createLiveLinearFieldAction) { handleCreateLiveTransformField(QStringLiteral("linear")); return; }
        if (action == createLiveNoiseFieldAction) { handleCreateLiveTransformField(QStringLiteral("noise")); return; }
        if (action == createLiveSolidFieldAction) { handleCreateLiveTransformField(QStringLiteral("solid")); return; }
        if (action == selectLiveRadialFieldAction) { handleSelectLiveRadialField(); return; }
        if (action == activatePreviousLiveRadialFieldAction) { handleActivateLiveRadialField(-1); return; }
        if (action == activateNextLiveRadialFieldAction) { handleActivateLiveRadialField(1); return; }
        if (action == editLiveRadialFieldAction) { handleEditLiveRadialField(); return; }
        if (action == toggleLiveRadialFieldAction) { handleToggleLiveRadialField(); return; }
        if (action == moveActiveLiveRadialFieldUpAction) { handleMoveActiveLiveRadialField(-1); return; }
        if (action == moveActiveLiveRadialFieldDownAction) { handleMoveActiveLiveRadialField(1); return; }
        if (action == moveLiveRadialFieldUpAction) { handleMoveLiveRadialField(-1); return; }
        if (action == moveLiveRadialFieldDownAction) { handleMoveLiveRadialField(1); return; }
        if (action == removeLiveRadialFieldAction) { handleRemoveLiveRadialField(); return; }
        if (action == addParametricParameterAction) { handleAddParametricParameter(); return; }
        if (action == publishParametricParameterAction) { handlePublishParametricParameter(); return; }
        if (action == editParametricControlAction) { handleEditParametricControl(); return; }
        if (action == unpublishParametricControlAction) { handleUnpublishParametricControl(); return; }
        if (action == controllerLearnAction) { handleControllerLearn(); return; }
        if (action == alignLeftAction) { handleAlign(ArtifactCore::AlignType::Left); return; }
        if (action == alignHCenterAction) { handleAlign(ArtifactCore::AlignType::CenterHorizontal); return; }
        if (action == alignRightAction) { handleAlign(ArtifactCore::AlignType::Right); return; }
        if (action == alignTopAction) { handleAlign(ArtifactCore::AlignType::Top); return; }
        if (action == alignVCenterAction) { handleAlign(ArtifactCore::AlignType::CenterVertical); return; }
        if (action == alignBottomAction) { handleAlign(ArtifactCore::AlignType::Bottom); return; }
        if (action == distributeHCenterAction) { handleDistribute(ArtifactCore::DistributeType::CenterHorizontal); return; }
        if (action == distributeVCenterAction) { handleDistribute(ArtifactCore::DistributeType::CenterVertical); return; }
        if (action == distributeSpacingAction) { handleDistributeSpacing(); return; }
        if (action == resolveLayoutCollisionsAction) { handleResolveLayoutCollisions(); return; }
        if (action == trackCameraAction) { handleTrackCamera(); return; }
        if (action == createMotionTrackerAction) { handleCreateMotionTracker(); return; }
    };

    QObject::connect(menu, &QMenu::triggered, menu, dispatchAction);

    auto& eventBus = ArtifactCore::globalEventBus();
    eventBusSubscriptions_.push_back(
        eventBus.subscribe<LayerSelectionChangedEvent>(
            [this](const LayerSelectionChangedEvent& event) {
                const ArtifactCore::LayerID layerId(event.layerId);
                if (!event.compositionId.isEmpty()) {
                    auto* service = ArtifactProjectService::instance();
                    if (service) {
                        if (const auto comp = service->currentComposition().lock()) {
                            if (comp->id().toString() != event.compositionId) {
                                return;
                            }
                        }
                    }
                }
                selectedLayerId_ = layerId;
                requestRefreshEnabledState();
            }));
    eventBusSubscriptions_.push_back(
        eventBus.subscribe<LayerChangedEvent>(
            [this](const LayerChangedEvent& event) {
            if (event.changeType == LayerChangedEvent::ChangeType::FrameReady) return;
                if (!event.compositionId.isEmpty()) {
                    auto* service = ArtifactProjectService::instance();
                    if (service) {
                        if (const auto comp = service->currentComposition().lock()) {
                            if (comp->id().toString() != event.compositionId) {
                                return;
                            }
                        }
                    }
                }
                if (event.changeType == LayerChangedEvent::ChangeType::Removed &&
                    selectedLayerId_ == ArtifactCore::LayerID(event.layerId)) {
                    selectedLayerId_ = {};
                }
                requestRefreshEnabledState();
            }));
    eventBusSubscriptions_.push_back(
        eventBus.subscribe<CurrentCompositionChangedEvent>(
            [this](const CurrentCompositionChangedEvent&) {
                requestRefreshEnabledState();
            }));
    eventBusSubscriptions_.push_back(
        eventBus.subscribe<ProjectChangedEvent>(
            [this](const ProjectChangedEvent&) {
                requestRefreshEnabledState();
            }));
    QObject::connect(menu, &QMenu::aboutToShow, menu, [this]() {
        refreshEnabledState();
        synchronizeLayerMenuActionHints(menu_);
    });
}

void ArtifactLayerMenu::Impl::requestRefreshEnabledState()
{
    if (!menu_) {
        return;
    }
    if (QThread::currentThread() == menu_->thread()) {
        refreshEnabledState();
        return;
    }
    QMetaObject::invokeMethod(menu_, [this]() {
        refreshEnabledState();
    }, Qt::QueuedConnection);
}

bool ArtifactLayerMenu::Impl::hasCurrentComposition() const
{
    auto* service = ArtifactProjectService::instance();
    return service && static_cast<bool>(service->currentComposition().lock());
}

bool ArtifactLayerMenu::Impl::ensureCurrentComposition()
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return false;
    }
    if (service->currentComposition().lock()) {
        return true;
    }
    if (!service->hasProject()) {
        return false;
    }

    service->createComposition(UniString(QStringLiteral("Composition")));
    return static_cast<bool>(service->currentComposition().lock());
}

bool ArtifactLayerMenu::Impl::hasSelectedLayer() const
{
    return hasCurrentComposition() && !selectedLayerId_.isNil();
}

void ArtifactLayerMenu::Impl::refreshEnabledState()
{
    auto* service = ArtifactProjectService::instance();
    const bool hasProject = service && service->hasProject();
    const bool hasComp = hasCurrentComposition();
    const bool hasLayer = hasSelectedLayer();
    bool hasMask = false;
    if (hasLayer && service) {
        if (auto comp = service->currentComposition().lock()) {
            if (auto layer = comp->layerById(selectedLayerId_)) {
                hasMask = layer->hasMasks();
            }
        }
    }
    const bool hasParent = hasLayer && service && service->layerHasParentInCurrentComposition(selectedLayerId_);

    // Creation actions can auto-create first composition when a project exists.
    createSolidAction->setEnabled(hasProject);
    createRigAction->setEnabled(hasProject);
    createQuickLayerAction->setEnabled(hasProject);
    createNullAction->setEnabled(hasProject);
    createConstructionAction->setEnabled(hasProject);
    createAdjustAction->setEnabled(hasProject);
    createTextAction->setEnabled(hasProject);
    createParticleAction->setEnabled(hasProject);
    createParticle3DAction->setEnabled(hasProject);
    createPaintAction->setEnabled(hasProject);
    createCameraAction->setEnabled(hasProject);
    createLightAction->setEnabled(hasProject);
    createAudioAction->setEnabled(hasProject);
    createSpatialAudioAction->setEnabled(hasProject);
    createSvgAction->setEnabled(hasProject);
    createGaussianSplatAction->setEnabled(hasProject);
    createModel3DAction->setEnabled(hasProject);
    exportModel3DUsdAction->setEnabled(hasLayer);
    createPlane3DAction->setEnabled(hasProject);
    createBox3DAction->setEnabled(hasProject);
    createSphere3DAction->setEnabled(hasProject);
    createCylinder3DAction->setEnabled(hasProject);
    createCone3DAction->setEnabled(hasProject);
    createTorus3DAction->setEnabled(hasProject);
    createCapsule3DAction->setEnabled(hasProject);
    createPyramid3DAction->setEnabled(hasProject);
    startHiddenAction->setEnabled(hasProject);
    if (service) {
        startHiddenAction->setChecked(service->defaultNewLayerHidden());
    }
    addDebugBindlessPlanesAction->setEnabled(hasProject);
    addDebugParticleLayerAction->setEnabled(hasProject);
    createShapeRectAction->setEnabled(hasProject);
    createShapeSquareAction->setEnabled(hasProject);
    createShapePolygonAction->setEnabled(hasProject);
    createShapeTriangleAction->setEnabled(hasProject);
    createShapeEllipseAction->setEnabled(hasProject);
    createShapeStarAction->setEnabled(hasProject);
    createShapeBlockArrowAction->setEnabled(hasProject);
    createShapeHeartAction->setEnabled(hasProject);
    createShapeDiamondAction->setEnabled(hasProject);
    createShapeGearAction->setEnabled(hasProject);
    createShapeCrossAction->setEnabled(hasProject);
    createShapeLineAction->setEnabled(hasProject);
    createShapeDashedLineAction->setEnabled(hasProject);
    createShapeBezierCurveAction->setEnabled(hasProject);
    createShapeArcAction->setEnabled(hasProject);
    createShapeArrowAction->setEnabled(hasProject);
    createShapeDoubleArrowAction->setEnabled(hasProject);

    duplicateLayerAction->setEnabled(hasLayer);
    renameLayerAction->setEnabled(hasLayer);
    deleteLayerAction->setEnabled(hasLayer);
    if (hasLayer) {
        const bool visible = service && service->isLayerVisibleInCurrentComposition(selectedLayerId_);
        const bool locked = service && service->isLayerLockedInCurrentComposition(selectedLayerId_);
        const bool solo = service && service->isLayerSoloInCurrentComposition(selectedLayerId_);
        const bool shy = service && service->isLayerShyInCurrentComposition(selectedLayerId_);
        int cachePolicy = 0;
        if (service) {
            if (auto comp = service->currentComposition().lock()) {
                if (auto layer = comp->layerById(selectedLayerId_)) {
                    if (auto prop = layer->getProperty(QStringLiteral("layer.cachePolicy"))) {
                        cachePolicy = prop->getValue().toInt();
                    }
                }
            }
        }
        toggleVisibleAction->setText(visible ? TranslationManager::instance().tr(QStringLiteral("menu.layer.hide"), QStringLiteral("非表示にする")) : TranslationManager::instance().tr(QStringLiteral("menu.layer.show"), QStringLiteral("表示する")));
        toggleLockAction->setText(locked ? TranslationManager::instance().tr(QStringLiteral("menu.layer.unlock"), QStringLiteral("ロックを解除")) : TranslationManager::instance().tr(QStringLiteral("menu.layer.lock"), QStringLiteral("ロックする")));
        toggleSoloAction->setText(solo ? TranslationManager::instance().tr(QStringLiteral("menu.layer.unsolo"), QStringLiteral("ソロを解除")) : TranslationManager::instance().tr(QStringLiteral("menu.layer.make_solo"), QStringLiteral("ソロにする")));
        toggleShyAction->setText(shy ? TranslationManager::instance().tr(QStringLiteral("menu.layer.unshy"), QStringLiteral("シャイを解除")) : TranslationManager::instance().tr(QStringLiteral("menu.layer.make_shy"), QStringLiteral("シャイにする")));
        cacheDefaultAction->setChecked(cachePolicy == 0);
        cacheEnabledAction->setChecked(cachePolicy == 1);
        cacheDisabledAction->setChecked(cachePolicy == 2);
    } else {
        toggleVisibleAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_visibility"), QStringLiteral("表示/非表示を切替")));
        toggleLockAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_lock"), QStringLiteral("ロックを切替")));
        toggleSoloAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_solo"), QStringLiteral("ソロを切替")));
        toggleShyAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.toggle_shy"), QStringLiteral("シャイを切替")));
        cacheDefaultAction->setChecked(true);
        cacheEnabledAction->setChecked(false);
        cacheDisabledAction->setChecked(false);
    }
    toggleVisibleAction->setEnabled(hasLayer);
    toggleLockAction->setEnabled(hasLayer);
    toggleSoloAction->setEnabled(hasLayer);
    toggleShyAction->setEnabled(hasLayer);
    bool isTextLayerSelected = false;
    if (hasLayer && service) {
        if (auto comp = service->currentComposition().lock()) {
            isTextLayerSelected = static_cast<bool>(
                ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(
                    comp->layerById(selectedLayerId_)));
        }
    }
    createMaskFromTextAction->setEnabled(isTextLayerSelected);
    ArtifactCore::SharedPtr<ArtifactShapeLayer> selectedShapeLayer;
    if (hasLayer && service) {
        if (auto comp = service->currentComposition().lock()) {
            selectedShapeLayer = ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
                comp->layerById(selectedLayerId_));
        }
    }
    const bool isShapeLayerSelected = static_cast<bool>(selectedShapeLayer);
    convertShapeToMaskAction->setEnabled(isShapeLayerSelected);
    linkShapeToMaskAction->setEnabled(isShapeLayerSelected);
    convertLineToBezierPathAction->setEnabled(
        selectedShapeLayer &&
        selectedShapeLayer->shapeType() == ShapeType::Line &&
        !selectedShapeLayer->hasCustomPath());
    const auto selectedPathVertices = selectedShapeLayer
        ? selectedShapeLayer->customPathVertices()
        : std::vector<CustomPathVertex>{};
    const bool isThreePointLineBezier =
        selectedShapeLayer && selectedShapeLayer->shapeType() == ShapeType::Line &&
        !selectedShapeLayer->customPathClosed() &&
        selectedPathVertices.size() == 3 && selectedPathVertices[1].smooth;
    restoreBezierPathToLineAction->setEnabled(
        isThreePointLineBezier);
    importSvgIntoShapeAction->setEnabled(isShapeLayerSelected);
    bool isSvgLayerSelected = false;
    if (hasLayer && service) {
        if (auto comp = service->currentComposition().lock()) {
            isSvgLayerSelected = static_cast<bool>(
                ArtifactCore::dynamicPointerCast<ArtifactSvgLayer>(
                    comp->layerById(selectedLayerId_)));
        }
    }
    createShapesFromVectorAction->setEnabled(isSvgLayerSelected);
    cacheDefaultAction->setEnabled(hasLayer);
    cacheEnabledAction->setEnabled(hasLayer);
    cacheDisabledAction->setEnabled(hasLayer);
    soloOnlyAction->setEnabled(hasLayer && hasComp);
    if (hasLayer && hasParent) {
        const auto parentId = service->layerParentIdInCurrentComposition(selectedLayerId_);
        const QString parentName = service ? service->layerNameInCurrentComposition(parentId) : QString();
        const QString displayName = parentName.trimmed().isEmpty()
                                        ? QStringLiteral("Parent")
                                        : parentName.trimmed();
        selectParentAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.select_parent_named"), QStringLiteral("親を選択 (%1)")).arg(displayName));
        clearParentAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.unparent_named"), QStringLiteral("親を解除 (%1)")).arg(displayName));
    } else {
        selectParentAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.select_parent"), QStringLiteral("親を選択")));
        clearParentAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.layer.unparent"), QStringLiteral("親を解除")));
    }
    selectParentAction->setEnabled(hasParent);
    clearParentAction->setEnabled(hasParent);
    openInspectorAction->setEnabled(hasLayer);
    openPropertiesAction->setEnabled(hasLayer);
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    bool canApplyLipSync = false;
    if (hasComp && selectionManager) {
        const auto selected = selectionManager->selectedLayers();
        bool hasAudio = false;
        bool hasSwitch = false;
        if (auto comp = service->currentComposition().lock()) {
            for (const auto& layer : comp->allLayer()) {
                if (!layer) {
                    continue;
                }
                bool selectedMatch = false;
                for (const auto& selectedLayer : selected) {
                    if (selectedLayer && selectedLayer->id() == layer->id()) {
                        selectedMatch = true;
                        break;
                    }
                }
                if (!selectedMatch) {
                    continue;
                }
                hasAudio = hasAudio ||
                           static_cast<bool>(ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer));
                hasSwitch = hasSwitch ||
                            static_cast<bool>(ArtifactCore::dynamicPointerCast<ArtifactSwitchLayer>(layer));
            }
        }
        canApplyLipSync = hasAudio && hasSwitch;
    }
    applyLipSyncAction->setEnabled(canApplyLipSync);
    precomposeAction->setEnabled(hasLayer);
    addCompositionLayerAction->setEnabled(hasCurrentComposition());
    bool isPrecomposeLayer = false;
    if (hasLayer) {
        if (auto *svc = ArtifactProjectService::instance()) {
            auto comp = svc->currentComposition().lock();
            auto compLayer = comp ? ArtifactCore::dynamicPointerCast<ArtifactCompositionLayer>(
                                        comp->layerById(selectedLayerId_))
                                  : nullptr;
            isPrecomposeLayer = compLayer && !compLayer->sourceCompositionId().isNil();
        }
    }
    unprecomposeAction->setEnabled(isPrecomposeLayer);
    groupSelectionAction->setEnabled(hasLayer && hasComp);
    
    // Ungroup: 選択中のレイヤーがグループの場合のみ有効
    // NodeStore kindを正とし、composition不在時のみvirtualへフォールバックする。
    bool isGroupSelected = false;
    if (app && app->layerSelectionManager()) {
        auto current = app->layerSelectionManager()->currentLayer();
        if (current) {
            if (service) {
                if (auto comp = service->currentComposition().lock()) {
                    isGroupSelected = comp->isGroupLayerResolved(current);
                } else {
                    isGroupSelected = current->isGroupLayer();
                }
            } else {
                isGroupSelected = current->isGroupLayer();
            }
        }
    }
    ungroupAction->setEnabled(isGroupSelected && hasComp);
    
    splitAction->setEnabled(hasLayer);

    const auto parametricLayer = currentSelectedParametricLayer();
    const bool hasParametricLayer = static_cast<bool>(parametricLayer);
    const auto parametricDefinition =
        hasParametricLayer ? parametricLayer->definition()
                           : ArtifactCore::SharedPtr<const ParametricCompositionDefinition>{};
    addParametricParameterAction->setEnabled(hasParametricLayer);
    publishParametricParameterAction->setEnabled(
        parametricDefinition && !parametricDefinition->parameters().isEmpty());
    editParametricControlAction->setEnabled(
        parametricDefinition && !parametricDefinition->publishedControls().isEmpty());
    unpublishParametricControlAction->setEnabled(
        parametricDefinition && !parametricDefinition->publishedControls().isEmpty());
    controllerLearnAction->setEnabled(
        activePropertyWidget(mainWindow_ ? mainWindow_ : menu_->window()) != nullptr);

    // 3Dカメラトラッキング: 動画レイヤーが選択されている場合のみ有効
    bool isVideoSelected = false;
    bool hasProxy = false;
    int selectedVideoCount = 0;
    int selectedVideoProxyCount = 0;
    ProxyQuality proxyQuality = ProxyQuality::None;
    if (hasLayer && hasComp) {
        if (auto comp = service->currentComposition().lock()) {
            if (auto layer = comp->layerById(selectedLayerId_)) {
                isVideoSelected = layer->hasVideo();
                if (auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
                    proxyQuality = videoLayer->proxyQuality();
                    hasProxy = videoLayer->hasProxy();
                }
            }
        }
    }

    auto* currentSelectionManager = app ? app->layerSelectionManager() : nullptr;
    const int selectedLayerCount =
        currentSelectionManager ? currentSelectionManager->selectedLayers().size() : 0;
    radialTransformAction->setEnabled(hasComp && selectedLayerCount >= 2);
    createLiveRadialFieldAction->setEnabled(hasComp && selectedLayerCount >= 2);
    createLiveBoxFieldAction->setEnabled(hasComp && selectedLayerCount >= 2);
    createLiveLinearFieldAction->setEnabled(hasComp && selectedLayerCount >= 2);
    createLiveNoiseFieldAction->setEnabled(hasComp && selectedLayerCount >= 2);
    createLiveSolidFieldAction->setEnabled(hasComp && selectedLayerCount >= 2);
    const auto currentComposition =
        service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
    const bool hasLiveFields =
        currentComposition && !currentComposition->transformFields().isEmpty();
    const bool canReorderLiveFields =
        currentComposition && currentComposition->transformFields().size() >= 2;
    const bool hasActiveLiveField =
        currentComposition && !currentComposition->activeTransformFieldId().trimmed().isEmpty();
    if (liveFieldMenu) {
        liveFieldMenu->setEnabled(hasLiveFields);
        if (hasLiveFields && currentComposition) {
            const auto fields = currentComposition->transformFields();
            const QString activeFieldId = currentComposition->activeTransformFieldId();
            const int fieldCount = fields.size();
            QString activeFieldName = QStringLiteral("none");
            for (const auto& field : fields) {
                if (field.fieldId == activeFieldId) {
                    activeFieldName = field.displayName.trimmed().isEmpty()
                                          ? QStringLiteral("Radial Transform Field")
                                          : field.displayName.trimmed();
                    break;
                }
            }
            liveFieldMenu->setTitle(
                QStringLiteral("Live Fields (%1)").arg(fieldCount));
            liveFieldMenu->setToolTip(
                QStringLiteral("Active: %1").arg(activeFieldName));
        } else {
            liveFieldMenu->setTitle(QStringLiteral("Live Fields"));
            liveFieldMenu->setToolTip(QStringLiteral("No live fields in this composition"));
        }
    }
    selectLiveRadialFieldAction->setEnabled(hasLiveFields);
    activatePreviousLiveRadialFieldAction->setEnabled(canReorderLiveFields);
    activateNextLiveRadialFieldAction->setEnabled(canReorderLiveFields);
    editLiveRadialFieldAction->setEnabled(hasLiveFields);
    toggleLiveRadialFieldAction->setEnabled(hasLiveFields);
    moveActiveLiveRadialFieldUpAction->setEnabled(canReorderLiveFields && hasActiveLiveField);
    moveActiveLiveRadialFieldDownAction->setEnabled(canReorderLiveFields && hasActiveLiveField);
    moveLiveRadialFieldUpAction->setEnabled(canReorderLiveFields);
    moveLiveRadialFieldDownAction->setEnabled(canReorderLiveFields);
    removeLiveRadialFieldAction->setEnabled(hasLiveFields);

    clearLiveFieldListActions(liveFieldMenu, liveFieldListActions_);
    if (hasLiveFields && liveFieldMenu && currentComposition) {
        const auto fields = currentComposition->transformFields();
        const QString activeFieldId = currentComposition->activeTransformFieldId();
        for (const auto& field : fields) {
            const QString blendLabel = transformFieldBlendModeLabel(field.blendMode);
            const QString shapeLabel = field.shape == QStringLiteral("box")
                                           ? QStringLiteral("box")
                                           : field.shape == QStringLiteral("linear")
                                                 ? QStringLiteral("linear")
                                                 : QStringLiteral("radial");
            auto* action = new QAction(
                QStringLiteral("%1  [%2 / %3 / %4 / %5 / %6%7]")
                    .arg(field.displayName.trimmed().isEmpty()
                             ? QStringLiteral("Radial Transform Field")
                             : field.displayName.trimmed(),
                         field.fieldId == activeFieldId ? QStringLiteral("active")
                                                        : QStringLiteral("inactive"),
                          field.enabled ? QStringLiteral("enabled")
                                        : QStringLiteral("disabled"),
                          shapeLabel,
                          blendLabel,
                          transformFieldStrengthLabel(field.strength),
                          field.invert ? QStringLiteral(" / inv") : QString()),
                liveFieldMenu);
            action->setCheckable(true);
            action->setChecked(field.fieldId == activeFieldId);
            action->setData(QStringLiteral("live-field:activate:%1").arg(field.fieldId));
            liveFieldMenu->addAction(action);
            liveFieldListActions_.push_back(action);
        }
    }
    if (hasComp && selectionManager) {
        const auto selected = selectionManager->selectedLayers();
        auto isSelected = [&selected](const LayerID& id) {
            for (const auto& layer : selected) {
                if (layer && layer->id() == id) {
                    return true;
                }
            }
            return false;
        };
        if (auto comp = service->currentComposition().lock()) {
            QSet<QString> seen;
            for (const auto& layer : comp->allLayer()) {
                if (!layer || !isSelected(layer->id())) {
                    continue;
                }
                auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
                if (!videoLayer) {
                    continue;
                }
                const QString sourcePath = videoLayer->sourcePath().trimmed();
                if (sourcePath.isEmpty() || seen.contains(sourcePath)) {
                    continue;
                }
                seen.insert(sourcePath);
                ++selectedVideoCount;
                if (videoLayer->hasProxy()) {
                    ++selectedVideoProxyCount;
                }
            }
        }
    }
    trackCameraAction->setEnabled(isVideoSelected);
    createMotionTrackerAction->setEnabled(isVideoSelected);
    proxyMenu->setEnabled(isVideoSelected);
    generateProxyAction->setEnabled(isVideoSelected);
    revealProxyAction->setEnabled(isVideoSelected && hasProxy);
    clearProxyAction->setEnabled(isVideoSelected && hasProxy);
    generateSelectedProxyAction->setEnabled(selectedVideoCount > 1);
    clearSelectedProxyAction->setEnabled(selectedVideoCount > 1 && selectedVideoProxyCount > 0);
    saveMaskPresetAction->setEnabled(hasMask);
    loadMaskPresetAction->setEnabled(hasLayer);
    newMaskAction->setEnabled(hasLayer);
    convertMaskToShapeAction->setEnabled(hasMask);
    maskMenu->setEnabled(hasLayer);
    if (isVideoSelected) {
        proxyNoneAction->setChecked(proxyQuality == ProxyQuality::None);
        proxyQuarterAction->setChecked(proxyQuality == ProxyQuality::Quarter);
        proxyEighthAction->setChecked(proxyQuality == ProxyQuality::Eighth);
        proxyHalfAction->setChecked(proxyQuality == ProxyQuality::Half);
        proxyFullAction->setChecked(proxyQuality == ProxyQuality::Full);
    } else {
        proxyNoneAction->setChecked(false);
        proxyQuarterAction->setChecked(false);
        proxyEighthAction->setChecked(false);
        proxyHalfAction->setChecked(false);
        proxyFullAction->setChecked(false);
    }
}

void ArtifactLayerMenu::Impl::handleCreateSolid()
{
    auto service = ArtifactProjectService::instance();
    if (!ensureCurrentComposition()) {
        QWidget* parentWindow = mainWindow_ ? mainWindow_ : (menu_ ? menu_->window() : nullptr);
        QMessageBox::warning(parentWindow, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    QWidget* parentWindow = mainWindow_ ? mainWindow_ : (menu_ ? menu_->window() : nullptr);
    CreateSolidLayerSettingDialog dialog(layerCreationPlacementMode(), parentWindow);
    dialog.setModal(true);
    if (dialog.exec() != QDialog::Accepted || !service) {
        return;
    }
    service->addLayerToCurrentComposition(
        dialog.submittedParams(), true,
        dialog.submittedPlacementMode() == LayerCreationPlacementMode::Playhead);
}

void ArtifactLayerMenu::Impl::handleCreateRig()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr,
                             QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }

    const auto composition = service->currentComposition().lock();
    if (!composition) {
        return;
    }

    const QSize compositionSize = composition->settings().compositionSize();
    ArtifactSolidLayerInitParams params(uniqueLayerName(QStringLiteral("Rig Layer 1")));
    params.setWidth(std::max(1, compositionSize.width()));
    params.setHeight(std::max(1, compositionSize.height()));
    params.setColor(FloatColor(0.16f, 0.20f, 0.26f, 1.0f));
    service->addLayerToCurrentComposition(params, true,
                                           placeAtCurrentFrameRequested());

    auto* selection = ArtifactLayerSelectionManager::instance();
    const auto created = selection ? selection->currentLayer()
                                   : ArtifactAbstractLayerPtr{};
    auto *rigLayer = created
        ? dynamic_cast<ArtifactAbstract2DLayer *>(created.get())
        : nullptr;
    if (!rigLayer) {
        return;
    }

    if (!rigLayer->rig2D().rootBone()) {
        auto *root = rigLayer->addRigBone(QStringLiteral("root"));
        if (root) {
            root->setLocalPosition(QVector2D(
                static_cast<float>(compositionSize.width()) * 0.5f,
                static_cast<float>(compositionSize.height()) * 0.5f));
            root->setLength(std::max(32.0f,
                                     static_cast<float>(compositionSize.height()) * 0.18f));
        }
    }
    rigLayer->addRigPoint(QStringLiteral("root_ctrl"), QVector2D(
        static_cast<float>(compositionSize.width()) * 0.5f,
        static_cast<float>(compositionSize.height()) * 0.5f));
    if (rigLayer->rig2D().rootBone()) {
        rigLayer->rig2D().rootBone()->updateHierarchy();
    }
    rigLayer->setLayerName(QStringLiteral("Rig Layer 1"));
    rigLayer->setOpacity(0.18f);
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{composition->id().toString(), rigLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
    if (auto *app = ArtifactApplicationManager::instance()) {
        if (auto *toolManager = app->toolManager()) {
            toolManager->setActiveTool(ToolType::RigSelect);
        }
    }
}

void ArtifactLayerMenu::Impl::handleCreateQuickLayer()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* service = ArtifactProjectService::instance();
    QWidget* parentWindow = mainWindow_ ? mainWindow_ : (menu_ ? menu_->window() : nullptr);
    if (!service) {
        return;
    }

    QuickLayerCreationDialog dialog(parentWindow);
    dialog.setModal(true);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QuickLayerCreationOptions options = dialog.submittedOptions();
    auto* selection = ArtifactLayerSelectionManager::instance();
    const auto anchorLayer = selection ? selection->currentLayer()
                                       : ArtifactAbstractLayerPtr{};
    const auto currentComposition = service->currentComposition().lock();
    int anchorIndex = -1;
    if (currentComposition) {
        anchorIndex = currentComposition->allLayerRef().indexOf(anchorLayer);
    }
    if (options.imageSource && !options.imagePath.isEmpty()) {
        ArtifactImageInitParams imageParams(options.solidParams.name().toQString());
        imageParams.setImagePath(options.imagePath);
        service->addLayerToCurrentComposition(
            imageParams, true,
            options.placementMode == LayerCreationPlacementMode::Playhead);
    } else {
        service->addLayerToCurrentComposition(
            options.solidParams, true,
            options.placementMode == LayerCreationPlacementMode::Playhead);
    }
    const auto createdLayer = selection ? selection->currentLayer()
                                        : ArtifactAbstractLayerPtr{};
    if (!createdLayer) {
        return;
    }

    const auto composition = service->currentComposition().lock();
    if (!composition) {
        return;
    }

    // The project service owns layer construction. Repackage its initial append and
    // all requested additions into one existing undo macro before exposing it.
    const int createdLayerIndex =
        composition->allLayerRef().indexOf(createdLayer);
    composition->removeLayer(createdLayer->id());
    auto transaction = std::make_unique<MacroUndoCommand>(
        QStringLiteral("Create Quick Layer"));
    transaction->addChild(std::make_unique<AddLayerCommand>(composition, createdLayer));
    if (options.placementMode != LayerCreationPlacementMode::Playhead) {
        int targetIndex = 0;
        if (options.placementMode == LayerCreationPlacementMode::BeforeSelected && anchorIndex >= 0) {
            targetIndex = anchorIndex;
        } else if (options.placementMode == LayerCreationPlacementMode::AfterSelected && anchorIndex >= 0) {
            targetIndex = anchorIndex + 1;
        }
        transaction->addChild(std::make_unique<MoveLayerIndexCommand>(
            composition, createdLayer, 0, targetIndex));
    }
    if (options.maskShape != QuickLayerMaskShape::None) {
        std::vector<LayerMask> masks;
        masks.push_back(quickLayerMask(options));
        transaction->addChild(std::make_unique<MaskEditCommand>(
            createdLayer, std::vector<LayerMask>{}, std::move(masks)));
    }
    if (options.envelope.enabled) {
        transaction->addChild(std::make_unique<SetLayerEffectEnvelopeCommand>(
            createdLayer, createdLayer->effectEnvelope(), options.envelope));
    }
    bool pushed = false;
    if (auto* manager = UndoManager::instance()) {
        pushed = manager->push(std::move(transaction));
    }
    if (!pushed) {
        if (!composition->containsLayerById(createdLayer->id())) {
            composition->appendLayerTop(createdLayer);
            if (createdLayerIndex >= 0) {
                composition->moveLayerToIndex(createdLayer->id(),
                                              createdLayerIndex);
            }
            composition->changed();
        }
    }
}

void ArtifactLayerMenu::Impl::handleCreateNull()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactNullLayerInitParams params(uniqueLayerName(u8"Null 1"));
    auto* service = ArtifactProjectService::instance();
    if (auto comp = service->currentComposition().lock()) {
        auto size = comp->settings().compositionSize();
        params.setWidth(size.width());
        params.setHeight(size.height());
    }
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateConstruction()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    ArtifactLayerInitParams params(uniqueLayerName(u8"Construction Layer 1"), LayerType::Construction);
    if (auto* service = ArtifactProjectService::instance()) {
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
    }
}

void ArtifactLayerMenu::Impl::handleCreateAdjust()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactLayerInitParams params(uniqueLayerName(u8"Adjustment Layer 1"), LayerType::Adjustment);
    ArtifactProjectService::instance()->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateText()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactTextLayerInitParams params(uniqueLayerName(u8"Text 1"));
    ArtifactProjectService::instance()->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateParticle()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactLayerInitParams params(uniqueLayerName(u8"2D Particle 1"), LayerType::Particle);
    ArtifactProjectService::instance()->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateMpmSand()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("MPM Sand 1")),
                                   LayerType::MpmSand2D);
    auto *service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    if (!composition) {
        return;
    }
    const auto previousLayerCount = composition->allLayer().size();
    service->addLayerToCurrentComposition(
        params, true, placeAtCurrentFrameRequested());
    if (composition->allLayer().size() == previousLayerCount) {
        QMessageBox::warning(
            menu_ ? menu_->window() : nullptr,
            QStringLiteral("Layer"),
            TranslationManager::instance().tr(
                QStringLiteral("dialog.layer.add_failed"),
                QStringLiteral("レイヤーの追加に失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleCreateParticle3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    ArtifactLayerInitParams params(uniqueLayerName(u8"3D Particle 1"), LayerType::Particle3D);
    ArtifactProjectService::instance()->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreatePaint()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Paint Layer 1")),
                                   LayerType::Paint);
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateFormParticle()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Form Particle 1")),
                                   LayerType::FormParticle);
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

    const auto created = ArtifactLayerSelectionManager::instance()
        ? ArtifactLayerSelectionManager::instance()->currentLayer()
        : ArtifactAbstractLayerPtr{};
    if (const auto formLayer = ArtifactCore::dynamicPointerCast<ArtifactFormParticleLayer>(created)) {
        formLayer->loadPreset(QStringLiteral("dotGrid"));
    }
}

void ArtifactLayerMenu::Impl::handleCreateProcedural3D(Procedural3DLayerKind kind)
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    const QString baseName = kind == Procedural3DLayerKind::Terrain
        ? QStringLiteral("Terrain 1")
        : (kind == Procedural3DLayerKind::TextExtrude
            ? QStringLiteral("Text 3D 1")
            : QStringLiteral("Path Tube 1"));
    ArtifactLayerInitParams params(uniqueLayerName(baseName), LayerType::Procedural3D);
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

    const auto created = ArtifactLayerSelectionManager::instance()
        ? ArtifactLayerSelectionManager::instance()->currentLayer()
        : ArtifactAbstractLayerPtr{};
    if (const auto layer = ArtifactCore::dynamicPointerCast<ArtifactProcedural3DLayer>(created)) {
        layer->loadPreset(kind == Procedural3DLayerKind::Terrain
                              ? QStringLiteral("lowPolyTerrain")
                              : (kind == Procedural3DLayerKind::TextExtrude
                                     ? QStringLiteral("beveledText3D")
                                     : QStringLiteral("neonPathTube")));
    }
}

void ArtifactLayerMenu::Impl::handleCreateCamera()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* const service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }

    QWidget* parentWindow = mainWindow_ ? mainWindow_ : (menu_ ? menu_->window() : nullptr);
    CreateCameraLayerDialog dialog(parentWindow);
    dialog.setModal(true);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    ArtifactCameraLayerInitParams params;
    params.setName(UniString(dialog.cameraName().trimmed().isEmpty()
                                 ? uniqueLayerName(u8"Camera 1")
                                 : dialog.cameraName()));

    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto camera = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(selectionManager->currentLayer())
        : nullptr;
    if (!camera) {
        return;
    }

    camera->setZoom(dialog.zoom());
    camera->setFocusDistance(dialog.focusDistance());
            camera->setAperture(dialog.apertureF());
    camera->setDepthOfField(dialog.depthOfFieldEnabled());
    camera->setMotionBlur(dialog.motionBlur());
    camera->setBlurAmount(dialog.blurAmount());
    // Focal length (35mm-equivalent) drives manual FOV, keeping the dialog
    // preset unit system intact through to the layer.
    camera->setFocalLength(dialog.focalLength());
    const auto cameraPosition = camera->position3D();
    camera->setPosition3D({cameraPosition.x, cameraPosition.y,
                           std::max(1.0f, dialog.zoom().value)});
    camera->setLocked(dialog.cameraLocked());
}

void ArtifactLayerMenu::Impl::handleCreateLight()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer",
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* const service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }

    QWidget* const parentWindow = menu_ ? menu_->window() : nullptr;
    CreateLightLayerDialog dialog(parentWindow);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    ArtifactLayerInitParams params(
        uniqueLayerName(dialog.lightName().isEmpty() ? QStringLiteral("Light 1")
                                                     : dialog.lightName()),
                                   LayerType::Light);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

    auto* const app = ArtifactApplicationManager::instance();
    auto* const selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto light = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactLightLayer>(selectionManager->currentLayer())
        : ArtifactLightLayerPtr{};
    if (light) {
        dialog.applyTo(*light);
    }
}

void ArtifactLayerMenu::Impl::handleCreateAudio(bool spatial)
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    const QString path = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_audio"), QStringLiteral("オーディオを選択")),
        QString(),
        QStringLiteral("WAV Audio (*.wav);;All Files (*.*)"));
    if (path.isEmpty()) {
        return;
    }

    ArtifactAudioInitParams params(uniqueLayerName(QFileInfo(path).baseName()),
                                   spatial ? LayerType::SpatialAudio : LayerType::Audio);
    params.setAudioPath(path);
    ArtifactProjectService::instance()->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateSvg()
{
    auto* service = ArtifactProjectService::instance();
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    if (!service) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.svg_select"), QStringLiteral("SVGを選択")),
        QString(),
        QStringLiteral("SVG (*.svg);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }
    if (!filePath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr,
                             QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.svg_select_prompt"), QStringLiteral("SVG ファイルを選択してください。")));
        return;
    }
    QSvgRenderer validator(filePath);
    if (!validator.isValid()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr,
                             QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.svg_load_failed"), QStringLiteral("SVG を読み込めませんでした。")));
        return;
    }

    const QString layerName = uniqueLayerName(QFileInfo(filePath).completeBaseName());
    service->importAssetsFromPathsAsync(QStringList{filePath}, [service, layerName](QStringList importedPaths) {
        if (!service || importedPaths.isEmpty()) {
            return;
        }
        ArtifactSvgInitParams params(layerName);
        params.setSvgPath(importedPaths.first());
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
    });
}

void ArtifactLayerMenu::Impl::handleCreateGaussianSplat()
{
    auto* service = ArtifactProjectService::instance();
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    if (!service) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.gaussian_splat_select"), QStringLiteral("Gaussian Splat (.ply) を選択")),
        QString(),
        QStringLiteral("PLY (*.ply);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }

    ArtifactGaussianSplatLayerInitParams params(
        uniqueLayerName(QFileInfo(filePath).completeBaseName()));
    params.setSourcePath(filePath);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

namespace {

// An imported camera or light arrives as the world matrix of the node that
// carries it. ufbx leaves the FBX attribute axes alone, and an FBX camera
// points down its local +X (ufbx.h, `ufbx_load_opts.target_camera_axes`),
// while ArtifactCameraLayer documents the -Z forward convention every layer
// uses. Rotating the imported matrix by -90 degrees about its local Y turns
// one into the other; AnimatableTransform3D then composes the split rotation
// as Rz * Ry * Rx.
void applyImportedSceneTransform(ArtifactAbstractLayer& layer,
                                 const float* transform)
{
  QMatrix4x4 placed;
  placed.setRow(0, QVector4D(transform[0], transform[1], transform[2],
                             transform[3]));
  placed.setRow(1, QVector4D(transform[4], transform[5], transform[6],
                             transform[7]));
  placed.setRow(2, QVector4D(transform[8], transform[9], transform[10],
                             transform[11]));
  placed.setRow(3, QVector4D(0.0f, 0.0f, 0.0f, 1.0f));
  QMatrix4x4 forwardToView;
  forwardToView.rotate(-90.0f, 0.0f, 1.0f, 0.0f);
  placed = placed * forwardToView;

  layer.setPosition3D({placed(0, 3), placed(1, 3), placed(2, 3)});

  constexpr float radiansToDegrees = 57.29577951308232f;
  const float m20 = placed(2, 0);
  const float rotationY = std::asin(std::clamp(-m20, -1.0f, 1.0f));
  float rotationX = 0.0f;
  float rotationZ = 0.0f;
  if (std::abs(m20) > 0.9999f) {
    // Looking straight up or down: X and Z share an axis, so the pair is not
    // separable. Keeping X at zero preserves the Y the matrix encodes.
    rotationZ = std::atan2(-placed(0, 1), placed(1, 1));
  } else {
    rotationX = std::atan2(placed(2, 1), placed(2, 2));
    rotationZ = std::atan2(placed(1, 0), placed(0, 0));
  }
  layer.setRotation3D(QVector3D(rotationX * radiansToDegrees,
                                rotationY * radiansToDegrees,
                                rotationZ * radiansToDegrees));
}

} // namespace

// Creates one camera layer and one light layer per camera/light the imported
// scene declares, named after the FBX node that carries it. The parse behind
// the 3D model layer is owned by that layer, so the file is read once more
// here; the extra pass only runs when the scene has cameras or lights.
void createImportedSceneLayers(ArtifactProjectService* service,
                               const QString& modelPath)
{
  if (!service || modelPath.isEmpty()) {
    return;
  }
  ArtifactCore::MeshImporter importer;
  if (!importer.importMeshFromFile(UniString(modelPath))) {
    return;
  }
  const auto& cameras = importer.importedCameras();
  const auto& lights = importer.importedLights();
  if (cameras.empty() && lights.empty()) {
    return;
  }

  auto* app = ArtifactApplicationManager::instance();
  auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
  const ArtifactAbstractLayerPtr modelLayer = selectionManager
      ? selectionManager->currentLayer()
      : ArtifactAbstractLayerPtr{};
  const QString sceneName = QFileInfo(modelPath).completeBaseName();

  for (const ArtifactCore::MeshImporter::ImportedCamera& camera : cameras) {
    const QString importedName = camera.name.toQString().trimmed();
    ArtifactCameraLayerInitParams params;
    params.setName(UniString(uniqueLayerName(importedName.isEmpty()
        ? QStringLiteral("%1 Camera").arg(sceneName)
        : importedName)));
    service->addLayerToCurrentComposition(params, true,
                                          placeAtCurrentFrameRequested());
    const auto layer = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactCameraLayer>(
              selectionManager->currentLayer())
        : ArtifactCameraLayerPtr{};
    if (!layer) {
      continue;
    }
    const bool orthographic =
        camera.projection ==
        ArtifactCore::MeshImporter::ImportedCameraProjection::Orthographic;
    layer->setProjectionMode(orthographic ? ProjectionMode::Orthographic
                                          : ProjectionMode::Perspective);
    if (orthographic) {
      layer->setOrthoWidth(
          ArtifactCore::Units::Pixels{camera.orthographicWidth});
      layer->setOrthoHeight(
          ArtifactCore::Units::Pixels{camera.orthographicHeight});
    } else {
      layer->setFov(ArtifactCore::Units::Degrees{camera.verticalFovDegrees});
    }
    layer->setNearClipPlane(ArtifactCore::Units::Pixels{camera.nearPlane});
    layer->setFarClipPlane(ArtifactCore::Units::Pixels{camera.farPlane});
    applyImportedSceneTransform(*layer, camera.transform);
  }

  for (const ArtifactCore::MeshImporter::ImportedLight& light : lights) {
    const QString importedName = light.name.toQString().trimmed();
    ArtifactLayerInitParams params(
        uniqueLayerName(importedName.isEmpty()
            ? QStringLiteral("%1 Light").arg(sceneName)
            : importedName),
        LayerType::Light);
    service->addLayerToCurrentComposition(params, true,
                                          placeAtCurrentFrameRequested());
    const auto layer = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactLightLayer>(
              selectionManager->currentLayer())
        : ArtifactLightLayerPtr{};
    if (!layer) {
      continue;
    }
    switch (light.type) {
      case ArtifactCore::MeshImporter::ImportedLightType::Directional:
        layer->setLightType(LightType::Parallel);
        break;
      case ArtifactCore::MeshImporter::ImportedLightType::Spot:
        layer->setLightType(LightType::Spot);
        break;
      case ArtifactCore::MeshImporter::ImportedLightType::Area:
        layer->setLightType(LightType::Area);
        break;
      case ArtifactCore::MeshImporter::ImportedLightType::Volume:
      case ArtifactCore::MeshImporter::ImportedLightType::Point:
      default:
        // No volume light type exists yet; a point light is the closest
        // placement-preserving stand-in.
        layer->setLightType(LightType::Point);
        break;
    }
    // ufbx reports intensity relative to the FBX 100% default, and the layer
    // stores a percentage of that same reference.
    layer->setColor(ArtifactCore::FloatColor(
        light.color[0], light.color[1], light.color[2], 1.0f));
    layer->setIntensity(
        ArtifactCore::Units::Percent{light.intensity * 100.0f});
    layer->setConeAngle(
        ArtifactCore::Units::Degrees{light.outerConeDegrees});
    layer->setConeFeather(
        ArtifactCore::Units::Degrees{light.innerConeDegrees});
    layer->setCastsShadows(light.castsShadows);
    applyImportedSceneTransform(*layer, light.transform);
  }

  // The requested layer is the model, not the last camera or light created
  // while building the extra layers.
  if (selectionManager && modelLayer) {
    selectionManager->selectLayer(modelLayer);
  }
}

void ArtifactLayerMenu::Impl::handleCreateModel3D()
{
    auto* service = ArtifactProjectService::instance();
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    if (!service) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_3d_model"), QStringLiteral("3Dモデルを選択")),
        QString(),
        QStringLiteral("3D Models (%1);;All Files (*.*)").arg(
            ArtifactCore::FileTypeDetector::suffixPatterns(
                ArtifactCore::FileCapability::Model3D)));
    if (filePath.isEmpty()) {
        return;
    }

    const QString layerName = uniqueLayerName(QFileInfo(filePath).completeBaseName());
    service->importAssetsFromPathsAsync(QStringList{filePath}, [service, layerName](QStringList importedPaths) {
        if (!service || importedPaths.isEmpty()) {
            return;
        }
        ArtifactModel3DLayerInitParams params(layerName);
        params.setModelPath(importedPaths.first());
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
    createImportedSceneLayers(service, importedPaths.first());
    });
}

void ArtifactLayerMenu::Impl::handleExportModel3DUsd()
{
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto modelLayer = selectionManager
        ? ArtifactCore::dynamicPointerCast<Artifact3DLayer>(
              selectionManager->currentLayer())
        : nullptr;
    if (!modelLayer || !modelLayer->hasExportableUsdSource()) {
        QMessageBox::information(
            menu_ ? menu_->window() : nullptr, QStringLiteral("USD Export"),
            TranslationManager::instance().tr(
                QStringLiteral("dialog.layer.usd_export_requires_usd_layer"),
                QStringLiteral("選択中のレイヤーは USD ファイル由来ではありません。")));
        return;
    }

    const QString sourcePath = modelLayer->sourcePath();
    const QString suggestedName =
        QFileInfo(sourcePath).completeBaseName() + QStringLiteral(".usdz");
    const QString filePath = QFileDialog::getSaveFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(
            QStringLiteral("dialog.layer.usd_export_title"),
            QStringLiteral("USDを書き出し")),
        QFileInfo(sourcePath).absolutePath() + QLatin1Char('/') + suggestedName,
        QStringLiteral("USD (*.usdc *.usda *.usdz);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }
    QString resolvedPath = filePath;
    const QString suffix = QFileInfo(resolvedPath).suffix().toLower();
    if (suffix != QStringLiteral("usdc") && suffix != QStringLiteral("usda") &&
        suffix != QStringLiteral("usdz")) {
        resolvedPath += QStringLiteral(".usdc");
    }

    if (!modelLayer->exportSourceUsd(resolvedPath)) {
        QMessageBox::warning(
            menu_ ? menu_->window() : nullptr, QStringLiteral("USD Export"),
            TranslationManager::instance().tr(
                QStringLiteral("dialog.layer.usd_export_failed"),
                QStringLiteral("USD を書き出せませんでした。")));
    }
}

void ArtifactLayerMenu::Impl::handleCreatePlane3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Plane 1")),
                                                  FixedGeometry3D::Plane);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateBox3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Box 1")),
                                                  FixedGeometry3D::Cube);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateSphere3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Sphere 1")),
                                                  FixedGeometry3D::Sphere);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateCylinder3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Cylinder 1")),
                                                  FixedGeometry3D::Cylinder);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateCone3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Cone 1")),
                                                  FixedGeometry3D::Cone);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateTorus3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Torus 1")),
                                                  FixedGeometry3D::Torus);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreateCapsule3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Capsule 1")),
                                                  FixedGeometry3D::Capsule);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCreatePyramid3D()
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    ArtifactFixedGeometry3DLayerInitParams params(uniqueLayerName(QStringLiteral("3D Pyramid 1")),
                                                  FixedGeometry3D::Pyramid);
    service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
}

void ArtifactLayerMenu::Impl::handleCycleLayerCreation(bool reverse)
{
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }

    enum class Preset { Solid, Null, Construction, Adjust, Text, Particle, Camera, Light };
    static int lastIndex = -1;
    static std::chrono::steady_clock::time_point lastAt{};
    const auto now = std::chrono::steady_clock::now();
    const bool armed = lastAt.time_since_epoch().count() > 0 &&
                       (now - lastAt) <= std::chrono::seconds(4);
    constexpr int count = 8;
    if (!armed) {
        lastIndex = reverse ? count - 1 : 0;
    } else {
        lastIndex = reverse ? (lastIndex - 1 + count) % count : (lastIndex + 1) % count;
    }
    lastAt = now;

    switch (static_cast<Preset>(lastIndex)) {
    case Preset::Solid: {
        ArtifactSolidLayerInitParams params(uniqueLayerName(QStringLiteral("Solid 1")));
        params.setColor(FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Null: {
        ArtifactNullLayerInitParams params(uniqueLayerName(QStringLiteral("Null 1")));
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Construction: {
        ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Construction 1")),
                                      LayerType::Construction);
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Adjust: {
        ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Adjustment Layer 1")),
                                      LayerType::Adjustment);
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Text: {
        ArtifactTextLayerInitParams params(uniqueLayerName(QStringLiteral("Text 1")));
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Particle: {
        ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("2D Particle 1")),
                                      LayerType::Particle);
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Camera: {
        ArtifactCameraLayerInitParams params;
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    case Preset::Light: {
        ArtifactLayerInitParams params(uniqueLayerName(QStringLiteral("Light 1")),
                                      LayerType::Light);
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());
        break;
    }
    }
}

void ArtifactLayerMenu::Impl::handleCycleShapeCreation(bool reverse)
{
    static int lastIndex = -1;
    static std::chrono::steady_clock::time_point lastAt{};
    const auto now = std::chrono::steady_clock::now();
    const bool armed = lastAt.time_since_epoch().count() > 0 &&
                       (now - lastAt) <= std::chrono::seconds(4);
    constexpr int count = 12;
    if (!armed) {
        lastIndex = reverse ? count - 1 : 0;
    } else {
        lastIndex = reverse ? (lastIndex - 1 + count) % count : (lastIndex + 1) % count;
    }
    lastAt = now;

    switch (lastIndex) {
    case 0: handleCreateShape(ShapeType::Rect, QStringLiteral("Shape 1")); return;
    case 1: handleCreateShape(ShapeType::Ellipse, QStringLiteral("Ellipse 1")); return;
    case 2: handleCreateShape(ShapeType::Triangle, QStringLiteral("Triangle 1")); return;
    case 3: handleCreateShape(ShapeType::Square, QStringLiteral("Square 1")); return;
    case 4: handleCreateShape(ShapeType::Polygon, QStringLiteral("Polygon 1")); return;
    case 5: handleCreateShape(ShapeType::Star, QStringLiteral("Star 1")); return;
    case 6: handleCreateShape(ShapeType::Line, QStringLiteral("Line 1")); return;
    case 7: handleCreateShape(ShapeType::Arrow, QStringLiteral("Arrow 1")); return;
    case 8: handleCreateShape(ShapeType::Heart, QStringLiteral("Heart 1")); return;
    case 9: handleCreateShape(ShapeType::Diamond, QStringLiteral("Diamond 1")); return;
    case 10: handleCreateShape(ShapeType::Gear, QStringLiteral("Gear 1")); return;
    case 11: handleCreateShape(ShapeType::Cross, QStringLiteral("Cross 1")); return;
    }
}

void ArtifactLayerMenu::Impl::handleCreateShape(ShapeType type, const QString& nameBase)
{
    auto* service = ArtifactProjectService::instance();
    if (!ensureCurrentComposition()) {
        QMessageBox::warning(menu_ ? menu_->window() : nullptr, "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }
    if (!service) {
        return;
    }

    ArtifactLayerInitParams params(uniqueLayerName(nameBase), LayerType::Shape);
        service->addLayerToCurrentComposition(params, true, placeAtCurrentFrameRequested());

    if (auto* app = ArtifactApplicationManager::instance()) {
        if (auto* selectionManager = app->layerSelectionManager()) {
            if (auto current = selectionManager->currentLayer()) {
                if (auto shapeLayer = ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(current)) {
                    shapeLayer->setShapeType(type);
                    // A design line is a one-dimensional stroke.  Keep the
                    // default compact and immediately legible instead of
                    // inheriting the generic shape's square bounds.
                    if (type == ShapeType::Line) {
                        shapeLayer->setSize(240, 1);
                    } else if (type == ShapeType::Arrow) {
                        shapeLayer->setStarInnerRadius(0.30f);
                    } else if (type == ShapeType::Heart) {
                        shapeLayer->setStarInnerRadius(0.50f);
                    } else if (type == ShapeType::Gear) {
                        shapeLayer->setPolygonSides(8);
                        shapeLayer->setStarInnerRadius(0.70f);
                    } else if (type == ShapeType::Cross) {
                        shapeLayer->setStarInnerRadius(0.32f);
                    }
                }
            }
        }
    }
}

void ArtifactLayerMenu::Impl::handleDuplicateLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    if (!service->duplicateLayerInCurrentComposition(selectedLayerId_)) {
        QMessageBox::warning(menu_->window(), "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.duplicate_failed"), QStringLiteral("レイヤー複製に失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleRenameLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    const QString layerName = service->layerNameInCurrentComposition(selectedLayerId_);

    bool ok = false;
    const QString newName = ArtifactRenameDialog::getName(
        menu_->window(), ArtifactRenameTarget::Layer, layerName,
        QStringLiteral("Layer Menu / Selected Layer"), {}, {}, &ok);
    if (!ok) return;
    if (!service->renameLayerInCurrentComposition(selectedLayerId_, newName)) {
        QMessageBox::warning(menu_->window(), "Layer", TranslationManager::instance().tr(QStringLiteral("dialog.layer.rename_failed"), QStringLiteral("レイヤー名の変更に失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleDeleteLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    auto comp = service->currentComposition().lock();
    if (!comp) return;
    const QString message = service->layerRemovalConfirmationMessage(comp->id(), selectedLayerId_);
    if (!ArtifactMessageBox::confirmDelete(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.delete"), QStringLiteral("レイヤー削除")), message)) {
        return;
    }
    if (!service->removeLayerFromComposition(comp->id(), selectedLayerId_)) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("dialog.layer.delete_failed_title"), QStringLiteral("削除失敗")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.delete_failed"), QStringLiteral("レイヤー削除に失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleToggleVisible()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    auto comp = service->currentComposition().lock();
    if (!comp) return;
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) return;
    auto command = std::make_unique<SetLayerVisibilityCommand>(
        layer, !layer->isVisible());
    if (auto* manager = UndoManager::instance()) {
        if (!manager->push(std::move(command))) return;
    } else {
        command->redo();
        if (!command->lastOperationSucceeded()) return;
    }
}

void ArtifactLayerMenu::Impl::handleToggleLock()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    auto comp = service->currentComposition().lock();
    if (!comp) return;
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) return;
    auto command = std::make_unique<SetLayerLockCommand>(
        layer, !layer->isLocked());
    if (auto* manager = UndoManager::instance()) {
        if (!manager->push(std::move(command))) return;
    } else {
        command->redo();
        if (!command->lastOperationSucceeded()) return;
    }
}

void ArtifactLayerMenu::Impl::handleToggleSolo()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    auto comp = service->currentComposition().lock();
    if (!comp) return;
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) return;
    auto command = std::make_unique<SetLayerSoloCommand>(
        layer, !layer->isSolo());
    if (auto* manager = UndoManager::instance()) {
        if (!manager->push(std::move(command))) return;
    } else {
        command->redo();
        if (!command->lastOperationSucceeded()) return;
    }
}

void ArtifactLayerMenu::Impl::handleToggleShy()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    auto comp = service->currentComposition().lock();
    if (!comp) return;
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) return;
    auto command = std::make_unique<SetLayerShyCommand>(
        layer, !layer->isShy());
    if (auto* manager = UndoManager::instance()) {
        if (!manager->push(std::move(command))) return;
    } else {
        command->redo();
        if (!command->lastOperationSucceeded()) return;
    }
}

void ArtifactLayerMenu::Impl::handleSetLayerCachePolicy(int policy)
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) {
        return;
    }
    const QString propertyPath = QStringLiteral("layer.cachePolicy");
    const auto property = layer->getProperty(propertyPath);
    if (!property) {
        return;
    }
    const QVariant before = property->getValue();
    const QVariant after = policy;
    if (before == after) {
        return;
    }
    auto* manager = UndoManager::instance();
    if (manager) {
        if (!manager->push(std::make_unique<SetLayerPropertyValueCommand>(
                layer, propertyPath, before, after,
                QStringLiteral("Change Layer Cache Policy")))) {
            return;
        }
    } else if (!layer->setLayerPropertyValue(propertyPath, after)) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleSoloOnlySelected()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    service->smartSoloOnlyLayerInCurrentComposition(selectedLayerId_);
}

void ArtifactLayerMenu::Impl::handleSetProxyQuality(ProxyQuality quality)
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    auto videoLayer = layer ? ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) : nullptr;
    if (!videoLayer || videoLayer->proxyQuality() == quality) {
        return;
    }
    const QString propertyPath = QStringLiteral("video.proxyQuality");
    const auto property = videoLayer->getProperty(propertyPath);
    if (!property) {
        return;
    }
    const QVariant before = property->getValue();
    const QVariant after = static_cast<int>(quality);
    auto* manager = UndoManager::instance();
    if (manager) {
        if (!manager->push(std::make_unique<SetLayerPropertyValueCommand>(
                videoLayer, propertyPath, before, after,
                QStringLiteral("Change Proxy Quality")))) {
            return;
        }
    } else if (!videoLayer->setLayerPropertyValue(propertyPath, after)) {
        return;
    }
    videoLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{comp->id().toString(), videoLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
}

void ArtifactLayerMenu::Impl::handleGenerateProxy()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    auto videoLayer = layer ? ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) : nullptr;
    if (!videoLayer) {
        return;
    }
    const QString sourcePath = videoLayer->sourcePath().trimmed();
    if (sourcePath.isEmpty()) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.source_file_missing"), QStringLiteral("Source file が見つかりません。")));
        return;
    }

    auto* window = qobject_cast<QWidget*>(mainWindow_);
    if (!window) {
        return;
    }
    setDockVisible(window, QStringLiteral("Project"), true);
    activateDock(window, QStringLiteral("Project"));

    auto* projectDock = window->findChild<ArtifactProjectManagerWidget*>(QStringLiteral("artifactProjectManagerWidget"));
    if (!projectDock) {
        const auto docks = window->findChildren<ArtifactProjectManagerWidget*>();
        if (!docks.isEmpty()) {
            projectDock = docks.first();
        }
    }
    if (!projectDock) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_dock_missing"), QStringLiteral("Project dock が見つかりません。")));
        return;
    }

    const auto found = projectDock->selectItemsByFilePaths(QStringList{sourcePath});
    if (!found) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.source_select_failed"), QStringLiteral("Source file を Project で選択できませんでした。")));
        return;
    }
    projectDock->generateProxyForSelection();
}

void ArtifactLayerMenu::Impl::handleRevealProxy()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    auto videoLayer = layer ? ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) : nullptr;
    if (!videoLayer) {
        return;
    }
    const QString proxyPath = videoLayer->proxyPath();
    if (proxyPath.isEmpty() || !QFileInfo::exists(proxyPath)) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_proxy_to_show"), QStringLiteral("表示できるプロキシがありません。")));
        return;
    }
    const QString folder = QFileInfo(proxyPath).absolutePath();
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder))) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_folder_open_failed"), QStringLiteral("プロキシフォルダを開けませんでした。")));
    }
}

void ArtifactLayerMenu::Impl::handleClearProxy()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    auto videoLayer = layer ? ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) : nullptr;
    if (!videoLayer) {
        return;
    }
    const QString proxyPath = videoLayer->proxyPath();
    if (proxyPath.isEmpty()) {
        return;
    }
    auto* window = qobject_cast<QWidget*>(mainWindow_);
    auto* manager = window ? window->findChild<ArtifactProjectManagerWidget*>(QStringLiteral("artifactProjectManagerWidget")) : nullptr;
    if (manager) {
        if (!manager->clearProxyForFilePath(videoLayer->sourcePath())) {
            QMessageBox::warning(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_delete_failed"), QStringLiteral("プロキシファイルを削除できませんでした。")));
        }
        return;
    }
    if (QFileInfo::exists(proxyPath) && !QFile::remove(proxyPath)) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.proxy_delete_failed"), QStringLiteral("プロキシファイルを削除できませんでした。")));
        return;
    }
    videoLayer->clearProxy();
    videoLayer->changed();
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{comp->id().toString(), videoLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
}

QStringList ArtifactLayerMenu::Impl::selectedVideoSourcePathsInCurrentComposition() const
{
    QStringList sourcePaths;
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    auto* service = ArtifactProjectService::instance();
    if (!selectionManager || !service) {
        return sourcePaths;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return sourcePaths;
    }

    const auto selected = selectionManager->selectedLayers();
    auto isSelected = [&selected](const LayerID& id) {
        for (const auto& layer : selected) {
            if (layer && layer->id() == id) {
                return true;
            }
        }
        return false;
    };

    QSet<QString> seen;
    for (const auto& layer : comp->allLayer()) {
        if (!layer || !isSelected(layer->id())) {
            continue;
        }
        auto videoLayer = ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer);
        if (!videoLayer) {
            continue;
        }
        const QString sourcePath = videoLayer->sourcePath().trimmed();
        if (sourcePath.isEmpty() || seen.contains(sourcePath)) {
            continue;
        }
        seen.insert(sourcePath);
        sourcePaths.push_back(sourcePath);
    }

    return sourcePaths;
}

void ArtifactLayerMenu::Impl::handleGenerateSelectedProxies()
{
    const QStringList sourcePaths = selectedVideoSourcePathsInCurrentComposition();
    if (sourcePaths.size() <= 1) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_multiple_video"), QStringLiteral("複数の動画レイヤーを選択してください。")));
        return;
    }

    auto* window = qobject_cast<QWidget*>(mainWindow_);
    if (!window) {
        return;
    }
    setDockVisible(window, QStringLiteral("Project"), true);
    activateDock(window, QStringLiteral("Project"));

    auto* projectDock = window->findChild<ArtifactProjectManagerWidget*>(QStringLiteral("artifactProjectManagerWidget"));
    if (!projectDock) {
        const auto docks = window->findChildren<ArtifactProjectManagerWidget*>();
        if (!docks.isEmpty()) {
            projectDock = docks.first();
        }
    }
    if (!projectDock) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_dock_missing"), QStringLiteral("Project dock が見つかりません。")));
        return;
    }

    for (const QString& sourcePath : sourcePaths) {
        projectDock->generateProxyForFilePath(sourcePath);
    }
}

void ArtifactLayerMenu::Impl::handleClearSelectedProxies()
{
    const QStringList sourcePaths = selectedVideoSourcePathsInCurrentComposition();
    if (sourcePaths.size() <= 1) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_multiple_video"), QStringLiteral("複数の動画レイヤーを選択してください。")));
        return;
    }

    auto* window = qobject_cast<QWidget*>(mainWindow_);
    if (!window) {
        return;
    }
    auto* projectDock = window->findChild<ArtifactProjectManagerWidget*>(QStringLiteral("artifactProjectManagerWidget"));
    if (!projectDock) {
        const auto docks = window->findChildren<ArtifactProjectManagerWidget*>();
        if (!docks.isEmpty()) {
            projectDock = docks.first();
        }
    }
    if (!projectDock) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.project_dock_missing"), QStringLiteral("Project dock が見つかりません。")));
        return;
    }

    bool anyCleared = false;
    for (const QString& sourcePath : sourcePaths) {
        anyCleared = projectDock->clearProxyForFilePath(sourcePath) || anyCleared;
    }
    if (!anyCleared) {
        QMessageBox::information(menu_->window(), QStringLiteral("Proxy"), TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_proxy_to_delete"), QStringLiteral("削除できるプロキシがありませんでした。")));
    }
}

void ArtifactLayerMenu::Impl::handleSaveMaskPreset()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer || !layer->hasMasks()) {
        QMessageBox::information(menu_->window(), QStringLiteral("Mask Preset"),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_mask_to_save"), QStringLiteral("保存するマスクがありません。")));
        return;
    }

    const QString filePath = QFileDialog::getSaveFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.mask_preset_save"), QStringLiteral("マスクプリセットを保存")),
        QString(),
        QStringLiteral("Mask Preset (*.mask.json *.json);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }
    QString resolvedPath = filePath;
    if (!resolvedPath.endsWith(QStringLiteral(".mask.json"), Qt::CaseInsensitive) &&
        !resolvedPath.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        resolvedPath += QStringLiteral(".mask.json");
    }

    LayerMask mask;
    for (int i = 0; i < layer->maskCount(); ++i) {
        const LayerMask sourceMask = layer->mask(i);
        for (int p = 0; p < sourceMask.maskPathCount(); ++p) {
            mask.addMaskPath(sourceMask.maskPath(p));
        }
    }

    if (!ArtifactPresetManager::saveMaskPreset(mask, resolvedPath)) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Mask Preset"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.mask_preset_save_failed"), QStringLiteral("マスクプリセットを保存できませんでした。")));
    }
}

void ArtifactLayerMenu::Impl::handleCreateMaskFromText()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }

    auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(
        comp->layerById(selectedLayerId_));
    if (!textLayer) {
        return;
    }

    const LayerMask mask = textLayer->createMaskFromText();
    if (!mask.isEnabled() || mask.maskPathCount() == 0) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.text_mask"), QStringLiteral("テキストマスク")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_text_to_mask"), QStringLiteral("マスク化できる文字がありません。")));
        return;
    }

    const int maskIndex = textLayer->maskCount();
    if (!applyLayerMenuUndoCommand(std::make_unique<AddLayerMaskCommand>(
            textLayer, mask, maskIndex))) {
        QMessageBox::warning(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.text_mask"), QStringLiteral("テキストマスク")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.text_mask_failed"), QStringLiteral("テキストマスクを適用できませんでした。")));
        return;
    }
}

void ArtifactLayerMenu::Impl::handleNewMask()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }

    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) {
        return;
    }

    const auto size = layer->sourceSize();
    if (size.width <= 0 || size.height <= 0) {
        return;
    }

    MaskPath path;
    path.addVertex({QPointF(0.0, 0.0), {}, {}});
    path.addVertex({QPointF(size.width, 0.0), {}, {}});
    path.addVertex({QPointF(size.width, size.height), {}, {}});
    path.addVertex({QPointF(0.0, size.height), {}, {}});
    path.setClosed(true);

    LayerMask mask;
    mask.addMaskPath(path);

    const int maskIndex = layer->maskCount();
    if (!applyLayerMenuUndoCommand(std::make_unique<AddLayerMaskCommand>(
            layer, mask, maskIndex))) {
        QMessageBox::warning(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.new_mask"), QStringLiteral("新規マスク")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.new_mask_failed"), QStringLiteral("新規マスクを作成できませんでした。")));
        return;
    }
}

void ArtifactLayerMenu::Impl::handleConvertShapeToMask()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto shapeLayer = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!shapeLayer) {
        return;
    }

    const LayerMask convertedMask = shapeLayer->createMaskFromShape();
    if (convertedMask.maskPathCount() == 0) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.shape_to_mask"), QStringLiteral("シェイプをマスクに変換")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_convertible_path"), QStringLiteral("変換可能なパスがありません。")));
        return;
    }

    const int maskIndex = shapeLayer->maskCount();
    if (!applyLayerMenuUndoCommand(std::make_unique<AddLayerMaskCommand>(
            shapeLayer, convertedMask, maskIndex))) {
        QMessageBox::warning(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.shape_to_mask"), QStringLiteral("シェイプをマスクに変換")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.shape_to_mask_failed"), QStringLiteral("シェイプをマスクへ変換できませんでした。")));
        return;
    }
}

void ArtifactLayerMenu::Impl::handleLinkShapeToMask()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto shapeLayer = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!shapeLayer) {
        return;
    }
    if (shapeLayer->shapeMaskLiveLink()) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.link_shape_to_mask"), QStringLiteral("シェイプをマスクにリンク")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.already_live_linked"), QStringLiteral("既にliveリンク中です。")));
        return;
    }

    const LayerMask convertedMask = shapeLayer->createMaskFromShape();
    if (convertedMask.maskPathCount() == 0) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.link_shape_to_mask"), QStringLiteral("シェイプをマスクにリンク")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_convertible_path"), QStringLiteral("変換可能なパスがありません。")));
        return;
    }

    const int maskIndex = shapeLayer->maskCount();
    if (!applyLayerMenuUndoCommand(std::make_unique<AddLayerMaskCommand>(
            shapeLayer, convertedMask, maskIndex))) {
        QMessageBox::warning(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.link_shape_to_mask"), QStringLiteral("シェイプをマスクにリンク")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.shape_to_mask_failed"), QStringLiteral("シェイプをマスクへ変換できませんでした。")));
        return;
    }
    // Link setup itself is not undoable; the pushed slot above is.
    // Later shape edits refresh the slot geometry without undo entries.
    shapeLayer->setShapeMaskLiveLink(true, maskIndex);
}

void ArtifactLayerMenu::Impl::handleConvertMaskToShape()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto sourceLayer = composition
        ? composition->layerById(selectedLayerId_)
        : ArtifactAbstractLayerPtr{};
    if (!composition || !sourceLayer || !sourceLayer->hasMasks()) {
        return;
    }

    auto transaction = std::make_unique<MacroUndoCommand>(
        QStringLiteral("Convert Mask To Shape"));
    int createdCount = 0;
    for (int maskIndex = 0; maskIndex < sourceLayer->maskCount(); ++maskIndex) {
        const LayerMask layerMask = sourceLayer->mask(maskIndex);
        for (int pathIndex = 0; pathIndex < layerMask.maskPathCount(); ++pathIndex) {
            const MaskPath maskPath = layerMask.maskPath(pathIndex);
            if (maskPath.vertexCount() < 2) {
                continue;
            }

            std::vector<CustomPathVertex> vertices;
            vertices.reserve(static_cast<size_t>(maskPath.vertexCount()));
            for (int vertexIndex = 0; vertexIndex < maskPath.vertexCount(); ++vertexIndex) {
                const MaskVertex maskVertex = maskPath.vertex(vertexIndex);
                CustomPathVertex vertex;
                vertex.pos = maskVertex.position;
                vertex.inTangent = maskVertex.inTangent;
                vertex.outTangent = maskVertex.outTangent;
                vertex.smooth = !maskVertex.inTangent.isNull() ||
                                !maskVertex.outTangent.isNull();
                vertices.push_back(vertex);
            }

            auto shapeLayer = ArtifactCore::makeShared<ArtifactShapeLayer>();
            shapeLayer->setLayerName(uniqueLayerName(QStringLiteral("Mask Shape 1")));
            const auto sourceSize = sourceLayer->sourceSize();
            shapeLayer->setSize(std::max(1, sourceSize.width),
                                std::max(1, sourceSize.height));
            shapeLayer->setCustomPathVertices(vertices, maskPath.isClosed());
            shapeLayer->setFillEnabled(maskPath.isClosed());
            shapeLayer->setStrokeEnabled(!maskPath.isClosed());
            shapeLayer->transform2D() = sourceLayer->transform2D();
            transaction->addChild(
                std::make_unique<AddLayerCommand>(composition, shapeLayer));
            ++createdCount;
        }
    }

    if (createdCount == 0) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.mask_to_shape"), QStringLiteral("マスクをシェイプに変換")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_convertible_mask_path"), QStringLiteral("変換可能なマスクパスがありません。")));
        return;
    }
    if (!applyLayerMenuUndoCommand(std::move(transaction))) {
        QMessageBox::warning(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.mask_to_shape"), QStringLiteral("マスクをシェイプに変換")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.mask_to_shape_failed"), QStringLiteral("マスクをシェイプへ変換できませんでした。")));
        return;
    }
}

void ArtifactLayerMenu::Impl::handleCreateDashedLine()
{
    handleCreateShape(ShapeType::Line, QStringLiteral("Dashed Line 1"));
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto line = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              selectionManager->currentLayer())
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!line || line->shapeType() != ShapeType::Line) {
        return;
    }
    line->setStrokeWidth(3.0f);
    line->setDashPattern({12.0f, 8.0f});
    line->setStrokeCap(StrokeCap::Round);
}

void ArtifactLayerMenu::Impl::handleCreateBezierCurve()
{
    handleCreateShape(ShapeType::Line, QStringLiteral("Curve 1"));
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto curve = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              selectionManager->currentLayer())
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!curve || curve->shapeType() != ShapeType::Line) {
        return;
    }

    constexpr float kWidth = 240.0f;
    constexpr float kHeight = 120.0f;
    constexpr float kHandle = 48.0f;
    curve->setSize(static_cast<int>(kWidth), static_cast<int>(kHeight));
    curve->setCustomPathVertices(
        {{QPointF(0.0f, kHeight * 0.75f), QPointF(), QPointF(), false},
         {QPointF(kWidth * 0.5f, kHeight * 0.25f), QPointF(-kHandle, 0.0f),
          QPointF(kHandle, 0.0f), true},
         {QPointF(kWidth, kHeight * 0.75f), QPointF(), QPointF(), false}},
        false);
}

void ArtifactLayerMenu::Impl::handleCreateArc()
{
    handleCreateShape(ShapeType::Line, QStringLiteral("Arc 1"));
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto arc = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              selectionManager->currentLayer())
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!arc || arc->shapeType() != ShapeType::Line) {
        return;
    }

    constexpr float kWidth = 240.0f;
    constexpr float kHeight = 120.0f;
    constexpr float kCurveHandle = 66.0f;
    arc->setSize(static_cast<int>(kWidth), static_cast<int>(kHeight));
    arc->setCustomPathVertices(
        {{QPointF(0.0f, kHeight), QPointF(), QPointF(0.0f, -kCurveHandle), true},
         {QPointF(kWidth * 0.5f, 0.0f), QPointF(-kCurveHandle, 0.0f),
          QPointF(kCurveHandle, 0.0f), true},
         {QPointF(kWidth, kHeight), QPointF(0.0f, -kCurveHandle), QPointF(), true}},
        false);
}

void ArtifactLayerMenu::Impl::handleCreateArrow()
{
    handleCreateShape(ShapeType::Line, QStringLiteral("Arrow 1"));
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto arrow = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              selectionManager->currentLayer())
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!arrow || arrow->shapeType() != ShapeType::Line) {
        return;
    }

    constexpr float kWidth = 240.0f;
    constexpr float kHeight = 80.0f;
    constexpr float kHeadLength = 32.0f;
    constexpr float kHeadHalfHeight = 20.0f;
    const float centerY = kHeight * 0.5f;
    arrow->setSize(static_cast<int>(kWidth), static_cast<int>(kHeight));
    arrow->setCustomPathVertices(
        {{QPointF(0.0f, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth - kHeadLength, centerY - kHeadHalfHeight), QPointF(),
          QPointF(), false},
         {QPointF(kWidth, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth - kHeadLength, centerY + kHeadHalfHeight), QPointF(),
          QPointF(), false}},
        false);
}

void ArtifactLayerMenu::Impl::handleCreateDoubleArrow()
{
    handleCreateShape(ShapeType::Line, QStringLiteral("Double Arrow 1"));
    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    const auto arrow = selectionManager
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              selectionManager->currentLayer())
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!arrow || arrow->shapeType() != ShapeType::Line) {
        return;
    }

    constexpr float kWidth = 240.0f;
    constexpr float kHeight = 80.0f;
    constexpr float kHeadLength = 32.0f;
    constexpr float kHeadHalfHeight = 20.0f;
    const float centerY = kHeight * 0.5f;
    arrow->setSize(static_cast<int>(kWidth), static_cast<int>(kHeight));
    arrow->setCustomPathVertices(
        {{QPointF(kHeadLength, centerY), QPointF(), QPointF(), false},
         {QPointF(0.0f, centerY - kHeadHalfHeight), QPointF(), QPointF(), false},
         {QPointF(kHeadLength, centerY), QPointF(), QPointF(), false},
         {QPointF(0.0f, centerY + kHeadHalfHeight), QPointF(), QPointF(), false},
         {QPointF(kHeadLength, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth - kHeadLength, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth, centerY - kHeadHalfHeight), QPointF(), QPointF(), false},
         {QPointF(kWidth - kHeadLength, centerY), QPointF(), QPointF(), false},
         {QPointF(kWidth, centerY + kHeadHalfHeight), QPointF(), QPointF(), false}},
        false);
}

void ArtifactLayerMenu::Impl::handleConvertLineToBezierPath()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto line = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!line || line->shapeType() != ShapeType::Line || line->hasCustomPath()) {
        return;
    }

    const float width = static_cast<float>(std::max(1, line->shapeWidth()));
    const float centerY = static_cast<float>(std::max(1, line->shapeHeight())) * 0.5f;
    const float handle = width / 6.0f;
    std::vector<CustomPathVertex> bezierPath{
        {QPointF(0.0f, centerY), QPointF(), QPointF(), false},
        {QPointF(width * 0.5f, centerY), QPointF(-handle, 0.0f),
         QPointF(handle, 0.0f), true},
        {QPointF(width, centerY), QPointF(), QPointF(), false}};
    const auto before = line->customPathVertices();
    const bool beforeClosed = line->customPathClosed();

    line->setCustomPathVertices(bezierPath, false);
    if (!applyLayerMenuUndoCommand(std::make_unique<ShapePathVertexEditCommand>(
            line, before, bezierPath, beforeClosed, false))) {
        line->clearCustomPath();
    }
}

void ArtifactLayerMenu::Impl::handleRestoreBezierPathToLine()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto line = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    const auto vertices = line ? line->customPathVertices()
                               : std::vector<CustomPathVertex>{};
    if (!line || line->shapeType() != ShapeType::Line ||
        line->customPathClosed() || vertices.size() != 3 || !vertices[1].smooth) {
        return;
    }

    const auto before = vertices;
    const bool beforeClosed = line->customPathClosed();
    line->clearCustomPath();
    if (!applyLayerMenuUndoCommand(std::make_unique<ShapePathVertexEditCommand>(
            line, before, std::vector<CustomPathVertex>{}, beforeClosed, false))) {
        line->setCustomPathVertices(before, beforeClosed);
    }
}

// F9: SVG file import into the selected shape layer. Parsing runs first so
// the Undo command only ever carries convertible contents.
void ArtifactLayerMenu::Impl::handleImportSvgIntoShape()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto shapeLayer = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactShapeLayer>{};
    if (!shapeLayer) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import"), QStringLiteral("SVGをシェイプに取り込み")),
        QString(),
        QStringLiteral("SVG Files (*.svg);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }

    QFile file(filePath);
    if (!file.exists() || file.size() > 64 * 1024 * 1024) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import"), QStringLiteral("SVGをシェイプに取り込み")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.file_too_large"), QStringLiteral("ファイルを開けません(64MB上限)。")));
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import"), QStringLiteral("SVGをシェイプに取り込み")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.file_load_failed"), QStringLiteral("ファイルを読み込めませんでした。")));
        return;
    }
    const QString text = QString::fromUtf8(file.readAll());
    file.close();
    const std::vector<Artifact::ShapeContent> parsed =
        ArtifactShapeLayer::parseShapeContentsFromSvg(text);
    if (parsed.empty()) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import"), QStringLiteral("SVGをシェイプに取り込み")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_convertible_shape"), QStringLiteral("変換可能なシェイプがありません。")));
        return;
    }

    const int beforeCount = shapeLayer->shapeContentCount();
    if (!applyLayerMenuUndoCommand(std::make_unique<ShapeSvgImportUndoCommand>(
            shapeLayer, beforeCount, parsed))) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.svg_import"), QStringLiteral("SVGをシェイプに取り込み")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.shape_import_failed"), QStringLiteral("シェイプへ取り込めませんでした。")));
        return;
    }
    service->selectLayer(shapeLayer->id());
}

// F9: AE "Create Shapes from Vector Layer" equivalent. The selected SVG
// layer stays untouched; a new undoable shape layer receives the contents.
void ArtifactLayerMenu::Impl::handleCreateShapesFromVectorLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }
    const auto composition = service->currentComposition().lock();
    const auto svgLayer = composition
        ? ArtifactCore::dynamicPointerCast<ArtifactSvgLayer>(
              composition->layerById(selectedLayerId_))
        : ArtifactCore::SharedPtr<ArtifactSvgLayer>{};
    if (!svgLayer || !composition) {
        return;
    }
    const QString sourcePath = svgLayer->sourcePath();
    QFile file(sourcePath);
    if (sourcePath.trimmed().isEmpty() || !file.exists() ||
        file.size() > 64 * 1024 * 1024) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_to_shape"), QStringLiteral("ベクターからシェイプを作成")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.svg_source_open_failed"), QStringLiteral("SVGソースを開けません。")));
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_to_shape"), QStringLiteral("ベクターからシェイプを作成")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.svg_source_load_failed"), QStringLiteral("SVGソースを読み込めませんでした。")));
        return;
    }
    const QString text = QString::fromUtf8(file.readAll());
    file.close();
    const std::vector<Artifact::ShapeContent> parsed =
        ArtifactShapeLayer::parseShapeContentsFromSvg(text);
    if (parsed.empty()) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_to_shape"), QStringLiteral("ベクターからシェイプを作成")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_convertible_shape"), QStringLiteral("変換可能なシェイプがありません。")));
        return;
    }

    auto shapeLayer = ArtifactCore::makeShared<ArtifactShapeLayer>();
    shapeLayer->setLayerName(uniqueLayerName(svgLayer->layerName() + QStringLiteral(" Shapes")));
    const auto sourceSize = svgLayer->sourceSize();
    shapeLayer->setSize(std::max(1, sourceSize.width), std::max(1, sourceSize.height));
    for (const auto& content : parsed) {
        if (shapeLayer->addShapeContent(content) < 0) {
            QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_to_shape"), QStringLiteral("ベクターからシェイプを作成")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.shape_content_add_failed"), QStringLiteral("シェイプ内容を追加できませんでした。")));
            return;
        }
    }
    auto transaction = std::make_unique<MacroUndoCommand>(
        QStringLiteral("Create Shapes from Vector Layer"));
    transaction->addChild(
        std::make_unique<AddLayerCommand>(composition, shapeLayer));
    if (!applyLayerMenuUndoCommand(std::move(transaction))) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.vector_to_shape"), QStringLiteral("ベクターからシェイプを作成")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.shape_layer_create_failed"), QStringLiteral("シェイプレイヤーを作成できませんでした。")));
        return;
    }
    service->selectLayer(shapeLayer->id());
}

void ArtifactLayerMenu::Impl::handleLoadMaskPreset()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }
    auto layer = comp->layerById(selectedLayerId_);
    if (!layer) {
        return;
    }

    const QString filePath = QFileDialog::getOpenFileName(
        menu_ ? menu_->window() : nullptr,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.mask_preset_apply"), QStringLiteral("マスクプリセットを適用")),
        QString(),
        QStringLiteral("Mask Preset (*.mask.json *.json);;All Files (*.*)"));
    if (filePath.isEmpty()) {
        return;
    }

    LayerMask mask;
    if (!ArtifactPresetManager::loadMaskPreset(mask, filePath)) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Mask Preset"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.mask_preset_load_failed"), QStringLiteral("マスクプリセットを読み込めませんでした。")));
        return;
    }

    std::vector<LayerMask> before;
    before.reserve(static_cast<std::size_t>(layer->maskCount()));
    for (int index = 0; index < layer->maskCount(); ++index) {
        before.push_back(layer->mask(index));
    }
    std::vector<LayerMask> after;
    after.push_back(mask);
    if (!applyLayerMenuUndoCommand(std::make_unique<MaskEditCommand>(
            layer, std::move(before), std::move(after)))) {
        return;
    }
    layer->changed();
}

void ArtifactLayerMenu::Impl::handleSelectParent()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    const auto parentId = service->layerParentIdInCurrentComposition(selectedLayerId_);
    if (parentId.isNil()) return;
    service->selectLayer(parentId);
}

void ArtifactLayerMenu::Impl::handleClearParent()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;
    service->clearLayerParentInCurrentComposition(selectedLayerId_);
}

void ArtifactLayerMenu::Impl::handleOpenInspector()
{
    auto* window = qobject_cast<QWidget*>(mainWindow_);
    if (!window) {
        return;
    }
    setDockVisible(window, QStringLiteral("Inspector"), true);
    activateDock(window, QStringLiteral("Inspector"));
}

void ArtifactLayerMenu::Impl::handleOpenProperties()
{
    auto* window = qobject_cast<QWidget*>(mainWindow_);
    if (!window) {
        return;
    }
    setDockVisible(window, QStringLiteral("Properties"), true);
    activateDock(window, QStringLiteral("Properties"));
}

void ArtifactLayerMenu::Impl::handleApplyLipSyncToSwitchLayer()
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Lip Sync"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    if (!selectionManager) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Lip Sync"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.selected_layers_unavailable"), QStringLiteral("選択レイヤーを取得できませんでした。")));
        return;
    }

    ArtifactAbstractLayerPtr audioLayer;
    ArtifactAbstractLayerPtr switchLayer;
    const auto selected = selectionManager->selectedLayers();
    for (const auto& layer : selected) {
        if (!layer) {
            continue;
        }
        if (!audioLayer && ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(layer)) {
            audioLayer = layer;
            continue;
        }
        if (!switchLayer && ArtifactCore::dynamicPointerCast<ArtifactSwitchLayer>(layer)) {
            switchLayer = layer;
            continue;
        }
    }

    const auto audio = ArtifactCore::dynamicPointerCast<ArtifactAudioLayer>(audioLayer);
    auto switchTargetPtr = ArtifactCore::dynamicPointerCast<ArtifactSwitchLayer>(switchLayer);
    if (!audio || !switchTargetPtr) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Lip Sync"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_audio_and_switch"), QStringLiteral("音声レイヤーと Switch Layer の両方を選択してください。")));
        return;
    }

    QMessageBox::information(menu_->window(), QStringLiteral("Lip Sync"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.lipsync_disabled"), QStringLiteral("Lip Sync の適用は現在のビルドでは無効化されています。")));
}

void ArtifactLayerMenu::Impl::handlePrecompose()
{
    auto* service = ArtifactProjectService::instance();
    if (!service) {
        return;
    }
    auto comp = service->currentComposition().lock();
    if (!comp) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.precompose"), QStringLiteral("プリコンポーズ")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_composition_selected"), QStringLiteral("コンポジションが選択されていません。")));
        return;
    }

    auto* app = ArtifactApplicationManager::instance();
    auto* selectionManager = app ? app->layerSelectionManager() : nullptr;
    if (!selectionManager) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.precompose"), QStringLiteral("プリコンポーズ")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.selected_layers_unavailable"), QStringLiteral("選択レイヤーを取得できませんでした。")));
        return;
    }

    const auto selected = selectionManager->selectedLayers();
    QVector<LayerID> selectedIds;
    QStringList selectedNames;
    selectedIds.reserve(selected.size());
    selectedNames.reserve(selected.size());
    auto isSelected = [&selected](const LayerID& id) {
        for (const auto& layer : selected) {
            if (layer && layer->id() == id) {
                return true;
            }
        }
        return false;
    };
    for (const auto& layer : comp->allLayer()) {
        if (!layer || !isSelected(layer->id())) {
            continue;
        }
        selectedIds.push_back(layer->id());
        selectedNames.push_back(layer->layerName());
    }

    if (selectedIds.isEmpty()) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.precompose"), QStringLiteral("プリコンポーズ")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_selected_layer"), QStringLiteral("選択レイヤーがありません。")));
        return;
    }

    PrecomposeDialog dialog(menu_->window());
    dialog.setSelectedLayerNames(selectedNames);
    dialog.setTotalLayerCount(comp->layerCount());
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const PrecomposeMode mode = dialog.moveSelectedOnly()
                                    ? PrecomposeMode::MoveSelected
                                    : PrecomposeMode::MoveAllAttributes;
    if (!service->precomposeLayersWithUndo(
            selectedIds, UniString(dialog.newCompositionName()),
            dialog.openNewComposition(), dialog.matchWorkspaceDuration(), mode)) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.precompose"), QStringLiteral("プリコンポーズ")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.precompose_failed"), QStringLiteral("プリコンポーズに失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleAddCompositionLayer()
{
    auto* service = ArtifactProjectService::instance();
    auto target = service ? service->currentComposition().lock() : nullptr;
    if (!service || !target) return;

    QStringList names;
    QVector<CompositionID> ids;
    std::function<void(const QVector<ProjectItem*>&)> collect =
        [&](const QVector<ProjectItem*>& items) {
            for (auto* item : items) {
                if (!item) continue;
                if (item->type() == eProjectItemType::Composition) {
                    auto* compItem = static_cast<CompositionItem*>(item);
                    if (compItem->compositionId != target->id()) {
                        auto comp = service->findComposition(compItem->compositionId).ptr.lock();
                        if (comp) {
                            names.append(comp->settings().compositionName().toQString());
                            ids.append(comp->id());
                        }
                    }
                }
                collect(item->children);
            }
        };
    collect(service->projectItems());
    if (names.isEmpty()) {
        QMessageBox::information(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.add_composition_short"), QStringLiteral("コンポジションを追加")),
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_other_composition"), QStringLiteral("追加できる別コンポジションがありません。")));
        return;
    }
    bool accepted = false;
    const QString choice = QInputDialog::getItem(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.add_composition"), QStringLiteral("コンポジションをレイヤーとして追加")),
        TranslationManager::instance().tr(QStringLiteral("menu.layer.composition"), QStringLiteral("コンポジション")), names, 0, false, &accepted);
    if (!accepted) return;
    const int index = names.indexOf(choice);
    if (index < 0 || !service->addCompositionLayerToCurrentCompositionWithUndo(ids[index])) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.add_composition_short"), QStringLiteral("コンポジションを追加")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.add_failed_cycle"), QStringLiteral("循環参照、またはレイヤー追加により失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleUnprecompose()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    auto compLayer = comp ? ArtifactCore::dynamicPointerCast<ArtifactCompositionLayer>(
                                comp->layerById(selectedLayerId_))
                          : nullptr;
    if (!compLayer || compLayer->sourceCompositionId().isNil()) {
        return;
    }

    const auto reply = QMessageBox::question(
        menu_->window(),
        TranslationManager::instance().tr(QStringLiteral("menu.layer.unprecompose"), QStringLiteral("プリコンポーズを解除")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.confirm_unprecompose"), QStringLiteral("選択したプリコンポーズを解除しますか？")),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes) {
        return;
    }

    if (!service->unprecomposeLayerWithUndo(selectedLayerId_, true)) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.unprecompose"), QStringLiteral("プリコンポーズを解除")),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.unprecompose_failed"), QStringLiteral("プリコンポーズの解除に失敗しました。")));
    }
}

void ArtifactLayerMenu::Impl::handleGroupSelection()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || !hasCurrentComposition()) {
        return;
    }

    bool ok = false;
    const QString groupName = QInputDialog::getText(
        menu_->window(),
        TranslationManager::instance().tr(QStringLiteral("menu.layer.group"), QStringLiteral("グループ化")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.group_name"), QStringLiteral("グループ名:")),
        QLineEdit::Normal,
        QStringLiteral("Group 1"),
        &ok);
    if (!ok) {
        return;
    }

    if (!service->groupSelectedLayersWithUndo(UniString(groupName))) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.group"), QStringLiteral("グループ化")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.group_failed"), QStringLiteral("選択レイヤーをグループ化できませんでした。")));
    }
}

void ArtifactLayerMenu::Impl::handleUngroup()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || !hasCurrentComposition()) {
        return;
    }

    if (!service->ungroupSelectedGroupWithUndo()) {
        QMessageBox::warning(menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.ungroup"), QStringLiteral("グループ解除")), TranslationManager::instance().tr(QStringLiteral("dialog.layer.ungroup_failed"), QStringLiteral("グループを解除できませんでした。グループを選択してください。")));
    }
}

void ArtifactLayerMenu::Impl::handleSplitLayer()
{
    if (selectedLayerId_.isNil()) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_layer_to_split"), QStringLiteral("分割するレイヤーが選択されていません。")));
        return;
    }
    auto* svc = ArtifactProjectService::instance();
    if (!svc) {
        QMessageBox::warning(menu_->window(), QStringLiteral("Layer"),
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_active_context"), QStringLiteral("アクティブコンテキストが利用できません。")));
        return;
    }
    auto comp = svc->currentComposition().lock();
    if (!comp) return;
    svc->splitLayerWithUndo(comp->id(), selectedLayerId_);
    refreshEnabledState();
}

void ArtifactLayerMenu::Impl::handleTrackCamera()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) return;

    auto comp = service->currentComposition().lock();
    if (!comp) return;

    auto layer = comp->layerById(selectedLayerId_);
    if (!layer || !layer->hasVideo()) {
        QMessageBox::warning(menu_->window(), "3D Tracker", TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_video_layer"), QStringLiteral("動画レイヤーを選択してください。")));
        return;
    }

    auto* window = qobject_cast<QWidget*>(menu_ ? menu_->window() : nullptr);
    if (!window) return;

    const QPointer<QWidget> windowGuard(window);
    auto analysis = std::make_shared<
        ArtifactCameraTrackerTool::AnalysisResult>();
    auto analysisFinished = std::make_shared<std::atomic_bool>(false);
    QThreadPool::globalInstance()->start(QRunnable::create(
        [comp, layer, windowGuard, analysis, analysisFinished]() mutable {
            *analysis = ArtifactCameraTrackerTool::analyze(
                comp.get(), layer,
                [windowGuard](const ArtifactCameraTrackerTool::ProgressUpdate& update) {
                    if (!windowGuard) return;
                    const QString status = QStringLiteral("Tracking %1/%2: %3")
                                               .arg(update.currentFrame)
                                               .arg(update.totalFrames)
                                               .arg(update.message);
                    const int timeoutMs = update.currentFrame >= update.totalFrames
                                              ? 0
                                              : 1500;
                    QMetaObject::invokeMethod(
                        windowGuard.data(),
                        [windowGuard, status, timeoutMs]() {
                            if (windowGuard) {
                                if (auto* statusBar =
                                        windowGuard->findChild<QStatusBar*>()) {
                                    statusBar->showMessage(status, timeoutMs);
                                }
                            }
                        },
                        Qt::QueuedConnection);
                });
            analysisFinished->store(true, std::memory_order_release);
        }));
    auto poll = std::make_shared<std::function<void()>>();
    *poll = [analysis, analysisFinished, poll, windowGuard, comp]() {
        if (!windowGuard) {
            *poll = {};
            return;
        }
        if (!analysisFinished->load(std::memory_order_acquire)) {
            QTimer::singleShot(30, windowGuard.data(), *poll);
            return;
        }
        if (auto* statusBar = windowGuard->findChild<QStatusBar*>()) {
            statusBar->clearMessage();
        }
        const bool success = ArtifactCameraTrackerTool::apply(comp.get(), *analysis);
        *poll = {};
        if (success) {
            QMessageBox::information(
                windowGuard.data(), "3D Tracker",
                TranslationManager::instance().tr(
                    QStringLiteral("dialog.layer.tracking_done"),
                    QStringLiteral("トラッキングが完了しました。カメラと特徴点レイヤーが作成されました。")));
        } else {
            QMessageBox::warning(
                windowGuard.data(), "3D Tracker",
                TranslationManager::instance().tr(
                    QStringLiteral("dialog.layer.tracking_failed"),
                    QStringLiteral("トラッキングに失敗しました。十分な特徴点が見つからなかった可能性があります。")));
        }
    };
    QTimer::singleShot(0, window, *poll);
}

void ArtifactLayerMenu::Impl::handleCreateMotionTracker()
{
    auto* service = ArtifactProjectService::instance();
    if (!service || selectedLayerId_.isNil()) {
        return;
    }

    auto comp = service->currentComposition().lock();
    if (!comp) {
        return;
    }

    auto layer = comp->layerById(selectedLayerId_);
    auto videoLayer = layer ? ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer) : nullptr;
    if (!videoLayer || !videoLayer->hasVideo()) {
        QMessageBox::warning(menu_->window(), "Motion Tracker", TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_video_layer"), QStringLiteral("動画レイヤーを選択してください。")));
        return;
    }

    const int existingTrackerId = videoLayer->motionTrackerId();
    if (existingTrackerId > 0 && ArtifactCore::TrackerManager::instance().tracker(existingTrackerId)) {
        if (auto *app = ArtifactApplicationManager::instance()) {
            if (auto *toolManager = app->toolManager()) {
                toolManager->setActiveTool(ToolType::TrackPoint);
            }
        }
        QMessageBox::information(menu_->window(), "Motion Tracker",
                                 TranslationManager::instance().tr(QStringLiteral("dialog.layer.tracker_already_linked"), QStringLiteral("このレイヤーには既存のトラッカー #%1 が紐づいています。"))
                                     .arg(existingTrackerId));
        return;
    }

    const QString baseName = videoLayer->layerName().trimmed().isEmpty()
                                 ? QStringLiteral("Motion Tracker")
                                 : QStringLiteral("%1 Tracker").arg(videoLayer->layerName().trimmed());
    auto* tracker = ArtifactCore::TrackerManager::instance().createTracker(baseName);
    if (!tracker) {
        QMessageBox::warning(menu_->window(), "Motion Tracker", TranslationManager::instance().tr(QStringLiteral("dialog.layer.tracker_create_failed"), QStringLiteral("トラッカーを作成できませんでした。")));
        return;
    }

    const int previousTrackerId = videoLayer->motionTrackerId();
    if (!applyLayerMenuUndoCommand(std::make_unique<SetLayerMotionTrackerCommand>(
            layer, previousTrackerId, tracker->id()))) {
        QMessageBox::warning(menu_->window(), "Motion Tracker", TranslationManager::instance().tr(QStringLiteral("dialog.layer.tracker_create_failed"), QStringLiteral("トラッカーを作成できませんでした。")));
        return;
    }
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{comp->id().toString(), videoLayer->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});

    if (auto *app = ArtifactApplicationManager::instance()) {
        if (auto *toolManager = app->toolManager()) {
            toolManager->setActiveTool(ToolType::TrackPoint);
        }
    }

    QMessageBox::information(menu_->window(), "Motion Tracker",
                             TranslationManager::instance().tr(QStringLiteral("dialog.layer.tracker_created"), QStringLiteral("トラッカー #%1 を作成してレイヤーに紐づけました。"))
                                 .arg(tracker->id()));
}

namespace {

enum class LayerOrderOperation {
    BringToFront,
    BringForward,
    SendBackward,
    SendToBack,
};

bool pushLayerOrderMacro(const ArtifactCompositionPtr& composition,
                         const QVector<ArtifactAbstractLayerPtr>& selectedLayers,
                         LayerOrderOperation operation) {
    if (!composition || selectedLayers.isEmpty()) return false;
    auto* undo = UndoManager::instance();

    QList<ArtifactAbstractLayerPtr> simulated = composition->allLayerRef();
    QList<ArtifactAbstractLayerPtr> orderedSelected;
    orderedSelected.reserve(selectedLayers.size());
    for (const auto& layer : simulated) {
        if (layer && selectedLayers.contains(layer)) {
            orderedSelected.push_back(layer);
        }
    }
    if (orderedSelected.isEmpty()) return false;

    QString label;
    switch (operation) {
    case LayerOrderOperation::BringToFront:
        label = QStringLiteral("Bring Layers to Front");
        break;
    case LayerOrderOperation::BringForward:
        label = QStringLiteral("Bring Layers Forward");
        break;
    case LayerOrderOperation::SendBackward:
        label = QStringLiteral("Send Layers Backward");
        break;
    case LayerOrderOperation::SendToBack:
        label = QStringLiteral("Send Layers to Back");
        break;
    }

    auto macro = std::make_unique<MacroUndoCommand>(label);
    bool changed = false;
    const auto moveLayer = [&](const ArtifactAbstractLayerPtr& layer, int newIndex) {
        const int oldIndex = simulated.indexOf(layer);
        if (oldIndex < 0 || newIndex < 0 || newIndex >= simulated.size() ||
            oldIndex == newIndex) return;
        macro->addChild(std::make_unique<MoveLayerIndexCommand>(
            composition, layer, oldIndex, newIndex));
        simulated.move(oldIndex, newIndex);
        changed = true;
    };

    switch (operation) {
    case LayerOrderOperation::BringToFront:
        for (const auto& layer : orderedSelected) {
            moveLayer(layer, simulated.size() - 1);
        }
        break;
    case LayerOrderOperation::BringForward:
        for (int i = orderedSelected.size() - 1; i >= 0; --i) {
            const auto& layer = orderedSelected.at(i);
            const int oldIndex = simulated.indexOf(layer);
            if (oldIndex >= 0 && oldIndex < simulated.size() - 1) {
                moveLayer(layer, oldIndex + 1);
            }
        }
        break;
    case LayerOrderOperation::SendBackward:
        for (const auto& layer : orderedSelected) {
            const int oldIndex = simulated.indexOf(layer);
            if (oldIndex > 0) moveLayer(layer, oldIndex - 1);
        }
        break;
    case LayerOrderOperation::SendToBack:
        for (int i = orderedSelected.size() - 1; i >= 0; --i) {
            moveLayer(orderedSelected.at(i), 0);
        }
        break;
    }

    if (!changed) return false;
    if (undo) {
        return undo->push(std::move(macro));
    }
    macro->redo();
    return macro->lastOperationSucceeded();
}

} // namespace

void ArtifactLayerMenu::Impl::handleBringToFront()
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    pushLayerOrderMacro(sel->activeComposition(), sel->selectedLayersInOrder(),
                        LayerOrderOperation::BringToFront);
}

void ArtifactLayerMenu::Impl::handleBringForward()
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    pushLayerOrderMacro(sel->activeComposition(), sel->selectedLayersInOrder(),
                        LayerOrderOperation::BringForward);
}

void ArtifactLayerMenu::Impl::handleSendBackward()
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    pushLayerOrderMacro(sel->activeComposition(), sel->selectedLayersInOrder(),
                        LayerOrderOperation::SendBackward);
}

void ArtifactLayerMenu::Impl::handleSendToBack()
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    pushLayerOrderMacro(sel->activeComposition(), sel->selectedLayersInOrder(),
                        LayerOrderOperation::SendToBack);
}

void ArtifactLayerMenu::Impl::handleAlign(ArtifactCore::AlignType type)
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    auto comp = sel->activeComposition();
    if (!comp) return;
    const auto layers = sel->selectedLayersInOrder();
    if (layers.size() < 2) return;

    // Capture before state
    std::vector<AlignLayerSnapshot> snapshots;
    std::vector<ArtifactCore::AlignmentObject> objects;
    for (int i = 0; i < layers.size(); ++i) {
        auto layer = layers[i];
        if (!layer) continue;
        const float px = layer->transform3D().positionX();
        const float py = layer->transform3D().positionY();
        snapshots.push_back({layer->id().toString(), px, py, px, py,
                             layer->transform3D().scaleX(), layer->transform3D().scaleY(),
                             layer->transform3D().scaleX(), layer->transform3D().scaleY()});
        ArtifactCore::AlignmentObject obj;
        obj.id = i;
        obj.bounds = layer->transformedBoundingBox();
        obj.currentPosition = QPointF(px, py);
        objects.push_back(obj);
    }
    if (objects.size() < 2) return;

    // Run alignment
    QRectF containerBounds;
    ArtifactCore::LayerAlignment::align(objects, type, ArtifactCore::AlignmentTarget::Selection, containerBounds);

    // Write back and capture after state
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        auto layer = comp->layerById(ArtifactCore::LayerID(snapshots[i].layerId));
        if (!layer) continue;
        layer->transform3D().setPosition(ArtifactCore::RationalTime(0, 30000),
            static_cast<float>(obj.currentPosition.x()), static_cast<float>(obj.currentPosition.y()));
        layer->changed();
        snapshots[i].afterX = static_cast<float>(obj.currentPosition.x());
        snapshots[i].afterY = static_cast<float>(obj.currentPosition.y());
    }

    if (auto* manager = UndoManager::instance();
        manager && !manager->push(std::make_unique<AlignLayersUndoCommand>(
                         snapshots, QStringLiteral("Align Layers")))) {
        restoreAlignmentSnapshotState(comp, snapshots);
    }
}

void ArtifactLayerMenu::Impl::handleDistribute(ArtifactCore::DistributeType type)
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    auto comp = sel->activeComposition();
    if (!comp) return;
    const auto layers = sel->selectedLayersInOrder();
    if (layers.size() < 3) return;

    std::vector<AlignLayerSnapshot> snapshots;
    std::vector<ArtifactCore::AlignmentObject> objects;
    for (int i = 0; i < layers.size(); ++i) {
        auto layer = layers[i];
        if (!layer) continue;
        const float px = layer->transform3D().positionX();
        const float py = layer->transform3D().positionY();
        snapshots.push_back({layer->id().toString(), px, py, px, py,
                             layer->transform3D().scaleX(), layer->transform3D().scaleY(),
                             layer->transform3D().scaleX(), layer->transform3D().scaleY()});
        ArtifactCore::AlignmentObject obj;
        obj.id = i;
        obj.bounds = layer->transformedBoundingBox();
        obj.currentPosition = QPointF(px, py);
        objects.push_back(obj);
    }
    if (objects.size() < 3) return;

    ArtifactCore::LayerAlignment::distribute(objects, type);

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        auto layer = comp->layerById(ArtifactCore::LayerID(snapshots[i].layerId));
        if (!layer) continue;
        layer->transform3D().setPosition(ArtifactCore::RationalTime(0, 30000),
            static_cast<float>(obj.currentPosition.x()), static_cast<float>(obj.currentPosition.y()));
        layer->changed();
        snapshots[i].afterX = static_cast<float>(obj.currentPosition.x());
        snapshots[i].afterY = static_cast<float>(obj.currentPosition.y());
    }

    if (auto* manager = UndoManager::instance();
        manager && !manager->push(std::make_unique<AlignLayersUndoCommand>(
                         snapshots, QStringLiteral("Distribute Layers")))) {
        restoreAlignmentSnapshotState(comp, snapshots);
    }
}

void ArtifactLayerMenu::Impl::handleDistributeSpacing()
{
    auto* sel = ArtifactLayerSelectionManager::instance();
    if (!sel) return;
    auto comp = sel->activeComposition();
    if (!comp) return;
    const auto layers = sel->selectedLayersInOrder();
    if (layers.size() < 3) return;

    std::vector<AlignLayerSnapshot> snapshots;
    std::vector<ArtifactCore::AlignmentObject> objects;
    for (int i = 0; i < layers.size(); ++i) {
        auto layer = layers[i];
        if (!layer) continue;
        const float px = layer->transform3D().positionX();
        const float py = layer->transform3D().positionY();
        snapshots.push_back({layer->id().toString(), px, py, px, py,
                             layer->transform3D().scaleX(), layer->transform3D().scaleY(),
                             layer->transform3D().scaleX(), layer->transform3D().scaleY()});
        ArtifactCore::AlignmentObject obj;
        obj.id = i;
        obj.bounds = layer->transformedBoundingBox();
        obj.currentPosition = QPointF(px, py);
        objects.push_back(obj);
    }
    if (objects.size() < 3) return;

    QRectF compBounds;
    if (comp->effectiveCompositionSize().isValid()) {
        const auto s = comp->effectiveCompositionSize();
        compBounds = QRectF(0, 0, s.width(), s.height());
    }
    ArtifactCore::LayerAlignment::distributeSpacing(objects, ArtifactCore::DistributeType::CenterHorizontal,
        ArtifactCore::AlignmentTarget::Selection, compBounds);

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        auto layer = comp->layerById(ArtifactCore::LayerID(snapshots[i].layerId));
        if (!layer) continue;
        layer->transform3D().setPosition(ArtifactCore::RationalTime(0, 30000),
            static_cast<float>(obj.currentPosition.x()), static_cast<float>(obj.currentPosition.y()));
        layer->changed();
        snapshots[i].afterX = static_cast<float>(obj.currentPosition.x());
        snapshots[i].afterY = static_cast<float>(obj.currentPosition.y());
    }

    if (auto* manager = UndoManager::instance();
        manager && !manager->push(std::make_unique<AlignLayersUndoCommand>(
                         snapshots, QStringLiteral("Distribute Spacing")))) {
        restoreAlignmentSnapshotState(comp, snapshots);
    }
}

void ArtifactLayerMenu::Impl::handleResolveLayoutCollisions()
{
    auto* selection = ArtifactLayerSelectionManager::instance();
    if (!selection) return;
    auto composition = selection->activeComposition();
    if (!composition) return;
    const auto layers = selection->selectedLayersInOrder();
    if (layers.size() < 2) return;

    const auto size = composition->effectiveCompositionSize();
    if (!size.isValid()) return;
    std::vector<AlignLayerSnapshot> snapshots;
    std::vector<ArtifactCore::LayoutCollisionObject> objects;
    snapshots.reserve(layers.size());
    objects.reserve(layers.size());
    for (int i = 0; i < layers.size(); ++i) {
        const auto layer = layers[i];
        if (!layer) continue;
        const float px = layer->transform3D().positionX();
        const float py = layer->transform3D().positionY();
        snapshots.push_back({layer->id().toString(), px, py, px, py,
                             layer->transform3D().scaleX(), layer->transform3D().scaleY(),
                             layer->transform3D().scaleX(), layer->transform3D().scaleY()});
        ArtifactCore::LayoutCollisionObject object;
        object.id = i;
        object.bounds = layer->transformedBoundingBox();
        object.currentPosition = QPointF(px, py);
        object.priority = layers.size() - i;
        object.role = ArtifactCore::LayoutTargetRole::Generic;
        objects.push_back(object);
    }
    if (objects.size() < 2) return;

    ArtifactCore::LayerAlignment::resolveCollisions(
        objects, QRectF(0.0, 0.0, size.width(), size.height()));
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto layer = composition->layerById(ArtifactCore::LayerID(snapshots[i].layerId));
        if (!layer) continue;
        layer->transform3D().setPosition(ArtifactCore::RationalTime(0, 30000),
            static_cast<float>(objects[i].currentPosition.x()),
            static_cast<float>(objects[i].currentPosition.y()));
        const float scaledX = snapshots[i].beforeScaleX * static_cast<float>(objects[i].scale);
        const float scaledY = snapshots[i].beforeScaleY * static_cast<float>(objects[i].scale);
        layer->transform3D().setScale(ArtifactCore::RationalTime(0, 30000), scaledX, scaledY);
        layer->changed();
        snapshots[i].afterX = static_cast<float>(objects[i].currentPosition.x());
        snapshots[i].afterY = static_cast<float>(objects[i].currentPosition.y());
        snapshots[i].afterScaleX = scaledX;
        snapshots[i].afterScaleY = scaledY;
    }
    if (auto* manager = UndoManager::instance();
        manager && !manager->push(std::make_unique<AlignLayersUndoCommand>(
                         snapshots, QStringLiteral("Resolve Layout Collisions")))) {
        restoreAlignmentSnapshotState(composition, snapshots);
    }
}

void ArtifactLayerMenu::Impl::handleRadialTransform()
{
    auto* selection = ArtifactLayerSelectionManager::instance();
    auto* playback = ArtifactPlaybackService::instance();
    if (!selection) {
        return;
    }
    const auto composition = selection->activeComposition();
    if (!composition) {
        return;
    }

    QVector<ArtifactAbstractLayerPtr> layers;
    for (const auto& layer : selection->selectedLayersInOrder()) {
        if (layer && !layer->isTransformLocked()) {
            layers.push_back(layer);
        }
    }
    if (layers.size() < 2) {
        QMessageBox::information(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp"), QStringLiteral("放射状変形")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_two_unlocked"), QStringLiteral("変形ロックされていないレイヤーを2つ以上選択してください。")));
        return;
    }

    const LayerID commonParentId = layers.front()->parentLayerId();
    for (const auto& layer : layers) {
        if (layer->parentLayerId() != commonParentId) {
            QMessageBox::information(
                menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp"), QStringLiteral("放射状変形")),
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.same_parent_required"), QStringLiteral("異なる親を持つレイヤーは座標系が異なるため、同じ親のレイヤーだけを選択してください。")));
            return;
        }
    }

    bool accepted = false;
    const double expansionPercent = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp"), QStringLiteral("放射状変形")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_layer_amount_label"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_offset"), QStringLiteral("外側レイヤーの移動量 (%)\n正数で外側へ、負数で中心へ移動します。"))),
        25.0, -90.0, 500.0, 1, &accepted);
    if (!accepted) {
        return;
    }

    const double edgeScalePercent = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp"), QStringLiteral("放射状変形")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_scale_label"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_scale"), QStringLiteral("最外周のスケール (%)\n中心は元のスケールを維持します。"))),
        70.0, 1.0, 500.0, 1, &accepted);
    if (!accepted) {
        return;
    }

    QPointF center;
    for (const auto& layer : layers) {
        center += QPointF(
            static_cast<qreal>(layer->transform3D().positionX()),
            static_cast<qreal>(layer->transform3D().positionY()));
    }
    center /= static_cast<qreal>(layers.size());

    double maxDistance = 0.0;
    for (const auto& layer : layers) {
        const QPointF delta(
            static_cast<qreal>(layer->transform3D().positionX()) - center.x(),
            static_cast<qreal>(layer->transform3D().positionY()) - center.y());
        maxDistance = std::max(maxDistance, std::hypot(delta.x(), delta.y()));
    }
    if (maxDistance <= 0.0001) {
        QMessageBox::information(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.radial_warp"), QStringLiteral("放射状変形")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.same_position_warp_failed"), QStringLiteral("選択レイヤーが同じ位置にあるため、距離に基づく変形を計算できません。")));
        return;
    }

    const qint64 frame = playback ? playback->currentFrame().framePosition() : 0;
    const double rawFps = composition->frameRate().framerate();
    const qint64 timeScale = std::isfinite(rawFps) && rawFps > 0.0
                                 ? std::max<qint64>(
                                       1, static_cast<qint64>(std::llround(
                                              std::clamp(rawFps, 1.0, 10000.0))))
                                 : 30;
    const RationalTime time(frame, timeScale);
    const double expansion = expansionPercent / 100.0;
    const double edgeScale = edgeScalePercent / 100.0;

    std::vector<RadialTransformSnapshot> snapshots;
    snapshots.reserve(static_cast<std::size_t>(layers.size()));
    for (const auto& layer : layers) {
        auto& transform = layer->transform3D();
        const QPointF beforePosition(
            static_cast<qreal>(transform.positionX()),
            static_cast<qreal>(transform.positionY()));
        const QPointF delta = beforePosition - center;
        const double normalizedDistance =
            std::clamp(std::hypot(delta.x(), delta.y()) / maxDistance, 0.0, 1.0);
        const double influence =
            normalizedDistance * normalizedDistance * (3.0 - 2.0 * normalizedDistance);
        const QPointF afterPosition =
            center + delta * (1.0 + expansion * influence);
        const double scaleFactor = std::lerp(1.0, edgeScale, influence);

        RadialTransformSnapshot snapshot;
        snapshot.layer = layer;
        snapshot.beforeX = transform.positionX();
        snapshot.beforeY = transform.positionY();
        snapshot.beforeScaleX = transform.scaleX();
        snapshot.beforeScaleY = transform.scaleY();
        snapshot.afterX = static_cast<float>(afterPosition.x());
        snapshot.afterY = static_cast<float>(afterPosition.y());
        snapshot.afterScaleX =
            static_cast<float>(static_cast<double>(snapshot.beforeScaleX) * scaleFactor);
        snapshot.afterScaleY =
            static_cast<float>(static_cast<double>(snapshot.beforeScaleY) * scaleFactor);
        snapshots.push_back(snapshot);
    }

    auto command = std::make_unique<RadialTransformLayersCommand>(
        time, std::move(snapshots));
    if (auto* manager = UndoManager::instance()) {
        if (!manager->push(std::move(command))) return;
    } else {
        command->redo();
        if (!command->lastOperationSucceeded()) return;
    }
}

void ArtifactLayerMenu::Impl::handleCreateLiveTransformField(const QString& requestedShape)
{
    const QString normalizedShape = requestedShape.trimmed().toLower();
    const QString shape = normalizedShape == QStringLiteral("box") ||
                                  normalizedShape == QStringLiteral("linear") ||
                                  normalizedShape == QStringLiteral("noise") ||
                                  normalizedShape == QStringLiteral("solid")
                              ? normalizedShape
                              : QStringLiteral("radial");
    const QString dialogTitle = shape == QStringLiteral("box")
                                    ? TranslationManager::instance().tr(QStringLiteral("menu.layer.live_box_field"), QStringLiteral("ライブBox Field"))
                                    : shape == QStringLiteral("linear")
                                          ? TranslationManager::instance().tr(QStringLiteral("menu.layer.live_linear_field"), QStringLiteral("ライブLinear Field"))
                                          : shape == QStringLiteral("noise")
                                                ? TranslationManager::instance().tr(QStringLiteral("menu.layer.live_noise_field"), QStringLiteral("ライブNoise Field"))
                                                : shape == QStringLiteral("solid")
                                                      ? TranslationManager::instance().tr(QStringLiteral("menu.layer.live_solid_field"), QStringLiteral("ライブSolid Field"))
                                                      : TranslationManager::instance().tr(QStringLiteral("menu.layer.live_radial_field"), QStringLiteral("ライブ放射状Field"));
    auto* selection = ArtifactLayerSelectionManager::instance();
    if (!selection) {
        return;
    }
    const auto composition = selection->activeComposition();
    if (!composition) {
        return;
    }

    QVector<ArtifactAbstractLayerPtr> layers;
    for (const auto& layer : selection->selectedLayersInOrder()) {
        if (layer && !layer->isTransformLocked()) {
            layers.push_back(layer);
        }
    }
    if (layers.size() < 2) {
        QMessageBox::information(
            menu_->window(), dialogTitle,
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.select_two_unlocked"), QStringLiteral("変形ロックされていないレイヤーを2つ以上選択してください。")));
        return;
    }

    const LayerID commonParentId = layers.front()->parentLayerId();
    for (const auto& layer : layers) {
        if (layer->parentLayerId() != commonParentId) {
            QMessageBox::information(
                menu_->window(), dialogTitle,
                TranslationManager::instance().tr(QStringLiteral("dialog.layer.same_parent_required"), QStringLiteral("異なる親を持つレイヤーは座標系が異なるため、同じ親のレイヤーだけを選択してください。")));
            return;
        }
    }

    bool accepted = false;
    const double expansionPercent = QInputDialog::getDouble(
        menu_->window(), dialogTitle,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_layer_amount"), QStringLiteral("外側レイヤーの移動量 (%)")),
        25.0, -90.0, 500.0, 1, &accepted);
    if (!accepted) {
        return;
    }
    const double edgeScalePercent = QInputDialog::getDouble(
        menu_->window(), dialogTitle,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_scale"), QStringLiteral("最外周のスケール (%)")),
        70.0, 1.0, 500.0, 1, &accepted);
    if (!accepted) {
        return;
    }
    const double strength = QInputDialog::getDouble(
        menu_->window(), dialogTitle,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.strength"), QStringLiteral("強さ (strength)")),
        1.0, 0.0, 4.0, 2, &accepted);
    if (!accepted) {
        return;
    }

    const auto blendChoices = transformFieldBlendModeChoices();
    const QString blendMode = QInputDialog::getItem(
        menu_->window(), dialogTitle,
        QStringLiteral("Blend mode"), blendChoices, 0, false, &accepted);
    if (!accepted) {
        return;
    }

    const auto invertChoice = QMessageBox::question(
        menu_->window(), dialogTitle,
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.invert_field_confirm"), QStringLiteral("Field を反転しますか?")),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    const bool invert = invertChoice == QMessageBox::Yes;

    QPointF center;
    for (const auto& layer : layers) {
        center += QPointF(
            static_cast<qreal>(layer->transform3D().positionX()),
            static_cast<qreal>(layer->transform3D().positionY()));
    }
    center /= static_cast<qreal>(layers.size());

    qreal radius = 0.0;
    qreal secondaryRadius = 0.0;
    CompositionTransformField field;
    field.fieldId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    field.shape = shape;
    field.displayName = shape == QStringLiteral("box")
                            ? QStringLiteral("Box Transform Field")
                            : shape == QStringLiteral("linear")
                                  ? QStringLiteral("Linear Transform Field")
                            : shape == QStringLiteral("noise")
                                  ? QStringLiteral("Noise Transform Field")
                                  : shape == QStringLiteral("solid")
                                        ? QStringLiteral("Solid Transform Field")
                                        : QStringLiteral("Radial Transform Field");
    field.center = center;
    field.expansion = expansionPercent / 100.0;
    field.edgeScale = edgeScalePercent / 100.0;
    field.strength = strength;
    field.blendMode = blendMode;
    field.invert = invert;
    field.coordinateParentLayerId = commonParentId;
    for (const auto& layer : layers) {
        const QPointF position(
            static_cast<qreal>(layer->transform3D().positionX()),
            static_cast<qreal>(layer->transform3D().positionY()));
        if (shape == QStringLiteral("box") || shape == QStringLiteral("linear")) {
            radius = std::max(radius, std::abs(position.x() - center.x()));
            secondaryRadius =
                std::max(secondaryRadius, std::abs(position.y() - center.y()));
        } else {
            radius = std::max(radius, std::hypot(
                position.x() - center.x(), position.y() - center.y()));
        }
        field.targetLayerIds.append(layer->id());
    }
    if (shape == QStringLiteral("linear") && secondaryRadius > radius) {
        std::swap(radius, secondaryRadius);
        field.rotationDegrees = 90.0;
    }
    if (shape == QStringLiteral("box") || shape == QStringLiteral("linear")) {
        if (radius <= 0.0001 && secondaryRadius > 0.0001) {
            radius = secondaryRadius * 0.5;
        }
        if (secondaryRadius <= 0.0001 && radius > 0.0001) {
            secondaryRadius = radius * 0.5;
        }
    }
    if (shape == QStringLiteral("solid")) {
        radius = 1.0;
    } else if (shape == QStringLiteral("noise")) {
        radius = std::max<qreal>(1.0, radius);
    }
    if (radius <= 0.0001 ||
        ((shape == QStringLiteral("box") || shape == QStringLiteral("linear")) &&
         secondaryRadius <= 0.0001)) {
        QMessageBox::information(
            menu_->window(), dialogTitle,
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.same_position_field_failed"), QStringLiteral("選択レイヤーが同じ位置にあるため、Fieldを作成できません。")));
        return;
    }
    field.radius = radius;
    field.secondaryRadius = shape == QStringLiteral("box") ||
                                    shape == QStringLiteral("linear")
                                ? secondaryRadius
                                : radius;

    if (!applyLayerMenuUndoCommand(
            std::make_unique<AddCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), std::move(field)))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleSelectLiveRadialField()
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto selected = chooseTransformField(
        menu_->window(), composition, TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_select"), QStringLiteral("ライブFieldを選択")));
    if (!selected.has_value() || !composition) {
        return;
    }

    const QString beforeFieldId = composition->activeTransformFieldId();
    if (beforeFieldId == selected->fieldId) {
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetActiveCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), beforeFieldId,
                selected->fieldId))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleActivateLiveRadialField(const int direction)
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    if (!composition || direction == 0) {
        return;
    }

    const auto fields = composition->transformFields();
    if (fields.size() < 2) {
        return;
    }

    const QString activeFieldId = composition->activeTransformFieldId();
    int activeIndex = -1;
    for (int index = 0; index < fields.size(); ++index) {
        if (fields.at(index).fieldId == activeFieldId) {
            activeIndex = index;
            break;
        }
    }

    if (activeIndex < 0) {
        activeIndex = 0;
    }

    const int count = fields.size();
    const int nextIndex = (activeIndex + direction + count) % count;
    if (nextIndex < 0 || nextIndex >= count) {
        return;
    }

    const QString beforeFieldId = activeFieldId;
    const QString afterFieldId = fields.at(nextIndex).fieldId;
    if (beforeFieldId == afterFieldId) {
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetActiveCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), beforeFieldId,
                afterFieldId))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleActivateLiveFieldById(const QString& fieldId)
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    if (!composition || fieldId.trimmed().isEmpty()) {
        return;
    }

    const QString beforeFieldId = composition->activeTransformFieldId();
    const QString afterFieldId = fieldId.trimmed();
    if (beforeFieldId == afterFieldId) {
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetActiveCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), beforeFieldId,
                afterFieldId))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleEditLiveRadialField()
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto selected = activeOrChosenTransformField(
        menu_->window(), composition, TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")));
    if (!selected.has_value()) {
        return;
    }

    CompositionTransformField edited = *selected;
    bool accepted = false;
    edited.radius = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        edited.shape == QStringLiteral("box")
            ? TranslationManager::instance().tr(QStringLiteral("dialog.layer.radius_x"), QStringLiteral("X半径"))
            : edited.shape == QStringLiteral("linear")
                  ? TranslationManager::instance().tr(QStringLiteral("dialog.layer.gradient_half_width"), QStringLiteral("グラデーション半幅"))
                  : TranslationManager::instance().tr(QStringLiteral("dialog.layer.radius"), QStringLiteral("半径")),
        edited.radius, 0.01, 100000.0, 2, &accepted);
    if (!accepted) {
        return;
    }
    if (edited.shape == QStringLiteral("box") ||
        edited.shape == QStringLiteral("linear")) {
        edited.secondaryRadius = QInputDialog::getDouble(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
            edited.shape == QStringLiteral("box") ? TranslationManager::instance().tr(QStringLiteral("dialog.layer.radius_y"), QStringLiteral("Y半径"))
                                                    : TranslationManager::instance().tr(QStringLiteral("dialog.layer.guide_length"), QStringLiteral("ガイド長")),
            edited.secondaryRadius, 0.01, 100000.0,
            2, &accepted);
        if (!accepted) {
            return;
        }
    }
    if (edited.shape == QStringLiteral("linear")) {
        edited.rotationDegrees = QInputDialog::getDouble(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.direction"), QStringLiteral("方向 (degrees)")), edited.rotationDegrees,
            -360.0, 360.0, 1, &accepted);
        if (!accepted) {
            return;
        }
    }
    edited.expansion = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_layer_amount"), QStringLiteral("外側レイヤーの移動量 (%)")),
        edited.expansion * 100.0, -90.0, 500.0, 1, &accepted) / 100.0;
    if (!accepted) {
        return;
    }
    edited.edgeScale = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.outer_scale"), QStringLiteral("最外周のスケール (%)")),
        edited.edgeScale * 100.0, 1.0, 500.0, 1, &accepted) / 100.0;
    if (!accepted) {
        return;
    }
    edited.timeOffsetSeconds = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        QStringLiteral("Clone time offset (seconds)"),
        edited.timeOffsetSeconds, -60.0, 60.0, 3, &accepted);
    if (!accepted) {
        return;
    }

    edited.strength = QInputDialog::getDouble(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.strength"), QStringLiteral("強さ (strength)")),
        edited.strength, 0.0, 4.0, 2, &accepted);
    if (!accepted) {
        return;
    }

    const auto blendChoices = transformFieldBlendModeChoices();
    const qsizetype currentBlendIndexValue = std::max<qsizetype>(
        0, blendChoices.indexOf(
               transformFieldBlendModeLabel(edited.blendMode).toLower()));
    const int currentBlendIndex = static_cast<int>(currentBlendIndexValue);
    edited.blendMode = QInputDialog::getItem(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        QStringLiteral("Blend mode"), blendChoices, currentBlendIndex, false,
        &accepted);
    if (!accepted) {
        return;
    }

    const auto invertChoice = QMessageBox::question(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_edit"), QStringLiteral("ライブFieldを編集")),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.invert_field_confirm"), QStringLiteral("Field を反転しますか?")),
        QMessageBox::Yes | QMessageBox::No,
        edited.invert ? QMessageBox::Yes : QMessageBox::No);
    edited.invert = invertChoice == QMessageBox::Yes;

    if (!applyLayerMenuUndoCommand(
            std::make_unique<UpdateCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), *selected,
                std::move(edited)))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleToggleLiveRadialField()
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto selected = activeOrChosenTransformField(
        menu_->window(), composition, TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_toggle"), QStringLiteral("ライブFieldを有効/無効")));
    if (!selected.has_value()) {
        return;
    }
    CompositionTransformField edited = *selected;
    edited.enabled = !edited.enabled;
    if (!applyLayerMenuUndoCommand(
            std::make_unique<UpdateCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), *selected,
                std::move(edited)))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleMoveActiveLiveRadialField(const int direction)
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    if (!composition || direction == 0) {
        return;
    }

    const QString activeFieldId = composition->activeTransformFieldId();
    if (activeFieldId.isEmpty()) {
        QMessageBox::information(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_reorder"), QStringLiteral("ライブFieldの順序を変更")),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_active_field"), QStringLiteral("アクティブな Field がありません。先に Field を選択してください。")));
        return;
    }

    const auto reordered =
        reorderedTransformFieldsForMove(composition, activeFieldId, direction);
    if (!reordered.has_value()) {
        QMessageBox::information(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_reorder"), QStringLiteral("ライブFieldの順序を変更")),
            direction < 0
                ? TranslationManager::instance().tr(QStringLiteral("dialog.layer.cannot_move_up"), QStringLiteral("これ以上上へ移動できません。"))
                : TranslationManager::instance().tr(QStringLiteral("dialog.layer.cannot_move_down"), QStringLiteral("これ以上下へ移動できません。")));
        return;
    }

    const auto before = composition->transformFields();
    const auto& after = reordered->first;
    if (before.size() == after.size() &&
        std::equal(before.cbegin(), before.cend(), after.cbegin(),
                   [](const CompositionTransformField& lhs,
                      const CompositionTransformField& rhs) {
                       return lhs.fieldId == rhs.fieldId;
                   })) {
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<ReorderCompositionTransformFieldsCommand>(
                ArtifactCompositionWeakPtr(composition), before, after,
                direction < 0 ? QStringLiteral("Move Active Live Field Up")
                              : QStringLiteral("Move Active Live Field Down")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleMoveLiveRadialField(const int direction)
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto selected = chooseTransformField(
        menu_->window(), composition, TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_reorder"), QStringLiteral("ライブFieldの順序を変更")));
    if (!selected.has_value() || !composition) {
        return;
    }

    const auto reordered =
        reorderedTransformFieldsForMove(composition, selected->fieldId, direction);
    if (!reordered.has_value()) {
        QMessageBox::information(
            menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_reorder"), QStringLiteral("ライブFieldの順序を変更")),
            direction < 0
                ? TranslationManager::instance().tr(QStringLiteral("dialog.layer.cannot_move_up"), QStringLiteral("これ以上上へ移動できません。"))
                : TranslationManager::instance().tr(QStringLiteral("dialog.layer.cannot_move_down"), QStringLiteral("これ以上下へ移動できません。")));
        return;
    }

    const auto before = composition->transformFields();
    const auto& after = reordered->first;
    const bool sameOrder =
        before.size() == after.size() &&
        std::equal(before.cbegin(), before.cend(), after.cbegin(),
                   [](const CompositionTransformField& lhs,
                      const CompositionTransformField& rhs) {
                       return lhs.fieldId == rhs.fieldId;
                   });
    if (sameOrder) {
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<ReorderCompositionTransformFieldsCommand>(
                ArtifactCompositionWeakPtr(composition), before, after,
                direction < 0 ? QStringLiteral("Move Live Field Up")
                              : QStringLiteral("Move Live Field Down")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleRemoveLiveRadialField()
{
    const auto composition =
        ArtifactProjectService::instance()
            ? ArtifactProjectService::instance()->currentComposition().lock()
            : ArtifactCompositionPtr{};
    auto selected = activeOrChosenTransformField(
        menu_->window(), composition, TranslationManager::instance().tr(QStringLiteral("menu.layer.live_field_delete"), QStringLiteral("ライブFieldを削除")));
    if (!selected.has_value()) {
        return;
    }
    const QString activeFieldId = composition ? composition->activeTransformFieldId() : QString();
    if (!applyLayerMenuUndoCommand(
            std::make_unique<RemoveCompositionTransformFieldCommand>(
                ArtifactCompositionWeakPtr(composition), std::move(*selected),
                activeFieldId))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleAddParametricParameter()
{
    const auto layer = currentSelectedParametricLayer();
    if (!layer) {
        return;
    }

    bool accepted = false;
    const QString key = QInputDialog::getText(
        menu_->window(), QStringLiteral("Parametric Parameter"),
        QStringLiteral("Parameter Key"),
        QLineEdit::Normal, QStringLiteral("control.value"), &accepted).trimmed();
    if (!accepted || key.isEmpty()) {
        return;
    }

    const double defaultValue = QInputDialog::getDouble(
        menu_->window(), QStringLiteral("Parametric Parameter"),
        QStringLiteral("Default Value"), 0.0, -1000000.0, 1000000.0, 3, &accepted);
    if (!accepted) {
        return;
    }

    const auto before = layer->definition();
    auto after = ArtifactCore::makeShared<ParametricCompositionDefinition>(
        before ? *before
               : makeDefaultParametricCompositionDefinition(
                     QStringLiteral("parametric.layer"),
                     QStringLiteral("Parametric Composition")));
    if (after->hasParameter(key)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Parametric Parameter"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.parameter_add_failed_dup"), QStringLiteral("Parameter を追加できませんでした。既に同名の parameter がある可能性があります。")));
        return;
    }

    ParametricCompositionParameter parameter;
    parameter.key = key;
    parameter.displayName = key;
    parameter.defaultValue = QVariant(defaultValue);
    if (!after->addParameter(parameter)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Parametric Parameter"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.parameter_add_failed"), QStringLiteral("Parameter を追加できませんでした。")));
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetParametricDefinitionCommand>(
                ArtifactAbstractLayerWeak(layer), before, after,
                QStringLiteral("Add Parametric Parameter")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handlePublishParametricParameter()
{
    const auto layer = currentSelectedParametricLayer();
    if (!layer || !layer->definition()) {
        return;
    }

    QStringList parameterChoices;
    for (const auto& parameter : layer->definition()->parameters()) {
        parameterChoices.append(parameter.key);
    }
    if (parameterChoices.isEmpty()) {
        QMessageBox::information(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_publishable_parameter"), QStringLiteral("公開できる parameter がありません。先に parameter を追加してください。")));
        return;
    }

    bool accepted = false;
    const QString parameterKey = QInputDialog::getItem(
        menu_->window(), QStringLiteral("Published Control"),
        QStringLiteral("Parameter"), parameterChoices, 0, false, &accepted);
    if (!accepted || parameterKey.isEmpty()) {
        return;
    }

    const QString displayName = QInputDialog::getText(
        menu_->window(), QStringLiteral("Published Control"),
        QStringLiteral("Display Name"),
        QLineEdit::Normal, parameterKey, &accepted).trimmed();
    if (!accepted) {
        return;
    }

    const auto before = layer->definition();
    if (!before) {
        return;
    }
    auto after = ArtifactCore::makeShared<ParametricCompositionDefinition>(*before);
    ParametricCompositionPublishedControl control;
    control.sourceParameterKey = parameterKey;
    control.controlId = parameterKey;
    control.displayName = displayName.isEmpty() ? parameterKey : displayName;
    if (const auto* parameter = after->parameter(parameterKey)) {
        control.defaultValue = parameter->defaultValue;
        control.displayName =
            displayName.isEmpty() ? parameter->displayName : displayName;
        control.valueType = QString::fromLatin1(parameter->defaultValue.typeName());
    }
    if (after->hasPublishedControl(control.controlId) ||
        !after->addPublishedControl(control)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.published_create_failed"), QStringLiteral("Published Control を作成できませんでした。既に公開済みの可能性があります。")));
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetParametricDefinitionCommand>(
                ArtifactAbstractLayerWeak(layer), before, after,
                QStringLiteral("Publish Parametric Control")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleEditParametricControl()
{
    const auto layer = currentSelectedParametricLayer();
    if (!layer || !layer->definition()) {
        return;
    }

    const auto& controls = layer->definition()->publishedControls();
    if (controls.isEmpty()) {
        QMessageBox::information(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_editable_published"), QStringLiteral("編集できる Published Control がありません。")));
        return;
    }

    QStringList controlChoices;
    controlChoices.reserve(controls.size());
    for (const auto& control : controls) {
        const QString title = control.displayName.trimmed().isEmpty()
                                  ? control.controlId
                                  : control.displayName;
        controlChoices.append(QStringLiteral("%1 (%2)")
                                  .arg(title, control.controlId));
    }

    bool accepted = false;
    const QString selectedChoice = QInputDialog::getItem(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.published_edit"), QStringLiteral("Published Controlを編集")),
        QStringLiteral("Control"), controlChoices, 0, false, &accepted);
    if (!accepted || selectedChoice.isEmpty()) {
        return;
    }

    const int selectedIndex = controlChoices.indexOf(selectedChoice);
    if (selectedIndex < 0 || selectedIndex >= controls.size()) {
        return;
    }

    const auto before = layer->definition();
    if (!before) {
        return;
    }
    auto after = ArtifactCore::makeShared<ParametricCompositionDefinition>(*before);
    auto selectedControl = controls.at(selectedIndex);

    const QString newDisplayName = QInputDialog::getText(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.published_edit"), QStringLiteral("Published Controlを編集")),
        QStringLiteral("Display Name"),
        QLineEdit::Normal, selectedControl.displayName, &accepted).trimmed();
    if (!accepted) {
        return;
    }

    const QString newControlId = QInputDialog::getText(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.published_edit"), QStringLiteral("Published Controlを編集")),
        QStringLiteral("Control ID"),
        QLineEdit::Normal, selectedControl.controlId, &accepted).trimmed();
    if (!accepted || newControlId.isEmpty()) {
        return;
    }

    if (newControlId != selectedControl.controlId &&
        after->hasPublishedControl(newControlId)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.duplicate_control_id"), QStringLiteral("同じ Control ID が既に存在します。")));
        return;
    }

    if (!after->removePublishedControl(selectedControl.controlId)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.published_update_failed"), QStringLiteral("Published Control を更新できませんでした。")));
        return;
    }

    selectedControl.displayName =
        newDisplayName.isEmpty() ? selectedControl.displayName : newDisplayName;
    selectedControl.controlId = newControlId;
    if (!after->addPublishedControl(selectedControl)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.published_update_failed"), QStringLiteral("Published Control を更新できませんでした。")));
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetParametricDefinitionCommand>(
                ArtifactAbstractLayerWeak(layer), before, after,
                QStringLiteral("Edit Published Control")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleUnpublishParametricControl()
{
    const auto layer = currentSelectedParametricLayer();
    if (!layer || !layer->definition()) {
        return;
    }

    const auto& controls = layer->definition()->publishedControls();
    if (controls.isEmpty()) {
        QMessageBox::information(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_releasable_published"), QStringLiteral("解除できる Published Control がありません。")));
        return;
    }

    QStringList controlChoices;
    for (const auto& control : controls) {
        controlChoices.append(control.controlId);
    }

    bool accepted = false;
    const QString controlId = QInputDialog::getItem(
        menu_->window(), TranslationManager::instance().tr(QStringLiteral("menu.layer.published_release"), QStringLiteral("Published Control を解除")),
        QStringLiteral("Control"), controlChoices, 0, false, &accepted);
    if (!accepted || controlId.isEmpty()) {
        return;
    }

    const auto before = layer->definition();
    if (!before) {
        return;
    }
    auto after = ArtifactCore::makeShared<ParametricCompositionDefinition>(*before);
    if (!after->removePublishedControl(controlId)) {
        QMessageBox::warning(
            menu_->window(), QStringLiteral("Published Control"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.published_release_failed"), QStringLiteral("Published Control を解除できませんでした。")));
        return;
    }

    if (!applyLayerMenuUndoCommand(
            std::make_unique<SetParametricDefinitionCommand>(
                ArtifactAbstractLayerWeak(layer), before, after,
                QStringLiteral("Unpublish Parametric Control")))) {
        return;
    }
}

void ArtifactLayerMenu::Impl::handleControllerLearn()
{
    QWidget* root = mainWindow_ ? mainWindow_ : (menu_ ? menu_->window() : nullptr);
    auto* propertyWidget = activePropertyWidget(root);
    if (!propertyWidget) {
        QMessageBox::information(
            root,
            QStringLiteral("Controller Learn"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_focused_property"), QStringLiteral("フォーカス中の animatable property が見つかりません。")));
        return;
    }

    const auto layer = propertyWidget->activePropertyLayer();
    const QString propertyPath = propertyWidget->activePropertyPath().trimmed();
    if (!layer || propertyPath.isEmpty()) {
        QMessageBox::information(
            root,
            QStringLiteral("Controller Learn"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.learn_target_missing"), QStringLiteral("Learn 先の property を特定できませんでした。")));
        return;
    }

    auto& controlManager = ArtifactCore::ExternalControlManager::instance();
    QString address = controlManager.lastObservedAddress().trimmed();
    if (address.isEmpty()) {
        bool ok = false;
        address = QInputDialog::getText(
            root,
            QStringLiteral("Controller Learn"),
            TranslationManager::instance().tr(QStringLiteral("dialog.layer.no_controller_input"), QStringLiteral("最後に観測した controller input がありません。address を入力してください。")),
            QLineEdit::Normal,
            QStringLiteral("midi:1:1"),
            &ok).trimmed();
        if (!ok || address.isEmpty()) {
            return;
        }
    }

    controlManager.setMapping(address, layer->id(), propertyPath);
    QMessageBox::information(
        root,
        QStringLiteral("Controller Learn"),
        TranslationManager::instance().tr(QStringLiteral("dialog.layer.assigned"), QStringLiteral("%1 → %2 に割り当てました。"))
            .arg(address, propertyPath));
}

ArtifactLayerMenu::ArtifactLayerMenu(QWidget* mainWindow, QWidget* parent)
    : QMenu(parent), impl_(new Impl(this))
{
    impl_->mainWindow_ = mainWindow ? mainWindow->window() : nullptr;
    setTitle(TranslationManager::instance().tr(QStringLiteral("menu.layer.label"), QStringLiteral("レイヤー(&L)")));
}

ArtifactLayerMenu::~ArtifactLayerMenu()
{
    delete impl_;
}

QMenu* ArtifactLayerMenu::newLayerMenu() const
{
    return impl_->createMenu;
}

} // namespace Artifact

extern "C++" QMenu*
Artifact::applicationCreateLayerMenuForWindow(QWidget* mainWindow, QWidget* parent)
{
 return new Artifact::ArtifactLayerMenu(mainWindow, parent);
}
