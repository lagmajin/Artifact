module;
#include <utility>
#include <wobjectimpl.h>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPointer>
#include <QGraphicsRectItem>
#include <QGraphicsPathItem>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSceneContextMenuEvent>
#include <QMenu>
#include <QAction>
#include <QInputDialog>
#include <QComboBox>
#include <QCompleter>
#include <QLineEdit>
#include <QLabel>
#include <QVBoxLayout>
#include <QDialog>
#include <QPlainTextEdit>
#include <QStyleOptionGraphicsItem>
#include <qevent.h>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QWidget>
#include <QPalette>
#include <QColor>
#include <QChar>
#include <QList>
#include <QUuid>
#include <QPainter>
#include <QPen>
#include <QBrush>
#include <QFont>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QScrollBar>
#include <QPointF>
#include <QPoint>
#include <QRectF>
#include <QPainterPath>
#include <QString>
#include <QStringList>
#include <string>
#include <vector>
#include <memory>
#include <cmath>
#include <algorithm>
#include <functional>

module Artifact.Widgets.ShaderGraphWidget;

import Artifact.ShaderNode.Core;
import Container.Debug;
import Artifact.Widgets.CompositionEditor;
import Artifact.Widgets.CompositionRenderController;
import Asset.Database;
import AssetType;
import Container.NamedVector;

namespace Artifact {

W_OBJECT_IMPL(ArtifactShaderGraphWidget)

namespace {

constexpr float kNodeWidth = 190.0f;
constexpr float kHeaderHeight = 26.0f;
constexpr float kRowHeight = 20.0f;
constexpr float kPortRadius = 5.0f;
constexpr float kPortHitRadius = 9.0f;

QColor shaderPortColor(ShaderNode::PinType type) {
    using PinType = ShaderNode::PinType;
    switch (type) {
        case PinType::Float: return QColor(160, 160, 160);
        case PinType::Vector2: return QColor(120, 200, 120);
        case PinType::Vector3: return QColor(220, 220, 120);
        case PinType::Vector4: return QColor(200, 140, 220);
        case PinType::Texture2D: return QColor(220, 150, 80);
        case PinType::Shader: return QColor(120, 200, 235);
        default: return QColor(140, 140, 140);
    }
}

QString shaderPinTypeName(ShaderNode::PinType type) {
    using PinType = ShaderNode::PinType;
    switch (type) {
        case PinType::Float: return QStringLiteral("F");
        case PinType::Vector2: return QStringLiteral("V2");
        case PinType::Vector3: return QStringLiteral("V3");
        case PinType::Vector4: return QStringLiteral("V4");
        case PinType::Texture2D: return QStringLiteral("T");
        case PinType::Shader: return QStringLiteral("S");
        default: return QStringLiteral("?");
    }
}

bool parseFloatList(const QString& text, std::vector<float>& out, int count) {
    out.clear();
    const QString normalized = QString(text).replace(QLatin1Char(','), QLatin1Char(' '));
    const QStringList parts = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() != count) {
        return false;
    }
    for (const QString& part : parts) {
        bool ok = false;
        const float v = part.toFloat(&ok);
        if (!ok || !std::isfinite(v)) {
            return false;
        }
        out.push_back(v);
    }
    return true;
}

bool parseFloatValues(const QString& text, float* out, int count) {
    if (!out || count < 1 || count > 4) {
        return false;
    }
    const QString normalized = QString(text).replace(QLatin1Char(','), QLatin1Char(' '));
    const QStringList parts = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() != count) {
        return false;
    }
    for (int index = 0; index < count; ++index) {
        bool ok = false;
        const float value = parts[index].toFloat(&ok);
        if (!ok || !std::isfinite(value)) {
            return false;
        }
        out[index] = value;
    }
    return true;
}

int shaderPinDefaultLaneCount(ShaderNode::PinType type) {
    using PinType = ShaderNode::PinType;
    switch (type) {
        case PinType::Float: return 1;
        case PinType::Vector2: return 2;
        case PinType::Vector3: return 3;
        case PinType::Vector4: return 4;
        default: return 0;
    }
}

QString shaderPinDefaultText(const ShaderNode::Pin* pin) {
    if (!pin || !pin->hasDefaultValue) {
        return {};
    }
    QStringList components;
    const int laneCount = shaderPinDefaultLaneCount(pin->type);
    for (int lane = 0; lane < laneCount; ++lane) {
        components.push_back(QString::number(pin->defaultValue[lane], 'g', 4));
    }
    return components.join(QLatin1Char(' '));
}

ArtifactCompositionEditor* findActiveCompositionEditor(QWidget* origin) {
    QWidget* window = origin ? origin->window() : nullptr;
    if (!window) {
        return nullptr;
    }
    const auto editors = window->findChildren<ArtifactCompositionEditor*>();
    if (editors.isEmpty()) {
        return nullptr;
    }
    QWidget* focus = QApplication::focusWidget();
    for (ArtifactCompositionEditor* editor : editors) {
        if (!editor || !editor->isVisible()) {
            continue;
        }
        if (focus && (editor == focus || editor->isAncestorOf(focus))) {
            return editor;
        }
    }
    for (ArtifactCompositionEditor* editor : editors) {
        if (editor && editor->isVisible()) {
            return editor;
        }
    }
    return editors.front();
}

} // namespace

enum class ShaderGraphNodeKind {
    Value, RGB, TexCoord, Mapping, Mapping3D, ImageTexture, Noise, Voronoi, Checker, Gradient,
    Math, MixRGB, ColorRamp, Principled, Diffuse, Glossy, Glass, Holdout, Emission, MixShader,
    Geometry, Fresnel, LayerWeight, Blackbody, NormalMap, Bump,
    Invert, Gamma, HueSatVal, Luminance, SeparateColor, CombineColor,
    SeparateXYZ, CombineXYZ,
    VectorMath,
    Vector3Scale, Vector3Dot, Vector3Cross, Vector3Distance,
    Vector3Length, Vector3Normalize, MapRange, Clamp, MaterialOutput
};

struct ShaderGraphNodeDef {
    ShaderGraphNodeKind kind;
    const char* menuLabel;
    const char* title;
    const char* nodeId;
};

const std::vector<ShaderGraphNodeDef>& shaderGraphNodeDefs() {    static const std::vector<ShaderGraphNodeDef> defs = {
        {ShaderGraphNodeKind::Value, "Input > Value", "Value", "value"},
        {ShaderGraphNodeKind::RGB, "Input > RGB", "RGB", "rgb"},
        {ShaderGraphNodeKind::TexCoord, "Input > Texture Coordinate", "Texture Coordinate", "texcoord"},
        {ShaderGraphNodeKind::Mapping, "Vector > Mapping", "Mapping", "mapping"},
        {ShaderGraphNodeKind::Mapping3D, "Vector > Mapping 3D", "Mapping 3D", "mapping3d"},
        {ShaderGraphNodeKind::Geometry, "Input > Geometry", "Geometry", "geometry"},
        {ShaderGraphNodeKind::ImageTexture, "Texture > Image Texture", "Image Texture", "image"},
        {ShaderGraphNodeKind::Noise, "Texture > Noise Texture", "Noise Texture", "noise"},
        {ShaderGraphNodeKind::Voronoi, "Texture > Voronoi Texture", "Voronoi Texture", "voronoi"},
        {ShaderGraphNodeKind::Checker, "Texture > Checker Texture", "Checker Texture", "checker"},
        {ShaderGraphNodeKind::Gradient, "Texture > Gradient Texture", "Gradient Texture", "gradient"},
        {ShaderGraphNodeKind::Math, "Converter > Math", "Math", "math"},
        {ShaderGraphNodeKind::MixRGB, "Color > Mix", "Mix", "mix"},
        {ShaderGraphNodeKind::ColorRamp, "Color > Color Ramp", "Color Ramp", "ramp"},
        {ShaderGraphNodeKind::Invert, "Color > Invert", "Invert", "invert"},
        {ShaderGraphNodeKind::Gamma, "Color > Gamma", "Gamma", "gamma"},
        {ShaderGraphNodeKind::HueSatVal, "Color > Hue Saturation Value", "Hue Saturation Value", "hsv"},
        {ShaderGraphNodeKind::Luminance, "Color > Luminance", "Luminance", "luma"},
        {ShaderGraphNodeKind::SeparateColor, "Color > Separate Color", "Separate Color", "separatecolor"},
        {ShaderGraphNodeKind::CombineColor, "Color > Combine Color", "Combine Color", "combinecolor"},
        {ShaderGraphNodeKind::SeparateXYZ, "Vector > Separate XYZ", "Separate XYZ", "separatexyz"},
        {ShaderGraphNodeKind::CombineXYZ, "Vector > Combine XYZ", "Combine XYZ", "combinexyz"},
        {ShaderGraphNodeKind::VectorMath, "Vector > Vector Math", "Vector Math", "vectormath"},
        {ShaderGraphNodeKind::MapRange, "Converter > Map Range", "Map Range", "maprange"},
        {ShaderGraphNodeKind::Clamp, "Converter > Clamp", "Clamp", "clamp"},
        {ShaderGraphNodeKind::Principled, "Shader > Principled BSDF", "Principled BSDF", "principled"},
        {ShaderGraphNodeKind::Diffuse, "Shader > Diffuse BSDF", "Diffuse BSDF", "diffuse"},
        {ShaderGraphNodeKind::Glossy, "Shader > Glossy BSDF", "Glossy BSDF", "glossy"},
        {ShaderGraphNodeKind::Glass, "Shader > Glass BSDF", "Glass BSDF", "glass"},
        {ShaderGraphNodeKind::Holdout, "Shader > Holdout", "Holdout", "holdout"},
        {ShaderGraphNodeKind::Emission, "Shader > Emission", "Emission", "emission"},
        {ShaderGraphNodeKind::MixShader, "Shader > Mix Shader", "Mix Shader", "mixshader"},
        {ShaderGraphNodeKind::Fresnel, "Shader > Fresnel", "Fresnel", "fresnel"},
        {ShaderGraphNodeKind::LayerWeight, "Shader > Layer Weight", "Layer Weight", "layerweight"},
        {ShaderGraphNodeKind::Blackbody, "Shader > Blackbody", "Blackbody", "blackbody"},
        {ShaderGraphNodeKind::NormalMap, "Vector > Normal Map", "Normal Map", "normalmap"},
        {ShaderGraphNodeKind::Bump, "Vector > Bump", "Bump", "bump"},
        {ShaderGraphNodeKind::MaterialOutput, "Output > Material Output", "Material Output", "output"},
    };
    return defs;
}

class ShaderGraphNodeItem : public QGraphicsRectItem {
public:
    ShaderNode::ShaderNodeBase* node = nullptr;
    ShaderGraphNodeKind kind = ShaderGraphNodeKind::Value;
    QString title;
    QString summary;
    std::function<void()> positionChanged;
    std::function<void(const QString&)> socketDefaultChanged;
    QWidget* dialogParent = nullptr;

    ShaderGraphNodeItem(ShaderNode::ShaderNodeBase* backendNode,
                        ShaderGraphNodeKind nodeKind,
                        const QString& nodeTitle)
        : node(backendNode), kind(nodeKind), title(nodeTitle) {
        setFlag(ItemIsMovable);
        setFlag(ItemIsSelectable);
        setFlag(ItemSendsGeometryChanges);
        setToolTip(QStringLiteral("Double-click a numeric input row to edit its default. Enter 'inherit' to clear it."));
        refreshRect();
    }

    int inputCount() const {
        return node ? static_cast<int>(node->inputs.size()) : 0;
    }

    int outputCount() const {
        return node ? static_cast<int>(node->outputs.size()) : 0;
    }

    int rowCount() const {
        return std::max(1, std::max(inputCount(), outputCount()));
    }

    void refreshRect() {
        setRect(0, 0, kNodeWidth, kHeaderHeight + rowCount() * kRowHeight + 4.0f);
    }

    QPointF inputPortPos(int index) const {
        return mapToScene(QPointF(0.0f, kHeaderHeight + index * kRowHeight + kRowHeight * 0.5f));
    }

    QPointF outputPortPos(int index) const {
        return mapToScene(QPointF(kNodeWidth, kHeaderHeight + index * kRowHeight + kRowHeight * 0.5f));
    }

    // Returns {isInput, pinIndex} or {false, -1} when no port hit.
    std::pair<bool, int> portAt(const QPointF& scenePos) const {
        for (int i = 0; i < inputCount(); ++i) {
            const QPointF d = scenePos - inputPortPos(i);
            if (d.x() * d.x() + d.y() * d.y() <= kPortHitRadius * kPortHitRadius) {
                return {true, i};
            }
        }
        for (int i = 0; i < outputCount(); ++i) {
            const QPointF d = scenePos - outputPortPos(i);
            if (d.x() * d.x() + d.y() * d.y() <= kPortHitRadius * kPortHitRadius) {
                return {false, i};
            }
        }
        return {false, -1};
    }

    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override {
        Q_UNUSED(option);
        Q_UNUSED(widget);
        const QRectF bounds = rect();
        const bool selected = isSelected();
        painter->setPen(QPen(selected ? QColor(240, 200, 90) : QColor(70, 70, 75), selected ? 2.0f : 1.0f));
        painter->setBrush(QColor(42, 42, 46));
        painter->drawRoundedRect(bounds, 5.0f, 5.0f);
        painter->setBrush(QColor(58, 58, 64));
        painter->drawRoundedRect(QRectF(bounds.left(), bounds.top(), bounds.width(), kHeaderHeight), 5.0f, 5.0f);
        painter->setPen(QColor(230, 230, 230));
        QFont titleFont = painter->font();
        titleFont.setBold(true);
        painter->setFont(titleFont);
        painter->drawText(QRectF(bounds.left() + 8.0f, bounds.top(), bounds.width() - 16.0f, kHeaderHeight),
                          Qt::AlignLeft | Qt::AlignVCenter, title);
        painter->setFont(QFont());
        QFont smallFont = painter->font();
        smallFont.setPointSize(std::max(7, smallFont.pointSize() - 1));
        painter->setFont(smallFont);
        for (int i = 0; i < inputCount(); ++i) {
            const QPointF local = mapFromScene(inputPortPos(i));
            const ShaderNode::Pin* pin = node->inputs[static_cast<size_t>(i)].get();
            painter->setPen(QPen(QColor(20, 20, 20)));
            painter->setBrush(shaderPortColor(pin->type));
            painter->drawEllipse(local, kPortRadius, kPortRadius);
            painter->setPen(QColor(200, 200, 200));
            QString label = QString::fromStdString(pin->name);
            const QString defaultText = shaderPinDefaultText(pin);
            if (!defaultText.isEmpty()) {
                label += QStringLiteral(" = ") + defaultText;
            }
            painter->drawText(QRectF(12.0f, kHeaderHeight + i * kRowHeight, kNodeWidth - 24.0f, kRowHeight),
                              Qt::AlignLeft | Qt::AlignVCenter, label);
        }
        for (int i = 0; i < outputCount(); ++i) {
            const QPointF local = mapFromScene(outputPortPos(i));
            painter->setPen(QPen(QColor(20, 20, 20)));
            painter->setBrush(shaderPortColor(node->outputs[static_cast<size_t>(i)]->type));
            painter->drawEllipse(local, kPortRadius, kPortRadius);
            painter->setPen(QColor(200, 200, 200));
            painter->drawText(QRectF(12.0f, kHeaderHeight + (rowCount() - outputCount() + i) * kRowHeight,
                                     kNodeWidth - 24.0f, kRowHeight),
                              Qt::AlignRight | Qt::AlignVCenter,
                              QString::fromStdString(node->outputs[static_cast<size_t>(i)]->name));
        }
        if (!summary.isEmpty()) {
            painter->setPen(QColor(150, 150, 155));
            painter->drawText(QRectF(bounds.left() + 8.0f, bounds.bottom() - 16.0f,
                                     bounds.width() - 16.0f, 14.0f),
                              Qt::AlignLeft | Qt::AlignVCenter, summary);
        }
    }

    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override {
        const int row = static_cast<int>((event->pos().y() - kHeaderHeight) / kRowHeight);
        if (node && event->pos().x() >= 10.0 && event->pos().x() <= kNodeWidth * 0.72f &&
            row >= 0 && row < inputCount()) {
            ShaderNode::Pin* pin = node->inputs[static_cast<size_t>(row)].get();
            const int laneCount = pin ? shaderPinDefaultLaneCount(pin->type) : 0;
            if (pin && laneCount > 0) {
                const QString initial = pin->hasDefaultValue
                    ? shaderPinDefaultText(pin)
                    : QStringLiteral("inherit");
                bool accepted = false;
                const QString value = QInputDialog::getText(
                    dialogParent, QString::fromStdString(node->name) + QStringLiteral(" Input"),
                    QString::fromStdString(pin->name) +
                        QStringLiteral(" (space-separated values; current: %1; use inherit to clear):")
                            .arg(pin->hasDefaultValue ? shaderPinDefaultText(pin)
                                                      : QStringLiteral("inherit")),
                    QLineEdit::Normal, initial, &accepted);
                if (accepted) {
                    if (value.trimmed().compare(QStringLiteral("inherit"), Qt::CaseInsensitive) == 0) {
                        pin->hasDefaultValue = false;
                        update();
                        if (socketDefaultChanged) {
                            socketDefaultChanged(QStringLiteral("Socket uses its inherited default. Apply to rebuild the material."));
                        }
                    } else {
                        float values[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                        if (!parseFloatValues(value, values, laneCount)) {
                            if (socketDefaultChanged) {
                                socketDefaultChanged(QStringLiteral("Socket default needs finite values matching its type."));
                            }
                        } else {
                            for (int lane = 0; lane < 4; ++lane) {
                                pin->defaultValue[lane] = lane < laneCount
                                    ? values[lane]
                                    : (lane == 3 ? 1.0f : 0.0f);
                            }
                            pin->hasDefaultValue = true;
                            update();
                            if (socketDefaultChanged) {
                                socketDefaultChanged(QStringLiteral("Socket default saved. Apply to rebuild the material."));
                            }
                        }
                    }
                }
                event->accept();
                return;
            }
        }
        QGraphicsRectItem::mouseDoubleClickEvent(event);
    }

    QVariant itemChange(QGraphicsItem::GraphicsItemChange change,
                        const QVariant& value) override {
        const QVariant result = QGraphicsRectItem::itemChange(change, value);
        if (change == QGraphicsItem::ItemPositionHasChanged && positionChanged) {
            positionChanged();
        }
        return result;
    }
};

class ShaderGraphEdgeItem : public QGraphicsPathItem {
public:
    ShaderNode::Pin* fromPin = nullptr;
    ShaderNode::Pin* toPin = nullptr;
    ShaderGraphNodeItem* fromItem = nullptr;
    ShaderGraphNodeItem* toItem = nullptr;
    int fromIndex = -1;
    int toIndex = -1;

