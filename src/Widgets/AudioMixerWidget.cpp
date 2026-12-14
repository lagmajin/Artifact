module;
#include <utility>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSlider>
#include <QLabel>
#include <QPainter>
#include <QTimer>
#include <QMenu>
#include <QAction>
#include <QMouseEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QColor>
#include <QDialog>
#include <QCloseEvent>
#include <QResizeEvent>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QInputDialog>
#include <QStringList>
#include <QLineEdit>
#include <QFileDialog>
#include <QToolTip>
#include <QJsonObject>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPointer>
#include <QSize>
#include <QString>
#include <memory>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <wobjectimpl.h>

module Artifact.Widgets.AudioMixer;

import Audio.Bus;
import Audio.Effect;
import Audio.Mixer;
import Audio.Effect.Spectrum;
import Artifact.VST.Effect;
import Artifact.VST.Host;
import CLAP.Host;
import Artifact.Audio.Effects.Manager;
import Artifact.Audio.Effects.Base;
import Memory.SharedPtr;
import Settings.Accessibility;
import Core.ArtifactString;

namespace Artifact {
W_OBJECT_IMPL(AudioEffectSlotWidget)
W_OBJECT_IMPL(AudioChannelStripWidget)
W_OBJECT_IMPL(AudioMixerWidget)

class PluginEditorDialog final : public QDialog {
public:
    explicit PluginEditorDialog(QWidget* parent) : QDialog(parent) {
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        container_ = new QWidget(this);
        container_->setAttribute(Qt::WA_NativeWindow);
        layout->addWidget(container_);
    }

    ~PluginEditorDialog() override {
        if (editorCloser_) editorCloser_();
    }

    QWidget* nativeContainer() const { return container_; }
    void setEditorCloser(std::function<void()> closer) {
        editorCloser_ = std::move(closer);
    }
    void setEditorResizeHandler(std::function<bool(int&, int&)> handler) {
        editorResizeHandler_ = std::move(handler);
    }
    void setPluginResizable(bool resizable) { pluginResizable_ = resizable; }
    void resizeForPlugin(int width, int height) {
        if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return;
        applyingPluginResize_ = true;
        const QSize frameSize = size() - container_->size();
        container_->resize(width, height);
        resize(width + frameSize.width(), height + frameSize.height());
        lastPluginSize_ = QSize(width, height);
        applyingPluginResize_ = false;
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        if (editorCloser_) {
            editorCloser_();
            editorCloser_ = {};
        }
        QDialog::closeEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override {
        QDialog::resizeEvent(event);
        if (!pluginResizable_ || applyingPluginResize_ || !editorResizeHandler_) {
            return;
        }
        const QSize requestedSize = container_->size();
        int width = requestedSize.width();
        int height = requestedSize.height();
        if (!editorResizeHandler_(width, height)) {
            resizeForPlugin(lastPluginSize_.width(), lastPluginSize_.height());
            return;
        }
        if (width != requestedSize.width() || height != requestedSize.height()) {
            resizeForPlugin(width, height);
            return;
        }
        lastPluginSize_ = container_->size();
    }

private:
    QWidget* container_ = nullptr;
    std::function<void()> editorCloser_;
    std::function<bool(int&, int&)> editorResizeHandler_;
    QSize lastPluginSize_{640, 420};
    bool pluginResizable_ = false;
    bool applyingPluginResize_ = false;
};

void* nativeWindowHandle(QWidget* widget) {
    if (!widget) return nullptr;
    const WId handle = widget->winId();
#ifdef Q_OS_WIN
    return reinterpret_cast<void*>(handle);
#else
    return reinterpret_cast<void*>(static_cast<quintptr>(handle));
#endif
}

clap_window clapWindowForNativeHandle(void* nativeHandle) {
    clap_window window{};
    if (!nativeHandle) return window;
#ifdef Q_OS_WIN
    window.api = "win32";
    window.win32 = nativeHandle;
#elif defined(Q_OS_MACOS)
    window.api = "cocoa";
    window.cocoa = nativeHandle;
#elif defined(Q_OS_LINUX)
    window.api = "x11";
    window.x11 = static_cast<unsigned long>(
        reinterpret_cast<quintptr>(nativeHandle));
#endif
    return window;
}

clap::Host& clapPluginHost() {
    return clap::Host::getInstance();
}

bool resizePluginEditorContainer(void* context, int width, int height) {
    auto* dialog = static_cast<PluginEditorDialog*>(context);
    if (!dialog || width <= 0 || height <= 0 || width > 8192 || height > 8192) {
        return false;
    }
    dialog->resizeForPlugin(width, height);
    return true;
}

PluginEditorDialog* openPluginEditorDialog(
    QWidget* owner, const void* editorKey, const QString& title,
    const std::function<bool(QWidget*, void*, int&, int&, void*,
                             bool (*)(void*, int, int), bool&)>& openEditor,
    std::function<bool(int&, int&)> resizeEditor,
    std::function<void()> closeEditor) {
    static std::map<const void*, QPointer<PluginEditorDialog>> openEditors;
    const auto existing = openEditors.find(editorKey);
    if (existing != openEditors.end() && existing->second) {
        existing->second->showNormal();
        existing->second->raise();
        existing->second->activateWindow();
        return existing->second;
    }

    auto* dialog = new PluginEditorDialog(owner);
    dialog->setWindowTitle(title);
    auto* container = dialog->nativeContainer();
    int width = 640;
    int height = 420;
    container->resize(width, height);
    dialog->resize(width, height);
    bool resizable = false;
    if (!openEditor(container, nativeWindowHandle(container), width, height,
                    dialog, resizePluginEditorContainer, resizable)) {
        delete dialog;
        QMessageBox::warning(owner, title,
                             QStringLiteral("The plug-in editor could not be opened."));
        return nullptr;
    }
    dialog->resize(std::clamp(width, 240, 8192),
                   std::clamp(height, 160, 8192));
    dialog->setPluginResizable(resizable);
    dialog->setEditorResizeHandler(std::move(resizeEditor));
    dialog->resizeForPlugin(std::clamp(width, 240, 8192),
                            std::clamp(height, 160, 8192));
    if (!resizable) dialog->setFixedSize(dialog->size());
    dialog->setEditorCloser([editorKey, dialog,
                             closeEditor = std::move(closeEditor)]() mutable {
        const auto current = openEditors.find(editorKey);
        if (current != openEditors.end() && current->second == dialog) {
            openEditors.erase(current);
        }
        if (closeEditor) closeEditor();
    });
    openEditors[editorKey] = dialog;
    dialog->show();
    return dialog;
}

// 外部ホスト実装（VST / CLAP）のエディタ編集を 1 経路に集約する binding。
// ここでの dynamic_cast は 2 箇所だけの分岐に閉じており、
// メニュー構築側は具象型を知らずに同じ編集経路を使える。
// identity はダイアログの再オープン判定用のキーで、
// エディタ操作はクロージャが各エフェクトを捕まえるため型に依存しない。
struct ExternalPluginEditorBinding {
    const void* identity = nullptr;
    std::function<bool()> hasEditor;
    std::function<bool(QWidget*, void*, int&, int&, void*,
                       bool (*)(void*, int, int), bool&)> openEditor;
    std::function<bool(int&, int&)> resizeEditor;
    std::function<void()> closeEditor;
};

static ExternalPluginEditorBinding bindExternalPluginEditor(
    ArtifactCore::SharedPtr<ArtifactCore::AudioEffect> effect) {
    ExternalPluginEditorBinding binding;
    if (auto vst = ArtifactCore::dynamicPointerCast<Artifact::VSTEffect>(effect)) {
        binding.identity = vst.get();
        binding.hasEditor = [vst]() { return vst->hasEditor(); };
        binding.openEditor = [vst](QWidget*, void* nativeParent, int& width,
                                   int& height, void* resizeContext,
                                   bool (*resizeCallback)(void*, int, int),
                                   bool& resizable) {
            return vst->openEditorWindow(nativeParent, resizeContext,
                                         resizeCallback, width, height,
                                         resizable);
        };
        binding.resizeEditor = [vst](int& width, int& height) {
            return vst->resizeEditor(width, height);
        };
        binding.closeEditor = [vst]() { vst->closeEditor(); };
        return binding;
    }
    if (auto clapEffect =
            ArtifactCore::dynamicPointerCast<clap::ClapEffect>(effect)) {
        binding.identity = clapEffect.get();
        binding.hasEditor = [clapEffect]() { return clapEffect->hasEditor(); };
        binding.openEditor = [clapEffect](QWidget*, void* nativeParent,
                                          int& width, int& height,
                                          void* resizeContext,
                                          bool (*resizeCallback)(void*, int, int),
                                          bool& resizable) {
            const clap_window parent =
                clapWindowForNativeHandle(nativeParent);
            if (!parent.api) return false;
            uint32_t pluginWidth = 0;
            uint32_t pluginHeight = 0;
            const bool opened = clapEffect->openEditor(
                parent, resizeContext, resizeCallback,
                pluginWidth, pluginHeight, resizable);
            if (opened) {
                width = static_cast<int>(pluginWidth);
                height = static_cast<int>(pluginHeight);
            }
            return opened;
        };
        binding.resizeEditor = [clapEffect](int& width, int& height) {
            if (width <= 0 || height <= 0) return false;
            uint32_t pluginWidth = static_cast<uint32_t>(width);
            uint32_t pluginHeight = static_cast<uint32_t>(height);
            const bool resized = clapEffect->resizeEditor(
                pluginWidth, pluginHeight);
            if (resized) {
                width = static_cast<int>(pluginWidth);
                height = static_cast<int>(pluginHeight);
            }
            return resized;
        };
        binding.closeEditor = [clapEffect]() { clapEffect->closeEditor(); };
        return binding;
    }
    return binding;
}

class RoutingComboBox final : public QComboBox {
public:
    explicit RoutingComboBox(QWidget* parent = nullptr) : QComboBox(parent) {}
    std::function<void(int)> acceptedSelection;

protected:
    void hidePopup() override {
        QComboBox::hidePopup();
        if (acceptedSelection) acceptedSelection(currentIndex());
    }
};

class SidechainButton final : public QPushButton {
public:
    explicit SidechainButton(QWidget* parent = nullptr) : QPushButton(parent) {}
    std::function<void()> openEditor;

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && openEditor) {
            openEditor();
            event->accept();
            return;
        }
        QPushButton::mousePressEvent(event);
    }
};

class ActionButton final : public QPushButton {
public:
    explicit ActionButton(QWidget* parent = nullptr) : QPushButton(parent) {}
    ArtifactCore::ArtifactFunction<void()> invoked;
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && invoked) {
            invoked();
            event->accept();
            return;
        }
        QPushButton::mousePressEvent(event);
    }
};

// ============================================================================
// AudioEffectSlotWidget
// ============================================================================

AudioEffectSlotWidget::AudioEffectSlotWidget(ArtifactCore::SharedPtr<ArtifactCore::AudioBus> bus, int slotIndex, QWidget* parent)
    : QWidget(parent), bus_(bus), slotIndex_(slotIndex) {
    
    setFixedHeight(24);
    setCursor(Qt::PointingHandCursor);
}

AudioEffectSlotWidget::~AudioEffectSlotWidget() = default;