    void refreshPath() {
        if (!fromItem || !toItem) {
            return;
        }
        const QPointF p0 = fromItem->outputPortPos(fromIndex);
        const QPointF p1 = toItem->inputPortPos(toIndex);
        const double dx = std::max(24.0, std::abs(p1.x() - p0.x()) * 0.5);
        QPainterPath path(p0);
        path.cubicTo(p0 + QPointF(dx, 0), p1 - QPointF(dx, 0), p1);
        setPath(path);
    }
};

class ArtifactShaderGraphWidget::Impl {
public:
    ArtifactShaderGraphWidget* owner_ = nullptr;
    // Keep the Qt-owned children observable during dock teardown.  The view
    // must be destroyed before the scene so that QGraphicsScene cannot call
    // back into a partially destroyed QGraphicsView.
    QPointer<QGraphicsScene> scene_;
    QPointer<QGraphicsView> view_;
    QLabel* status_ = nullptr;
    ShaderNode::NodeGraph graph_;
    std::vector<ShaderGraphNodeItem*> items_;
    std::vector<ShaderGraphEdgeItem*> edges_;
    int nodeCounter_ = 0;

    struct SelectedEdge {
        QString fromNodeId;
        int fromIndex = -1;
        QString toNodeId;
        int toIndex = -1;
    };

    struct GraphSnapshot {
        std::string json;
        ArtifactCore::NamedVector<QString> selectedNodeIds{
            ArtifactCore::ContainerName{"ShaderGraph.Undo.SelectedNodeIds"}};
        ArtifactCore::NamedVector<SelectedEdge> selectedEdges{
            ArtifactCore::ContainerName{"ShaderGraph.Undo.SelectedEdges"}};
        bool eligibleForHistory = false;
    };

    struct GraphHistoryEntry {
        QString label;
        GraphSnapshot before;
        GraphSnapshot after;
    };

    static constexpr size_t kGraphHistoryMaxEntries = 64;
    static constexpr size_t kGraphHistoryMaxBytes = 32u * 1024u * 1024u;
    static constexpr size_t kGraphHistoryMaxSnapshotBytes = 16u * 1024u * 1024u;

    ArtifactCore::NamedVector<GraphHistoryEntry> graphUndoHistory_{
        ArtifactCore::ContainerName{"ShaderGraph.UndoHistory"}};
    ArtifactCore::NamedVector<GraphHistoryEntry> graphRedoHistory_{
        ArtifactCore::ContainerName{"ShaderGraph.RedoHistory"}};
    size_t graphHistoryBytes_ = 0;
    GraphSnapshot pointerEditBefore_;
    bool pointerEditActive_ = false;

    class GraphEditScope {
    public:
        GraphEditScope(Impl& impl, QString label)
            : impl_(impl), label_(std::move(label)) {
            impl_.finishPointerEdit();
            before_ = impl_.captureGraphSnapshot();
        }

        ~GraphEditScope() {
            impl_.commitGraphEdit(std::move(before_), label_);
        }

        GraphEditScope(const GraphEditScope&) = delete;
        GraphEditScope& operator=(const GraphEditScope&) = delete;

    private:
        Impl& impl_;
        GraphSnapshot before_;
        QString label_;
    };

    struct PendingLink {
        bool active = false;
        ShaderGraphNodeItem* fromItem = nullptr;
        int fromIndex = -1;
        QGraphicsPathItem* preview = nullptr;
    } pending_;

    class GraphView : public QGraphicsView {
    public:
        Impl* impl_ = nullptr;
        GraphView(QGraphicsScene* scene, Impl* impl, QWidget* parent = nullptr)
            : QGraphicsView(scene, parent), impl_(impl) {}

    private:
        bool spaceDown_ = false;
        bool panning_ = false;
        Qt::MouseButton panButton_ = Qt::NoButton;
        QPoint lastPanPosition_;

        void beginPan(QMouseEvent* event) {
            panning_ = true;
            panButton_ = event->button();
            lastPanPosition_ = event->position().toPoint();
            viewport()->setCursor(Qt::ClosedHandCursor);
            event->accept();
        }

    public:

        bool event(QEvent* event) override {
            if (impl_ && event->type() == QEvent::ShortcutOverride) {
                const auto* keyEvent = static_cast<const QKeyEvent*>(event);
                const bool undoShortcut =
                    keyEvent->modifiers() == Qt::ControlModifier &&
                    keyEvent->key() == Qt::Key_Z && impl_->canUndoGraphEdit();
                const bool redoShortcut =
                    ((keyEvent->modifiers() ==
                          (Qt::ControlModifier | Qt::ShiftModifier) &&
                      keyEvent->key() == Qt::Key_Z) ||
                     (keyEvent->modifiers() == Qt::ControlModifier &&
                      keyEvent->key() == Qt::Key_Y)) &&
                    impl_->canRedoGraphEdit();
                const bool addNodeShortcut =
                    keyEvent->modifiers() == Qt::ShiftModifier &&
                    keyEvent->key() == Qt::Key_A;
                const bool copyShortcut =
                    keyEvent->modifiers() == Qt::ControlModifier &&
                    keyEvent->key() == Qt::Key_C &&
                    impl_->selectedNodeCount() > 0;
                const bool pasteShortcut =
                    keyEvent->modifiers() == Qt::ControlModifier &&
                    keyEvent->key() == Qt::Key_V &&
                    impl_->hasSelectionClipboard();
                if (undoShortcut || redoShortcut || addNodeShortcut ||
                    copyShortcut || pasteShortcut) {
                    event->accept();
                    return true;
                }
            }
            return QGraphicsView::event(event);
        }

        void focusOutEvent(QFocusEvent* event) override {
            // Key/button releases may go to another widget after focus moves.
            spaceDown_ = false;
            panning_ = false;
            panButton_ = Qt::NoButton;
            viewport()->unsetCursor();
            QGraphicsView::focusOutEvent(event);
        }

        void mousePressEvent(QMouseEvent* event) override {
            if (event->button() == Qt::MiddleButton ||
                (event->button() == Qt::LeftButton && spaceDown_)) {
                beginPan(event);
                return;
            }
            if (impl_ && event->button() == Qt::LeftButton) {
                const QPointF scenePos = mapToScene(event->position().toPoint());
                impl_->beginPointerEdit(scenePos);
                if (impl_->handlePortPress(scenePos)) {
                    return;
                }
            }
            QGraphicsView::mousePressEvent(event);
        }

        void mouseReleaseEvent(QMouseEvent* event) override {
            if (panning_ && event->button() == panButton_) {
                panning_ = false;
                panButton_ = Qt::NoButton;
                viewport()->unsetCursor();
                event->accept();
                return;
            }
            QGraphicsView::mouseReleaseEvent(event);
            if (impl_ && event->button() == Qt::LeftButton) {
                impl_->finishPointerEdit();
            }
        }

        void mouseDoubleClickEvent(QMouseEvent* event) override {
            if (impl_ && event->button() == Qt::LeftButton) {
                impl_->beginPointerEdit(mapToScene(event->position().toPoint()));
            }
            QGraphicsView::mouseDoubleClickEvent(event);
            if (impl_ && event->button() == Qt::LeftButton) {
                impl_->finishPointerEdit();
            }
        }

        void mouseMoveEvent(QMouseEvent* event) override {
            if (panning_) {
                const QPoint position = event->position().toPoint();
                const QPoint delta = position - lastPanPosition_;
                horizontalScrollBar()->setValue(
                    horizontalScrollBar()->value() - delta.x());
                verticalScrollBar()->setValue(
                    verticalScrollBar()->value() - delta.y());
                lastPanPosition_ = position;
                event->accept();
                return;
            }
            if (impl_) {
                impl_->handleMouseMove(mapToScene(event->position().toPoint()));
            }
            QGraphicsView::mouseMoveEvent(event);
        }

        void contextMenuEvent(QContextMenuEvent* event) override {
            if (impl_) {
                impl_->showContextMenu(event->globalPos(), mapToScene(event->pos()));
                event->accept();
                return;
            }
            QGraphicsView::contextMenuEvent(event);
        }

        void wheelEvent(QWheelEvent* event) override {
            if (event->modifiers() == Qt::ControlModifier &&
                event->angleDelta().y() != 0) {
                const qreal currentZoom = transform().m11();
                if (currentZoom > 0.0) {
                    const qreal steps =
                        static_cast<qreal>(event->angleDelta().y()) / 120.0;
                    const qreal requestedZoom = currentZoom * std::pow(1.15, steps);
                    const qreal targetZoom = std::clamp(requestedZoom, 0.4, 2.0);
                    scale(targetZoom / currentZoom, targetZoom / currentZoom);
                }
                event->accept();
                return;
            }
            QGraphicsView::wheelEvent(event);
        }

        void keyPressEvent(QKeyEvent* event) override {
            if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
                spaceDown_ = true;
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::NoModifier &&
                event->key() == Qt::Key_F) {
                impl_->frameGraph(true);
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::NoModifier &&
                event->key() == Qt::Key_Home) {
                impl_->frameGraph(false);
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::ShiftModifier &&
                event->key() == Qt::Key_A) {
                impl_->searchAddNode();
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::ControlModifier &&
                event->key() == Qt::Key_Z && impl_->canUndoGraphEdit()) {
                impl_->undoGraphEdit();
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                ((event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
                  event->key() == Qt::Key_Z) ||
                 (event->modifiers() == Qt::ControlModifier &&
                  event->key() == Qt::Key_Y)) &&
                impl_->canRedoGraphEdit()) {
                impl_->redoGraphEdit();
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::ControlModifier &&
                event->key() == Qt::Key_C &&
                impl_->selectedNodeCount() > 0) {
                impl_->copySelectedNodes();
                event->accept();
                return;
            }
            if (impl_ && !event->isAutoRepeat() &&
                event->modifiers() == Qt::ControlModifier &&
                event->key() == Qt::Key_V &&
                impl_->hasSelectionClipboard()) {
                impl_->pasteSelectedNodes(impl_->sceneCenter());
                event->accept();
                return;
            }
            if (impl_ && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
                !event->isAutoRepeat()) {
                impl_->deleteSelected();
                event->accept();
                return;
            }
            if (impl_ && event->key() == Qt::Key_Escape && !event->isAutoRepeat()) {
                impl_->cancelPending();
                event->accept();
                return;
            }
            QGraphicsView::keyPressEvent(event);
        }