void AudioEffectSlotWidget::paintEvent(QPaintEvent* event) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    bool hasEffect = (bus_ && slotIndex_ < bus_->getEffectCount());
    auto effect = hasEffect ? bus_->getEffect(slotIndex_) : nullptr;

    // Background
    painter.fillRect(rect(), QColor(30, 30, 30));
    painter.setPen(QPen(QColor(60, 60, 60), 1));
    painter.drawRect(rect().adjusted(0,0,-1,-1));

    // Text
    painter.setPen(hasEffect ? QColor(0, 200, 255) : QColor(100, 100, 100));
    QString text = hasEffect
        ? QString::fromStdString(ArtifactCore::toStdString(effect->getName()))
        : "--- Empty ---";
    
    QFont font = painter.font();
    font.setPointSize(8);
    painter.setFont(font);
    painter.drawText(rect().adjusted(5, 0, -5, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
}

// Helper: build parameter editor dialog
// The mixer FX rack in ArtifactCompositionAudioMixerPresentation reuses this
// dialog so an audio effect has one parameter editor, not two.
QDialog* createParameterEditor(const ArtifactCore::String& effectName,
    ArtifactCore::AudioEffect* effect, QWidget* parent) {

    auto* dlg = new QDialog(parent);
    dlg->setWindowTitle(QString::fromStdString(ArtifactCore::toStdString(effectName)) + " Parameters");
    dlg->setMinimumWidth(320);

    auto* layout = new QVBoxLayout(dlg);
    auto* form = new QFormLayout();

    // Try new ArtifactAbstractAudioEffect interface first
    auto absEffect = dynamic_cast<Artifact::ArtifactAbstractAudioEffect*>(effect);
    if (absEffect) {
        auto newParams = absEffect->getUiParameters();
        for (const auto& p : newParams) {
            ArtifactCore::String pName = p.name;
            std::string pDisplay = ArtifactCore::toStdString(p.displayName);
            if (p.type == Artifact::AudioEffectParameterType::Bool) {
                auto* cb = new QComboBox();
                cb->addItem("Off");
                cb->addItem("On");
                 cb->setCurrentIndex(absEffect->getParameter(pName) > 0.5f ? 1 : 0);
                QObject::connect(cb, &QComboBox::currentIndexChanged, [effect = absEffect, pName](int idx) {
                    effect->setParameter(pName, idx > 0 ? 1.0f : 0.0f);
                });
                form->addRow(QString::fromStdString(pDisplay), cb);
            } else {
                auto* spin = new QDoubleSpinBox();
                spin->setRange(p.minValue, p.maxValue);
                spin->setDecimals(1);
                spin->setValue(absEffect->getParameter(pName));
                QObject::connect(spin, &QDoubleSpinBox::valueChanged, [effect = absEffect, pName](double val) {
                    effect->setParameter(pName, static_cast<float>(val));
                });
                form->addRow(QString::fromStdString(pDisplay), spin);
            }
        }
    } else {
        // Fall back to legacy EffectParameter interface
         auto legacyParams = effect->getParameters();
        for (const auto& p : legacyParams) {
            ArtifactCore::String pId = p.id;
            std::string pDisplay = ArtifactCore::toStdString(p.displayName);
            auto* spin = new QDoubleSpinBox();
            spin->setRange(p.minValue, p.maxValue);
            spin->setDecimals(1);
            spin->setValue(p.value);
            QObject::connect(spin, &QDoubleSpinBox::valueChanged, [effect, pId](double val) {
                effect->setParameterValue(pId, static_cast<float>(val));
            });
            form->addRow(QString::fromStdString(pDisplay), spin);
        }
    }

    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::close);
    layout->addWidget(buttons);

    return dlg;
}

void AudioEffectSlotWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    if (!bus_) return;

    QMenu menu(this);
    bool hasEffect = (bus_ && slotIndex_ < bus_->getEffectCount());

    if (!hasEffect) {
        // Submenu: Native Effects (from Manager)
        QMenu* nativeMenu = menu.addMenu("Insert Native Effect");
        auto& mgr = Artifact::ArtifactAudioEffectManager::instance();
        auto available = mgr.getAvailableEffects();
        if (available.empty()) {
            nativeMenu->addAction("(no effects registered)")->setEnabled(false);
        } else {
            for (const auto& id : available) {
                // Create a temporary effect just to get the display name
                auto tempEffect = mgr.createEffect(id);
                QString displayName = tempEffect
                    ? QString::fromStdString(ArtifactCore::toStdString(tempEffect->getName()))
                    : QString::fromStdString(ArtifactCore::toStdString(id));
                nativeMenu->addAction(displayName, [this, idCopy = id]() {
                    auto effect = Artifact::ArtifactAudioEffectManager::instance().createEffect(idCopy);
                    if (effect) {
                        ArtifactCore::SharedPtr<ArtifactCore::AudioEffect> shared = std::move(effect);
                        bus_->addEffect(shared);
                        update();
                    }
                });
            }
        }

        QMenu* vstMenu = menu.addMenu("Insert VST Plug-in");
        vstMenu->addAction("VST3 Bundle...", [this]() {
            const QString path = QFileDialog::getExistingDirectory(
                this, QStringLiteral("Select VST3 Plug-in Bundle"));
            if (path.isEmpty()) return;
            if (!VSTPluginLoader::isVST3Plugin(path.toStdString())) {
                QMessageBox::warning(
                    this, QStringLiteral("VST3 Plug-in"),
                    QStringLiteral("Select a folder whose name ends in .vst3."));
                return;
            }
            auto vst = ArtifactCore::makeShared<Artifact::VSTEffect>();
            if (!vst->loadPlugin(path.toStdString())) {
                QMessageBox::warning(
                    this, QStringLiteral("VST3 Plug-in"),
                    QStringLiteral("The VST3 plug-in could not be loaded."));
                return;
            }
            bus_->addEffect(vst);
            update();
        });
        vstMenu->addAction("VST2 Plug-in...", [this]() {
            const QString path = QFileDialog::getOpenFileName(
                this, QStringLiteral("Select VST2 Plug-in"), QString(),
                QStringLiteral("VST plug-ins (*.dll *.so *.vst);;All files (*)"));
            if (path.isEmpty()) return;
            auto vst = ArtifactCore::makeShared<Artifact::VSTEffect>();
            if (!vst->loadPlugin(path.toStdString())) {
                QMessageBox::warning(
                    this, QStringLiteral("VST2 Plug-in"),
                    QStringLiteral("The VST2 plug-in could not be loaded."));
                return;
            }
            bus_->addEffect(vst);
            update();
        });
        menu.addAction("Insert CLAP Plug-in...", [this]() {
            const QString path = QFileDialog::getOpenFileName(
                this, QStringLiteral("Select CLAP Plug-in"), QString(),
                QStringLiteral("CLAP plug-ins (*.clap);;All files (*)"));
            if (path.isEmpty()) return;
            clap::Plugin* plugin = clapPluginHost().loadPlugin(path.toStdString());
            if (!plugin) {
                QMessageBox::warning(
                    this, QStringLiteral("CLAP Plug-in"),
                    QStringLiteral("The CLAP plug-in could not be loaded."));
                return;
            }
            const QString pluginName = QString::fromStdString(
                plugin->descriptor().name);
            auto effectOwner = clapPluginHost().createEffect(
                plugin, ArtifactCore::String(pluginName.toStdString()));
            if (!effectOwner) return;
            ArtifactCore::SharedPtr<clap::ClapEffect> effect(
                std::shared_ptr<clap::ClapEffect>(std::move(effectOwner)));
            bus_->addEffect(effect);
            update();
        });
    } else {
        auto effect = bus_->getEffect(slotIndex_);
        menu.addAction(effect->isBypassed() ? "Enable" : "Bypass", [this, effect]() {
            effect->setBypass(!effect->isBypassed());
            update();
        });
        menu.addAction("Remove", [this]() {
            bus_->removeEffect(slotIndex_);
            update();
        });

        // Parameter editor (available for both legacy and new effects)
        bool hasParams = false;
        if (dynamic_cast<Artifact::ArtifactAbstractAudioEffect*>(effect.get())) {
            hasParams = true;
        } else if (!effect->getParameters().empty()) {
            hasParams = true;
        }

        if (hasParams) {
            menu.addAction("Edit Parameters...", [this, effect]() {
             auto* dlg = createParameterEditor(effect->getName(), effect.get(), this);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->show();
            });
        }

        const ExternalPluginEditorBinding binding = bindExternalPluginEditor(effect);
        if (binding.identity && binding.hasEditor && binding.hasEditor()) {
            menu.addAction("Open Plug-in UI...", [this, effect, binding]() {
                const QString title = QString::fromStdString(
                    ArtifactCore::toStdString(effect->getName()));
                openPluginEditorDialog(
                    this, binding.identity, title,
                    binding.openEditor, binding.resizeEditor,
                    binding.closeEditor);
            });
        }
    }

    const QPoint origin = mapToGlobal(event->pos());
    int menuX = origin.x();
    int menuY = origin.y();
    Accessibility::adjustContextMenuPosition(menuX, menuY,
                                              menu.sizeHint().width());
    menu.exec(QPoint(menuX, menuY));
}

// ============================================================================
// AudioChannelStripWidget
// ============================================================================

AudioChannelStripWidget::AudioChannelStripWidget(
    ArtifactCore::SharedPtr<ArtifactCore::AudioBus> bus,
    ArtifactCore::AudioMixer* mixer, ArtifactCore::ArtifactFunction<void()> onChanged, QWidget* parent,
    ArtifactCore::ArtifactFunction<void(const QJsonObject&, const QJsonObject&)> onRoutingChanged)
    : QWidget(parent), bus_(bus), mixer_(mixer), onChanged_(std::move(onChanged)),
      onRoutingChanged_(std::move(onRoutingChanged)) {
    
    analyzer_ = std::make_unique<ArtifactCore::AudioAnalyzer>(1024);
    loudnessAnalyzer_ = std::make_unique<ArtifactCore::AudioSpectrum>();
    clipTimer_.start();
    
    setFixedWidth(80);
    setMinimumHeight(350);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(5, 5, 5, 10);
    layout->setSpacing(8);

    // 0. Spectrum Analyzer at Top
    analyzerWidget_ = new SpectrumAnalyzerWidget(this);
    layout->addWidget(analyzerWidget_);

    loudnessLabel_ = new QLabel(QStringLiteral("M: —  S: —\nI: —  LRA: —\nTP: —"), this);
    loudnessLabel_->setAlignment(Qt::AlignCenter);
    loudnessLabel_->setAccessibleName(QStringLiteral("Loudness meter"));
    loudnessLabel_->setAccessibleDescription(
        QStringLiteral("Momentary, short-term, integrated, range, and true-peak loudness for this audio bus"));
    QPalette loudnessPalette = loudnessLabel_->palette();
    loudnessPalette.setColor(QPalette::WindowText, QColor(170, 190, 205));
    loudnessLabel_->setPalette(loudnessPalette);
    layout->addWidget(loudnessLabel_);

    // 0.5. FX Slots (FX Rack)
    QVBoxLayout* fxLayout = new QVBoxLayout();
    fxLayout->setSpacing(2);
    for (int i = 0; i < 4; ++i) {
        fxLayout->addWidget(new AudioEffectSlotWidget(bus, i, this));
    }
    layout->addLayout(fxLayout);

    // 1. Bus Name Label
    const auto busNameZero = bus->getName();
    QString busName =
        QString::fromUtf8(busNameZero.data(), static_cast<qsizetype>(busNameZero.length()));
    QLabel* nameLabel = new QLabel(busName, this);
    nameLabel->setAlignment(Qt::AlignCenter);
    QFont nameFont = nameLabel->font();
    nameFont.setBold(true);
    nameFont.setPointSize(11);
    nameLabel->setFont(nameFont);
    QPalette namePalette = nameLabel->palette();
    namePalette.setColor(QPalette::WindowText, QColor(224, 224, 224));
    nameLabel->setPalette(namePalette);
    layout->addWidget(nameLabel);

    if (mixer_ && bus_ && bus_ != mixer_->getMasterBus()) {
        auto* editButton = new ActionButton(this);
        editButton->setText(QStringLiteral("Rename"));
        editButton->setAccessibleName(QStringLiteral("Rename bus: %1").arg(busName));
        editButton->invoked = [this, busName]() {
            if (!bus_) return;
            bool accepted = false;
            const QString next = QInputDialog::getText(
                this, QStringLiteral("Rename audio bus"), QStringLiteral("Name"),
                QLineEdit::Normal, busName, &accepted).trimmed();
            if (!accepted || next.isEmpty() || !mixer_) return;
            if (!mixer_->findBusByName(next)) {
                const QJsonObject before = mixer_->serialize();
                bus_->setName(ArtifactCore::ZeroString(next.toUtf8().constData()));
                if (onRoutingChanged_) {
                    onRoutingChanged_(before, mixer_->serialize());
                }
                if (onChanged_) onChanged_();
            }
        };
        layout->addWidget(editButton);

        auto* removeButton = new ActionButton(this);
        removeButton->setText(QStringLiteral("Remove"));
        removeButton->setAccessibleName(QStringLiteral("Remove bus: %1").arg(busName));
        removeButton->invoked = [this]() {
            if (!mixer_ || !bus_) return;
            const QJsonObject before = mixer_->serialize();
            mixer_->removeBus(bus_);
            if (onRoutingChanged_) {
                onRoutingChanged_(before, mixer_->serialize());
            }
            if (onChanged_) onChanged_();
        };
        layout->addWidget(removeButton);

        if (mixer_->busKind(bus_) == ArtifactCore::AudioBusKind::Vca) {
            auto* membersButton = new ActionButton(this);
            membersButton->setText(QStringLiteral("VCA Members"));
            membersButton->setAccessibleName(QStringLiteral("VCA members: %1").arg(busName));
            membersButton->invoked = [this, membersButton]() {
                if (!mixer_ || !bus_) return;
                QMenu menu(this);
                const auto assigned = mixer_->getVcaMembers(bus_);
                const auto buses = mixer_->getAllBuses();
                for (const auto& candidate : buses) {
                    if (!candidate || candidate == mixer_->getMasterBus() ||
                        candidate == bus_ ||
                        mixer_->busKind(candidate) == ArtifactCore::AudioBusKind::Vca) {
                        continue;
                    }
                    const auto name = candidate->getName();
                    const QString label = QString::fromUtf8(
                        name.data(), static_cast<qsizetype>(name.length()));
                    auto* action = menu.addAction(label);
                    action->setCheckable(true);
                    action->setChecked(std::find(assigned.begin(), assigned.end(), candidate) != assigned.end());
                    action->setData(label);
                }
                QAction* chosen = menu.exec(
                    membersButton->mapToGlobal(QPoint(0, membersButton->height())));
                if (!chosen) return;
                const auto candidate = mixer_->findBusByName(chosen->data().toString());
                if (!candidate) return;
                const QJsonObject before = mixer_->serialize();
                const bool wasAssigned = chosen->isChecked();
                const auto result = wasAssigned
                    ? mixer_->removeVcaMember(bus_, candidate)
                    : mixer_->assignVcaMember(bus_, candidate);
                if (result != ArtifactCore::AudioRoutingResult::Applied) {
                    QToolTip::showText(membersButton->mapToGlobal(
                        QPoint(0, membersButton->height())),
                        ArtifactCore::AudioMixer::routingResultDescription(result),
                        membersButton);
                } else if (onChanged_) {
                    if (onRoutingChanged_) {
                        onRoutingChanged_(before, mixer_->serialize());
                    }
                    onChanged_();
                }
            };
            layout->addWidget(membersButton);
        }
    }

    // Output routing is edited through AudioMixer, which owns the graph.
    if (mixer_ && bus_ && bus_ != mixer_->getMasterBus()) {
        auto* routeLabel = new QLabel(QStringLiteral("Route"), this);
        routeLabel->setAlignment(Qt::AlignCenter);
        auto* routingCombo = new RoutingComboBox(this);
        routeCombo_ = routingCombo;
        routeCombo_->setAccessibleName(QStringLiteral("Output route: %1").arg(busName));
        routeCombo_->setAccessibleDescription(
            QStringLiteral("Select the destination bus for %1").arg(busName));
        const auto buses = mixer_->getAllBuses();
        int selectedIndex = 0;
        for (const auto& target : buses) {
            if (!target || target == bus_) continue;
            const auto targetName = target->getName();
            const QString label = QString::fromUtf8(
                targetName.data(), static_cast<qsizetype>(targetName.length()));
            routeCombo_->addItem(label);
            if (mixer_->getRoutingTarget(bus_) == target)
                selectedIndex = routeCombo_->count() - 1;
        }
        if (routeCombo_->count() > 0) {
            routeCombo_->setCurrentIndex(selectedIndex);
            routingCombo->acceptedSelection = [this](int index) {
                if (!mixer_ || !bus_ || index < 0) return;
                const auto buses = mixer_->getAllBuses();
                int routeIndex = 0;
                for (const auto& target : buses) {
                    if (!target || target == bus_) continue;
                    if (routeIndex++ == index) {
                        const QJsonObject before = mixer_->serialize();
                        const auto result = mixer_->connect(bus_, target);
                        if (result != ArtifactCore::AudioRoutingResult::Applied) {
                            QToolTip::showText(mapToGlobal(rect().center()),
                                ArtifactCore::AudioMixer::routingResultDescription(result), this);
                        } else if (onChanged_) {
                            if (onRoutingChanged_) {
                                onRoutingChanged_(before, mixer_->serialize());
                            }
                            onChanged_();
                        }
                        return;
                    }
                }
            };
            layout->addWidget(routeLabel);
            layout->addWidget(routeCombo_);

            auto* sidechainButton = new SidechainButton(this);
            sidechainButton->setText(QStringLiteral("SC"));
            sidechainButton->setAccessibleName(
                QStringLiteral("Sidechain sends: %1").arg(busName));
            sidechainButton->setAccessibleDescription(
                QStringLiteral("Edit sidechain sends from %1").arg(busName));
            sidechainButton->openEditor = [this, busName, sidechainButton]() {
                if (!mixer_ || !bus_) return;
                QMenu menu(this);
                const auto buses = mixer_->getAllBuses();
                const auto existingSends = mixer_->getSideChainSends(bus_);
                for (const auto& target : buses) {
                    if (!target || target == bus_) continue;
                    const auto name = target->getName();
                    const QString targetName = QString::fromUtf8(
                        name.data(), static_cast<qsizetype>(name.length()));
                    float amount = 0.0f;
                    bool hasSend = false;
                    for (const auto& send : existingSends) {
                        if (send.first == target) {
                            amount = send.second;
                            hasSend = true;
                            break;
                        }
                    }
                    const QString mode = hasSend && mixer_->isSideChainSendPreFader(bus_, target)
                        ? QStringLiteral("Pre") : QStringLiteral("Post");
                    const QString label = hasSend
                        ? QStringLiteral("%1  (%2, %3-Fader)")
                            .arg(targetName).arg(amount, 0, 'f', 2).arg(mode)
                        : targetName;
                    auto* action = menu.addAction(label);
                    action->setData(targetName);
                    action->setCheckable(true);
                    action->setChecked(hasSend);
                }
                menu.addSeparator();
                auto* clearAction = menu.addAction(QStringLiteral("Clear sends"));
                QAction* chosen = menu.exec(
                    sidechainButton->mapToGlobal(QPoint(0, sidechainButton->height())));
                if (!chosen) return;
                if (chosen == clearAction) {
                    const QJsonObject before = mixer_->serialize();
                    bool removedAny = false;
                    for (const auto& send : mixer_->getSideChainSends(bus_)) {
                        if (send.first && mixer_->removeSideChainSend(bus_, send.first) ==
                            ArtifactCore::AudioRoutingResult::Applied) {
                            removedAny = true;
                        }
                    }
                    if (removedAny && onChanged_) {
                        if (onRoutingChanged_) {
                            onRoutingChanged_(before, mixer_->serialize());
                        }
                        onChanged_();
                    }
                    return;
                }
                const QString targetName = chosen->data().toString();
                const auto target = mixer_->findBusByName(targetName);
                if (!target) return;
                bool accepted = false;
                const double amount = QInputDialog::getDouble(
                    this, QStringLiteral("Sidechain amount"),
                    QStringLiteral("Amount for %1 → %2")
                        .arg(busName, targetName), 1.0, 0.0, 1.0, 2, &accepted);
                if (accepted) {
                    const QStringList modes{QStringLiteral("Post-Fader"), QStringLiteral("Pre-Fader")};
                    const QString mode = QInputDialog::getItem(
                        this, QStringLiteral("Sidechain timing"),
                        QStringLiteral("Send timing for %1 → %2")
                            .arg(busName, targetName), modes, 0, false, &accepted);
                    if (!accepted) return;
                    const QJsonObject before = mixer_->serialize();
                    const auto result = mixer_->addSideChainSend(
                        bus_, target, static_cast<float>(amount),
                        mode == QStringLiteral("Pre-Fader"));
                    if (result != ArtifactCore::AudioRoutingResult::Applied) {
                        QToolTip::showText(sidechainButton->mapToGlobal(QPoint(0, sidechainButton->height())),
                            ArtifactCore::AudioMixer::routingResultDescription(result), sidechainButton);
                    } else if (onChanged_) {
                        if (onRoutingChanged_) {
                            onRoutingChanged_(before, mixer_->serialize());
                        }
                        onChanged_();
                    }
                }
            };
            layout->addWidget(sidechainButton);
        } else {
            delete routeCombo_;
            routeCombo_ = nullptr;
            delete routeLabel;
        }
    }

    // 2. Pan Pot (簡易的に水平スライダー)
    QSlider* panSlider = new QSlider(Qt::Horizontal, this);
    panSlider->setRange(-100, 100);
    panSlider->setValue(static_cast<int>(bus->getPan() * 100));
    panSlider->setAccessibleName(QStringLiteral("Pan: %1").arg(busName));
    panSlider->setAccessibleDescription(QStringLiteral("Adjust stereo pan for %1").arg(busName));
    connect(panSlider, &QSlider::valueChanged, this, [this](int val) {
        if (!bus_) return;
        // A layer bus is a routing node whose pan is already baked into the
        // layer's PCM, so mirroring the slider there would pan twice. Group and
        // return buses have no such upstream stage and keep their own pan.
        if (mixer_ && mixer_->busKind(bus_) == ArtifactCore::AudioBusKind::Layer) {
            return;
        }
        bus_->setPan(val / 100.0f);
    });
    layout->addWidget(panSlider);

    // 3. Fader & Meter Area (水平に並べる)
    QHBoxLayout* faderArea = new QHBoxLayout();
    
    // Volume Fader
    QSlider* fader = new QSlider(Qt::Vertical, this);
    fader->setRange(-600, 120); // -60dB to +12dB (0.1dB step)
    fader->setValue(static_cast<int>(bus->getVolume() * 10));
    fader->setAccessibleName(QStringLiteral("Volume: %1").arg(busName));
    fader->setAccessibleDescription(QStringLiteral("Adjust volume for %1 in decibels").arg(busName));
    connect(fader, &QSlider::valueChanged, this, [this](int val) {
        if (!bus_) return;
        // A layer bus is a routing node whose volume is already applied to the
        // layer's PCM, so a fader here would square the gain. Group and return
        // buses have no such upstream stage and keep their own fader.
        if (mixer_ && mixer_->busKind(bus_) == ArtifactCore::AudioBusKind::Layer) {
            return;
        }
        bus_->setVolume(val / 10.0f);
    });
    faderArea->addWidget(fader);
    
    layout->addLayout(faderArea);

    // 4. Mute / Solo Buttons
    QHBoxLayout* btnLayout = new QHBoxLayout();
    QPushButton* muteBtn = new QPushButton("M", this);
    muteBtn->setCheckable(true);
    muteBtn->setFixedSize(28, 28);
    muteBtn->setFlat(true);
    muteBtn->setAccessibleName(QStringLiteral("Mute: %1").arg(busName));
    muteBtn->setAccessibleDescription(QStringLiteral("Mute or unmute %1").arg(busName));
    connect(muteBtn, &QPushButton::toggled, this, [this](bool checked) {
        if (!bus_) return;
        bus_->setMute(checked);
    });

    QPushButton* soloBtn = new QPushButton("S", this);
    soloBtn->setCheckable(true);
    soloBtn->setFixedSize(28, 28);
    soloBtn->setFlat(true);
    soloBtn->setAccessibleName(QStringLiteral("Solo: %1").arg(busName));
    soloBtn->setAccessibleDescription(QStringLiteral("Solo or unsolo %1").arg(busName));
    connect(soloBtn, &QPushButton::toggled, this, [this](bool checked) {
        if (!bus_) return;
        bus_->setSolo(checked);
    });

    btnLayout->addWidget(muteBtn);
    btnLayout->addWidget(soloBtn);
    layout->addLayout(btnLayout);

    // レンダリングスタイル
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    QPalette stripPalette = palette();
    stripPalette.setColor(QPalette::Window, QColor(26, 27, 30));
    setPalette(stripPalette);
}