        void keyReleaseEvent(QKeyEvent* event) override {
            if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
                spaceDown_ = false;
                event->accept();
                return;
            }
            QGraphicsView::keyReleaseEvent(event);
        }
    };

    void setupUi(QWidget* parent) {
        auto* layout = new QVBoxLayout(parent);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        scene_ = new QGraphicsScene(parent);
        auto* graphView = new GraphView(scene_, this, parent);
        graphView->setAccessibleName(QStringLiteral("Shader graph view"));
        graphView->setAccessibleDescription(
            QStringLiteral(
                "Edit the Blender-style material node graph. Press Shift+A to search and add a node."));
        graphView->setRenderHint(QPainter::Antialiasing);
        graphView->setDragMode(QGraphicsView::RubberBandDrag);
        graphView->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        graphView->setResizeAnchor(QGraphicsView::AnchorViewCenter);
        graphView->setBackgroundBrush(QColor(30, 30, 32));
        view_ = graphView;
        layout->addWidget(view_);
        status_ = new QLabel(
            QStringLiteral("Shift+A: Search/add node. Right-click: Add node / Apply. ") +
                QStringLiteral("Drag from an output port to link. Ctrl+wheel: zoom; ") +
                QStringLiteral("middle-drag or Space+drag: pan. F: focus selection/output; ") +
                QStringLiteral("Home: frame all. Ctrl+C/V: copy/paste; ") +
                QStringLiteral("Ctrl+Z / Ctrl+Shift+Z: undo / redo."),
            parent);
        status_->setWordWrap(true);
        status_->setMinimumHeight(28);
        QPalette statusPalette = status_->palette();
        statusPalette.setColor(QPalette::Window, QColor(38, 38, 42));
        statusPalette.setColor(QPalette::WindowText, QColor(200, 200, 200));
        status_->setPalette(statusPalette);
        status_->setAutoFillBackground(true);
        layout->addWidget(status_);
        setStatus(QStringLiteral("Empty graph. Right-click to add nodes."));
    }

    void setStatus(const QString& text) {
        if (status_) {
            status_->setText(text);
        }
    }

    void frameGraph(bool selectionOnly, ShaderGraphNodeItem* explicitItem = nullptr) {
        if (!view_) {
            return;
        }
        QRectF bounds;
        bool hasBounds = false;
        const auto addItemBounds = [&bounds, &hasBounds](
            const ShaderGraphNodeItem* item) {
            if (!item) {
                return;
            }
            const QRectF itemBounds = item->sceneBoundingRect();
            bounds = hasBounds ? bounds.united(itemBounds) : itemBounds;
            hasBounds = true;
        };
        if (explicitItem) {
            addItemBounds(explicitItem);
        } else {
            for (const ShaderGraphNodeItem* item : items_) {
                if (!item) {
                    continue;
                }
                if (!selectionOnly || item->isSelected()) {
                    addItemBounds(item);
                }
            }
        }
        bool focusedActiveOutput = false;
        bool framedAllFallback = false;
        if (selectionOnly && !explicitItem && !hasBounds) {
            for (const ShaderGraphNodeItem* item : items_) {
                const auto* output = item
                    ? dynamic_cast<const ShaderNode::MaterialOutputNode*>(item->node)
                    : nullptr;
                if (output && output->active) {
                    addItemBounds(item);
                    focusedActiveOutput = true;
                    break;
                }
            }
            if (!hasBounds) {
                for (const ShaderGraphNodeItem* item : items_) {
                    addItemBounds(item);
                }
                framedAllFallback = hasBounds;
            }
        }
        if (!hasBounds) {
            setStatus(QStringLiteral("There are no shader nodes to frame."));
            return;
        }

        bounds.adjust(-56.0, -40.0, 56.0, 40.0);
        view_->fitInView(bounds, Qt::KeepAspectRatio);
        const qreal fittedZoom = view_->transform().m11();
        if (fittedZoom > 0.0) {
            const qreal boundedZoom = std::clamp(fittedZoom, 0.4, 2.0);
            if (boundedZoom != fittedZoom) {
                view_->scale(boundedZoom / fittedZoom, boundedZoom / fittedZoom);
            }
        }
        view_->centerOn(bounds.center());
        if (explicitItem) {
            setStatus(QStringLiteral("Focused %1.").arg(explicitItem->title));
        } else if (selectionOnly && selectedNodeCount() > 0) {
            setStatus(QStringLiteral("Focused selected shader nodes."));
        } else if (focusedActiveOutput) {
            setStatus(QStringLiteral("Focused the active output."));
        } else if (framedAllFallback) {
            setStatus(QStringLiteral("Focused all shader nodes; no active output was selected."));
        } else {
            setStatus(QStringLiteral("Framed all shader nodes."));
        }
    }

    GraphSnapshot captureGraphSnapshot() const {
        GraphSnapshot snapshot;
        snapshot.json = graph_.toJson(exportLayout());
        snapshot.eligibleForHistory = !snapshot.json.empty() &&
            snapshot.json.size() <= kGraphHistoryMaxSnapshotBytes;
        if (!snapshot.eligibleForHistory) {
            return snapshot;
        }

        for (const ShaderGraphNodeItem* item : items_) {
            if (item && item->node && item->isSelected()) {
                snapshot.selectedNodeIds.push_back(
                    QString::fromStdString(item->node->id));
            }
        }
        for (const ShaderGraphEdgeItem* edge : edges_) {
            if (!edge || !edge->isSelected() || !edge->fromItem ||
                !edge->fromItem->node || !edge->toItem || !edge->toItem->node) {
                continue;
            }
            snapshot.selectedEdges.push_back(SelectedEdge{
                QString::fromStdString(edge->fromItem->node->id), edge->fromIndex,
                QString::fromStdString(edge->toItem->node->id), edge->toIndex});
        }
        return snapshot;
    }

    static size_t graphSnapshotBytes(const GraphSnapshot& snapshot) {
        size_t bytes = sizeof(GraphSnapshot) + snapshot.json.capacity();
        bytes += snapshot.selectedNodeIds.capacity() * sizeof(QString);
        for (const QString& id : snapshot.selectedNodeIds) {
            bytes += static_cast<size_t>(id.capacity()) * sizeof(QChar);
        }
        bytes += snapshot.selectedEdges.capacity() *
            sizeof(SelectedEdge);
        for (const SelectedEdge& edge : snapshot.selectedEdges) {
            bytes += static_cast<size_t>(edge.fromNodeId.capacity() +
                                         edge.toNodeId.capacity()) *
                sizeof(QChar);
        }
        return bytes;
    }

    static size_t graphHistoryEntryBytes(const GraphHistoryEntry& entry) {
        return sizeof(GraphHistoryEntry) + graphSnapshotBytes(entry.before) +
            graphSnapshotBytes(entry.after) +
            static_cast<size_t>(entry.label.capacity()) * sizeof(QChar);
    }

    void clearGraphHistory() {
        graphUndoHistory_.clear();
        graphRedoHistory_.clear();
        graphHistoryBytes_ = 0;
    }

    void commitGraphEdit(GraphSnapshot before, const QString& label) {
        GraphSnapshot after = captureGraphSnapshot();
        if (before.json == after.json) {
            return;
        }

        for (const GraphHistoryEntry& entry : graphRedoHistory_) {
            graphHistoryBytes_ -= graphHistoryEntryBytes(entry);
        }
        graphRedoHistory_.clear();

        if (!before.eligibleForHistory || !after.eligibleForHistory) {
            clearGraphHistory();
            setStatus(QStringLiteral("Graph edit applied; undo history reset because the graph exceeds the 16 MiB snapshot limit."));
            return;
        }

        GraphHistoryEntry entry{label, std::move(before), std::move(after)};
        const size_t entryBytes = graphHistoryEntryBytes(entry);
        if (entryBytes > kGraphHistoryMaxBytes) {
            clearGraphHistory();
            setStatus(QStringLiteral("Graph edit applied; undo history reset because this edit exceeds the 32 MiB history limit."));
            return;
        }
        graphUndoHistory_.push_back(std::move(entry));
        graphHistoryBytes_ += entryBytes;
        while (static_cast<size_t>(graphUndoHistory_.size()) > kGraphHistoryMaxEntries ||
               graphHistoryBytes_ > kGraphHistoryMaxBytes) {
            const GraphHistoryEntry* oldest = graphUndoHistory_.front();
            if (!oldest) {
                clearGraphHistory();
                break;
            }
            graphHistoryBytes_ -= graphHistoryEntryBytes(*oldest);
            graphUndoHistory_.removeFirst();
        }
    }

    bool restoreGraphSnapshot(const GraphSnapshot& snapshot) {
        if (!snapshot.eligibleForHistory || snapshot.json.empty()) {
            return false;
        }
        ShaderNode::NodeGraph restoredGraph;
        const ShaderNode::MaterialGraphLoadResult loaded =
            restoredGraph.fromJson(snapshot.json);
        if (!loaded.ok) {
            return false;
        }
        graph_ = std::move(restoredGraph);
        rebuildFromBackend(loaded.layout);
        for (ShaderGraphNodeItem* item : items_) {
            if (item && item->node) {
                item->setSelected(snapshot.selectedNodeIds.contains(
                    QString::fromStdString(item->node->id)));
            }
        }
        for (ShaderGraphEdgeItem* edge : edges_) {
            if (!edge || !edge->fromItem || !edge->fromItem->node ||
                !edge->toItem || !edge->toItem->node) {
                continue;
            }
            const QString fromId = QString::fromStdString(edge->fromItem->node->id);
            const QString toId = QString::fromStdString(edge->toItem->node->id);
            const bool selected = std::any_of(
                snapshot.selectedEdges.begin(), snapshot.selectedEdges.end(),
                [&edge, &fromId, &toId](const SelectedEdge& candidate) {
                    return candidate.fromNodeId == fromId &&
                        candidate.fromIndex == edge->fromIndex &&
                        candidate.toNodeId == toId &&
                        candidate.toIndex == edge->toIndex;
                });
            edge->setSelected(selected);
        }
        return true;
    }

    bool canUndoGraphEdit() const { return graphUndoHistory_.notEmpty(); }
    bool canRedoGraphEdit() const { return graphRedoHistory_.notEmpty(); }

    void undoGraphEdit() {
        finishPointerEdit();
        if (graphUndoHistory_.isEmpty()) {
            return;
        }
        GraphHistoryEntry entry = graphUndoHistory_.takeLast();
        if (!restoreGraphSnapshot(entry.before)) {
            graphUndoHistory_.push_back(std::move(entry));
            setStatus(QStringLiteral("Could not restore the previous shader graph state."));
            return;
        }
        setStatus(QStringLiteral("Undid: %1. Apply to rebuild the material.").arg(entry.label));
        graphRedoHistory_.push_back(std::move(entry));
    }

    void redoGraphEdit() {
        finishPointerEdit();
        if (graphRedoHistory_.isEmpty()) {
            return;
        }
        GraphHistoryEntry entry = graphRedoHistory_.takeLast();
        if (!restoreGraphSnapshot(entry.after)) {
            graphRedoHistory_.push_back(std::move(entry));
            setStatus(QStringLiteral("Could not restore the redone shader graph state."));
            return;
        }
        setStatus(QStringLiteral("Redid: %1. Apply to rebuild the material.").arg(entry.label));
        graphUndoHistory_.push_back(std::move(entry));
    }

    void beginPointerEdit(const QPointF& scenePos) {
        finishPointerEdit();
        if (!scene_ || !view_) {
            return;
        }
        QGraphicsItem* root = scene_->itemAt(scenePos, view_->transform());
        while (root) {
            if (dynamic_cast<ShaderGraphNodeItem*>(root)) {
                pointerEditBefore_ = captureGraphSnapshot();
                // Keep oversized snapshots until the edit boundary too:
                // commitGraphEdit must invalidate stale history if JSON changed.
                pointerEditActive_ = true;
                return;
            }
            root = root->parentItem();
        }
    }

    void finishPointerEdit() {
        if (!pointerEditActive_) {
            return;
        }
        pointerEditActive_ = false;
        commitGraphEdit(std::move(pointerEditBefore_),
                        QStringLiteral("Move or connect shader nodes"));
        pointerEditBefore_ = GraphSnapshot{};
    }

    ShaderGraphNodeItem* itemForNode(ShaderNode::ShaderNodeBase* node) const {
        for (ShaderGraphNodeItem* item : items_) {
            if (item && item->node == node) {
                return item;
            }
        }
        return nullptr;
    }

    ShaderNode::ShaderNodeBase* createBackendNode(ShaderGraphNodeKind kind, const std::string& id) {        using namespace ShaderNode;
        switch (kind) {
            case ShaderGraphNodeKind::Value: return graph_.addNode(std::make_unique<ValueNode>(id));
            case ShaderGraphNodeKind::RGB: return graph_.addNode(std::make_unique<RGBNode>(id));
            case ShaderGraphNodeKind::TexCoord: return graph_.addNode(std::make_unique<TexCoordNode>(id));
            case ShaderGraphNodeKind::Mapping: return graph_.addNode(std::make_unique<MappingNode>(id));
            case ShaderGraphNodeKind::Mapping3D: return graph_.addNode(std::make_unique<Mapping3DNode>(id));
            case ShaderGraphNodeKind::ImageTexture: return graph_.addNode(std::make_unique<ImageTextureNode>(id));
            case ShaderGraphNodeKind::Noise: return graph_.addNode(std::make_unique<NoiseTextureNode>(id));
            case ShaderGraphNodeKind::Voronoi: return graph_.addNode(std::make_unique<VoronoiTextureNode>(id));
            case ShaderGraphNodeKind::Checker: return graph_.addNode(std::make_unique<CheckerTextureNode>(id));
            case ShaderGraphNodeKind::Gradient: return graph_.addNode(std::make_unique<GradientTextureNode>(id));
            case ShaderGraphNodeKind::Math: return graph_.addNode(std::make_unique<MathNode>(id));
            case ShaderGraphNodeKind::MixRGB: return graph_.addNode(std::make_unique<MixRGBNode>(id));
            case ShaderGraphNodeKind::ColorRamp: return graph_.addNode(std::make_unique<ColorRampNode>(id));
            case ShaderGraphNodeKind::Principled: return graph_.addNode(std::make_unique<PrincipledBSDFNode>(id));
            case ShaderGraphNodeKind::Diffuse: return graph_.addNode(std::make_unique<DiffuseBSDFNode>(id));
            case ShaderGraphNodeKind::Glossy: return graph_.addNode(std::make_unique<GlossyBSDFNode>(id));
            case ShaderGraphNodeKind::Glass: return graph_.addNode(std::make_unique<GlassBSDFNode>(id));
            case ShaderGraphNodeKind::Holdout: return graph_.addNode(std::make_unique<HoldoutNode>(id));
            case ShaderGraphNodeKind::Emission: return graph_.addNode(std::make_unique<EmissionNode>(id));
            case ShaderGraphNodeKind::MixShader: return graph_.addNode(std::make_unique<MixShaderNode>(id));
            case ShaderGraphNodeKind::Geometry: return graph_.addNode(std::make_unique<GeometryNode>(id));
            case ShaderGraphNodeKind::Fresnel: return graph_.addNode(std::make_unique<FresnelNode>(id));
            case ShaderGraphNodeKind::LayerWeight: return graph_.addNode(std::make_unique<LayerWeightNode>(id));
            case ShaderGraphNodeKind::Blackbody: return graph_.addNode(std::make_unique<BlackbodyNode>(id));
            case ShaderGraphNodeKind::NormalMap: return graph_.addNode(std::make_unique<NormalMapNode>(id));
            case ShaderGraphNodeKind::Bump: return graph_.addNode(std::make_unique<BumpNode>(id));
            case ShaderGraphNodeKind::Invert: return graph_.addNode(std::make_unique<InvertNode>(id));
            case ShaderGraphNodeKind::Gamma: return graph_.addNode(std::make_unique<GammaNode>(id));
            case ShaderGraphNodeKind::HueSatVal: return graph_.addNode(std::make_unique<HueSatValNode>(id));
            case ShaderGraphNodeKind::Luminance: return graph_.addNode(std::make_unique<LuminanceNode>(id));
            case ShaderGraphNodeKind::SeparateColor: return graph_.addNode(std::make_unique<SeparateColorNode>(id));
            case ShaderGraphNodeKind::CombineColor: return graph_.addNode(std::make_unique<CombineColorNode>(id));
            case ShaderGraphNodeKind::SeparateXYZ: return graph_.addNode(std::make_unique<SeparateXYZNode>(id));
            case ShaderGraphNodeKind::CombineXYZ: return graph_.addNode(std::make_unique<CombineXYZNode>(id));
            case ShaderGraphNodeKind::VectorMath: return graph_.addNode(std::make_unique<VectorMathNode>(id));
            case ShaderGraphNodeKind::Vector3Scale: return graph_.addNode(std::make_unique<Vector3ScaleNode>(id));
            case ShaderGraphNodeKind::Vector3Dot: return graph_.addNode(std::make_unique<Vector3DotNode>(id));
            case ShaderGraphNodeKind::Vector3Cross: return graph_.addNode(std::make_unique<Vector3CrossNode>(id));
            case ShaderGraphNodeKind::Vector3Distance: return graph_.addNode(std::make_unique<Vector3DistanceNode>(id));
            case ShaderGraphNodeKind::Vector3Length: return graph_.addNode(std::make_unique<Vector3LengthNode>(id));
            case ShaderGraphNodeKind::Vector3Normalize: return graph_.addNode(std::make_unique<Vector3NormalizeNode>(id));
            case ShaderGraphNodeKind::MapRange: return graph_.addNode(std::make_unique<MapRangeNode>(id));
            case ShaderGraphNodeKind::Clamp: return graph_.addNode(std::make_unique<ClampNode>(id));
            case ShaderGraphNodeKind::MaterialOutput: return graph_.addNode(std::make_unique<MaterialOutputNode>(id));
        }
        return nullptr;
    }

    static bool kindForBackendNode(ShaderNode::ShaderNodeBase* node, ShaderGraphNodeKind& kind) {
        using namespace ShaderNode;
        if (!node) {
            return false;
        }
        if (dynamic_cast<ValueNode*>(node)) { kind = ShaderGraphNodeKind::Value; return true; }
        if (dynamic_cast<RGBNode*>(node)) { kind = ShaderGraphNodeKind::RGB; return true; }
        if (dynamic_cast<TexCoordNode*>(node)) { kind = ShaderGraphNodeKind::TexCoord; return true; }
        if (dynamic_cast<MappingNode*>(node)) { kind = ShaderGraphNodeKind::Mapping; return true; }
        if (dynamic_cast<Mapping3DNode*>(node)) { kind = ShaderGraphNodeKind::Mapping3D; return true; }
        if (dynamic_cast<ImageTextureNode*>(node)) { kind = ShaderGraphNodeKind::ImageTexture; return true; }
        if (dynamic_cast<NoiseTextureNode*>(node)) { kind = ShaderGraphNodeKind::Noise; return true; }
        if (dynamic_cast<VoronoiTextureNode*>(node)) { kind = ShaderGraphNodeKind::Voronoi; return true; }
        if (dynamic_cast<CheckerTextureNode*>(node)) { kind = ShaderGraphNodeKind::Checker; return true; }
        if (dynamic_cast<GradientTextureNode*>(node)) { kind = ShaderGraphNodeKind::Gradient; return true; }
        if (dynamic_cast<MathNode*>(node)) { kind = ShaderGraphNodeKind::Math; return true; }
        if (dynamic_cast<MixRGBNode*>(node)) { kind = ShaderGraphNodeKind::MixRGB; return true; }
        if (dynamic_cast<ColorRampNode*>(node)) { kind = ShaderGraphNodeKind::ColorRamp; return true; }
        if (dynamic_cast<PrincipledBSDFNode*>(node)) { kind = ShaderGraphNodeKind::Principled; return true; }
        if (dynamic_cast<DiffuseBSDFNode*>(node)) { kind = ShaderGraphNodeKind::Diffuse; return true; }
        if (dynamic_cast<GlossyBSDFNode*>(node)) { kind = ShaderGraphNodeKind::Glossy; return true; }
        if (dynamic_cast<GlassBSDFNode*>(node)) { kind = ShaderGraphNodeKind::Glass; return true; }
        if (dynamic_cast<HoldoutNode*>(node)) { kind = ShaderGraphNodeKind::Holdout; return true; }
        if (dynamic_cast<EmissionNode*>(node)) { kind = ShaderGraphNodeKind::Emission; return true; }
        if (dynamic_cast<MixShaderNode*>(node)) { kind = ShaderGraphNodeKind::MixShader; return true; }
        if (dynamic_cast<GeometryNode*>(node)) { kind = ShaderGraphNodeKind::Geometry; return true; }
        if (dynamic_cast<FresnelNode*>(node)) { kind = ShaderGraphNodeKind::Fresnel; return true; }
        if (dynamic_cast<LayerWeightNode*>(node)) { kind = ShaderGraphNodeKind::LayerWeight; return true; }
        if (dynamic_cast<BlackbodyNode*>(node)) { kind = ShaderGraphNodeKind::Blackbody; return true; }
        if (dynamic_cast<NormalMapNode*>(node)) { kind = ShaderGraphNodeKind::NormalMap; return true; }
        if (dynamic_cast<BumpNode*>(node)) { kind = ShaderGraphNodeKind::Bump; return true; }
        if (dynamic_cast<InvertNode*>(node)) { kind = ShaderGraphNodeKind::Invert; return true; }
        if (dynamic_cast<GammaNode*>(node)) { kind = ShaderGraphNodeKind::Gamma; return true; }
        if (dynamic_cast<HueSatValNode*>(node)) { kind = ShaderGraphNodeKind::HueSatVal; return true; }
        if (dynamic_cast<LuminanceNode*>(node)) { kind = ShaderGraphNodeKind::Luminance; return true; }
        if (dynamic_cast<SeparateColorNode*>(node)) { kind = ShaderGraphNodeKind::SeparateColor; return true; }
        if (dynamic_cast<CombineColorNode*>(node)) { kind = ShaderGraphNodeKind::CombineColor; return true; }
        if (dynamic_cast<SeparateXYZNode*>(node)) { kind = ShaderGraphNodeKind::SeparateXYZ; return true; }
        if (dynamic_cast<CombineXYZNode*>(node)) { kind = ShaderGraphNodeKind::CombineXYZ; return true; }
        if (dynamic_cast<VectorMathNode*>(node)) { kind = ShaderGraphNodeKind::VectorMath; return true; }
        if (dynamic_cast<Vector3ScaleNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Scale; return true; }
        if (dynamic_cast<Vector3DotNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Dot; return true; }
        if (dynamic_cast<Vector3CrossNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Cross; return true; }
        if (dynamic_cast<Vector3DistanceNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Distance; return true; }
        if (dynamic_cast<Vector3LengthNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Length; return true; }
        if (dynamic_cast<Vector3NormalizeNode*>(node)) { kind = ShaderGraphNodeKind::Vector3Normalize; return true; }
        if (dynamic_cast<MapRangeNode*>(node)) { kind = ShaderGraphNodeKind::MapRange; return true; }
        if (dynamic_cast<ClampNode*>(node)) { kind = ShaderGraphNodeKind::Clamp; return true; }
        if (dynamic_cast<MaterialOutputNode*>(node)) { kind = ShaderGraphNodeKind::MaterialOutput; return true; }
        return false;
    }

    static QString titleForKind(ShaderGraphNodeKind kind,
                                const ShaderNode::ShaderNodeBase* node = nullptr) {
        for (const auto& def : shaderGraphNodeDefs()) {
            if (def.kind == kind) {
                return QString::fromUtf8(def.title);
            }
        }
        if (node && !node->name.empty()) {
            return QString::fromStdString(node->name);
        }
        return QStringLiteral("Node");
    }

    void searchAddNode() {
        QStringList choices;
        for (const ShaderGraphNodeDef& def : shaderGraphNodeDefs()) {
            const QString title = QString::fromUtf8(def.title);
            const QString category =
                QString::fromUtf8(def.menuLabel)
                    .section(QLatin1Char('>'), 0, 0).trimmed();
            choices.push_back(QStringLiteral("%1  —  %2")
                                  .arg(title, category));
        }

        QInputDialog dialog(owner_);
        dialog.setWindowTitle(QStringLiteral("Add Shader Node"));
        dialog.setLabelText(QStringLiteral("Search by node name or category:"));
        dialog.setInputMode(QInputDialog::TextInput);
        dialog.setComboBoxItems(choices);
        dialog.setComboBoxEditable(true);
        dialog.setTextValue(QString());
        if (auto* combo = dialog.findChild<QComboBox*>()) {
            combo->setCurrentIndex(-1);
            combo->clearEditText();
            if (auto* completer = combo->completer()) {
                completer->setCaseSensitivity(Qt::CaseInsensitive);
                completer->setFilterMode(Qt::MatchContains);
                completer->setCompletionMode(QCompleter::PopupCompletion);
            }
        }
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }

        const QString query = dialog.textValue().trimmed();
        if (query.isEmpty()) {
            return;
        }
        const ShaderGraphNodeDef* selected = nullptr;
        const ShaderGraphNodeDef* partialMatch = nullptr;
        bool ambiguous = false;
        for (const ShaderGraphNodeDef& def : shaderGraphNodeDefs()) {
            const QString title = QString::fromUtf8(def.title);
            const QString menuPath = QString::fromUtf8(def.menuLabel);
            const QString category =
                menuPath.section(QLatin1Char('>'), 0, 0).trimmed();
            const QString display =
                QStringLiteral("%1  —  %2").arg(title, category);
            if (query.compare(title, Qt::CaseInsensitive) == 0 ||
                query.compare(display, Qt::CaseInsensitive) == 0) {
                selected = &def;
                break;
            }
            if (title.contains(query, Qt::CaseInsensitive) ||
                category.contains(query, Qt::CaseInsensitive)) {
                if (partialMatch) {
                    ambiguous = true;
                } else {
                    partialMatch = &def;
                }
            }
        }
        if (!selected && !ambiguous) {
            selected = partialMatch;
        }
        if (!selected) {
            setStatus(ambiguous
                          ? QStringLiteral(
                                "Several nodes match. Choose a full node name.")
                          : QStringLiteral("No shader node matches that search."));
            return;
        }

        addNode(selected->kind, sceneCenter());
        setStatus(QStringLiteral("Added %1.")
                      .arg(QString::fromUtf8(selected->title)));
    }

    void addNode(ShaderGraphNodeKind kind, const QPointF& scenePos) {
        const ShaderGraphNodeDef* def = nullptr;
        for (const auto& candidate : shaderGraphNodeDefs()) {
            if (candidate.kind == kind) {
                def = &candidate;
                break;
            }
        }
        if (!def) {
            return;
        }
        std::string id;
        do {
            ++nodeCounter_;
            id = std::string(def->nodeId) + "_" + std::to_string(nodeCounter_);
        } while (std::any_of(graph_.nodes.begin(), graph_.nodes.end(),
                             [&id](const auto& node) {
                                 return node && node->id == id;
                             }));
        GraphEditScope graphEdit(*this,
            QStringLiteral("Add %1").arg(QString::fromUtf8(def->title)));
        ShaderNode::ShaderNodeBase* backend = createBackendNode(kind, id);
        if (!backend) {
            return;
        }
        auto* item = new ShaderGraphNodeItem(backend, kind, QString::fromUtf8(def->title));
        item->setPos(scenePos);
        item->positionChanged = [this]() { refreshEdges(); };
        refreshSummary(item);
        scene_->addItem(item);
        items_.push_back(item);
    }

    void refreshEdges() {
        for (ShaderGraphEdgeItem* edge : edges_) {
            if (edge) {
                edge->refreshPath();
            }
        }
        if (pending_.preview && pending_.fromItem) {
            // Preview path is refreshed on mouse move; nothing to do here.
        }
    }

    void removeEdge(ShaderGraphEdgeItem* edge) {
        if (!edge) {
            return;
        }
        graph_.unlink(edge->fromPin, edge->toPin);
        edges_.erase(std::remove(edges_.begin(), edges_.end(), edge), edges_.end());
        scene_->removeItem(edge);
        delete edge;
    }

    void deleteNodeItem(ShaderGraphNodeItem* item) {
        if (!item) {
            return;
        }
        if (pending_.fromItem == item) {
            cancelPending();
        }
        for (size_t i = 0; i < edges_.size();) {
            ShaderGraphEdgeItem* edge = edges_[i];
            if (edge && (edge->fromItem == item || edge->toItem == item)) {
                graph_.unlink(edge->fromPin, edge->toPin);
                scene_->removeItem(edge);
                delete edge;
                edges_.erase(edges_.begin() + static_cast<ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        graph_.removeNode(item->node);
        items_.erase(std::remove(items_.begin(), items_.end(), item), items_.end());
        scene_->removeItem(item);
        delete item;
    }

    void deleteSelected() {
        const bool hasSelectedEdge = std::any_of(
            edges_.begin(), edges_.end(), [](const ShaderGraphEdgeItem* edge) {
                return edge && edge->isSelected();
            });
        const bool hasSelectedNode = std::any_of(
            items_.begin(), items_.end(), [](const ShaderGraphNodeItem* item) {
                return item && item->isSelected();
            });
        if (!hasSelectedEdge && !hasSelectedNode) {
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Delete Shader Graph Selection"));
        bool changed = false;
        for (size_t i = 0; i < edges_.size();) {
            ShaderGraphEdgeItem* edge = edges_[i];
            if (edge && edge->isSelected()) {
                graph_.unlink(edge->fromPin, edge->toPin);
                scene_->removeItem(edge);
                delete edge;
                edges_.erase(edges_.begin() + static_cast<ptrdiff_t>(i));
                changed = true;
            } else {
                ++i;
            }
        }
        std::vector<ShaderGraphNodeItem*> doomed;
        for (ShaderGraphNodeItem* item : items_) {
            if (item && item->isSelected()) {
                doomed.push_back(item);
            }
        }
        for (ShaderGraphNodeItem* item : doomed) {
            deleteNodeItem(item);
            changed = true;
        }
        if (changed) {
            setStatus(QStringLiteral("Edited. Apply to rebuild the material."));
        }
    }

    void cancelPending() {
        if (pending_.preview) {
            scene_->removeItem(pending_.preview);
            delete pending_.preview;
            pending_.preview = nullptr;
        }
        pending_.active = false;
        pending_.fromItem = nullptr;
        pending_.fromIndex = -1;
    }

    bool handlePortPress(const QPointF& scenePos) {
        QGraphicsItem* root = scene_->itemAt(scenePos, view_->transform());
        ShaderGraphNodeItem* nodeItem = nullptr;
        while (root) {
            nodeItem = dynamic_cast<ShaderGraphNodeItem*>(root);
            if (nodeItem) {
                break;
            }
            root = root->parentItem();
        }
        if (!nodeItem) {
            if (pending_.active) {
                cancelPending();
                return true;
            }
            return false;
        }
        const auto hit = nodeItem->portAt(scenePos);
        if (hit.second < 0) {
            return false;
        }
        if (!hit.first) {
            cancelPending();
            pending_.active = true;
            pending_.fromItem = nodeItem;
            pending_.fromIndex = hit.second;
            pending_.preview = new QGraphicsPathItem();
            pending_.preview->setPen(QPen(QColor(180, 220, 255), 2.0f));
            scene_->addItem(pending_.preview);
            return true;
        }
        if (!pending_.active || !pending_.fromItem) {
            return false;
        }
        tryCompleteLink(nodeItem, hit.second);
        return true;
    }

    void handleMouseMove(const QPointF& scenePos) {
        if (!pending_.active || !pending_.preview || !pending_.fromItem) {
            return;
        }
        const QPointF p0 = pending_.fromItem->outputPortPos(pending_.fromIndex);
        const double dx = std::max(24.0, std::abs(scenePos.x() - p0.x()) * 0.5);
        QPainterPath path(p0);
        path.cubicTo(p0 + QPointF(dx, 0), scenePos - QPointF(dx, 0), scenePos);
        pending_.preview->setPath(path);
    }

    void tryCompleteLink(ShaderGraphNodeItem* toItem, int toIndex) {
        ShaderGraphNodeItem* fromItem = pending_.fromItem;
        const int fromIndex = pending_.fromIndex;
        cancelPending();
        if (!fromItem || !toItem || fromIndex < 0 || toIndex < 0) {
            return;
        }
        if (fromIndex >= fromItem->outputCount() || toIndex >= toItem->inputCount()) {
            return;
        }
        ShaderNode::Pin* fromPin = fromItem->node->outputs[static_cast<size_t>(fromIndex)].get();
        ShaderNode::Pin* toPin = toItem->node->inputs[static_cast<size_t>(toIndex)].get();
        if (!fromPin || !toPin) {
            return;
        }
        if (fromPin->type != toPin->type) {
            setStatus(QStringLiteral("Incompatible sockets: %1 -> %2.")
                          .arg(shaderPinTypeName(fromPin->type), shaderPinTypeName(toPin->type)));
            return;
        }
        if (fromItem == toItem) {
            setStatus(QStringLiteral("Self-links are rejected."));
            return;
        }
        for (const auto& link : graph_.links) {
            if (link && link->toPin == toPin && link->fromPin == fromPin) {
                return;
            }
        }
        if (wouldCreateCycle(fromItem->node, toItem->node)) {
            setStatus(QStringLiteral("Connection rejected: shader graph cycles are not allowed."));
            return;
        }
        graph_.disconnectInput(toPin);
        for (size_t i = 0; i < edges_.size();) {
            ShaderGraphEdgeItem* edge = edges_[i];
            if (edge && edge->toPin == toPin) {
                scene_->removeItem(edge);
                delete edge;
                edges_.erase(edges_.begin() + static_cast<ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        graph_.link(fromPin, toPin);
        auto* edge = new ShaderGraphEdgeItem();
        edge->fromPin = fromPin;
        edge->toPin = toPin;
        edge->fromItem = fromItem;
        edge->toItem = toItem;
        edge->fromIndex = fromIndex;
        edge->toIndex = toIndex;
        edge->setPen(QPen(QColor(150, 200, 240), 2.0f));
        edge->setFlag(QGraphicsItem::ItemIsSelectable);
        scene_->addItem(edge);
        edge->refreshPath();
        edges_.push_back(edge);
    }

    bool wouldCreateCycle(const ShaderNode::ShaderNodeBase* from,
                          const ShaderNode::ShaderNodeBase* to) const {
        if (from == to) {
            return true;
        }
        // One traversal per explicit connection edit, never per drag update.
        // Reserve once; each graph node enters the work list at most once.
        ArtifactCore::NamedVector<const ShaderNode::ShaderNodeBase*> reachable{
            ArtifactCore::ContainerName{"ShaderGraph.ConnectionReachability"}};
        reachable.reserve(graph_.nodes.size());
        reachable.push_back(to);
        for (size_t index = 0; index < reachable.size(); ++index) {
            const auto* node = reachable[index];
            for (const auto& link : graph_.links) {
                if (!link || !link->fromPin || !link->toPin ||
                    link->fromPin->owner != node || !link->toPin->owner) {
                    continue;
                }
                const auto* next = link->toPin->owner;
                if (next == from) {
                    return true;
                }
                if (!reachable.contains(next)) {
                    reachable.push_back(next);
                }
            }
        }
        return false;
    }

    void showContextMenu(const QPoint& globalPos, const QPointF& scenePos) {
        QGraphicsItem* root = scene_->itemAt(scenePos, view_->transform());
        ShaderGraphNodeItem* nodeItem = nullptr;
        while (root) {
            nodeItem = dynamic_cast<ShaderGraphNodeItem*>(root);
            if (nodeItem) {
                break;
            }
            root = root->parentItem();
        }
        if (nodeItem) {
            showNodeMenu(nodeItem, globalPos);
            return;
        }
        QMenu menu;
        QAction* focusAction =
            menu.addAction(QStringLiteral("Focus Selection / Active Output"));
        QAction* frameAllAction = menu.addAction(QStringLiteral("Frame All Nodes"));
        menu.addSeparator();
        QAction* undoAction = menu.addAction(QStringLiteral("Undo Graph Edit"));
        undoAction->setEnabled(canUndoGraphEdit());
        QAction* redoAction = menu.addAction(QStringLiteral("Redo Graph Edit"));
        redoAction->setEnabled(canRedoGraphEdit());
        menu.addSeparator();
        QMenu* addMenu = menu.addMenu(QStringLiteral("Add Node"));
        struct PendingAdd { const ShaderGraphNodeDef* def; QAction* action; };
        std::vector<PendingAdd> adds;
        for (const auto& def : shaderGraphNodeDefs()) {
            QAction* action = addMenu->addAction(QString::fromUtf8(def.menuLabel));
            adds.push_back(PendingAdd{&def, action});
        }
        menu.addSeparator();
        QAction* applyAction = menu.addAction(QStringLiteral("Apply to Selected 3D Layer"));
        QAction* loadAction = menu.addAction(QStringLiteral("Load Selected Layer Graph"));
        QAction* clearMatAction = menu.addAction(QStringLiteral("Clear Selected Layer Graph"));
        QAction* previewAction = menu.addAction(QStringLiteral("Preview HLSL..."));
        menu.addSeparator();
        QAction* copyAction = menu.addAction(QStringLiteral("Copy Graph JSON"));
        QAction* pasteAction = menu.addAction(QStringLiteral("Paste Graph JSON"));
        QAction* copySelectionAction = nullptr;
        if (selectedNodeCount() > 0) {
            copySelectionAction =
                menu.addAction(QStringLiteral("Copy Selected Nodes"));
        }
        QAction* pasteSelectionAction =
            menu.addAction(QStringLiteral("Paste Nodes"));
        pasteSelectionAction->setEnabled(hasSelectionClipboard());
        menu.addSeparator();
        QAction* clearAction = menu.addAction(QStringLiteral("Clear Graph"));
        QAction* chosen = menu.exec(globalPos);
        if (!chosen) {
            return;
        }
        if (chosen == focusAction) {
            frameGraph(true);
            return;
        }
        if (chosen == frameAllAction) {
            frameGraph(false);
            return;
        }
        if (chosen == undoAction) {
            undoGraphEdit();
            return;
        }
        if (chosen == redoAction) {
            redoGraphEdit();
            return;
        }
        for (const PendingAdd& add : adds) {
            if (chosen == add.action) {
                addNode(add.def->kind, scenePos);
                setStatus(QStringLiteral("Added %1.").arg(QString::fromUtf8(add.def->title)));
                return;
            }
        }
        if (chosen == applyAction) {
            applyGraph();
        } else if (chosen == loadAction) {
            loadSelectedLayerGraph();
        } else if (chosen == clearMatAction) {
            clearMaterial();
        } else if (chosen == previewAction) {
            previewHlsl();
        } else if (chosen == copyAction) {
            copyGraphJson();
        } else if (chosen == pasteAction) {
            pasteGraphJson();
        } else if (copySelectionAction && chosen == copySelectionAction) {
            copySelectedNodes();
        } else if (chosen == pasteSelectionAction) {
            pasteSelectedNodes(scenePos);
        } else if (chosen == clearAction) {
            clearGraph();
        }
    }

    std::vector<ShaderNode::MaterialGraphLayout> exportLayout() const {
        std::vector<ShaderNode::MaterialGraphLayout> layout;
        for (ShaderGraphNodeItem* item : items_) {
            if (item && item->node) {
                ShaderNode::MaterialGraphLayout placed;
                placed.nodeId = item->node->id;
                placed.x = static_cast<float>(item->pos().x());
                placed.y = static_cast<float>(item->pos().y());
                layout.push_back(placed);
            }
        }
        return layout;
    }

    int selectedNodeCount() const {
        return static_cast<int>(std::count_if(
            items_.begin(), items_.end(),
            [](const ShaderGraphNodeItem* item) {
                return item && item->node && item->isSelected();
            }));
    }

    bool hasSelectionClipboard() const {
        QClipboard* clipboard = QApplication::clipboard();
        const QMimeData* mimeData = clipboard ? clipboard->mimeData() : nullptr;
        return mimeData && mimeData->hasFormat(
            QStringLiteral("application/x-artifact-shader-node-selection+json"));
    }

    QPointF sceneCenter() const {
        return view_ ? view_->mapToScene(view_->viewport()->rect().center())
                     : QPointF();
    }

    QPointF scenePosFromGlobal(const QPoint& globalPos) const {
        if (!view_) {
            return {};
        }
        return view_->mapToScene(view_->viewport()->mapFromGlobal(globalPos));
    }

    void copySelectedNodes() {
        if (!owner_) {
            return;
        }
        QClipboard* clipboard = QApplication::clipboard();
        if (!clipboard) {
            setStatus(QStringLiteral("No clipboard available."));
            return;
        }
        QStringList selectedIds;
        selectedIds.reserve(selectedNodeCount());
        for (const ShaderGraphNodeItem* item : items_) {
            if (item && item->node && item->isSelected()) {
                selectedIds.push_back(QString::fromStdString(item->node->id));
            }
        }
        if (selectedIds.isEmpty()) {
            setStatus(QStringLiteral("Select nodes to copy."));
            return;
        }

        const QByteArray source = QByteArray::fromStdString(
            graph_.toJson(exportLayout()));
        QJsonParseError parseError{};
        const QJsonDocument sourceDocument =
            QJsonDocument::fromJson(source, &parseError);
        if (parseError.error != QJsonParseError::NoError ||
            !sourceDocument.isObject()) {
            setStatus(QStringLiteral("Could not serialize the selected nodes."));
            return;
        }

        const auto isSelectedId = [&selectedIds](const QString& id) {
            return selectedIds.contains(id);
        };
        QJsonObject selection = sourceDocument.object();
        QJsonArray selectedNodes;
        for (const QJsonValue& value :
             selection.value(QStringLiteral("nodes")).toArray()) {
            const QJsonObject node = value.toObject();
            if (isSelectedId(node.value(QStringLiteral("id")).toString())) {
                selectedNodes.push_back(node);
            }
        }
        QJsonArray selectedLinks;
        for (const QJsonValue& value :
             selection.value(QStringLiteral("links")).toArray()) {
            const QJsonObject link = value.toObject();
            if (isSelectedId(link.value(QStringLiteral("from")).toString()) &&
                isSelectedId(link.value(QStringLiteral("to")).toString())) {
                selectedLinks.push_back(link);
            }
        }
        selection[QStringLiteral("nodes")] = selectedNodes;
        selection[QStringLiteral("links")] = selectedLinks;
        const QByteArray selectionBytes =
            QJsonDocument(selection).toJson(QJsonDocument::Compact);
        auto* mimeData = new QMimeData();
        mimeData->setData(
            QStringLiteral("application/x-artifact-shader-node-selection+json"),
            selectionBytes);
        mimeData->setText(QString::fromUtf8(selectionBytes.constData(),
                                             selectionBytes.size()));
        clipboard->setMimeData(mimeData);
        setStatus(QStringLiteral("Copied %1 selected node(s).")
                      .arg(selectedNodes.size()));
    }

    void pasteSelectedNodes(const QPointF& targetCenter) {
        if (!owner_) {
            return;
        }
        QClipboard* clipboard = QApplication::clipboard();
        const QMimeData* mimeData = clipboard ? clipboard->mimeData() : nullptr;
        const QString selectionMime =
            QStringLiteral("application/x-artifact-shader-node-selection+json");
        if (!mimeData || !mimeData->hasFormat(selectionMime)) {
            setStatus(QStringLiteral("Clipboard has no copied node selection."));
            return;
        }
        const QByteArray sourceBytes = mimeData->data(selectionMime);
        QJsonParseError parseError{};
        const QJsonDocument sourceDocument =
            QJsonDocument::fromJson(sourceBytes, &parseError);
        if (parseError.error != QJsonParseError::NoError ||
            !sourceDocument.isObject()) {
            setStatus(QStringLiteral("Copied node selection is invalid."));
            return;
        }
        const std::string sourceJson(sourceBytes.constData(),
                                     static_cast<size_t>(sourceBytes.size()));
        ShaderNode::NodeGraph sourceGraph;
        const ShaderNode::MaterialGraphLoadResult sourceLoad =
            sourceGraph.fromJson(sourceJson);
        if (!sourceLoad.ok) {
            setStatus(QString::fromStdString(sourceLoad.error));
            return;
        }

        const QByteArray targetBytes = QByteArray::fromStdString(
            graph_.toJson(exportLayout()));
        QJsonParseError targetParseError{};
        const QJsonDocument targetDocument =
            QJsonDocument::fromJson(targetBytes, &targetParseError);
        if (targetParseError.error != QJsonParseError::NoError ||
            !targetDocument.isObject()) {
            setStatus(QStringLiteral("Could not serialize the current graph."));
            return;
        }

        QJsonObject merged = targetDocument.object();
        QJsonArray mergedNodes = merged.value(QStringLiteral("nodes")).toArray();
        QJsonArray mergedLinks = merged.value(QStringLiteral("links")).toArray();
        const QJsonArray sourceNodes =
            sourceDocument.object().value(QStringLiteral("nodes")).toArray();
        const QJsonArray sourceLinks =
            sourceDocument.object().value(QStringLiteral("links")).toArray();
        if (sourceNodes.isEmpty()) {
            setStatus(QStringLiteral("Copied node selection is empty."));
            return;
        }

        double minX = 0.0;
        double minY = 0.0;
        double maxX = 0.0;
        double maxY = 0.0;
        bool hasPosition = false;
        for (const QJsonValue& value : sourceNodes) {
            const QJsonObject node = value.toObject();
            const double rawX = node.value(QStringLiteral("x")).toDouble(0.0);
            const double rawY = node.value(QStringLiteral("y")).toDouble(0.0);
            const double x = std::isfinite(rawX) ? rawX : 0.0;
            const double y = std::isfinite(rawY) ? rawY : 0.0;
            if (!hasPosition) {
                minX = maxX = x;
                minY = maxY = y;
                hasPosition = true;
            } else {
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
        const QPointF offset(targetCenter.x() - (minX + maxX) * 0.5,
                             targetCenter.y() - (minY + maxY) * 0.5);

        QStringList oldIds;
        QStringList pastedIds;
        oldIds.reserve(sourceNodes.size());
        pastedIds.reserve(sourceNodes.size());
        for (const QJsonValue& value : sourceNodes) {
            QJsonObject node = value.toObject();
            const QString oldId = node.value(QStringLiteral("id")).toString();
            const QString newId = QUuid::createUuid().toString(
                QUuid::WithoutBraces);
            oldIds.push_back(oldId);
            pastedIds.push_back(newId);
            node[QStringLiteral("id")] = newId;
            const double rawX = node.value(QStringLiteral("x")).toDouble(0.0);
            const double rawY = node.value(QStringLiteral("y")).toDouble(0.0);
            node[QStringLiteral("x")] =
                (std::isfinite(rawX) ? rawX : 0.0) + offset.x();
            node[QStringLiteral("y")] =
                (std::isfinite(rawY) ? rawY : 0.0) + offset.y();

            mergedNodes.push_back(node);
        }
        const auto remapId = [&oldIds, &pastedIds](const QString& id) {
            const qsizetype index = oldIds.indexOf(id);
            return index >= 0 ? pastedIds.at(index) : id;
        };
        for (const QJsonValue& value : sourceLinks) {
            QJsonObject link = value.toObject();
            link[QStringLiteral("from")] =
                remapId(link.value(QStringLiteral("from")).toString());
            link[QStringLiteral("to")] =
                remapId(link.value(QStringLiteral("to")).toString());
            mergedLinks.push_back(link);
        }
        QString firstOutputId;
        QString firstActiveOutputId;
        int outputCount = 0;
        int activeOutputCount = 0;
        for (const QJsonValue& value : mergedNodes) {
            const QJsonObject node = value.toObject();
            if (node.value(QStringLiteral("type")).toString() !=
                QStringLiteral("MaterialOutput")) {
                continue;
            }
            const QString id = node.value(QStringLiteral("id")).toString();
            if (outputCount == 0) {
                firstOutputId = id;
            }
            ++outputCount;
            if (node.value(QStringLiteral("params")).toObject()
                    .value(QStringLiteral("active")).toBool()) {
                if (activeOutputCount == 0) {
                    firstActiveOutputId = id;
                }
                ++activeOutputCount;
            }
        }
        if (outputCount > 1) {
            const QString selectedOutputId =
                activeOutputCount > 0 ? firstActiveOutputId : firstOutputId;
            for (qsizetype i = 0; i < mergedNodes.size(); ++i) {
                QJsonObject node = mergedNodes.at(i).toObject();
                if (node.value(QStringLiteral("type")).toString() !=
                    QStringLiteral("MaterialOutput")) {
                    continue;
                }
                QJsonObject params =
                    node.value(QStringLiteral("params")).toObject();
                params[QStringLiteral("active")] =
                    node.value(QStringLiteral("id")).toString() ==
                    selectedOutputId;
                node[QStringLiteral("params")] = params;
                mergedNodes.replace(i, node);
            }
        }
        merged[QStringLiteral("nodes")] = mergedNodes;
        merged[QStringLiteral("links")] = mergedLinks;
        const QByteArray mergedBytes =
            QJsonDocument(merged).toJson(QJsonDocument::Compact);
        const std::string mergedJson(mergedBytes.constData(),
                                     static_cast<size_t>(mergedBytes.size()));
        GraphEditScope graphEdit(*this, QStringLiteral("Paste Shader Nodes"));
        const ShaderNode::MaterialGraphLoadResult mergedLoad =
            graph_.fromJson(mergedJson);
        if (!mergedLoad.ok) {
            setStatus(QString::fromStdString(mergedLoad.error));
            return;
        }
        rebuildFromBackend(mergedLoad.layout);
        for (ShaderGraphNodeItem* item : items_) {
            if (item && item->node) {
                const QString id = QString::fromStdString(item->node->id);
                item->setSelected(pastedIds.contains(id));
            }
        }
        if (view_) {
            view_->setFocus(Qt::ShortcutFocusReason);
        }
        setStatus(QStringLiteral("Pasted %1 node(s). Apply to rebuild the material.")
                      .arg(sourceNodes.size()));
    }

    void copyGraphJson() {
        if (!owner_) {
            return;
        }
        QClipboard* clipboard = QApplication::clipboard();
        if (!clipboard) {
            setStatus(QStringLiteral("No clipboard available."));
            return;
        }
        clipboard->setText(QString::fromStdString(graph_.toJson(exportLayout())));
        setStatus(QStringLiteral("Copied %1 node(s) as JSON.").arg(items_.size()));
    }

    void pasteGraphJson() {
        if (!owner_) {
            return;
        }
        QClipboard* clipboard = QApplication::clipboard();
        if (!clipboard) {
            setStatus(QStringLiteral("No clipboard available."));
            return;
        }
        const std::string json = clipboard->text().toStdString();
        if (json.empty()) {
            setStatus(QStringLiteral("Clipboard is empty."));
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Paste Shader Graph JSON"));
        const ShaderNode::MaterialGraphLoadResult loaded = graph_.fromJson(json);
        if (!loaded.ok) {
            setStatus(QString::fromStdString(loaded.error));
            return;
        }
        rebuildFromBackend(loaded.layout);
        const QString warning = QString::fromStdString(loaded.error);
        setStatus(warning.isEmpty() ? QStringLiteral("Pasted graph JSON.")
                                    : QStringLiteral("Pasted graph JSON. ") + warning);
    }

    void rebuildFromBackend(const std::vector<ShaderNode::MaterialGraphLayout>& layout) {
        cancelPending();
        for (ShaderGraphEdgeItem* edge : edges_) {
            if (edge) {
                scene_->removeItem(edge);
                delete edge;
            }
        }
        edges_.clear();
        for (ShaderGraphNodeItem* item : items_) {
            if (item) {
                scene_->removeItem(item);
                delete item;
            }
        }
        items_.clear();
        int cascade = 0;
        for (const auto& backend : graph_.nodes) {
            if (!backend) {
                continue;
            }
            ShaderGraphNodeKind kind = ShaderGraphNodeKind::Value;
            if (!kindForBackendNode(backend.get(), kind)) {
                continue;
            }
            auto* item = new ShaderGraphNodeItem(
                backend.get(), kind, titleForKind(kind, backend.get()));
            item->dialogParent = owner_;
            QPointF pos(cascade * 24.0, cascade * 24.0);
            for (const auto& placed : layout) {
                if (placed.nodeId == backend->id) {
                    // JSON coordinates are parsed as double, but saved layout
                    // uses float. Overflow must not reach the graphics scene.
                    if (std::isfinite(placed.x) && std::isfinite(placed.y)) {
                        pos = QPointF(placed.x, placed.y);
                    }
                    break;
                }
            }
            item->setPos(pos);
            item->positionChanged = [this]() { refreshEdges(); };
            item->socketDefaultChanged = [this](const QString& message) { setStatus(message); };
            refreshSummary(item);
            scene_->addItem(item);
            items_.push_back(item);
            ++cascade;
        }
        for (const auto& link : graph_.links) {
            if (!link || !link->fromPin || !link->toPin) {
                continue;
            }
            ShaderGraphNodeItem* fromItem = itemForNode(link->fromPin->owner);
            ShaderGraphNodeItem* toItem = itemForNode(link->toPin->owner);
            if (!fromItem || !toItem) {
                continue;
            }
            int fromIndex = -1;
            int toIndex = -1;
            for (size_t i = 0; i < fromItem->node->outputs.size(); ++i) {
                if (fromItem->node->outputs[i].get() == link->fromPin) {
                    fromIndex = static_cast<int>(i);
                    break;
                }
            }
            for (size_t i = 0; i < toItem->node->inputs.size(); ++i) {
                if (toItem->node->inputs[i].get() == link->toPin) {
                    toIndex = static_cast<int>(i);
                    break;
                }
            }
            if (fromIndex < 0 || toIndex < 0) {
                continue;
            }
            auto* edge = new ShaderGraphEdgeItem();
            edge->fromPin = link->fromPin;
            edge->toPin = link->toPin;
            edge->fromItem = fromItem;
            edge->toItem = toItem;
            edge->fromIndex = fromIndex;
            edge->toIndex = toIndex;
            edge->setPen(QPen(QColor(150, 200, 240), 2.0f));
            edge->setFlag(QGraphicsItem::ItemIsSelectable);
            scene_->addItem(edge);
            edge->refreshPath();
            edges_.push_back(edge);
        }
    }

    void showNodeMenu(ShaderGraphNodeItem* item, const QPoint& globalPos) {
        if (!item) {
            return;
        }
        QMenu menu;
        QAction* focusNodeAction = menu.addAction(QStringLiteral("Focus Node"));
        menu.addSeparator();
        QAction* undoAction = menu.addAction(QStringLiteral("Undo Graph Edit"));
        undoAction->setEnabled(canUndoGraphEdit());
        QAction* redoAction = menu.addAction(QStringLiteral("Redo Graph Edit"));
        redoAction->setEnabled(canRedoGraphEdit());
        menu.addSeparator();
        QAction* editAction = nullptr;
        if (nodeHasEditableParams(item->kind)) {
            editAction = menu.addAction(QStringLiteral("Edit Parameters..."));
        }
        if (item->kind == ShaderGraphNodeKind::ColorRamp) {
            menu.addSeparator();
        }
        QAction* addStopAction = nullptr;
        QAction* removeStopAction = nullptr;
        QAction* activeOutputAction = nullptr;
        if (item->kind == ShaderGraphNodeKind::ColorRamp) {
            addStopAction = menu.addAction(QStringLiteral("Add Ramp Stop..."));
            removeStopAction = menu.addAction(QStringLiteral("Remove Last Ramp Stop"));
        }
        if (item->kind == ShaderGraphNodeKind::MaterialOutput) {
            const auto* output = dynamic_cast<const ShaderNode::MaterialOutputNode*>(item->node);
            activeOutputAction = menu.addAction(QStringLiteral("Set Active Output"));
            activeOutputAction->setCheckable(true);
            activeOutputAction->setChecked(output && output->active);
        }
        QAction* copySelectionAction = nullptr;
        if (selectedNodeCount() > 0) {
            copySelectionAction =
                menu.addAction(QStringLiteral("Copy Selected Nodes"));
        }
        QAction* pasteSelectionAction =
            menu.addAction(QStringLiteral("Paste Nodes"));
        pasteSelectionAction->setEnabled(hasSelectionClipboard());
        menu.addSeparator();
        QAction* deleteAction = menu.addAction(QStringLiteral("Delete Node"));
        QAction* chosen = menu.exec(globalPos);
        if (!chosen) {
            return;
        }
        if (chosen == focusNodeAction) {
            frameGraph(true, item);
        } else if (chosen == undoAction) {
            undoGraphEdit();
        } else if (chosen == redoAction) {
            redoGraphEdit();
        } else if (editAction && chosen == editAction) {
            editNodeParameters(item);
        } else if (copySelectionAction && chosen == copySelectionAction) {
            copySelectedNodes();
        } else if (chosen == pasteSelectionAction) {
            pasteSelectedNodes(scenePosFromGlobal(globalPos));
        } else if (addStopAction && chosen == addStopAction) {
            editRampAddStop(item);
        } else if (removeStopAction && chosen == removeStopAction) {
            editRampRemoveStop(item);
        } else if (activeOutputAction && chosen == activeOutputAction) {
            GraphEditScope graphEdit(*this, QStringLiteral("Set Active Material Output"));
            for (const auto& backend : graph_.nodes) {
                if (auto* output = dynamic_cast<ShaderNode::MaterialOutputNode*>(backend.get())) {
                    output->active = output == item->node;
                }
            }
            for (ShaderGraphNodeItem* outputItem : items_) {
                if (outputItem && outputItem->kind == ShaderGraphNodeKind::MaterialOutput) {
                    refreshSummary(outputItem);
                }
            }
            setStatus(QStringLiteral("Active output changed. Apply to rebuild the material."));
        } else if (chosen == deleteAction) {
            GraphEditScope graphEdit(*this, QStringLiteral("Delete Shader Node"));
            deleteNodeItem(item);
            setStatus(QStringLiteral("Deleted. Apply to rebuild the material."));
        }
    }

    static QString vectorMathOperationName(
        ShaderNode::VectorMathNode::Op operation) {
        using Op = ShaderNode::VectorMathNode::Op;
        switch (operation) {
            case Op::Add: return QStringLiteral("Add");
            case Op::Subtract: return QStringLiteral("Subtract");
            case Op::Multiply: return QStringLiteral("Multiply");
            case Op::Scale: return QStringLiteral("Scale");
            case Op::Dot: return QStringLiteral("Dot Product");
            case Op::Cross: return QStringLiteral("Cross Product");
            case Op::Distance: return QStringLiteral("Distance");
            case Op::Length: return QStringLiteral("Length");
            case Op::Normalize: return QStringLiteral("Normalize");
            case Op::Divide: return QStringLiteral("Divide");
            case Op::MultiplyAdd: return QStringLiteral("Multiply Add");
            case Op::Project: return QStringLiteral("Project");
            case Op::Reflect: return QStringLiteral("Reflect");
            case Op::Refract: return QStringLiteral("Refract");
            case Op::Faceforward: return QStringLiteral("Faceforward");
            case Op::Absolute: return QStringLiteral("Absolute");
            case Op::Power: return QStringLiteral("Power");
            case Op::Sign: return QStringLiteral("Sign");
            case Op::Minimum: return QStringLiteral("Minimum");
            case Op::Maximum: return QStringLiteral("Maximum");
            case Op::Round: return QStringLiteral("Round");
            case Op::Floor: return QStringLiteral("Floor");
            case Op::Ceil: return QStringLiteral("Ceil");
            case Op::Fraction: return QStringLiteral("Fraction");
            case Op::Modulo: return QStringLiteral("Modulo");
            case Op::Wrap: return QStringLiteral("Wrap");
            case Op::Snap: return QStringLiteral("Snap");
            case Op::Sine: return QStringLiteral("Sine");
            case Op::Cosine: return QStringLiteral("Cosine");
            case Op::Tangent: return QStringLiteral("Tangent");
        }
        return QStringLiteral("Add");
    }

    static bool nodeHasEditableParams(ShaderGraphNodeKind kind) {
        switch (kind) {
            case ShaderGraphNodeKind::Value:
            case ShaderGraphNodeKind::RGB:
            case ShaderGraphNodeKind::Mapping:
            case ShaderGraphNodeKind::Mapping3D:
            case ShaderGraphNodeKind::NormalMap:
            case ShaderGraphNodeKind::Math:
            case ShaderGraphNodeKind::MixRGB:
            case ShaderGraphNodeKind::ColorRamp:
            case ShaderGraphNodeKind::ImageTexture:
            case ShaderGraphNodeKind::MapRange:
            case ShaderGraphNodeKind::SeparateColor:
            case ShaderGraphNodeKind::CombineColor:
            case ShaderGraphNodeKind::VectorMath:
                return true;
            default:
                return false;
        }
    }

    void refreshSummary(ShaderGraphNodeItem* item) {
        if (!item || !item->node) {
            return;
        }
        using namespace ShaderNode;
        QString text;
        switch (item->kind) {
            case ShaderGraphNodeKind::MaterialOutput: {
                const auto* n = static_cast<const MaterialOutputNode*>(item->node);
                if (n->active) {
                    text = QStringLiteral("Active output");
                }
                break;
            }
            case ShaderGraphNodeKind::Value: {
                const auto* n = static_cast<const ValueNode*>(item->node);
                text = QStringLiteral("v=%1").arg(n->value, 0, 'f', 3);
                break;
            }
            case ShaderGraphNodeKind::RGB: {
                const auto* n = static_cast<const RGBNode*>(item->node);
                text = QStringLiteral("%1,%2,%3,%4").arg(n->r, 0, 'f', 2).arg(n->g, 0, 'f', 2).arg(n->b, 0, 'f', 2).arg(n->a, 0, 'f', 2);
                break;
            }
            case ShaderGraphNodeKind::SeparateColor: {
                const auto* n = static_cast<const SeparateColorNode*>(item->node);
                text = n->mode == SeparateColorNode::Mode::HSV
                    ? QStringLiteral("HSV")
                    : n->mode == SeparateColorNode::Mode::HSL
                        ? QStringLiteral("HSL")
                        : QStringLiteral("RGB");
                break;
            }
            case ShaderGraphNodeKind::CombineColor: {
                const auto* n = static_cast<const CombineColorNode*>(item->node);
                text = n->mode == CombineColorNode::Mode::HSV
                    ? QStringLiteral("HSV")
                    : n->mode == CombineColorNode::Mode::HSL
                        ? QStringLiteral("HSL")
                        : QStringLiteral("RGB");
                break;
            }
            case ShaderGraphNodeKind::Mapping: {
                const auto* n = static_cast<const MappingNode*>(item->node);
                text = QStringLiteral("scale %1,%2  rot %3°  offset %4,%5")
                           .arg(n->scaleX, 0, 'f', 2).arg(n->scaleY, 0, 'f', 2)
                           .arg(static_cast<double>(n->rotationRadians) * 57.29577951308232, 0, 'f', 1)
                           .arg(n->offsetX, 0, 'f', 2).arg(n->offsetY, 0, 'f', 2);
                break;
            }
            case ShaderGraphNodeKind::Mapping3D: {
                const auto* n = static_cast<const Mapping3DNode*>(item->node);
                text = mapping3DTypeName(n->mappingType);
                break;
            }
            case ShaderGraphNodeKind::NormalMap: {
                const auto* n = static_cast<const NormalMapNode*>(item->node);
                const QString space = n->space == NormalMapNode::Space::Object
                    ? QStringLiteral("Object")
                    : n->space == NormalMapNode::Space::World
                        ? QStringLiteral("World") : QStringLiteral("Tangent");
                const QString convention =
                    n->convention == NormalMapNode::Convention::DirectX
                        ? QStringLiteral("DirectX") : QStringLiteral("OpenGL");
                text = space + QStringLiteral(" · ") + convention;
                break;
            }
            case ShaderGraphNodeKind::Math: {
                const auto* n = static_cast<const MathNode*>(item->node);
                text = mathOpName(n->op) + (n->clampResult ? QStringLiteral(" clamp") : QString());
                break;
            }
            case ShaderGraphNodeKind::VectorMath: {
                const auto* n = static_cast<const VectorMathNode*>(item->node);
                text = vectorMathOperationName(n->operation());
                break;
            }
            case ShaderGraphNodeKind::MixRGB: {
                const auto* n = static_cast<const MixRGBNode*>(item->node);
                text = mixBlendName(n->blend);
                break;
            }
            case ShaderGraphNodeKind::ColorRamp: {
                const auto* n = static_cast<const ColorRampNode*>(item->node);
                text = QStringLiteral("%1 stops %2").arg(n->stops.size()).arg(rampInterpName(n->interp));
                break;
            }
            case ShaderGraphNodeKind::Gradient: {
                const auto* n = static_cast<const GradientTextureNode*>(item->node);
                text = gradientTypeName(n->gradientType);
                break;
            }
            case ShaderGraphNodeKind::ImageTexture: {
                const auto* n = static_cast<const ImageTextureNode*>(item->node);
                if (n->assetId.empty()) {
                    text = QStringLiteral("slot: %1").arg(textureSlotName(n->slot));
                } else {
                    text = QStringLiteral("asset %1 · %2")
                        .arg(QString::fromStdString(n->assetId).left(8))
                        .arg(n->srgb ? QStringLiteral("sRGB")
                                     : QStringLiteral("Linear"));
                }
                break;
            }
            case ShaderGraphNodeKind::MapRange: {
                const auto* n = static_cast<const MapRangeNode*>(item->node);
                text = mapRangeInterpName(n->interp) + (n->clampRange ? QStringLiteral(" clamp") : QString());
                break;
            }
            default:
                break;
        }
        item->summary = text;
        item->update();
    }

    static QString mathOpName(ShaderNode::MathNode::Op op) {
        using Op = ShaderNode::MathNode::Op;
        switch (op) {
            case Op::Add: return QStringLiteral("Add");
            case Op::Subtract: return QStringLiteral("Subtract");
            case Op::Multiply: return QStringLiteral("Multiply");
            case Op::Divide: return QStringLiteral("Divide");
            case Op::Mix: return QStringLiteral("Mix");
            case Op::Sine: return QStringLiteral("Sine");
            case Op::Cosine: return QStringLiteral("Cosine");
            case Op::Power: return QStringLiteral("Power");
            case Op::Minimum: return QStringLiteral("Minimum");
            case Op::Maximum: return QStringLiteral("Maximum");
            case Op::LessThan: return QStringLiteral("Less Than");
            case Op::GreaterThan: return QStringLiteral("Greater Than");
            case Op::Modulo: return QStringLiteral("Modulo");
            case Op::Absolute: return QStringLiteral("Absolute");
            case Op::Floor: return QStringLiteral("Floor");
            case Op::Ceil: return QStringLiteral("Ceil");
            case Op::Fract: return QStringLiteral("Fract");
        }
        return QStringLiteral("Add");
    }

    static QString mixBlendName(ShaderNode::MixRGBNode::Blend blend) {
        using Blend = ShaderNode::MixRGBNode::Blend;
        switch (blend) {
            case Blend::Mix: return QStringLiteral("Mix");
            case Blend::Add: return QStringLiteral("Add");
            case Blend::Multiply: return QStringLiteral("Multiply");
            case Blend::Screen: return QStringLiteral("Screen");
            case Blend::Overlay: return QStringLiteral("Overlay");
            case Blend::Darken: return QStringLiteral("Darken");
            case Blend::Lighten: return QStringLiteral("Lighten");
            case Blend::Difference: return QStringLiteral("Difference");
        }
        return QStringLiteral("Mix");
    }

    static QString rampInterpName(ShaderNode::ColorRampNode::Interp interp) {
        using Interp = ShaderNode::ColorRampNode::Interp;
        switch (interp) {
            case Interp::Linear: return QStringLiteral("Linear");
            case Interp::Constant: return QStringLiteral("Constant");
            case Interp::Ease: return QStringLiteral("Ease");
        }
        return QStringLiteral("Linear");
    }

    static QString mapRangeInterpName(ShaderNode::MapRangeNode::Interp interp) {
        using Interp = ShaderNode::MapRangeNode::Interp;
        switch (interp) {
            case Interp::Linear: return QStringLiteral("Linear");
            case Interp::Stepped: return QStringLiteral("Stepped");
            case Interp::SmoothStep: return QStringLiteral("Smooth Step");
            case Interp::SmootherStep: return QStringLiteral("Smoother Step");
        }
        return QStringLiteral("Linear");
    }

    static QString textureSlotName(ShaderNode::ImageTextureNode::Slot slot) {
        using Slot = ShaderNode::ImageTextureNode::Slot;
        switch (slot) {
            case Slot::BaseColor: return QStringLiteral("BaseColor");
            case Slot::Opacity: return QStringLiteral("Opacity");
            case Slot::Emission: return QStringLiteral("Emission");
            case Slot::MetallicRoughness: return QStringLiteral("MetallicRoughness");
            case Slot::Normal: return QStringLiteral("Normal");
            case Slot::Occlusion: return QStringLiteral("Occlusion");
        }
        return QStringLiteral("BaseColor");
    }

    static QString gradientTypeName(ShaderNode::GradientTextureNode::Type type) {
        using Type = ShaderNode::GradientTextureNode::Type;
        switch (type) {
            case Type::Linear: return QStringLiteral("Linear");
            case Type::Quadratic: return QStringLiteral("Quadratic");
            case Type::Easing: return QStringLiteral("Easing");
            case Type::Diagonal: return QStringLiteral("Diagonal");
            case Type::Radial: return QStringLiteral("Radial");
            case Type::QuadraticSphere: return QStringLiteral("Quadratic Sphere");
            case Type::Spherical: return QStringLiteral("Spherical");
        }
        return QStringLiteral("Linear");
    }

    static QString mapping3DTypeName(ShaderNode::Mapping3DNode::Type type) {
        using Type = ShaderNode::Mapping3DNode::Type;
        switch (type) {
            case Type::Point: return QStringLiteral("Point");
            case Type::Texture: return QStringLiteral("Texture");
            case Type::Vector: return QStringLiteral("Vector");
            case Type::Normal: return QStringLiteral("Normal");
        }
        return QStringLiteral("Point");
    }

    static bool askYesNo(QWidget* parent, const QString& title, const QString& label,
                         bool current, bool* accepted = nullptr) {
        const QStringList options = {QStringLiteral("No"), QStringLiteral("Yes")};
        bool ok = false;
        const QString chosen = QInputDialog::getItem(parent, title, label, options,
                                                     current ? 1 : 0, false, &ok);
        if (accepted) {
            *accepted = ok;
        }
        return ok ? chosen == QStringLiteral("Yes") : current;
    }

    void editNodeParameters(ShaderGraphNodeItem* item) {
        if (!item || !item->node || !owner_) {
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Edit Shader Node Parameters"));
        using namespace ShaderNode;
        bool ok = false;
        switch (item->kind) {
            case ShaderGraphNodeKind::SeparateColor: {
                auto* n = static_cast<SeparateColorNode*>(item->node);
                const QStringList modes = {
                    QStringLiteral("RGB"), QStringLiteral("HSV"),
                    QStringLiteral("HSL")};
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Separate Color"),
                    QStringLiteral("Mode:"), modes,
                    static_cast<int>(n->mode), false, &ok);
                if (!ok) {
                    return;
                }
                const int modeIndex = modes.indexOf(chosen);
                if (modeIndex < 0 || modeIndex == static_cast<int>(n->mode)) {
                    break;
                }

                const std::string nodeId = n->id;
                const auto layout = exportLayout();
                if (!graph_.setSeparateColorMode(
                        n, static_cast<SeparateColorNode::Mode>(modeIndex))) {
                    setStatus(QStringLiteral("Could not change Separate Color mode."));
                    return;
                }
                rebuildFromBackend(layout);
                for (ShaderGraphNodeItem* rebuiltItem : items_) {
                    if (rebuiltItem && rebuiltItem->node &&
                        rebuiltItem->node->id == nodeId) {
                        rebuiltItem->setSelected(true);
                        break;
                    }
                }
                setStatus(QStringLiteral(
                    "Changed Separate Color mode; output links keep their channel positions. Apply to rebuild the material."));
                return;
            }
            case ShaderGraphNodeKind::CombineColor: {
                auto* n = static_cast<CombineColorNode*>(item->node);
                const QStringList modes = {
                    QStringLiteral("RGB"), QStringLiteral("HSV"),
                    QStringLiteral("HSL")};
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Combine Color"),
                    QStringLiteral("Mode:"), modes,
                    static_cast<int>(n->mode), false, &ok);
                if (!ok) {
                    return;
                }
                const int modeIndex = modes.indexOf(chosen);
                if (modeIndex < 0 || modeIndex == static_cast<int>(n->mode)) {
                    break;
                }

                const std::string nodeId = n->id;
                const auto layout = exportLayout();
                if (!graph_.setCombineColorMode(
                        n, static_cast<CombineColorNode::Mode>(modeIndex))) {
                    setStatus(QStringLiteral("Could not change Combine Color mode."));
                    return;
                }
                rebuildFromBackend(layout);
                for (ShaderGraphNodeItem* rebuiltItem : items_) {
                    if (rebuiltItem && rebuiltItem->node &&
                        rebuiltItem->node->id == nodeId) {
                        rebuiltItem->setSelected(true);
                        break;
                    }
                }
                setStatus(QStringLiteral(
                    "Changed Combine Color mode; input links and defaults keep their channel positions. Apply to rebuild the material."));
                return;
            }
            case ShaderGraphNodeKind::VectorMath: {
                auto* n = static_cast<VectorMathNode*>(item->node);
                QStringList operations;
                for (int index = static_cast<int>(VectorMathNode::Op::Add);
                     index <= static_cast<int>(VectorMathNode::Op::Tangent);
                     ++index) {
                    operations.push_back(vectorMathOperationName(
                        static_cast<VectorMathNode::Op>(index)));
                }
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Vector Math"),
                    QStringLiteral("Operation:"), operations,
                    static_cast<int>(n->operation()), false, &ok);
                if (!ok) {
                    return;
                }
                const int operationIndex = operations.indexOf(chosen);
                if (operationIndex < 0 ||
                    operationIndex == static_cast<int>(n->operation())) {
                    break;
                }

                const std::string nodeId = n->id;
                const auto layout = exportLayout();
                const size_t previousLinkCount = graph_.links.size();
                if (!graph_.setVectorMathOperation(
                        n, static_cast<VectorMathNode::Op>(operationIndex))) {
                    setStatus(QStringLiteral("Could not change Vector Math operation."));
                    return;
                }
                const size_t removedLinkCount =
                    previousLinkCount - graph_.links.size();
                rebuildFromBackend(layout);
                for (ShaderGraphNodeItem* rebuiltItem : items_) {
                    if (rebuiltItem && rebuiltItem->node &&
                        rebuiltItem->node->id == nodeId) {
                        rebuiltItem->setSelected(true);
                        break;
                    }
                }
                setStatus(QStringLiteral(
                    "Changed operation; removed %1 incompatible links. Apply to rebuild the material.")
                    .arg(removedLinkCount));
                return;
            }
            case ShaderGraphNodeKind::Value: {
                auto* n = static_cast<ValueNode*>(item->node);
                const double v = QInputDialog::getDouble(owner_, QStringLiteral("Value"),
                                                         QStringLiteral("Value:"), n->value,
                                                         -100000.0, 100000.0, 3, &ok);
                if (ok) {
                    n->value = static_cast<float>(v);
                }
                break;
            }
            case ShaderGraphNodeKind::RGB: {
                auto* n = static_cast<RGBNode*>(item->node);
                const QString current = QStringLiteral("%1 %2 %3 %4").arg(n->r).arg(n->g).arg(n->b).arg(n->a);
                const QString text = QInputDialog::getText(owner_, QStringLiteral("RGB"),
                                                           QStringLiteral("r g b a (0-1):"), QLineEdit::Normal,
                                                           current, &ok);
                std::vector<float> values;
                if (ok && parseFloatList(text, values, 4)) {
                    n->r = values[0];
                    n->g = values[1];
                    n->b = values[2];
                    n->a = values[3];
                } else if (ok) {
                    setStatus(QStringLiteral("RGB needs 4 numbers."));
                    return;
                }
                break;
            }
            case ShaderGraphNodeKind::Mapping: {
                auto* n = static_cast<MappingNode*>(item->node);
                const QString current = QStringLiteral("%1 %2 %3 %4 %5")
                                            .arg(n->scaleX).arg(n->scaleY)
                                            .arg(static_cast<double>(n->rotationRadians) * 57.29577951308232)
                                            .arg(n->offsetX).arg(n->offsetY);
                const QString text = QInputDialog::getText(
                    owner_, QStringLiteral("Mapping"),
                    QStringLiteral("scaleX scaleY rotationDegrees offsetX offsetY:"),
                    QLineEdit::Normal, current, &ok);
                std::vector<float> values;
                if (ok && parseFloatList(text, values, 5)) {
                    n->scaleX = values[0];
                    n->scaleY = values[1];
                    n->rotationRadians = values[2] * 0.017453292519943295f;
                    n->offsetX = values[3];
                    n->offsetY = values[4];
                } else if (ok) {
                    setStatus(QStringLiteral("Mapping needs 5 finite numbers."));
                    return;
                }
                break;
            }
            case ShaderGraphNodeKind::Mapping3D: {
                auto* n = static_cast<Mapping3DNode*>(item->node);
                const QStringList modes = {
                    QStringLiteral("Point"), QStringLiteral("Texture"),
                    QStringLiteral("Vector"), QStringLiteral("Normal")};
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Mapping 3D"),
                    QStringLiteral("Type:"), modes,
                    static_cast<int>(n->mappingType), false, &ok);
                if (!ok) {
                    return;
                }
                const int modeIndex = modes.indexOf(chosen);
                if (modeIndex < 0 || modeIndex == static_cast<int>(n->mappingType)) {
                    break;
                }

                const bool hidesLocation =
                    modeIndex == static_cast<int>(Mapping3DNode::Type::Vector) ||
                    modeIndex == static_cast<int>(Mapping3DNode::Type::Normal);
                bool removedLocationLink = false;
                if (hidesLocation) {
                    for (const auto& input : n->inputs) {
                        if (!input || input->name != "Location") {
                            continue;
                        }
                        removedLocationLink = std::any_of(
                            graph_.links.begin(), graph_.links.end(),
                            [&input](const auto& link) {
                                return link && link->toPin == input.get();
                            });
                        break;
                    }
                }

                const std::string nodeId = n->id;
                const auto layout = exportLayout();
                const size_t previousLinkCount = graph_.links.size();
                if (!graph_.setMapping3DType(
                        n, static_cast<Mapping3DNode::Type>(modeIndex))) {
                    setStatus(QStringLiteral("Could not change Mapping 3D type."));
                    return;
                }
                const size_t removedLinkCount =
                    previousLinkCount - graph_.links.size();
                rebuildFromBackend(layout);
                for (ShaderGraphNodeItem* rebuiltItem : items_) {
                    if (rebuiltItem && rebuiltItem->node &&
                        rebuiltItem->node->id == nodeId) {
                        rebuiltItem->setSelected(true);
                        break;
                    }
                }
                const QString linkMessage = removedLocationLink
                    ? QStringLiteral("Location link was removed because this type hides Location.")
                    : QStringLiteral("Compatible links and socket defaults were preserved; %1 incompatible link(s) were removed.")
                          .arg(removedLinkCount);
                setStatus(QStringLiteral("Changed Mapping 3D type. %1 Apply to rebuild the material.")
                              .arg(linkMessage));
                return;
            }
            case ShaderGraphNodeKind::NormalMap: {
                auto* n = static_cast<NormalMapNode*>(item->node);
                const QStringList spaces = {
                    QStringLiteral("Tangent"), QStringLiteral("Object"),
                    QStringLiteral("World")};
                const QStringList conventions = {
                    QStringLiteral("OpenGL"), QStringLiteral("DirectX")};
                const QString chosenSpace = QInputDialog::getItem(
                    owner_, QStringLiteral("Normal Map"),
                    QStringLiteral("Space:"), spaces,
                    static_cast<int>(n->space), false, &ok);
                if (!ok) {
                    break;
                }
                const QString chosenConvention = QInputDialog::getItem(
                    owner_, QStringLiteral("Normal Map"),
                    QStringLiteral("Convention:"), conventions,
                    static_cast<int>(n->convention), false, &ok);
                if (ok) {
                    const int spaceIndex = spaces.indexOf(chosenSpace);
                    const int conventionIndex =
                        conventions.indexOf(chosenConvention);
                    if (spaceIndex >= 0 && conventionIndex >= 0) {
                        n->space = static_cast<NormalMapNode::Space>(spaceIndex);
                        n->convention = static_cast<NormalMapNode::Convention>(
                            conventionIndex);
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::Math: {
                auto* n = static_cast<MathNode*>(item->node);
                QStringList ops;
                for (int i = 0; i <= static_cast<int>(MathNode::Op::Fract); ++i) {
                    ops.push_back(mathOpName(static_cast<MathNode::Op>(i)));
                }
                int current = static_cast<int>(n->op);
                const QString chosen = QInputDialog::getItem(owner_, QStringLiteral("Math"),
                                                             QStringLiteral("Operation:"), ops, current,
                                                             false, &ok);
                if (ok) {
                    const int index = ops.indexOf(chosen);
                    if (index >= 0) {
                        n->op = static_cast<MathNode::Op>(index);
                    }
                }
                if (ok) {
                    bool clampAccepted = false;
                    const bool clampResult = askYesNo(
                        owner_, QStringLiteral("Math"), QStringLiteral("Clamp result?"),
                        n->clampResult, &clampAccepted);
                    if (clampAccepted) {
                        n->clampResult = clampResult;
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::MixRGB: {
                auto* n = static_cast<MixRGBNode*>(item->node);
                QStringList blends;
                for (int i = 0; i <= static_cast<int>(MixRGBNode::Blend::Difference); ++i) {
                    blends.push_back(mixBlendName(static_cast<MixRGBNode::Blend>(i)));
                }
                const QString chosen = QInputDialog::getItem(owner_, QStringLiteral("Mix"),
                                                             QStringLiteral("Blend type:"),
                                                             blends, static_cast<int>(n->blend),
                                                             false, &ok);
                if (ok) {
                    const int index = blends.indexOf(chosen);
                    if (index >= 0) {
                        n->blend = static_cast<MixRGBNode::Blend>(index);
                    }
                }
                if (ok) {
                    bool clampFactorAccepted = false;
                    const bool clampFactor = askYesNo(
                        owner_, QStringLiteral("Mix"), QStringLiteral("Clamp factor?"),
                        n->clampFactor, &clampFactorAccepted);
                    if (clampFactorAccepted) {
                        n->clampFactor = clampFactor;
                    } else {
                        break;
                    }
                }
                if (ok) {
                    bool clampResultAccepted = false;
                    const bool clampResult = askYesNo(
                        owner_, QStringLiteral("Mix"), QStringLiteral("Clamp result?"),
                        n->clampResult, &clampResultAccepted);
                    if (clampResultAccepted) {
                        n->clampResult = clampResult;
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::ColorRamp: {
                auto* n = static_cast<ColorRampNode*>(item->node);
                const QStringList interps = {QStringLiteral("Linear"), QStringLiteral("Constant"),
                                             QStringLiteral("Ease")};
                const QString chosen = QInputDialog::getItem(owner_, QStringLiteral("Color Ramp"),
                                                             QStringLiteral("Interpolation:"),
                                                             interps, static_cast<int>(n->interp),
                                                             false, &ok);
                if (ok) {
                    const int index = interps.indexOf(chosen);
                    if (index >= 0) {
                        n->interp = static_cast<ColorRampNode::Interp>(index);
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::Gradient: {
                auto* n = static_cast<GradientTextureNode*>(item->node);
                const QStringList types = {
                    QStringLiteral("Linear"), QStringLiteral("Quadratic"),
                    QStringLiteral("Easing"), QStringLiteral("Diagonal"),
                    QStringLiteral("Radial"), QStringLiteral("Quadratic Sphere"),
                    QStringLiteral("Spherical")};
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Gradient Texture"),
                    QStringLiteral("Gradient type:"), types,
                    static_cast<int>(n->gradientType), false, &ok);
                if (ok) {
                    const int index = types.indexOf(chosen);
                    if (index >= 0) {
                        n->gradientType =
                            static_cast<GradientTextureNode::Type>(index);
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::ImageTexture: {
                auto* n = static_cast<ImageTextureNode*>(item->node);
                const QList<ArtifactCore::AssetInfo> images =
                    ArtifactCore::AssetDatabase::instance().findAssetsByType(
                        ArtifactCore::AssetType::Image);
                QStringList imageChoices = {
                    QStringLiteral("Use bound material slot…")};
                int selectedImage = n->assetId.empty() ? 0 : -1;
                for (qsizetype index = 0; index < images.size(); ++index) {
                    const ArtifactCore::AssetInfo& asset = images.at(index);
                    const QString id = asset.id.toString(QUuid::WithoutBraces);
                    imageChoices.push_back(QStringLiteral("%1  [%2]")
                        .arg(asset.name, id));
                    if (id.compare(QString::fromStdString(n->assetId),
                                   Qt::CaseInsensitive) == 0) {
                        selectedImage = static_cast<int>(index + 1);
                    }
                }
                if (selectedImage < 0 && !n->assetId.empty()) {
                    imageChoices.push_back(QStringLiteral("Missing project image [%1]")
                        .arg(QString::fromStdString(n->assetId)));
                    selectedImage = static_cast<int>(imageChoices.size() - 1);
                }
                const QString chosen = QInputDialog::getItem(
                    owner_, QStringLiteral("Image Texture"),
                    QStringLiteral("Project image asset:"), imageChoices,
                    std::max(0, selectedImage), false, &ok);
                if (!ok) {
                    break;
                }
                const int chosenIndex = imageChoices.indexOf(chosen);
                if (chosenIndex == 0) {
                    const QStringList textureSlots = {
                        QStringLiteral("BaseColor"), QStringLiteral("Opacity"),
                        QStringLiteral("Emission"),
                        QStringLiteral("MetallicRoughness"),
                        QStringLiteral("Normal"), QStringLiteral("Occlusion")};
                    const QString chosenSlot = QInputDialog::getItem(
                        owner_, QStringLiteral("Image Texture"),
                        QStringLiteral("Bound material slot:"), textureSlots,
                        static_cast<int>(n->slot), false, &ok);
                    if (ok) {
                        const int index = textureSlots.indexOf(chosenSlot);
                        if (index >= 0) {
                            n->slot = static_cast<ImageTextureNode::Slot>(index);
                            n->assetId.clear();
                            n->srgb = true;
                        }
                    }
                } else if (chosenIndex > 0 && chosenIndex <= images.size()) {
                    const QStringList colorSpaces = {
                        QStringLiteral("sRGB (color data)"),
                        QStringLiteral("Linear (data / normal maps)")};
                    const QString chosenColorSpace = QInputDialog::getItem(
                        owner_, QStringLiteral("Image Texture"),
                        QStringLiteral("Interpret image as:"), colorSpaces,
                        n->srgb ? 0 : 1, false, &ok);
                    if (ok) {
                        const ArtifactCore::AssetInfo& asset =
                            images.at(chosenIndex - 1);
                        n->assetId = asset.id.toString(
                            QUuid::WithoutBraces).toStdString();
                        n->srgb = chosenColorSpace == colorSpaces.at(0);
                    }
                }
                break;
            }
            case ShaderGraphNodeKind::MapRange: {
                auto* n = static_cast<MapRangeNode*>(item->node);
                const QStringList interps = {QStringLiteral("Linear"), QStringLiteral("Stepped"),
                                             QStringLiteral("Smooth Step"),
                                             QStringLiteral("Smoother Step")};
                const QString chosen = QInputDialog::getItem(owner_, QStringLiteral("Map Range"),
                                                             QStringLiteral("Interpolation:"),
                                                             interps, static_cast<int>(n->interp),
                                                             false, &ok);
                if (ok) {
                    const int index = interps.indexOf(chosen);
                    if (index >= 0) {
                        n->interp = static_cast<MapRangeNode::Interp>(index);
                    }
                }
                if (ok) {
                    bool clampAccepted = false;
                    const bool clampRange = askYesNo(
                        owner_, QStringLiteral("Map Range"), QStringLiteral("Clamp result?"),
                        n->clampRange, &clampAccepted);
                    if (clampAccepted) {
                        n->clampRange = clampRange;
                    }
                }
                break;
            }
            default:
                return;
        }
        refreshSummary(item);
        setStatus(QStringLiteral("Edited. Apply to rebuild the material."));
    }

    void editRampAddStop(ShaderGraphNodeItem* item) {
        auto* n = static_cast<ShaderNode::ColorRampNode*>(item->node);
        if (!n || !owner_) {
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Add Color Ramp Stop"));
        bool ok = false;
        const double pos = QInputDialog::getDouble(owner_, QStringLiteral("Add Ramp Stop"),
                                                   QStringLiteral("Position (0-1):"), 0.5,
                                                   0.0, 1.0, 3, &ok);
        if (!ok) {
            return;
        }
        const QString text = QInputDialog::getText(owner_, QStringLiteral("Add Ramp Stop"),
                                                   QStringLiteral("r g b a (0-1):"), QLineEdit::Normal,
                                                   QStringLiteral("1 1 1 1"), &ok);
        std::vector<float> values;
        if (!ok || !parseFloatList(text, values, 4)) {
            return;
        }
        ShaderNode::ColorRampNode::Stop stop;
        stop.pos = static_cast<float>(pos);
        stop.r = values[0];
        stop.g = values[1];
        stop.b = values[2];
        stop.a = values[3];
        n->stops.push_back(stop);
        refreshSummary(item);
        setStatus(QStringLiteral("Edited. Apply to rebuild the material."));
    }

    void editRampRemoveStop(ShaderGraphNodeItem* item) {
        auto* n = static_cast<ShaderNode::ColorRampNode*>(item->node);
        if (!n) {
            return;
        }
        if (n->stops.size() <= 1) {
            setStatus(QStringLiteral("A ramp needs at least one stop."));
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Remove Color Ramp Stop"));
        n->stops.pop_back();
        refreshSummary(item);
        setStatus(QStringLiteral("Edited. Apply to rebuild the material."));
    }

    CompositionRenderController* renderController() const {
        if (!owner_) {
            return nullptr;
        }
        ArtifactCompositionEditor* editor = findActiveCompositionEditor(owner_);
        if (!editor) {
            return nullptr;
        }
        return editor->renderController();
    }

    void applyGraph() {
        CompositionRenderController* controller = renderController();
        if (!controller) {
            setStatus(QStringLiteral("No composition editor is open."));
            return;
        }
        const ShaderNode::MaterialGraphResult probe = graph_.compileMaterialGraph();
        if (!probe.ok) {
            setStatus(QStringLiteral(
                "Graph was not applied; the stored material remains active: %1")
                          .arg(QString::fromStdString(probe.error)));
            return;
        }
        const std::string json = graph_.toJson(exportLayout());
        if (!controller->setMaterialGraphJsonOnSelectedLayer(json)) {
            setStatus(QStringLiteral(
                "Could not apply graph. Select an editable 3D model layer."));
            return;
        }
        const QString warning = QString::fromStdString(probe.error);
        setStatus(QStringLiteral("Stored on the 3D layer [%1], applies on next frame%2")
                      .arg(QString::fromStdString(probe.hashHex))
                      .arg(warning.isEmpty() ? QString() : QStringLiteral(" ") + warning));
    }

    void loadSelectedLayerGraph() {
        CompositionRenderController* controller = renderController();
        if (!controller) {
            setStatus(QStringLiteral("No composition editor is open."));
            return;
        }
        const std::string json = controller->materialGraphJsonOfSelectedLayer();
        if (json.empty()) {
            setStatus(QStringLiteral("Selected layer has no stored graph."));
            return;
        }
        GraphEditScope graphEdit(*this, QStringLiteral("Load Selected Layer Graph"));
        const ShaderNode::MaterialGraphLoadResult loaded = graph_.fromJson(json);
        if (!loaded.ok) {
            setStatus(QString::fromStdString(loaded.error));
            return;
        }
        rebuildFromBackend(loaded.layout);
        setStatus(QStringLiteral("Loaded stored graph."));
    }

    void clearMaterial() {        CompositionRenderController* controller = renderController();
        if (!controller) {
            setStatus(QStringLiteral("No composition editor is open."));
            return;
        }
        setStatus(controller->clearMaterialGraphOnSelectedLayer()
                      ? QStringLiteral("Cleared material graph on the selected layer.")
                      : QStringLiteral(
                            "Could not clear the selected layer's material graph."));
    }

    void previewHlsl() {
        if (!owner_) {
            return;
        }
        const ShaderNode::MaterialGraphResult result = graph_.compileMaterialGraph();
        QDialog dialog(owner_);
        dialog.setWindowTitle(QStringLiteral("Material Graph HLSL"));
        dialog.resize(720, 520);
        auto* layout = new QVBoxLayout(&dialog);
        auto* view = new QPlainTextEdit(&dialog);
        view->setReadOnly(true);
        QPalette palette = view->palette();
        palette.setColor(QPalette::Base, QColor(30, 30, 32));
        palette.setColor(QPalette::Text, QColor(210, 210, 210));
        view->setPalette(palette);
        QString text = QString::fromStdString(result.helperHlsl) +
                       QString::fromStdString(result.blockHlsl);
        if (!result.ok) {
            text = QStringLiteral("// ") + QString::fromStdString(result.error) + QStringLiteral("\n") + text;
        }
        view->setPlainText(text);
        layout->addWidget(view);
        dialog.exec();
    }

    void clearGraph() {
        GraphEditScope graphEdit(*this, QStringLiteral("Clear Shader Graph"));
        cancelPending();
        for (ShaderGraphEdgeItem* edge : edges_) {
            if (edge) {
                scene_->removeItem(edge);
                delete edge;
            }
        }
        edges_.clear();
        for (ShaderGraphNodeItem* item : items_) {
            if (item) {
                scene_->removeItem(item);
                delete item;
            }
        }
        items_.clear();
        graph_ = ShaderNode::NodeGraph();
        setStatus(QStringLiteral("Empty graph. Right-click to add nodes."));
    }
};

ArtifactShaderGraphWidget::ArtifactShaderGraphWidget(QWidget* parent)
    : QWidget(parent), impl_(new Impl()) {
    impl_->owner_ = this;
    setAccessibleName(QStringLiteral("Shader graph panel"));
    setAccessibleDescription(QStringLiteral("Edit the Blender-style material node graph."));
    impl_->setupUi(this);
}

ArtifactShaderGraphWidget::~ArtifactShaderGraphWidget() {
    // QWidget will otherwise delete these children later, after Impl has
    // already been destroyed.  Delete the view first so its scene reference
    // is detached while both Qt objects are still valid; do not call
    // setScene(nullptr) here because that can touch a half-destroyed view.
    delete impl_->view_;
    delete impl_->scene_;
    delete impl_;
    impl_ = nullptr;
}

QSize ArtifactShaderGraphWidget::sizeHint() const {
    return QSize(360, 480);
}

} // namespace Artifact