AudioChannelStripWidget::~AudioChannelStripWidget() = default;

void AudioChannelStripWidget::updateMeters() {
    // 実際に解析を行う
    if (analyzer_ && bus_) {
        auto result = analyzer_->analyze(bus_->getOutputBuffer());
        analyzerWidget_->setSpectrum(result.spectrum);
    }
    if (loudnessAnalyzer_ && bus_ && loudnessLabel_) {
        auto output = bus_->getOutputBuffer();
        loudnessAnalyzer_->process(output);
        const auto formatDb = [](float value) {
            return std::isfinite(value) ? QString::number(value, 'f', 1)
                                        : QStringLiteral("-");
        };
        const auto formatLu = [](float value) {
            return std::isfinite(value) ? QString::number(value, 'f', 1) + QStringLiteral(" LU")
                                        : QStringLiteral("-");
        };
        loudnessLabel_->setText(
            QStringLiteral("M: %1  S: %2\nI: %3  LRA: %4\nTP: %5 dB")
            .arg(formatDb(loudnessAnalyzer_->getMomentaryLufs()))
            .arg(formatDb(loudnessAnalyzer_->getShortTermLufs()))
            .arg(formatDb(loudnessAnalyzer_->getIntegratedLufs()))
            .arg(formatLu(loudnessAnalyzer_->getLoudnessRangeLufs()))
            .arg(formatDb(loudnessAnalyzer_->getTruePeakDb())));
    }

    if (bus_) {
        const float peak = std::max(bus_->getPeakLevel(0), bus_->getPeakLevel(1));
        clipPeak_ = peak;
        if (peak >= 1.0f) {
            clipLatchedUntilMs_ = clipTimer_.elapsed() + 1200;
        }
    }
    
    update(); // 強制再描画
}

void AudioChannelStripWidget::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);

    // The strip can outlive its bus briefly while the mixer is rebuilding its
    // rows.  updateMeters() already treats that state as inactive; keep the
    // paint path consistent and avoid dereferencing a detached bus.
    if (!bus_) {
        return;
    }
    
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // レベルメーターの描画 (Volume Faderの横に配置したい)
    // 描画座標を計算
    int meterX = width() - 15;
    int meterY = 60;
    int meterH = height() - 120;
    int meterW = 6;

    // BG
    painter.fillRect(meterX, meterY, meterW, meterH, QColor(30,30,30));

    // Get levels (L/R 平均または最大)
    float peak = std::max(bus_->getPeakLevel(0), bus_->getPeakLevel(1));
    float rms = std::max(bus_->getRMSLevel(0), bus_->getRMSLevel(1));
    const bool clipped = clipPeak_ >= 1.0f || clipTimer_.elapsed() < clipLatchedUntilMs_;

    // Convert to 0-1 range for display (Logarithmic)
    auto toDbfs = [](float val) {
        if (val <= 0.0001f) return -60.0f;
        return 20.0f * std::log10(val);
    };

    float peakDbfs = toDbfs(peak);
    float peakNorm = std::clamp((peakDbfs + 60.0f) / 60.0f, 0.0f, 1.0f);
    
    // グラデーションで塗りつぶし
    QLinearGradient grad(0, meterY + meterH, 0, meterY);
    grad.setColorAt(0.0, QColor(0, 200, 0));  // Green
    grad.setColorAt(0.7, QColor(200, 200, 0)); // Yellow
    grad.setColorAt(1.0, QColor(255, 0, 0));    // Red

    int fillH = static_cast<int>(peakNorm * meterH);
    painter.fillRect(meterX, meterY + meterH - fillH, meterW, fillH, grad);

    if (clipped) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(232, 54, 54));
        painter.drawRoundedRect(QRect(meterX - 34, meterY - 24, 42, 18), 6, 6);
        painter.setPen(QColor(255, 245, 245));
        QFont clipFont = painter.font();
        clipFont.setBold(true);
        clipFont.setPixelSize(9);
        painter.setFont(clipFont);
        painter.drawText(QRect(meterX - 34, meterY - 24, 42, 18), Qt::AlignCenter, QStringLiteral("CLIP"));
    }

    // 目盛り (dBFS scale)
    static const struct { float db; bool showLabel; } kMarks[] = {
        {  0.0f, true  },
        { -3.0f, false },
        { -6.0f, true  },
        {-12.0f, true  },
        {-18.0f, false },
        {-24.0f, true  },
        {-36.0f, false },
        {-48.0f, true  },
    };
    {
        QFont scaleFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        scaleFont.setPixelSize(8);
        painter.setFont(scaleFont);

        for (const auto& mark : kMarks) {
            const float norm = (mark.db + 60.0f) / 60.0f;
            const int tickY = meterY + meterH - static_cast<int>(norm * meterH);

            // メーターバーを横断するティックライン (半透明白)
            painter.setPen(QPen(QColor(255, 255, 255, 65), 1));
            painter.drawLine(meterX, tickY, meterX + meterW, tickY);

            if (mark.showLabel) {
                const QString label = (mark.db == 0.0f)
                    ? QStringLiteral("0")
                    : QString::number(static_cast<int>(mark.db));
                painter.setPen(QColor(120, 140, 158));
                painter.drawText(QRect(meterX - 22, tickY - 4, 20, 9),
                                 Qt::AlignRight | Qt::AlignVCenter, label);
            }
        }
    }

    // 5. Gain Reduction Meter (Orange bar, top-down)
    float gr = bus_->getGainReduction(); // 0.0 ~ 1.0 (1.0 = no reduction)
    if (gr < 0.99f) {
        int grX = meterX - 8;
        int grFillH = static_cast<int>((1.0f - gr) * meterH);
        painter.fillRect(grX, meterY, 4, grFillH, QColor(255, 128, 0));
    }
}

// ============================================================================
// AudioMixerWidget
// ============================================================================

AudioMixerWidget::AudioMixerWidget(
    ArtifactCore::AudioMixer* mixer, QWidget* parent,
    ArtifactCore::ArtifactFunction<void(const QJsonObject&, const QJsonObject&)> onRoutingChanged)
    : QWidget(parent), mixer_(mixer), onRoutingChanged_(std::move(onRoutingChanged)) {
    setAccessibleName(QStringLiteral("Audio Mixer"));
    setAccessibleDescription(
        QStringLiteral("Adjust audio bus levels, mute state, and effects."));
    
    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->setAlignment(Qt::AlignLeft);

    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    QPalette mixerPalette = palette();
    mixerPalette.setColor(QPalette::Window, QColor(15, 16, 18));
    setPalette(mixerPalette);

    graphLatencyLabel_ = new QLabel(QStringLiteral("PDC: 0 smp\nTail: 0 smp"), this);
    graphLatencyLabel_->setAlignment(Qt::AlignCenter);
    graphLatencyLabel_->setAccessibleName(QStringLiteral("Audio graph latency"));
    graphLatencyLabel_->setAccessibleDescription(
        QStringLiteral("Current primary audio graph latency and effect tail in samples"));
    QPalette latencyPalette = graphLatencyLabel_->palette();
    latencyPalette.setColor(QPalette::WindowText, QColor(170, 190, 205));
    graphLatencyLabel_->setPalette(latencyPalette);
    layout->addWidget(graphLatencyLabel_);

    // メーター定期更新タイマー（表示中のみ稼働）
    meterTimer_ = new QTimer(this);
    connect(meterTimer_, &QTimer::timeout, this, &AudioMixerWidget::updateAllMeters);
    meterTimer_->start(33); // 30fps

    refreshBuses();
}

AudioMixerWidget::~AudioMixerWidget() = default;

void AudioMixerWidget::refreshBuses() {
    if (addBusButton_) {
        layout()->removeWidget(addBusButton_);
        addBusButton_->deleteLater();
        addBusButton_ = nullptr;
    }
    for (auto* strip : strips_) {
        layout()->removeWidget(strip);
        strip->deleteLater();
    }
    strips_.clear();

    auto* addButton = new ActionButton(this);
    addBusButton_ = addButton;
    addButton->setText(QStringLiteral("+ Bus"));
    addButton->setFixedWidth(72);
    addButton->setAccessibleName(QStringLiteral("Add audio bus"));
    addButton->invoked = [this]() {
        if (!mixer_) return;
        bool accepted = false;
        const QString name = QInputDialog::getText(
            this, QStringLiteral("Add audio bus"), QStringLiteral("Name"),
            QLineEdit::Normal, QStringLiteral("Bus"), &accepted).trimmed();
        if (!accepted || name.isEmpty() || mixer_->findBusByName(name)) {
            return;
        }
        const QStringList kinds{QStringLiteral("Group"), QStringLiteral("Return"),
                                QStringLiteral("VCA")};
        const QString selectedKind = QInputDialog::getItem(
            this, QStringLiteral("Add audio bus"), QStringLiteral("Type"),
            kinds, 0, false, &accepted);
        if (!accepted) return;
        const auto kind = selectedKind == QStringLiteral("Return")
            ? ArtifactCore::AudioBusKind::Return
            : selectedKind == QStringLiteral("VCA")
                ? ArtifactCore::AudioBusKind::Vca
                : ArtifactCore::AudioBusKind::Group;
        const QJsonObject before = mixer_->serialize();
        if (mixer_->createBus(
                ArtifactCore::String(name.toUtf8().constData()), kind)) {
            if (onRoutingChanged_) {
                onRoutingChanged_(before, mixer_->serialize());
            }
            refreshBuses();
        }
    };
    layout()->addWidget(addButton);

    if (!mixer_) {
        addButton->setEnabled(false);
        return;
    }

    auto allBuses = mixer_->getAllBuses();
    bool hasMaster = false;

    for (const auto& bus : allBuses) {
        if (!bus) continue;
        bool isMaster = (bus == mixer_->getMasterBus());
        if (isMaster && hasMaster) continue;
        hasMaster = hasMaster || isMaster;

        auto* strip = new AudioChannelStripWidget(
            bus, mixer_, [this]() { refreshBuses(); }, this,
            [this](const QJsonObject& before, const QJsonObject& after) {
                if (onRoutingChanged_) onRoutingChanged_(before, after);
            });
        strip->setFixedWidth(isMaster ? 120 : 80);
        layout()->addWidget(strip);
        strips_.push_back(strip);
    }
}

void AudioMixerWidget::updateAllMeters() {
    clapPluginHost().dispatchMainThreadCallbacks();
    for (auto* strip : strips_) {
        strip->updateMeters();
    }
    if (graphLatencyLabel_ && mixer_) {
        graphLatencyLabel_->setText(
            QStringLiteral("PDC: %1 smp\nTail: %2 smp")
                .arg(mixer_->graphLatencySamples())
                .arg(mixer_->graphTailSamples()));
    }
}

void AudioMixerWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (meterTimer_ && !meterTimer_->isActive()) {
        meterTimer_->start(33);
    }
}

void AudioMixerWidget::hideEvent(QHideEvent* event)
{
    if (meterTimer_) {
        meterTimer_->stop();
    }
    QWidget::hideEvent(event);
}

} // namespace Artifact
