module;
#include <array>
#include <utility>
#include <QWidget>
#include <QMenu>
#include <QAction>
#include <QKeySequence>
#include <QActionGroup>
#include <QPointer>
#include <QApplication>
#include <QGuiApplication>
#include <QDir>
#include <QList>
#include <QDockWidget>
#include <QColor>
#include <QDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QImage>
#include <QQuaternion>
#include <QStandardPaths>
#include <QVariantList>
#include <QVariantMap>
#include <QStringList>


#include <wobjectimpl.h>

#include <QMessageBox>
#include <QSignalBlocker>
#include <QSettings>
#include <QCheckBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <algorithm>
#include <functional>
#include <cmath>
#include <optional>
#include <vector>

#include "../../../include/Widgets/ArtifactMenuBarOpaqueAccess.hpp"
module Artifact.Menu.View;
import Translation.Manager;

import Artifact.Core.SmartGuidesManager;
import Artifact.Service.Project;
import Artifact.Service.Playback;
import Artifact.Application.Manager;
import Artifact.Layers.Selection.Manager;
import Artifact.Layer.Abstract;
import Artifact.MainWindow;
import Artifact.Widgets.CompositionEditor;
import Artifact.Widgets.CompositionRenderController;
import Artifact.Widgets.TransformGizmo;
import Artifact.Widgets.Dialog.FloatColorPickerHooks;
import FloatColorPickerDialog;
import Color.Float;
import Application.AppSettings;
import Artifact.Grid.System;
import Core.FastSettingsStore;
import Artifact.Workspace.Manager;
import Artifact.Workspace.Modes;
import Artifact.Widgets.ColorPaletteWidget;
import Artifact.Widgets.ColorSciencePanel;
import Artifact.Widgets.EffectPalette;
import Artifact.Widgets.SecondaryPreviewWindow;
import Artifact.Widgets.DetachedTaskTray;
import Widgets.AssetBrowser;
import Widgets.ToolBar;
import Artifact.Widgets.ReactiveEventEditorWindow;
import Utils.Path;
import Event.Bus;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;
import Artifact.Event.Workspace.Types;
import Image.ImageF32x4_RGBA;
import UI.ShortcutBindings;
import Frame.Position;
import Utils.Id;
import Frame.Range;
import ImageProcessing.ProceduralTexture;
import Container.Debug;
import Artifact.Composition.Abstract;
import Artifact.Composition.InitParams;

namespace Artifact {
 using namespace ArtifactCore;
 namespace {
  ArtifactMainWindow* asArtifactMainWindow(QWidget* window)
  {
   return dynamic_cast<ArtifactMainWindow*>(window);
  }

 QWidget* findWidgetByClassHint(const QString& classHint)
  {
   const auto widgets = QApplication::allWidgets();
   for (QWidget* w : widgets) {
    if (!w) continue;
    const QString className = QString::fromLatin1(w->metaObject()->className());
    if (className.contains(classHint, Qt::CaseInsensitive)) {
     return w;
    }
  }
  return nullptr;
  }

  class ViewportClippingCheckBox final : public QCheckBox {
  public:
   using ChangeHandler = std::function<void(bool)>;
   explicit ViewportClippingCheckBox(QWidget* parent) : QCheckBox(parent) {}
   ChangeHandler onChange;

  protected:
   void nextCheckState() override {
    QCheckBox::nextCheckState();
    if (onChange) onChange(isChecked());
   }
  };

  class ViewportPreferenceSlider final : public QSlider {
  public:
   using ChangeHandler = std::function<void(int)>;
   explicit ViewportPreferenceSlider(QWidget* parent)
       : QSlider(Qt::Horizontal, parent) {}
   ChangeHandler onChange;
   void setValueFromModel(int value) {
    synchronizing_ = true;
    setValue(value);
    synchronizing_ = false;
   }

  protected:
   void sliderChange(SliderChange change) override {
    QSlider::sliderChange(change);
    if (change == SliderValueChange && !synchronizing_ && onChange)
     onChange(value());
   }

  private:
   bool synchronizing_ = false;
  };

  class ViewportCallbackButton final : public QPushButton {
  public:
   using ActivateHandler = std::function<void()>;
   explicit ViewportCallbackButton(QWidget* parent) : QPushButton(parent) {}
   ActivateHandler onActivate;

  protected:
   void mouseReleaseEvent(QMouseEvent* event) override {
    const bool activate = event->button() == Qt::LeftButton && isDown() &&
        rect().contains(event->position().toPoint());
    QPushButton::mouseReleaseEvent(event);
    if (activate && onActivate) onActivate();
   }
   void keyReleaseEvent(QKeyEvent* event) override {
    const int key = event->key();
    const bool activate = isDown() &&
        (key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter);
    QPushButton::keyReleaseEvent(event);
    if (activate && onActivate) onActivate();
   }
  };

  class ViewportSnapPriorityButton final : public QPushButton {
  public:
   using ActivateHandler = std::function<void()>;
   explicit ViewportSnapPriorityButton(QWidget* parent) : QPushButton(parent) {}
   ActivateHandler onActivate;

  protected:
   void mouseReleaseEvent(QMouseEvent* event) override {
    const bool activate = event->button() == Qt::LeftButton && isDown() &&
        rect().contains(event->position().toPoint());
    QPushButton::mouseReleaseEvent(event);
    if (activate && onActivate) onActivate();
   }
   void keyReleaseEvent(QKeyEvent* event) override {
    const int key = event->key();
    const bool activate = isDown() &&
        (key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter);
    QPushButton::keyReleaseEvent(event);
    if (activate && onActivate) onActivate();
   }
  };

  class ViewportSnapSensitivitySlider final : public QSlider {
  public:
   using ChangeHandler = std::function<void(int)>;
   using CommitHandler = std::function<void(int)>;
   explicit ViewportSnapSensitivitySlider(QWidget* parent)
       : QSlider(Qt::Horizontal, parent) {}
   ChangeHandler onChange;
   CommitHandler onCommit;
   void setValueFromModel(int value) {
    synchronizing_ = true;
    setValue(value);
    synchronizing_ = false;
    lastCommittedValue_ = this->value();
   }

  protected:
   void sliderChange(SliderChange change) override {
    QSlider::sliderChange(change);
    if (change == SliderValueChange && !synchronizing_ && onChange)
     onChange(value());
   }
   void mouseReleaseEvent(QMouseEvent* event) override {
    QSlider::mouseReleaseEvent(event);
    commitIfChanged();
   }
   void keyReleaseEvent(QKeyEvent* event) override {
    QSlider::keyReleaseEvent(event);
    commitIfChanged();
   }
   void wheelEvent(QWheelEvent* event) override {
    const int previousValue = value();
    QSlider::wheelEvent(event);
    if (value() != previousValue) commitIfChanged();
   }

  private:
   void commitIfChanged() {
    if (value() == lastCommittedValue_) return;
    lastCommittedValue_ = value();
    if (onCommit) onCommit(lastCommittedValue_);
   }
   bool synchronizing_ = false;
   int lastCommittedValue_ = 0;
  };

  void applySnapColorButtonSwatch(QPushButton* button, const QColor& color)
  {
   if (!button || !color.isValid()) return;
   QPalette palette = button->palette();
   palette.setColor(QPalette::Button, color);
   button->setAutoFillBackground(true);
   button->setPalette(palette);
   button->setToolTip(color.name(QColor::HexArgb));
  }

  float normalizedGridPercentInterval(float value)
  {
   return std::isfinite(value) ? std::clamp(value, 0.01f, 100.0f) : 10.0f;
  }

  QDockWidget* findDockByTitle(QWidget* window, const QString& title)
  {
   if (!window) return nullptr;
   const auto docks = window->findChildren<QDockWidget*>();
   for (QDockWidget* dock : docks) {
    if (dock && dock->windowTitle() == title) {
     return dock;
    }
   }
   return nullptr;
  }

  QStringList dockTitles(QWidget* window)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    return artifactWindow->dockTitles();
   }

   QStringList titles;
   if (!window) return titles;
   const auto docks = window->findChildren<QDockWidget*>();
   for (QDockWidget* dock : docks) {
    if (!dock) continue;
    const QString title = dock->windowTitle().trimmed();
    if (!title.isEmpty() && !titles.contains(title)) {
     titles.push_back(title);
    }
   }
   return titles;
  }

  bool isDockVisible(QWidget* window, const QString& title)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    return artifactWindow->isDockVisible(title);
   }

   const auto* dock = findDockByTitle(window, title);
   return dock ? dock->isVisible() : false;
  }

  void setDockVisible(QWidget* window, const QString& title, bool visible)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    artifactWindow->setDockVisible(title, visible);
    return;
   }

   auto* dock = findDockByTitle(window, title);
   if (!dock) return;
   dock->setVisible(visible);
   if (visible) {
    dock->raise();
   }
  }

  bool isDockPinned(QWidget* window, const QString& title)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    return artifactWindow->isDockPinned(title);
   }
   return false;
  }

  void setDockPinned(QWidget* window, const QString& title, bool pinned)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    artifactWindow->setDockPinned(title, pinned);
   }
  }

  void activateDock(QWidget* window, const QString& title)
  {
   if (auto* artifactWindow = asArtifactMainWindow(window)) {
    artifactWindow->activateDock(title);
    return;
   }

   auto* dock = findDockByTitle(window, title);
   if (!dock) return;
   dock->setVisible(true);
   dock->raise();
   dock->activateWindow();
  }

  void addFloatingDock(QWidget* window, const QString& title,
                       const QString& dockId, QWidget* widget,
                       const QRect& floatingGeometry)
  {
   if (!window || !widget) return;
   auto* dock = new QDockWidget(title, window);
   dock->setObjectName(dockId);
   dock->setWidget(widget);
   dock->setFloating(true);
   dock->setGeometry(floatingGeometry);
   dock->show();
  }

  struct ViewportBookmarkEntry {
   QString name;
   double zoom = 1.0;
   double panX = 0.0;
   double panY = 0.0;
   double rotation = 0.0;
   QQuaternion orientation;
   int previewQualityPreset = static_cast<int>(::PreviewQualityPreset::Preview);
  };

  struct ViewportTemplateEntry {
   QString name;
   double zoom = 1.0;
   double panX = 0.0;
   double panY = 0.0;
   double rotation = 0.0;
   bool showGrid = true;
   bool showGuides = true;
   bool showSafeMargins = true;
   bool showReferenceOverlay = true;
   int previewQualityPreset = static_cast<int>(::PreviewQualityPreset::Preview);
  };

  struct SelectionSetEntry {
   QString name;
   QStringList layerIds;
   int frame = 0;
  };

  class ViewportBookmarkStore {
  public:
   QString storePath() const
   {
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appData).filePath(QStringLiteral("ViewportBookmarks/viewport_bookmarks.cbor"));
   }

   static QString entriesKey(const QString& compositionId)
   {
    return QStringLiteral("ViewportBookmarks/%1/Entries").arg(compositionId.trimmed());
   }

   static QVariantMap entryToVariantMap(const ViewportBookmarkEntry& entry)
   {
    QVariantMap map;
    map.insert(QStringLiteral("name"), entry.name);
    map.insert(QStringLiteral("zoom"), entry.zoom);
    map.insert(QStringLiteral("panX"), entry.panX);
    map.insert(QStringLiteral("panY"), entry.panY);
     map.insert(QStringLiteral("rotation"), entry.rotation);
     map.insert(QStringLiteral("previewQualityPreset"), entry.previewQualityPreset);
    map.insert(QStringLiteral("orientationW"), entry.orientation.scalar());
    map.insert(QStringLiteral("orientationX"), entry.orientation.x());
    map.insert(QStringLiteral("orientationY"), entry.orientation.y());
    map.insert(QStringLiteral("orientationZ"), entry.orientation.z());
    return map;
   }

   static std::optional<ViewportBookmarkEntry> entryFromVariantMap(
       const QVariantMap& map)
   {
    const QString name = map.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty()) {
     return std::nullopt;
    }

    ViewportBookmarkEntry entry;
    entry.name = name;
    entry.zoom = map.value(QStringLiteral("zoom"), 1.0).toDouble();
    entry.panX = map.value(QStringLiteral("panX"), 0.0).toDouble();
    entry.panY = map.value(QStringLiteral("panY"), 0.0).toDouble();
     entry.rotation = map.value(QStringLiteral("rotation"), 0.0).toDouble();
     entry.previewQualityPreset = map.value(
         QStringLiteral("previewQualityPreset"),
         static_cast<int>(::PreviewQualityPreset::Preview)).toInt();
    entry.orientation = QQuaternion(
        static_cast<float>(map.value(QStringLiteral("orientationW"), 1.0).toDouble()),
        static_cast<float>(map.value(QStringLiteral("orientationX"), 0.0).toDouble()),
        static_cast<float>(map.value(QStringLiteral("orientationY"), 0.0).toDouble()),
        static_cast<float>(map.value(QStringLiteral("orientationZ"), 0.0).toDouble()));
    return entry;
   }

   QStringList bookmarkNames(const QString& compositionId) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return {};
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    QStringList names;
    names.reserve(list.size());
   for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry) {
     names.push_back(entry->name);
     }
    }
    names.removeDuplicates();
    std::sort(names.begin(), names.end(),
              [](const QString& lhs, const QString& rhs) {
               const int cmp = lhs.compare(rhs, Qt::CaseInsensitive);
               if (cmp != 0) {
                return cmp < 0;
               }
               return lhs < rhs;
              });
    return names;
   }

   std::optional<ViewportBookmarkEntry> bookmark(const QString& compositionId,
                                                 const QString& bookmarkName) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return std::nullopt;
    }
    const QString wanted = bookmarkName.trimmed();
    if (wanted.isEmpty()) {
     return std::nullopt;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry && entry->name.compare(wanted, Qt::CaseInsensitive) == 0) {
      return entry;
     }
    }
    return std::nullopt;
   }

   bool saveBookmark(const QString& compositionId, const ViewportBookmarkEntry& entry) const
   {
    const QString compId = compositionId.trimmed();
    if (compId.isEmpty() || entry.name.trimmed().isEmpty()) {
     return false;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QString key = entriesKey(compId);
    QVariantList list = store.value(key, QVariantList()).toList();

    bool replaced = false;
    for (QVariant& item : list) {
     QVariantMap map = item.toMap();
     const QString existingName = map.value(QStringLiteral("name")).toString().trimmed();
     if (existingName.compare(entry.name, Qt::CaseInsensitive) == 0) {
      map = entryToVariantMap(entry);
      item = map;
      replaced = true;
      break;
     }
    }

    if (!replaced) {
     list.push_back(entryToVariantMap(entry));
    }

    store.setValue(key, list);
    return store.sync();
   }

   bool deleteBookmark(const QString& compositionId, const QString& bookmarkName) const
   {
    const QString compId = compositionId.trimmed();
    const QString wanted = bookmarkName.trimmed();
    if (compId.isEmpty() || wanted.isEmpty()) {
     return false;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QString key = entriesKey(compId);
    QVariantList list = store.value(key, QVariantList()).toList();
    bool removed = false;
    for (int i = list.size() - 1; i >= 0; --i) {
     const QVariantMap map = list[i].toMap();
     const QString existingName = map.value(QStringLiteral("name")).toString().trimmed();
     if (existingName.compare(wanted, Qt::CaseInsensitive) == 0) {
      list.removeAt(i);
      removed = true;
     }
    }
    if (!removed) {
     return false;
    }

    store.setValue(key, list);
    return store.sync();
   }
  };

  class ViewportTemplateStore {
  public:
   QString storePath() const
   {
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appData).filePath(QStringLiteral("ViewportTemplates/view_templates.cbor"));
   }

   static QString entriesKey(const QString& compositionId)
   {
    return QStringLiteral("ViewportTemplates/%1/Entries").arg(compositionId.trimmed());
   }

   static QVariantMap entryToVariantMap(const ViewportTemplateEntry& entry)
   {
    QVariantMap map;
    map.insert(QStringLiteral("name"), entry.name);
    map.insert(QStringLiteral("zoom"), entry.zoom);
    map.insert(QStringLiteral("panX"), entry.panX);
    map.insert(QStringLiteral("panY"), entry.panY);
    map.insert(QStringLiteral("rotation"), entry.rotation);
    map.insert(QStringLiteral("showGrid"), entry.showGrid);
    map.insert(QStringLiteral("showGuides"), entry.showGuides);
    map.insert(QStringLiteral("showSafeMargins"), entry.showSafeMargins);
    map.insert(QStringLiteral("showReferenceOverlay"), entry.showReferenceOverlay);
    map.insert(QStringLiteral("previewQualityPreset"), entry.previewQualityPreset);
    return map;
   }

   static std::optional<ViewportTemplateEntry> entryFromVariantMap(
       const QVariantMap& map)
   {
    const QString name = map.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty()) {
     return std::nullopt;
    }

    ViewportTemplateEntry entry;
    entry.name = name;
    entry.zoom = map.value(QStringLiteral("zoom"), 1.0).toDouble();
    entry.panX = map.value(QStringLiteral("panX"), 0.0).toDouble();
    entry.panY = map.value(QStringLiteral("panY"), 0.0).toDouble();
    entry.rotation = map.value(QStringLiteral("rotation"), 0.0).toDouble();
    entry.showGrid = map.value(QStringLiteral("showGrid"), true).toBool();
    entry.showGuides = map.value(QStringLiteral("showGuides"), true).toBool();
    entry.showSafeMargins = map.value(QStringLiteral("showSafeMargins"), true).toBool();
    entry.showReferenceOverlay = map.value(QStringLiteral("showReferenceOverlay"), true).toBool();
    entry.previewQualityPreset =
        map.value(QStringLiteral("previewQualityPreset"), 0).toInt();
    return entry;
   }

   QStringList templateNames(const QString& compositionId) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return {};
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    QStringList names;
    names.reserve(list.size());
    for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry) {
      names.push_back(entry->name);
     }
    }
    names.removeDuplicates();
    std::sort(names.begin(), names.end(),
              [](const QString& lhs, const QString& rhs) {
               const int cmp = lhs.compare(rhs, Qt::CaseInsensitive);
               if (cmp != 0) {
                return cmp < 0;
               }
               return lhs < rhs;
              });
    return names;
   }

   std::optional<ViewportTemplateEntry> templateEntry(const QString& compositionId,
                                                      const QString& templateName) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return std::nullopt;
    }
    const QString wanted = templateName.trimmed();
    if (wanted.isEmpty()) {
     return std::nullopt;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry && entry->name.compare(wanted, Qt::CaseInsensitive) == 0) {
      return entry;
     }
    }
    return std::nullopt;
   }

   bool saveTemplate(const QString& compositionId, const ViewportTemplateEntry& entry) const
   {
    const QString compId = compositionId.trimmed();
    if (compId.isEmpty() || entry.name.trimmed().isEmpty()) {
     return false;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QString key = entriesKey(compId);
    QVariantList list = store.value(key, QVariantList()).toList();

    bool replaced = false;
    for (QVariant& item : list) {
     QVariantMap map = item.toMap();
     const QString existingName = map.value(QStringLiteral("name")).toString().trimmed();
     if (existingName.compare(entry.name, Qt::CaseInsensitive) == 0) {
      map = entryToVariantMap(entry);
      item = map;
      replaced = true;
      break;
     }
    }

    if (!replaced) {
     list.push_back(entryToVariantMap(entry));
    }

    store.setValue(key, list);
    return store.sync();
   }

   bool deleteTemplate(const QString& compositionId, const QString& templateName) const
   {
    const QString compId = compositionId.trimmed();
    const QString wanted = templateName.trimmed();
    if (compId.isEmpty() || wanted.isEmpty()) {
     return false;
    }

    ArtifactCore::FastSettingsStore store(storePath());
    const QString key = entriesKey(compId);
    QVariantList list = store.value(key, QVariantList()).toList();
    bool removed = false;
    for (int i = list.size() - 1; i >= 0; --i) {
     const QVariantMap map = list[i].toMap();
     const QString existingName = map.value(QStringLiteral("name")).toString().trimmed();
     if (existingName.compare(wanted, Qt::CaseInsensitive) == 0) {
      list.removeAt(i);
      removed = true;
     }
    }
    if (!removed) {
     return false;
    }

    store.setValue(key, list);
    return store.sync();
   }
  };

  class SelectionSetStore {
  public:
   QString storePath() const
   {
    const QString appData =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appData).filePath(QStringLiteral("SelectionSets/selection_sets.cbor"));
   }

   static QString entriesKey(const QString& compositionId)
   {
    return QStringLiteral("SelectionSets/%1/Entries").arg(compositionId.trimmed());
   }

   static QVariantMap entryToVariantMap(const SelectionSetEntry& entry)
   {
    QVariantMap map;
    map.insert(QStringLiteral("name"), entry.name);
    map.insert(QStringLiteral("layerIds"), entry.layerIds);
    map.insert(QStringLiteral("frame"), entry.frame);
    return map;
   }

   static std::optional<SelectionSetEntry> entryFromVariantMap(const QVariantMap& map)
   {
    const QString name = map.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty()) {
     return std::nullopt;
    }
    SelectionSetEntry entry;
    entry.name = name;
    entry.layerIds = map.value(QStringLiteral("layerIds")).toStringList();
    entry.frame = map.value(QStringLiteral("frame"), 0).toInt();
    return entry;
   }

   QStringList selectionSetNames(const QString& compositionId) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return {};
    }
    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    QStringList names;
    for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry) {
      names.push_back(entry->name);
     }
    }
    names.removeDuplicates();
    return names;
   }

   std::optional<SelectionSetEntry> selectionSet(const QString& compositionId,
                                                 const QString& selectionSetName) const
   {
    if (compositionId.trimmed().isEmpty()) {
     return std::nullopt;
    }
    const QString wanted = selectionSetName.trimmed();
    if (wanted.isEmpty()) {
     return std::nullopt;
    }
    ArtifactCore::FastSettingsStore store(storePath());
    const QVariantList list = store.value(entriesKey(compositionId), QVariantList()).toList();
    for (const QVariant& item : list) {
     const auto entry = entryFromVariantMap(item.toMap());
     if (entry && entry->name.compare(wanted, Qt::CaseInsensitive) == 0) {
      return entry;
     }
    }
    return std::nullopt;
   }

   bool saveSelectionSet(const QString& compositionId, const SelectionSetEntry& entry) const
   {
    const QString compId = compositionId.trimmed();
    if (compId.isEmpty() || entry.name.trimmed().isEmpty()) {
     return false;
    }
    ArtifactCore::FastSettingsStore store(storePath());
    const QString key = entriesKey(compId);
    QVariantList list = store.value(key, QVariantList()).toList();
    bool replaced = false;
    for (QVariant& item : list) {
     QVariantMap map = item.toMap();
     const QString existingName = map.value(QStringLiteral("name")).toString().trimmed();
     if (existingName.compare(entry.name, Qt::CaseInsensitive) == 0) {
      item = entryToVariantMap(entry);
      replaced = true;
      break;
     }
    }
    if (!replaced) {
     list.push_back(entryToVariantMap(entry));
    }
    store.setValue(key, list);
    return store.sync();
   }
  };

  std::optional<SelectionSetEntry> currentSelectionSetState()
  {
   auto* app = ArtifactApplicationManager::instance();
   auto* selection = app ? app->layerSelectionManager() : nullptr;
   auto* playback = ArtifactPlaybackService::instance();
   if (!selection) {
    return std::nullopt;
   }
   const auto layers = selection->selectedLayers();
   if (layers.isEmpty()) {
    return std::nullopt;
   }
   SelectionSetEntry entry;
   for (const auto& layer : layers) {
    if (layer) {
     entry.layerIds.push_back(layer->id().toString());
    }
   }
   entry.frame = playback ? playback->currentFrame().framePosition() : 0;
   return entry;
  }

  std::optional<ViewportBookmarkEntry> currentViewportBookmarkState(
      ArtifactCompositionEditor* editor)
  {
   if (!editor) {
    return std::nullopt;
   }

   auto* controller = editor->renderController();
   if (!controller) {
    return std::nullopt;
   }

   auto* renderer = controller->renderer();
   if (!renderer) {
    return std::nullopt;
   }

   float panX = 0.0f;
   float panY = 0.0f;
   renderer->getPan(panX, panY);

   ViewportBookmarkEntry entry;
   entry.zoom = std::max(0.001, static_cast<double>(renderer->getZoom()));
   entry.panX = static_cast<double>(panX);
   entry.panY = static_cast<double>(panY);
    entry.rotation = static_cast<double>(renderer->getRotation());
    entry.orientation = controller->viewportOrientationQuaternion();
    if (auto* svc = ArtifactProjectService::instance()) {
     entry.previewQualityPreset = static_cast<int>(svc->previewQualityPreset());
    }
    return entry;
  }

  std::optional<ViewportTemplateEntry> currentViewportTemplateState(
      ArtifactCompositionEditor* editor)
  {
   if (!editor) {
    return std::nullopt;
   }

   auto* controller = editor->renderController();
   if (!controller) {
    return std::nullopt;
   }

   auto* renderer = controller->renderer();
   if (!renderer) {
    return std::nullopt;
   }

   float panX = 0.0f;
   float panY = 0.0f;
   renderer->getPan(panX, panY);

   ViewportTemplateEntry entry;
   entry.zoom = std::max(0.001, static_cast<double>(renderer->getZoom()));
   entry.panX = static_cast<double>(panX);
   entry.panY = static_cast<double>(panY);
   entry.rotation = static_cast<double>(renderer->getRotation());
   entry.showGrid = controller->isShowGrid();
   entry.showGuides = controller->isShowGuides();
   entry.showSafeMargins = controller->isShowSafeMargins();
   entry.showReferenceOverlay = controller->isShowReferenceOverlay();
   if (auto* svc = ArtifactProjectService::instance()) {
    entry.previewQualityPreset = static_cast<int>(svc->previewQualityPreset());
   }
   return entry;
  }

  ArtifactCompositionPtr currentViewportComposition(ArtifactCompositionEditor* editor)
  {
   if (editor) {
    if (auto* controller = editor->renderController()) {
     if (auto comp = controller->composition()) {
      return comp;
     }
    }
   }

   auto* service = ArtifactProjectService::instance();
   return service ? service->currentComposition().lock() : ArtifactCompositionPtr{};
  }

  bool applyViewportBookmarkState(ArtifactCompositionEditor* editor,
                                  const ViewportBookmarkEntry& entry)
  {
   if (!editor) {
    return false;
   }

   auto* controller = editor->renderController();
   if (!controller) {
    return false;
   }

   auto* renderer = controller->renderer();
   if (!renderer) {
    return false;
   }

   renderer->setZoom(static_cast<float>(std::max(0.001, entry.zoom)));
   renderer->setPan(static_cast<float>(entry.panX), static_cast<float>(entry.panY));
   renderer->setRotation(static_cast<float>(entry.rotation));
    controller->setViewportOrientationQuaternion(entry.orientation);
    editor->syncViewCubeOrientation();
    if (auto* svc = ArtifactProjectService::instance()) {
     const auto preset = static_cast<::PreviewQualityPreset>(
         std::clamp(entry.previewQualityPreset,
                    static_cast<int>(::PreviewQualityPreset::Draft),
                    static_cast<int>(::PreviewQualityPreset::Final)));
     svc->setPreviewQualityPreset(preset);
    }
    controller->markRenderDirty();
   return true;
  }

  bool applyViewportTemplateState(ArtifactCompositionEditor* editor,
                                  const ViewportTemplateEntry& entry)
  {
   if (!editor) {
    return false;
   }

   auto* controller = editor->renderController();
   if (!controller) {
    return false;
   }

   auto* renderer = controller->renderer();
   if (!renderer) {
    return false;
   }

   renderer->setZoom(static_cast<float>(std::max(0.001, entry.zoom)));
   renderer->setPan(static_cast<float>(entry.panX), static_cast<float>(entry.panY));
   renderer->setRotation(static_cast<float>(entry.rotation));
   controller->setShowGrid(entry.showGrid);
   controller->setShowGuides(entry.showGuides);
   controller->setShowSafeMargins(entry.showSafeMargins);
   controller->setShowReferenceOverlay(entry.showReferenceOverlay);
   if (auto* svc = ArtifactProjectService::instance()) {
    svc->setPreviewQualityPreset(static_cast<::PreviewQualityPreset>(
        std::clamp(entry.previewQualityPreset, 0, 2)));
   }
   controller->markRenderDirty();
   return true;
  }

  ArtifactCompositionEditor* activeCompositionEditor(QWidget* root)
  {
   const auto pickBest = [](const auto& widgets) -> ArtifactCompositionEditor* {
    for (auto* editor : widgets) {
     if (editor && editor->hasFocus()) {
      return editor;
     }
    }
    for (auto* editor : widgets) {
     if (editor && editor->isVisible()) {
      return editor;
     }
    }
    return widgets.isEmpty() ? nullptr : widgets.front();
   };

   if (root) {
    const auto editors = root->findChildren<ArtifactCompositionEditor*>();
    if (auto* editor = pickBest(editors)) {
     return editor;
    }
   }

   const auto allWidgets = QApplication::allWidgets();
   QList<ArtifactCompositionEditor*> editors;
   editors.reserve(allWidgets.size());
   for (QWidget* widget : allWidgets) {
    if (auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget)) {
     editors.push_back(editor);
    }
   }
   return pickBest(editors);
  }
 }

  class ArtifactViewMenu::Impl {
  public:
  Impl(ArtifactViewMenu* menu);
  ~Impl();

   ArtifactViewMenu* menu_ = nullptr;
   QAction* zoomInAction = nullptr;
   QAction* zoomOutAction = nullptr;
   QAction* defaultZoomAction = nullptr;
   QAction* fitToScreenAction = nullptr;
   QMenu* viewportBookmarkMenu = nullptr;
   QAction* saveViewportBookmarkAction = nullptr;
   QAction* deleteViewportBookmarkAction = nullptr;
   QMenu* viewportTemplateMenu = nullptr;
   QAction* saveViewportTemplateAction = nullptr;
   QAction* deleteViewportTemplateAction = nullptr;
   QMenu* compareMenu = nullptr;
   QActionGroup* compareGroup = nullptr;
   QAction* compareSurfaceAction = nullptr;
   QAction* compareOffAction = nullptr;
   QAction* compareAAction = nullptr;
   QAction* compareBAction = nullptr;
   QAction* compareDiffAction = nullptr;
   QAction* compareReferenceAction = nullptr;
   QAction* xRayAction = nullptr;
   QAction* isolationAction = nullptr;
   QMenu* selectionSetMenu = nullptr;
   QAction* saveSelectionSetAction = nullptr;
   
   QMenu* resolutionMenu = nullptr;
   QActionGroup* resolutionGroup = nullptr;
   QAction* resFullAction = nullptr;
   QAction* resHalfAction = nullptr;
   QAction* resThirdAction = nullptr;
   QAction* resQuarterAction = nullptr;

   QAction* showGridAction = nullptr;
   QAction* snapToGridAction = nullptr;
   QAction* showGuidesAction = nullptr;
   QAction* snapToGuidesAction = nullptr;
   QMenu* snapTargetsMenu = nullptr;
   struct SnapTargetControl {
    GuideType type = GuideType::LayerEdge;
    QPointer<ViewportClippingCheckBox> checkBox;
    QPointer<ViewportSnapPriorityButton> raisePriorityButton;
    QPointer<ViewportSnapPriorityButton> lowerPriorityButton;
    QPointer<ViewportCallbackButton> colorButton;
   };
   std::array<SnapTargetControl, 7> snapTargetControls_{};
   int snapTargetControlCount_ = 0;
   QAction* showRulersAction = nullptr;
   QAction* rulerPercentAction = nullptr;
   QActionGroup* viewportOriginGroup = nullptr;
   QAction* originTopLeftAction = nullptr;
   QAction* originCenterAction = nullptr;
   QAction* originBottomLeftAction = nullptr;
   QAction* gizmoScaleUpAction = nullptr;
   QAction* gizmoScaleDownAction = nullptr;
   QAction* showCullingStatsAction = nullptr;
   QAction* showPixelGridAction = nullptr;
   QAction* showOutsideCompositionAction = nullptr;
   QAction* showRigOverlayAction = nullptr;
   QAction* showRigWeightMapAction = nullptr;
   QAction* showOnionSkinAction = nullptr;
   QAction* showSafeMarginsAction = nullptr;
   QAction* viewportMagnifierAction = nullptr;
   QAction* viewportMagnifierFollowAction = nullptr;
   QAction* captureRigPoseAction = nullptr;
   QAction* saveRigPoseSlotAction = nullptr;
   QAction* applyRigPoseSlotAction = nullptr;
   QAction* clearRigPoseSlotsAction = nullptr;
   QAction* useDisplayColorManagementAction = nullptr;
   QMenu* gridSettingsMenu = nullptr;
   QAction* gridMajorIntervalAction = nullptr;
   QAction* gridSubdivisionsAction = nullptr;
   QAction* gridShowMajorAction = nullptr;
   QAction* gridShowMinorAction = nullptr;
   QAction* gridShowAxisAction = nullptr;
   QAction* gridShowNumbersAction = nullptr;
   QAction* gridAutoStepAction = nullptr;
   QAction* gridAutoTargetAction = nullptr;
   QAction* gridPolarAction = nullptr;
   QAction* gridIsometricAction = nullptr;

   // P1-5 display-only viewport exposure panel.
   QWidget* viewportExposurePanel_ = nullptr;
   struct ViewportLook {
     bool enabled = false;
     float gain = 0.0f;
     float gamma = 1.0f;
     float saturation = 1.0f;
   };
   QPointer<CompositionRenderController> viewportLookController_;
   ViewportLook viewportReferenceLook_;
   ViewportCallbackButton* swapViewportLookButton_ = nullptr;
   static ViewportLook captureViewportLook(const CompositionRenderController& controller)
   {
     return {controller.isViewportExposureEnabled(), controller.viewportExposureGain(),
             controller.viewportExposureGamma(), controller.viewportExposureSaturation()};
   }
   QCheckBox* viewportExposureEnabledCheckBox_ = nullptr;
   QSlider* viewportExposureGainSlider_ = nullptr;
   QLabel* viewportExposureGainValueLabel_ = nullptr;
   QSlider* viewportExposureGammaSlider_ = nullptr;
   QLabel* viewportExposureGammaValueLabel_ = nullptr;
   QSlider* viewportExposureSaturationSlider_ = nullptr;
   QLabel* viewportExposureSaturationValueLabel_ = nullptr;
   ViewportClippingCheckBox* viewportClippingWarningsCheckBox_ = nullptr;
   ViewportPreferenceSlider* viewportClippingUnderSlider_ = nullptr;
   QLabel* viewportClippingUnderValueLabel_ = nullptr;
   ViewportPreferenceSlider* viewportClippingOverSlider_ = nullptr;
   ViewportSnapSensitivitySlider* snapSensitivitySlider_ = nullptr;
   QLabel* snapSensitivityLabel_ = nullptr;
   ViewportSnapSensitivitySlider* snapHysteresisSlider_ = nullptr;
   QLabel* snapHysteresisLabel_ = nullptr;
   QLabel* viewportClippingOverValueLabel_ = nullptr;

   QMenu* qualityPresetMenu = nullptr;
   QActionGroup* qualityGroup = nullptr;
   QAction* qualityDraftAction = nullptr;
   QAction* qualityPreviewAction = nullptr;
   QAction* qualityFinalAction = nullptr;
   QAction* ramCacheAction = nullptr;
   QAction* diskCacheAction = nullptr;
   QMenu* workspaceMenu = nullptr;
   QMenu* workspacePresetMenu = nullptr;
   QActionGroup* workspaceGroup = nullptr;
   QAction* workspaceDefaultAction = nullptr;
   QAction* workspaceAnimationAction = nullptr;
   QAction* workspaceVfxAction = nullptr;
   QAction* workspaceCompositingAction = nullptr;
   QAction* workspaceAudioAction = nullptr;
   QList<QAction*> workspaceModeActions_;
   QAction* saveWorkspacePresetAction = nullptr;
   QAction* deleteWorkspacePresetAction = nullptr;
   QAction* restoreWorkspaceSessionAction = nullptr;
   QAction* resetWorkspaceLayoutAction = nullptr;
   QMenu* windowPanelsMenu = nullptr;
   QStringList cachedWorkspacePresetNames_;
   QStringList cachedDockTitles_;
   QWidget* mainWindow = nullptr;
   QPointer<ArtifactReactiveEventEditorWindow> reactiveEventEditorWindow;
     int newBrowserCount_ = 1;
     QAction* openContentsViewerAction = nullptr;
     QAction* openProjectPanelAction = nullptr;
     QAction* openColorPaletteAction = nullptr;
     QAction* openEffectPaletteAction = nullptr;
     QAction* openColorScienceAction = nullptr;
     QAction* newBrowserAction = nullptr;
     QAction* openReactiveEventEditorAction = nullptr;
   QAction* secondaryPreviewAction = nullptr;
   QPointer<ArtifactSecondaryPreviewWindow> secondaryPreviewWindow;
   QAction* detachedTaskTrayAction = nullptr;
   QPointer<ArtifactDetachedTaskTray> detachedTaskTray;
   ArtifactCore::EventBus eventBus_ = ArtifactCore::globalEventBus();
   std::vector<ArtifactCore::EventBus::Subscription> eventBusSubscriptions_;

   void refreshEnabledState();
   void refreshWorkspaceState();
   void refreshWorkspacePresetMenu();
   void refreshViewportBookmarkMenu();
   void refreshViewportTemplateMenu();
   void refreshCompareMenu();
   void refreshSelectionSetMenu();
   void buildSnapTargetsMenu(QMenu* targetMenu);
   void refreshSnapTargetControls();
   void setSnapTargetEnabled(GuideType type, bool enabled);
   void moveSnapTargetPriority(GuideType type, int direction);
   void setSnapSensitivity(int screenPixels);
   void setSnapReleaseMultiplier(int tenths);
   void editSnapGuideColor(GuideType type);
   void rebuildWindowPanelsMenu();
   void showProjectPanel();
   void showSecondaryPreview();
   void showDetachedTaskTray();
   void refreshSecondaryPreview();

   // P1-5: builds the display-only exposure submenu. Every control resolves the
   // active composition's render controller on interaction, so switching
   // compositions does not leave the panel bound to a stale controller.
   void buildViewportExposureMenu(QMenu* exposureMenu, QMenu* owner);
   CompositionRenderController* exposureController() const;
   void refreshViewportExposurePanel();
   };

  ArtifactViewMenu::Impl::Impl(ArtifactViewMenu* menu)
  {
   menu_ = menu;
   auto& shortcuts = ShortcutBindings::instance();
   zoomInAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_in"), QStringLiteral("ズームイン(&I)")));
   zoomInAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewZoomIn));
   zoomInAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_zoom_in.svg")));
   zoomInAction->setToolTip(QStringLiteral("Zoom In"));
   zoomInAction->setStatusTip(QStringLiteral("Zoom the viewport in"));
   
   zoomOutAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_out"), QStringLiteral("ズームアウト(&O)")));
   zoomOutAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewZoomOut));
   zoomOutAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_zoom_out.svg")));
   zoomOutAction->setToolTip(QStringLiteral("Zoom Out"));
   zoomOutAction->setStatusTip(QStringLiteral("Zoom the viewport out"));

   defaultZoomAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_100"), QStringLiteral("100% ズーム")));
   defaultZoomAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewDefaultZoom));
   defaultZoomAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_aspect_ratio.svg")));
   defaultZoomAction->setToolTip(QStringLiteral("Zoom to 100 Percent"));
   defaultZoomAction->setStatusTip(QStringLiteral("Reset the viewport zoom to full size"));

   fitToScreenAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.fit_to_view"), QStringLiteral("画面に合わせる(&F)")));
   fitToScreenAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewFitToScreen));
   fitToScreenAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_fit_screen.svg")));
   fitToScreenAction->setToolTip(QStringLiteral("Fit to Screen"));
   fitToScreenAction->setStatusTip(QStringLiteral("Fit the composition to the viewport"));

   // These four were constructed, given default shortcuts, added to the menu
   // and enabled, but never connected: pressing them (or their documented
   // Ctrl+= / Ctrl+- / Ctrl+/ / Shift+/ defaults) did nothing.  Reuse the same
   // event-bus command the toolbar zoom buttons publish so both surfaces drive
   // one code path instead of duplicating zoom logic here.  The editor
   // subscribes and dispatches these kinds unconditionally, so no editor
   // lookup is needed at trigger time.
   const auto publishViewCommand = [](CompositionViewCommandKind kind) {
     ArtifactCore::globalEventBus().publish(
         CompositionViewCommandRequestedEvent{kind});
   };
   QObject::connect(zoomInAction, &QAction::triggered, menu,
                    [publishViewCommand]() {
                      publishViewCommand(CompositionViewCommandKind::ZoomIn);
                    });
   QObject::connect(zoomOutAction, &QAction::triggered, menu,
                    [publishViewCommand]() {
                      publishViewCommand(CompositionViewCommandKind::ZoomOut);
                    });
   QObject::connect(defaultZoomAction, &QAction::triggered, menu,
                    [publishViewCommand]() {
                      publishViewCommand(CompositionViewCommandKind::Zoom100);
                    });
   QObject::connect(fitToScreenAction, &QAction::triggered, menu,
                    [publishViewCommand]() {
                      publishViewCommand(CompositionViewCommandKind::ZoomFit);
                    });

   viewportBookmarkMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark_accel"), QStringLiteral("Camera ブックマーク(&B)")));
   viewportBookmarkMenu->setObjectName(QStringLiteral("viewportBookmarkMenu"));
   viewportBookmarkMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
   viewportBookmarkMenu->setToolTip("Save and restore named camera / viewport states");
   viewportBookmarkMenu->setAccessibleName(QStringLiteral("Camera Bookmarks"));
   viewportBookmarkMenu->setAccessibleDescription(QStringLiteral("Save and restore named camera and viewport states"));
   viewportTemplateMenu = new QMenu("View Template(&T)");
   viewportTemplateMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_presets.svg")));
   viewportTemplateMenu->setAccessibleName(QStringLiteral("View Templates"));
   viewportTemplateMenu->setAccessibleDescription(QStringLiteral("Save and apply named view settings"));
   compareMenu = new QMenu("Compare(&C)");
   compareMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_contents_viewer.svg")));
   compareMenu->setAccessibleName(QStringLiteral("Compare Views"));
   compareMenu->setAccessibleDescription(QStringLiteral("Compare two render surfaces side by side"));
   compareGroup = new QActionGroup(menu);
   compareGroup->setExclusive(true);
   selectionSetMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set"), QStringLiteral("Selection セット(&S)")));
   selectionSetMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
   selectionSetMenu->setAccessibleName(QStringLiteral("Selection Sets"));
   selectionSetMenu->setAccessibleDescription(QStringLiteral("Save and restore named layer selections"));

   resolutionMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.resolution_label"), QStringLiteral("解像度(&R)")));
   resolutionMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_resolution_full.svg")));
   resolutionMenu->setAccessibleName(QStringLiteral("Preview Resolution"));
   resolutionMenu->setAccessibleDescription(QStringLiteral("Choose the viewport preview resolution"));
   resolutionGroup = new QActionGroup(menu);
   resolutionGroup->setExclusive(true);
   resFullAction = resolutionMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.resolution.full"), QStringLiteral("フル画質")));
   resFullAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_resolution_full.svg")));
   resFullAction->setToolTip(QStringLiteral("Full Preview Quality"));
   resFullAction->setStatusTip(QStringLiteral("Render the preview at full resolution"));
   resHalfAction = resolutionMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.resolution.half"), QStringLiteral("1/2画質")));
   resHalfAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_resolution_half.svg")));
   resHalfAction->setToolTip(QStringLiteral("Half Preview Quality"));
   resHalfAction->setStatusTip(QStringLiteral("Render the preview at half resolution"));
   resThirdAction = resolutionMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.resolution.third"), QStringLiteral("1/3画質")));
   resThirdAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_resolution_third.svg")));
   resThirdAction->setToolTip(QStringLiteral("Third Preview Quality"));
   resThirdAction->setStatusTip(QStringLiteral("Render the preview at third resolution"));
   resQuarterAction = resolutionMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.resolution.quarter"), QStringLiteral("1/4画質")));
   resQuarterAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_resolution_quarter.svg")));
   resQuarterAction->setToolTip(QStringLiteral("Quarter Preview Quality"));
   resQuarterAction->setStatusTip(QStringLiteral("Render the preview at quarter resolution"));
   resFullAction->setCheckable(true);
   resFullAction->setChecked(true);
   resHalfAction->setCheckable(true);
   resThirdAction->setCheckable(true);
   resQuarterAction->setCheckable(true);
   resolutionGroup->addAction(resFullAction);
   resolutionGroup->addAction(resHalfAction);
   resolutionGroup->addAction(resThirdAction);
   resolutionGroup->addAction(resQuarterAction);

   showGridAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_grid"), QStringLiteral("グリッドを表示(&G)")));
   showGridAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewShowGrid));
   showGridAction->setCheckable(true);
   showGridAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_grid_on.svg")));
   showGridAction->setToolTip(QStringLiteral("Show Grid"));
   showGridAction->setStatusTip(QStringLiteral("Toggle the viewport grid overlay"));

   snapToGridAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.snap_to_grid"), QStringLiteral("グリッドにスナップ(&S)")));
   snapToGridAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewSnapToGrid));
   snapToGridAction->setCheckable(true);
   snapToGridAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_grid_on.svg")));
   snapToGridAction->setToolTip(QStringLiteral("Snap to Grid"));
   snapToGridAction->setStatusTip(QStringLiteral("Snap dragged items to the grid"));

   showGuidesAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_guides"), QStringLiteral("ガイドを表示")));
   showGuidesAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewShowGuides));
   showGuidesAction->setCheckable(true);
   showGuidesAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_straighten.svg")));
   showGuidesAction->setToolTip(QStringLiteral("Show Guides"));
   showGuidesAction->setStatusTip(QStringLiteral("Toggle the guide overlays"));

   snapToGuidesAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.snap_to_composition"), QStringLiteral("コンポジション／ガイドにスナップ")));
   snapToGuidesAction->setToolTip(TranslationManager::instance().tr(QStringLiteral("menu.view.snap_tooltip"), QStringLiteral("正面ビューでコンポジションとレイヤーの端・中心に吸着。Altで一時解除")));
   snapToGuidesAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewSnapToGuides));
   snapToGuidesAction->setCheckable(true);
   snapToGuidesAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_linear_scale.svg")));
   snapToGuidesAction->setToolTip(QStringLiteral("Snap to Composition and Guides"));
   snapToGuidesAction->setStatusTip(QStringLiteral("Snap to composition and layer edges and centers"));

   showRulersAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_rulers"), QStringLiteral("定規を表示(&R)")));
   showRulersAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewShowRulers));
   showRulersAction->setCheckable(true);
   showRulersAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_straighten.svg")));
   showRulersAction->setToolTip(QStringLiteral("Show Rulers"));
   showRulersAction->setStatusTip(QStringLiteral("Toggle the viewport rulers"));
   QObject::connect(showRulersAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->setShowViewportRuler(checked);
                      QSettings settings;
                      settings.setValue(QStringLiteral("viewport/showRuler"), checked);
                    });

   rulerPercentAction = new QAction(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.ruler_percent"),
           QStringLiteral("Ruler as Percent")), menu);
   rulerPercentAction->setCheckable(true);
   rulerPercentAction->setToolTip(QStringLiteral("Ruler units: percent"));
   rulerPercentAction->setStatusTip(
       QStringLiteral("Show ruler labels as percentages of the composition"));
   QObject::connect(rulerPercentAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) return;
                      using Unit = CompositionRenderController::ViewportRulerUnit;
                      editor->renderController()->setViewportRulerUnit(
                          checked ? Unit::Percent : Unit::Pixels);
                      QSettings settings;
                      settings.setValue(QStringLiteral("viewport/rulerPercent"), checked);
                    });

   viewportOriginGroup = new QActionGroup(menu);
   viewportOriginGroup->setExclusive(true);
   const auto addOriginAction = [this](QString label, QString key, auto enumValue) {
     QAction* action = new QAction(std::move(label), menu_);
     action->setCheckable(true);
     action->setActionGroup(viewportOriginGroup);
     action->setStatusTip(QStringLiteral("Viewport ruler origin"));
     QObject::connect(action, &QAction::triggered, menu_, [this, key, enumValue](bool) {
       auto *editor = activeCompositionEditor(
           mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
       if (!editor || !editor->renderController()) return;
       editor->renderController()->setViewportOriginMode(enumValue);
       QSettings settings;
       settings.setValue(QStringLiteral("viewport/rulerOrigin"), key);
     });
     return action;
   };
   originTopLeftAction = addOriginAction(QStringLiteral("Top Left"),
       QStringLiteral("topLeft"), CompositionRenderController::ViewportOriginMode::TopLeft);
   originCenterAction = addOriginAction(QStringLiteral("Center"),
       QStringLiteral("center"), CompositionRenderController::ViewportOriginMode::Center);
   originBottomLeftAction = addOriginAction(QStringLiteral("Bottom Left"),
       QStringLiteral("bottomLeft"), CompositionRenderController::ViewportOriginMode::BottomLeft);

   gizmoScaleUpAction = new QAction(QStringLiteral("Gizmo Handle Size +"), menu);
   gizmoScaleUpAction->setToolTip(QStringLiteral("Increase gizmo display size"));
   QObject::connect(gizmoScaleUpAction, &QAction::triggered, menu, [this]() {
     auto *editor = activeCompositionEditor(
         mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
     if (!editor || !editor->renderController()) return;
     auto *controller = editor->renderController();
     controller->setGizmoScale(std::min(20.0f, controller->gizmoScale() * 1.25f));
     QSettings settings;
     settings.setValue(QStringLiteral("viewport/gizmoScale"), controller->gizmoScale());
   });
   gizmoScaleDownAction = new QAction(QStringLiteral("Gizmo Handle Size -"), menu);
   gizmoScaleDownAction->setToolTip(QStringLiteral("Decrease gizmo display size"));
   QObject::connect(gizmoScaleDownAction, &QAction::triggered, menu, [this]() {
     auto *editor = activeCompositionEditor(
         mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
     if (!editor || !editor->renderController()) return;
     auto *controller = editor->renderController();
     controller->setGizmoScale(std::max(0.05f, controller->gizmoScale() / 1.25f));
     QSettings settings;
     settings.setValue(QStringLiteral("viewport/gizmoScale"), controller->gizmoScale());
   });

   showCullingStatsAction = new QAction(
       QStringLiteral("Show 3D Culling Statistics"), menu);
   showCullingStatsAction->setCheckable(true);
   showCullingStatsAction->setStatusTip(
       QStringLiteral("Show tested / culled / drawn 3D layer counts in the viewport"));
   QObject::connect(showCullingStatsAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) return;
                      editor->renderController()->setShowViewportCullingStats(checked);
                      QSettings settings;
                      settings.setValue(QStringLiteral("viewport/showCullingStats"), checked);
                    });

   viewportMagnifierAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_magnifier"), QStringLiteral("Show Magnifier(&M)")));
   viewportMagnifierAction->setCheckable(true);
   viewportMagnifierAction->setToolTip(QStringLiteral("Viewport Magnifier"));
   viewportMagnifierAction->setStatusTip(QStringLiteral("Show an accessibility magnifier loupe in the viewport"));
   QObject::connect(viewportMagnifierAction, &QAction::toggled, menu,
                    [](bool checked) {
                      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                        settings->setAccessibilityViewportMagnifierEnabled(checked);
                      }
                    });

   viewportMagnifierFollowAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_magnifier_follow"), QStringLiteral("Magnifier Follows Cursor")));
   viewportMagnifierFollowAction->setCheckable(true);
   viewportMagnifierFollowAction->setToolTip(QStringLiteral("Magnifier Follows Cursor"));
   viewportMagnifierFollowAction->setStatusTip(QStringLiteral("Keep the accessibility magnifier next to the pointer"));
   QObject::connect(viewportMagnifierFollowAction, &QAction::toggled, menu,
                    [](bool checked) {
                      if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                        settings->setAccessibilityViewportMagnifierFollowCursor(checked);
                      }
                    });

   showPixelGridAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_pixel_grid"), QStringLiteral("ピクセルグリッドを表示")));
   showPixelGridAction->setCheckable(true);
   showPixelGridAction->setToolTip(QStringLiteral("Show Pixel Grid"));
   showPixelGridAction->setStatusTip(QStringLiteral("Toggle the pixel grid at high zoom"));
   QObject::connect(showPixelGridAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (editor && editor->renderController())
                        editor->renderController()->setShowPixelGrid(checked);
                    });

   showOutsideCompositionAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_composition_bounds"), QStringLiteral("コンポジション境界を表示")));
   showOutsideCompositionAction->setCheckable(true);
   showOutsideCompositionAction->setToolTip(QStringLiteral("Show Composition Bounds"));
   showOutsideCompositionAction->setStatusTip(QStringLiteral("Toggle the composition boundary frame"));
   QObject::connect(showOutsideCompositionAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (editor && editor->renderController())
                        editor->renderController()->setShowOutsideComposition(checked);
                    });

   showRigOverlayAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_rig_overlay"), QStringLiteral("リグオーバーレイを表示")));
   showRigOverlayAction->setStatusTip(
       QStringLiteral("Show or hide rig bones, controls and skin overlays"));
   showRigOverlayAction->setCheckable(true);
   showRigOverlayAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   showRigOverlayAction->setToolTip(QStringLiteral("Show Rig Overlay"));
   showRigOverlayAction->setStatusTip(QStringLiteral("Show or hide rig bones, controls and skin overlays"));
   QObject::connect(showRigOverlayAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->setShowRigOverlay(checked);
                    });

   showRigWeightMapAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_weight_map"), QStringLiteral("ウェイトマップを表示")));
   showRigWeightMapAction->setStatusTip(
       QStringLiteral("Show or hide the selected bone weight map"));
   showRigWeightMapAction->setCheckable(true);
   showRigWeightMapAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_grid_on.svg")));
   showRigWeightMapAction->setToolTip(QStringLiteral("Show Weight Map"));
   showRigWeightMapAction->setStatusTip(QStringLiteral("Show or hide the selected bone weight map"));
   QObject::connect(showRigWeightMapAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->setLineDebugKindVisible(
                          LineDebugKind::RigSkin, checked);
                    });

   showOnionSkinAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.onion_skin"), QStringLiteral("オニオンスキンを表示")));
   showOnionSkinAction->setStatusTip(
       QStringLiteral("Show or hide previous-frame onion skin previews"));
   showOnionSkinAction->setCheckable(true);
   showOnionSkinAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   showOnionSkinAction->setToolTip(QStringLiteral("Show Onion Skin"));
   showOnionSkinAction->setStatusTip(QStringLiteral("Show or hide previous-frame onion skin previews"));
   QObject::connect(showOnionSkinAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->setShowOnionSkin(checked);
                    });

   showSafeMarginsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_safe_margins"), QStringLiteral("セーフマージンを表示")));
   showSafeMarginsAction->setStatusTip(
       QStringLiteral("Show or hide title and action safe margins"));
   showSafeMarginsAction->setCheckable(true);
   showSafeMarginsAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_straighten.svg")));
   showSafeMarginsAction->setToolTip(QStringLiteral("Show Safe Margins"));
   showSafeMarginsAction->setStatusTip(QStringLiteral("Show or hide title and action safe margins"));
   QObject::connect(showSafeMarginsAction, &QAction::toggled, menu,
                    [this](bool checked) {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->setShowSafeMargins(checked);
                    });

   captureRigPoseAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.capture_rig_pose"), QStringLiteral("現在のRigポーズをCapture")));
   captureRigPoseAction->setStatusTip(
       QStringLiteral("Capture the current rig pose for later reuse"));
   captureRigPoseAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
   captureRigPoseAction->setToolTip(QStringLiteral("Capture Rig Pose"));
   captureRigPoseAction->setStatusTip(QStringLiteral("Capture the current rig pose for later reuse"));
   QObject::connect(captureRigPoseAction, &QAction::triggered, menu,
                    [this]() {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      if (editor->renderController()->captureRigPose()) {
                        editor->renderController()->setInfoOverlayText(
                            QStringLiteral("Rig Pose"),
                            QStringLiteral("Current pose captured"));
                      }
                    });

   saveRigPoseSlotAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_rig_pose_slot1"), QStringLiteral("現在のRigポーズをSlot 1へ保存")));
   saveRigPoseSlotAction->setStatusTip(
       QStringLiteral("Save the current rig pose in pose slot 1"));
   saveRigPoseSlotAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
   saveRigPoseSlotAction->setToolTip(QStringLiteral("Save Rig Pose to Slot 1"));
   saveRigPoseSlotAction->setStatusTip(QStringLiteral("Save the current rig pose in pose slot 1"));
   QObject::connect(saveRigPoseSlotAction, &QAction::triggered, menu,
                    [this]() {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      if (editor->renderController()->saveRigPoseSlot(1)) {
                        editor->renderController()->setInfoOverlayText(
                            QStringLiteral("Rig Pose"),
                            QStringLiteral("Current pose saved to Slot 1"));
                      }
                    });

   applyRigPoseSlotAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.apply_rig_pose_slot1"), QStringLiteral("Rig Pose Slot 1を適用 (50%)")));
   applyRigPoseSlotAction->setStatusTip(
       QStringLiteral("Blend pose slot 1 into the current rig at 50 percent"));
   applyRigPoseSlotAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
   applyRigPoseSlotAction->setToolTip(QStringLiteral("Apply Rig Pose Slot 1"));
   applyRigPoseSlotAction->setStatusTip(QStringLiteral("Blend pose slot 1 into the current rig at 50 percent"));
   QObject::connect(applyRigPoseSlotAction, &QAction::triggered, menu,
                    [this]() {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      if (editor->renderController()->applyRigPoseSlot(1, 0.5f)) {
                        editor->renderController()->setInfoOverlayText(
                            QStringLiteral("Rig Pose"),
                            QStringLiteral("Pose Slot 1 applied at 50%"));
                      }
                    });

   clearRigPoseSlotsAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.clear_rig_pose_slot"), QStringLiteral("Rig Pose Slotを消去")));
   clearRigPoseSlotsAction->setStatusTip(
       QStringLiteral("Clear all saved rig pose slots and the pose clipboard"));
   clearRigPoseSlotsAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_delete.svg")));
   clearRigPoseSlotsAction->setToolTip(QStringLiteral("Clear Rig Pose Slots"));
   clearRigPoseSlotsAction->setStatusTip(QStringLiteral("Clear all saved rig pose slots and the pose clipboard"));
   QObject::connect(clearRigPoseSlotsAction, &QAction::triggered, menu,
                    [this]() {
                      auto *editor = activeCompositionEditor(
                          mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
                      if (!editor || !editor->renderController()) {
                        return;
                      }
                      editor->renderController()->clearRigPoseSlots();
                      editor->renderController()->setInfoOverlayText(
                          QStringLiteral("Rig Pose"),
                          QStringLiteral("Pose slots cleared"));
                    });

   gridSettingsMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_settings"), QStringLiteral("グリッド設定")));
   gridSettingsMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_grid_on.svg")));
   gridSettingsMenu->setAccessibleName(QStringLiteral("Grid Settings"));
   gridSettingsMenu->setAccessibleDescription(QStringLiteral("Configure grid spacing and display"));
   gridMajorIntervalAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_major_interval"), QStringLiteral("主間隔を変更…")));
   gridMajorIntervalAction->setToolTip(QStringLiteral("Change Major Grid Interval"));
   gridMajorIntervalAction->setStatusTip(QStringLiteral("Change the major grid spacing"));
   gridSubdivisionsAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_subdivisions"), QStringLiteral("分割数を変更…")));
   gridSubdivisionsAction->setToolTip(QStringLiteral("Change Grid Subdivisions"));
   gridSubdivisionsAction->setStatusTip(QStringLiteral("Change how many parts each major cell splits into"));
   gridSettingsMenu->addSeparator();
   gridShowMajorAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_show_major"), QStringLiteral("Major グリッドを表示")));
   gridShowMajorAction->setCheckable(true);
   gridShowMajorAction->setToolTip(QStringLiteral("Show Major Grid"));
   gridShowMajorAction->setStatusTip(QStringLiteral("Toggle the major grid lines"));
   gridShowMinorAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_show_minor"), QStringLiteral("Minor グリッドを表示")));
   gridShowMinorAction->setCheckable(true);
   gridShowMinorAction->setToolTip(QStringLiteral("Show Minor Grid"));
   gridShowMinorAction->setStatusTip(QStringLiteral("Toggle the minor grid lines"));
   gridShowAxisAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.show_origin_axis"), QStringLiteral("原点軸を表示")));
   gridShowAxisAction->setCheckable(true);
   gridShowAxisAction->setToolTip(QStringLiteral("Show Origin Axis"));
   gridShowAxisAction->setStatusTip(QStringLiteral("Toggle the origin axis lines"));
   gridShowNumbersAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_show_numbers"), QStringLiteral("グリッド数値を表示")));
   gridShowNumbersAction->setCheckable(true);
   gridShowNumbersAction->setToolTip(QStringLiteral("Show Grid Numbers"));
   gridShowNumbersAction->setStatusTip(QStringLiteral("Toggle grid coordinate labels"));
   gridSettingsMenu->addSeparator();
   gridAutoStepAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_dependent_step"), QStringLiteral("ズーム連動ステップ")));
   gridAutoStepAction->setCheckable(true);
   gridAutoStepAction->setToolTip(QStringLiteral("Zoom-linked Grid Step"));
   gridAutoStepAction->setStatusTip(QStringLiteral("Scale the grid step with the zoom level"));
   gridAutoTargetAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_dependent_interval"), QStringLiteral("ズーム連動間隔を変更…")));
   gridAutoTargetAction->setToolTip(QStringLiteral("Change Zoom-linked Interval"));
   gridAutoTargetAction->setStatusTip(QStringLiteral("Change the zoom-linked grid interval"));
   gridPolarAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.polar_grid"), QStringLiteral("極座標グリッド")));
   gridPolarAction->setCheckable(true);
   gridPolarAction->setToolTip(QStringLiteral("Polar Grid"));
   gridPolarAction->setStatusTip(QStringLiteral("Use a polar coordinate grid"));
   gridIsometricAction = gridSettingsMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.isometric_grid"), QStringLiteral("アイソメトリックグリッド")));
   gridIsometricAction->setCheckable(true);
   gridIsometricAction->setToolTip(QStringLiteral("Isometric Grid"));
   gridIsometricAction->setStatusTip(QStringLiteral("Use an isometric grid"));

   QObject::connect(gridMajorIntervalAction, &QAction::triggered, menu, [this]() {
    auto *settings = ArtifactCore::ArtifactAppSettings::instance();
    if (!settings) return;
    const auto current = settings->compositionGridSettings();
    bool ok = false;
    const bool currentPercentMode = QSettings().value(
        QStringLiteral("viewport/gridIntervalPercent"), false).toBool();
    const QStringList units{
        TranslationManager::instance().tr(
            QStringLiteral("menu.view.grid_unit_pixels"), QStringLiteral("Pixels")),
        TranslationManager::instance().tr(
            QStringLiteral("menu.view.grid_unit_percent"),
            QStringLiteral("Percent of composition"))};
    const QString selectedUnit = QInputDialog::getItem(
        mainWindow ? mainWindow : menu_,
        TranslationManager::instance().tr(
            QStringLiteral("dialog.grid.major_interval"),
            QStringLiteral("Grid Major Interval")),
        TranslationManager::instance().tr(
            QStringLiteral("dialog.grid.interval_unit"),
            QStringLiteral("Grid interval unit:")),
        units, currentPercentMode ? 1 : 0, false, &ok);
    if (!ok) return;
    const bool percentMode = units.indexOf(selectedUnit) == 1;
    const float savedPercentInterval = normalizedGridPercentInterval(
        QSettings().value(
            QStringLiteral("viewport/gridMajorIntervalPercent"), 10.0)
            .toFloat());
    const double initialInterval = percentMode
        ? (currentPercentMode ? savedPercentInterval : 10.0)
        : current.majorInterval;
    const double minimumInterval = 0.01;
    const double maximumInterval = percentMode ? 100.0 : 100000.0;
    const QString intervalPrompt = percentMode
        ? TranslationManager::instance().tr(
              QStringLiteral("dialog.grid.major_interval_percent"),
              QStringLiteral("Major interval (% of composition):"))
        : TranslationManager::instance().tr(
              QStringLiteral("menu.view.grid_major_spacing"),
              QStringLiteral("Major grid spacing:"));
    const double interval = QInputDialog::getDouble(
        mainWindow ? mainWindow : menu_,
        TranslationManager::instance().tr(
            QStringLiteral("dialog.grid.major_interval"),
            QStringLiteral("Grid Major Interval")),
        intervalPrompt, initialInterval, minimumInterval, maximumInterval, 2,
        &ok);
    if (ok) {
      QSettings viewportSettings;
      viewportSettings.setValue(QStringLiteral("viewport/gridIntervalPercent"),
                                percentMode);
      if (percentMode) {
        viewportSettings.setValue(
            QStringLiteral("viewport/gridMajorIntervalPercent"), interval);
      } else {
        auto next = current;
        next.majorInterval = static_cast<float>(interval);
        settings->setCompositionGridSettings(next);
      }
      if (auto *editor = activeCompositionEditor(
              mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr))) {
        if (auto *controller = editor->renderController()) {
          controller->setGridIntervalPercentMode(percentMode);
          if (percentMode) {
            controller->setGridMajorIntervalPercent(
                static_cast<float>(interval));
          }
        }
      }
      if (gridMajorIntervalAction) {
        const QString intervalText = percentMode
            ? QStringLiteral("%1%").arg(QString::number(interval, 'f', 2))
            : QStringLiteral("%1 px").arg(QString::number(interval, 'f', 2));
        gridMajorIntervalAction->setText(
            TranslationManager::instance().tr(
                QStringLiteral("menu.view.grid_major_interval_value"),
                QStringLiteral("Change Major Interval… (%1)"))
                .arg(intervalText));
      }
    }
   });
   QObject::connect(gridSubdivisionsAction, &QAction::triggered, menu, [this]() {
    auto *settings = ArtifactCore::ArtifactAppSettings::instance();
    if (!settings) return;
    const auto current = settings->compositionGridSettings();
    bool ok = false;
    const int subdivisions = QInputDialog::getInt(
        mainWindow ? mainWindow : menu_, TranslationManager::instance().tr(QStringLiteral("dialog.grid.subdivisions"), QStringLiteral("グリッド分割数")),
        TranslationManager::instance().tr(QStringLiteral("menu.view.grid_major_divisions"), QStringLiteral("主グリッドの分割数:")), current.subdivisions, 1,
        32, 1, &ok);
    if (ok) {
      auto next = current;
      next.subdivisions = subdivisions;
      settings->setCompositionGridSettings(next);
    }
   });
   const auto updateGridFlag = [this](bool checked,
                                      bool Artifact::Grid::GridSettings::*member) {
    if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
      auto next = settings->compositionGridSettings();
      next.*member = checked;
      settings->setCompositionGridSettings(next);
    }
   };
   QObject::connect(gridShowMajorAction, &QAction::toggled, menu,
                    [updateGridFlag](bool checked) {
                      updateGridFlag(checked, &Artifact::Grid::GridSettings::showMajor);
                    });
   QObject::connect(gridShowMinorAction, &QAction::toggled, menu,
                    [updateGridFlag](bool checked) {
                      updateGridFlag(checked, &Artifact::Grid::GridSettings::showMinor);
                    });
   QObject::connect(gridShowAxisAction, &QAction::toggled, menu,
                    [updateGridFlag](bool checked) {
                      updateGridFlag(checked, &Artifact::Grid::GridSettings::showAxis);
                    });
   QObject::connect(gridShowNumbersAction, &QAction::toggled, menu,
                    [updateGridFlag](bool checked) {
                      updateGridFlag(checked, &Artifact::Grid::GridSettings::showNumbers);
                    });
   auto activeController = [this]() {
     auto* editor = activeCompositionEditor(
         mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
     return editor ? editor->renderController() : nullptr;
   };
   QObject::connect(showGridAction, &QAction::toggled, menu,
                    [](bool checked) {
                      ArtifactCore::globalEventBus().publish(
                          CompositionViewCommandRequestedEvent{
                              CompositionViewCommandKind::SetGridVisible,
                              checked});
                    });
   QObject::connect(showGuidesAction, &QAction::toggled, menu,
                    [](bool checked) {
                      ArtifactCore::globalEventBus().publish(
                          CompositionViewCommandRequestedEvent{
                              CompositionViewCommandKind::SetGuidesVisible,
                              checked});
                      QSettings settings;
                      settings.setValue(QStringLiteral("viewport/showGuides"), checked);
                    });
   QObject::connect(snapToGuidesAction, &QAction::toggled, menu,
                    [this, activeController](bool checked) {
                      if (auto* controller = activeController()) {
                        controller->setSnapToGuides(checked);
                        QSettings settings;
                        settings.setValue(QStringLiteral("viewport/snapGuides"), checked);
                      }
                    });
   QObject::connect(snapToGridAction, &QAction::toggled, menu,
                    [this, activeController](bool checked) {
                      if (auto* controller = activeController()) {
                        auto grid = controller->gridSettings();
                        grid.snapToGrid = checked;
                        controller->setGridSettings(grid);
                        if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
                          settings->setCompositionGridSettings(grid);
                        }
                      }
                    });
   QObject::connect(gridAutoStepAction, &QAction::toggled, menu,
                    [this, activeController](bool checked) {
                      if (auto* controller = activeController()) {
                        controller->setGridAutoStepEnabled(checked);
                        QSettings settings;
                        settings.setValue(QStringLiteral("viewport/gridAutoStep"), checked);
                      }
                    });
   QObject::connect(gridAutoTargetAction, &QAction::triggered, menu,
                    [this, activeController]() {
                      auto* controller = activeController();
                      if (!controller) {
                        return;
                      }
                      const double current = controller->gridAutoStepTargetViewportInterval();
                      bool ok = false;
                      const double value = QInputDialog::getDouble(
                          mainWindow ? mainWindow : menu_,
                          TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_dependent_grid"), QStringLiteral("ズーム連動グリッド間隔")),
                          TranslationManager::instance().tr(QStringLiteral("dialog.grid.target_spacing"), QStringLiteral("ビューポート上の目標間隔 (px):")),
                          current, 24.0, 512.0, 1, &ok);
                      if (!ok) {
                        return;
                      }
                      controller->setGridAutoStepTargetViewportInterval(
                          static_cast<float>(value));
                      QSettings settings;
                      settings.setValue(QStringLiteral("viewport/gridAutoTarget"), value);
                    });
   QObject::connect(gridPolarAction, &QAction::toggled, menu,
                    [this, activeController](bool checked) {
                      if (auto* controller = activeController()) {
                        controller->setGridPolarMode(checked);
                        if (checked && gridIsometricAction) {
                          const QSignalBlocker blocker(gridIsometricAction);
                          gridIsometricAction->setChecked(false);
                        }
                        QSettings settings;
                        settings.setValue(QStringLiteral("viewport/gridPolar"), checked);
                      }
                    });
   QObject::connect(gridIsometricAction, &QAction::toggled, menu,
                    [this, activeController](bool checked) {
                      if (auto* controller = activeController()) {
                        controller->setGridIsometricMode(checked);
                        if (checked && gridPolarAction) {
                          const QSignalBlocker blocker(gridPolarAction);
                          gridPolarAction->setChecked(false);
                        }
                        QSettings settings;
                        settings.setValue(QStringLiteral("viewport/gridIsometric"), checked);
                      }
                    });

   useDisplayColorManagementAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.color_management"), QStringLiteral("ディスプレイのカラーマネジメントを使用")));
   useDisplayColorManagementAction->setCheckable(true);
   useDisplayColorManagementAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_color_palette.svg")));
   useDisplayColorManagementAction->setToolTip(QStringLiteral("Use Display Color Management"));
   useDisplayColorManagementAction->setStatusTip(QStringLiteral("Apply display color management to the preview"));

   qualityPresetMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.quality_preset"), QStringLiteral("品質プリセット(&Q)")));
   qualityPresetMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_quality_preview.svg")));
   qualityPresetMenu->setAccessibleName(QStringLiteral("Preview Quality"));
   qualityPresetMenu->setAccessibleDescription(QStringLiteral("Choose preview quality and caching"));
   qualityGroup = new QActionGroup(menu);
   qualityGroup->setExclusive(true);

   qualityDraftAction = qualityPresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.quality.draft"), QStringLiteral("Draft (編集優先)")));
   qualityDraftAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_quality_draft.svg")));
   qualityDraftAction->setToolTip(QStringLiteral("Draft Quality"));
   qualityDraftAction->setStatusTip(QStringLiteral("Fast preview optimized for editing"));
   qualityPreviewAction = qualityPresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.quality.preview"), QStringLiteral("Preview (標準)")));
   qualityPreviewAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_quality_preview.svg")));
   qualityPreviewAction->setToolTip(QStringLiteral("Preview Quality"));
   qualityPreviewAction->setStatusTip(QStringLiteral("Balanced standard preview quality"));
   qualityFinalAction = qualityPresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.quality.final"), QStringLiteral("Final (品質優先)")));
   qualityFinalAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_quality_final.svg")));
   qualityFinalAction->setToolTip(QStringLiteral("Final Quality"));
   qualityFinalAction->setStatusTip(QStringLiteral("High quality preview for final checks"));

   qualityDraftAction->setCheckable(true);
   qualityPreviewAction->setCheckable(true);
   qualityFinalAction->setCheckable(true);
   qualityPreviewAction->setChecked(true);

   qualityGroup->addAction(qualityDraftAction);
   qualityGroup->addAction(qualityPreviewAction);
   qualityGroup->addAction(qualityFinalAction);
   qualityPresetMenu->addSeparator();
   ramCacheAction = qualityPresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.ram_cache"), QStringLiteral("RAM キャッシュを有効化")));
   ramCacheAction->setCheckable(true);
   ramCacheAction->setToolTip(QStringLiteral("Enable RAM Cache"));
   ramCacheAction->setStatusTip(QStringLiteral("Cache preview frames in memory"));
   diskCacheAction = qualityPresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.disk_cache"), QStringLiteral("ディスクキャッシュを有効化")));
   diskCacheAction->setCheckable(true);
   diskCacheAction->setToolTip(QStringLiteral("Enable Disk Cache"));
   diskCacheAction->setStatusTip(QStringLiteral("Cache preview frames on disk"));

   QObject::connect(resFullAction, &QAction::triggered, menu, []() {
    if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewResolutionPercent(100);
    }
   });
   QObject::connect(resHalfAction, &QAction::triggered, menu, []() {
    if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewResolutionPercent(50);
    }
   });
   QObject::connect(resThirdAction, &QAction::triggered, menu, []() {
    if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewResolutionPercent(33);
    }
   });
   QObject::connect(resQuarterAction, &QAction::triggered, menu, []() {
    if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewResolutionPercent(25);
    }
   });

   if (ArtifactCore::ArtifactAppSettings::instance()) {
    eventBusSubscriptions_.push_back(
        eventBus_.subscribe<ArtifactCore::AppSettingsChangedEvent>(
            [this](const ArtifactCore::AppSettingsChangedEvent&) {
              refreshEnabledState();
            }));
   }

   auto* svc = ArtifactProjectService::instance();
   if (svc) {
    QObject::connect(qualityDraftAction, &QAction::triggered, menu, [svc]() {
     svc->setPreviewQualityPreset(::PreviewQualityPreset::Draft);
     if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
      settings->setPreviewQualityText(QStringLiteral("Draft"));
     }
    });
    QObject::connect(qualityPreviewAction, &QAction::triggered, menu, [svc]() {
     svc->setPreviewQualityPreset(::PreviewQualityPreset::Preview);
     if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
      settings->setPreviewQualityText(QStringLiteral("Preview"));
     }
    });
    QObject::connect(qualityFinalAction, &QAction::triggered, menu, [svc]() {
     svc->setPreviewQualityPreset(::PreviewQualityPreset::Final);
     if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
      settings->setPreviewQualityText(QStringLiteral("Final"));
     }
    });

    eventBusSubscriptions_.push_back(eventBus_.subscribe<PreviewQualityPresetChangedEvent>(
        [this](const PreviewQualityPresetChangedEvent& event) {
         switch (static_cast<::PreviewQualityPreset>(event.preset)) {
         case ::PreviewQualityPreset::Draft:
          qualityDraftAction->setChecked(true);
          break;
         case ::PreviewQualityPreset::Preview:
          qualityPreviewAction->setChecked(true);
          break;
         case ::PreviewQualityPreset::Final:
          qualityFinalAction->setChecked(true);
          break;
         }
        }));

    eventBusSubscriptions_.push_back(eventBus_.subscribe<ProjectChangedEvent>(
        [this](const ProjectChangedEvent&) {
         refreshEnabledState();
         refreshSecondaryPreview();
        }));
    eventBusSubscriptions_.push_back(eventBus_.subscribe<CompositionCreatedEvent>(
        [this](const CompositionCreatedEvent&) {
         refreshEnabledState();
         refreshSecondaryPreview();
        }));
    eventBusSubscriptions_.push_back(eventBus_.subscribe<CurrentCompositionChangedEvent>(
        [this](const CurrentCompositionChangedEvent&) {
         refreshSecondaryPreview();
        }));
    eventBusSubscriptions_.push_back(eventBus_.subscribe<FrameChangedEvent>(
        [this](const FrameChangedEvent&) {
         refreshSecondaryPreview();
        }));
    eventBusSubscriptions_.push_back(eventBus_.subscribe<PlaybackStateChangedEvent>(
        [this](const PlaybackStateChangedEvent&) {
         refreshSecondaryPreview();
        }));
   }

   workspaceMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.workspace_accel"), QStringLiteral("ワークスペース(&K)")));
   workspaceMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_workspace.svg")));
   workspaceMenu->setAccessibleName(QStringLiteral("Workspace"));
   workspaceMenu->setAccessibleDescription(QStringLiteral("Switch the workspace layout mode"));
   workspaceGroup = new QActionGroup(menu);
   workspaceGroup->setExclusive(true);

   for (const auto &info : Artifact::workspaceModeInfos()) {
    QAction *action = workspaceMenu->addAction(info.label);
    action->setIcon(QIcon(resolveIconPath(info.iconPath)));
    action->setCheckable(true);
    action->setToolTip(QStringLiteral("Workspace: %1").arg(info.label));
    action->setStatusTip(QStringLiteral("Switch to the %1 workspace layout").arg(info.label));
    action->setData(static_cast<int>(info.mode));
    workspaceGroup->addAction(action);
    workspaceModeActions_.push_back(action);
    QObject::connect(action, &QAction::triggered, menu, [this, mode = info.mode]() {
     if (auto* window = qobject_cast<ArtifactMainWindow*>(mainWindow)) {
      window->setWorkspaceMode(mode);
     }
    });
    if (info.mode == WorkspaceMode::Default) {
     workspaceDefaultAction = action;
    } else if (info.mode == WorkspaceMode::Animation) {
     workspaceAnimationAction = action;
    } else if (info.mode == WorkspaceMode::VFX) {
     workspaceVfxAction = action;
    } else if (info.mode == WorkspaceMode::Compositing) {
     workspaceCompositingAction = action;
    } else if (info.mode == WorkspaceMode::Audio) {
     workspaceAudioAction = action;
    }
   }

   workspacePresetMenu = new QMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.presets"), QStringLiteral("プリセット")));
   workspacePresetMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_presets.svg")));
   workspacePresetMenu->setAccessibleName(QStringLiteral("Workspace Presets"));
   workspacePresetMenu->setAccessibleDescription(QStringLiteral("Save and restore workspace layouts"));
   saveWorkspacePresetAction = workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_layout"), QStringLiteral("現在のレイアウトを保存...")));
   saveWorkspacePresetAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_save_layout.svg")));
   saveWorkspacePresetAction->setToolTip(QStringLiteral("Save Current Layout"));
   saveWorkspacePresetAction->setStatusTip(QStringLiteral("Save the current panel layout as a preset"));
   deleteWorkspacePresetAction = workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets_dialog"), QStringLiteral("プリセットを削除...")));
   deleteWorkspacePresetAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_delete.svg")));
   deleteWorkspacePresetAction->setToolTip(QStringLiteral("Delete Workspace Presets"));
   deleteWorkspacePresetAction->setStatusTip(QStringLiteral("Delete saved workspace layout presets"));
   restoreWorkspaceSessionAction = workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.restore_last_session"), QStringLiteral("最後のセッションを復元")));
   restoreWorkspaceSessionAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_restore_session.svg")));
   restoreWorkspaceSessionAction->setToolTip(QStringLiteral("Restore Last Session"));
   restoreWorkspaceSessionAction->setStatusTip(QStringLiteral("Restore the previous session layout"));
   resetWorkspaceLayoutAction = workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.reset_layout"), QStringLiteral("デフォルトレイアウトにリセット")));
   resetWorkspaceLayoutAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_restore_session.svg")));
   resetWorkspaceLayoutAction->setToolTip(QStringLiteral("Reset to Default Layout"));
   resetWorkspaceLayoutAction->setStatusTip(QStringLiteral("Restore the default panel layout"));
   QObject::connect(saveWorkspacePresetAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    const QString defaultName = QStringLiteral("Custom");
    bool ok = false;
    const QString presetName = QInputDialog::getText(
        mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace"), QStringLiteral("ワークスペースを保存")),
        TranslationManager::instance().tr(QStringLiteral("menu.view.enter_preset_name"), QStringLiteral("プリセット名を入力してください")), QLineEdit::Normal,
        defaultName, &ok)
                                    .trimmed();
    if (!ok || presetName.isEmpty()) {
     return;
    }
    ArtifactWorkspaceManager manager;
    if (!manager.savePreset(presetName, mainWindow)) {
     QMessageBox::warning(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace"), QStringLiteral("ワークスペースを保存")),
                          TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace_failed"), QStringLiteral("ワークスペースの保存に失敗しました。")));
    }
                   });
   QObject::connect(deleteWorkspacePresetAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    ArtifactWorkspaceManager manager;
    const QStringList presets = manager.presetNames();
    if (presets.isEmpty()) {
     QMessageBox::information(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.workspace"), QStringLiteral("ワークスペース")),
                              TranslationManager::instance().tr(QStringLiteral("menu.view.no_deletable_presets"), QStringLiteral("削除できるプリセットがありません。")));
     return;
    }
    bool ok = false;
    const QString presetName = QInputDialog::getItem(
        mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
        TranslationManager::instance().tr(QStringLiteral("menu.view.select_preset_to_delete"), QStringLiteral("削除するプリセットを選択してください")),
        presets, 0, false, &ok);
    if (!ok || presetName.trimmed().isEmpty()) {
     return;
    }
    const QString confirmMessage = TranslationManager::instance().tr(QStringLiteral("menu.view.delete_preset_confirm"), QStringLiteral("プリセット「%1」を削除しますか？")).arg(presetName);
    if (QMessageBox::question(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
                              confirmMessage,
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
     return;
    }
    if (!manager.deletePreset(presetName)) {
     QMessageBox::warning(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
                          TranslationManager::instance().tr(QStringLiteral("menu.view.delete_preset_failed"), QStringLiteral("プリセットの削除に失敗しました。")));
    }
   });
   QObject::connect(restoreWorkspaceSessionAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    ArtifactWorkspaceManager manager;
    if (!manager.restoreSession(mainWindow)) {
     QMessageBox::information(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.restore_workspace"), QStringLiteral("ワークスペースを復元")),
                              TranslationManager::instance().tr(QStringLiteral("menu.view.no_session_to_restore"), QStringLiteral("復元できるセッションがありません。")));
    }
   });
   QObject::connect(ramCacheAction, &QAction::toggled, menu, [](bool enabled) {
    if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewEnableRamCache(enabled);
    }
   });
   QObject::connect(diskCacheAction, &QAction::toggled, menu, [](bool enabled) {
    if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
     settings->setPreviewEnableDiskCache(enabled);
    }
   });
   QObject::connect(resetWorkspaceLayoutAction, &QAction::triggered, menu, [this]() {
    auto *mw = qobject_cast<ArtifactMainWindow*>(mainWindow);
    if (!mw) return;
    if (!mw->resetDockManagerStateToDefault()) {
     QMessageBox::information(mw, TranslationManager::instance().tr(QStringLiteral("menu.view.workspace"), QStringLiteral("ワークスペース")),
                              TranslationManager::instance().tr(QStringLiteral("menu.view.reset_layout_failed"), QStringLiteral("デフォルトレイアウトを復元できません。")));
    }
   });
   
   QObject::connect(menu, &QMenu::aboutToShow, menu, [this]() {
    refreshEnabledState();
    refreshWorkspaceState();
    refreshWorkspacePresetMenu();
    refreshViewportBookmarkMenu();
    refreshViewportTemplateMenu();
    refreshCompareMenu();
    refreshSelectionSetMenu();
    refreshSnapTargetControls();
   });

   auto *navigationMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.navigation"), QStringLiteral("ナビゲーション(&N)")));
   navigationMenu->setAccessibleName(QStringLiteral("Viewport Navigation"));
   navigationMenu->setAccessibleDescription(QStringLiteral("Zoom and camera navigation tools"));
   navigationMenu->addAction(zoomInAction);
   navigationMenu->addAction(zoomOutAction);
   navigationMenu->addAction(defaultZoomAction);
   navigationMenu->addAction(fitToScreenAction);
   navigationMenu->addSeparator();
   navigationMenu->addMenu(viewportBookmarkMenu);
   navigationMenu->addMenu(viewportTemplateMenu);
   navigationMenu->addMenu(compareMenu);
   navigationMenu->addMenu(selectionSetMenu);

   auto *previewMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.preview"), QStringLiteral("プレビュー(&P)")));
   previewMenu->setAccessibleName(QStringLiteral("Preview"));
   previewMenu->setAccessibleDescription(QStringLiteral("Preview resolution, quality, and color settings"));
   previewMenu->addMenu(resolutionMenu);
   previewMenu->addMenu(qualityPresetMenu);
   previewMenu->addSeparator();
   previewMenu->addAction(useDisplayColorManagementAction);

   // P0-4: per-viewport layer-category Show submenu. Each entry toggles a
   // single category in the viewport mask; the "All" entry resets the
   // mask to CompositionViewportLayerCategory::All.
   auto *showMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.show_menu"), QStringLiteral("Show(&W)")));
   showMenu->setAccessibleName(QStringLiteral("Viewport Show"));
   showMenu->setAccessibleDescription(QStringLiteral("Per-category viewport visibility toggles"));
   auto *showCategories = showMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.show.categories"), QStringLiteral("Layer Categories(&L)")));
   showCategories->setAccessibleName(QStringLiteral("Layer Categories"));
   auto addShowToggle = [showCategories, menu](const QString &translationKey,
                                       const QString &defaultText,
                                       CompositionViewportLayerCategory category) {
     auto *action = new QAction(TranslationManager::instance().tr(translationKey, defaultText));
     QObject::connect(action, &QAction::triggered, [category, menu]() {
       if (auto *editor = activeCompositionEditor(menu->window())) {
         if (auto *controller = editor->renderController()) {
           controller->toggleViewportLayerCategory(category);
         }
       }
     });
     showCategories->addAction(action);
   };
   addShowToggle(QStringLiteral("menu.view.show.3d_lights"),
                 QStringLiteral("3D Lights(&L)"),
                 CompositionViewportLayerCategory::Light3D);
   addShowToggle(QStringLiteral("menu.view.show.3d_cameras"),
                 QStringLiteral("3D Cameras(&C)"),
                 CompositionViewportLayerCategory::Camera3D);
   addShowToggle(QStringLiteral("menu.view.show.audio"),
                 QStringLiteral("Audio(&A)"),
                 CompositionViewportLayerCategory::Audio);
   addShowToggle(QStringLiteral("menu.view.show.particle"),
                 QStringLiteral("Particle(&P)"),
                 CompositionViewportLayerCategory::Particle);
   auto *showAllAction = new QAction(TranslationManager::instance().tr(
       QStringLiteral("menu.view.show.all_categories"),
       QStringLiteral("Show All(&S)")));
   QObject::connect(showAllAction, &QAction::triggered, [menu]() {
     if (auto *editor = activeCompositionEditor(menu->window())) {
       if (auto *controller = editor->renderController()) {
         controller->setViewportLayerCategoryMask(
             static_cast<CompositionViewportLayerCategoryMask>(
                 CompositionViewportLayerCategory::All));
       }
     }
   });
   showCategories->addSeparator();
   showCategories->addAction(showAllAction);

   auto *overlaysMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.overlay"), QStringLiteral("オーバーレイ(&O)")));
   overlaysMenu->setAccessibleName(QStringLiteral("Viewport Overlays"));
   overlaysMenu->setAccessibleDescription(QStringLiteral("Grid, guides, rulers, and display overlays"));
   auto *gridAndSnapMenu = overlaysMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.grid_snap"), QStringLiteral("グリッドとスナップ(&G)")));
   gridAndSnapMenu->setAccessibleName(QStringLiteral("Grid and Snap"));
   gridAndSnapMenu->setAccessibleDescription(QStringLiteral("Grid display, snapping, and grid settings"));
   gridAndSnapMenu->addAction(showGridAction);
   gridAndSnapMenu->addMenu(gridSettingsMenu);
   gridAndSnapMenu->addAction(snapToGridAction);
   gridAndSnapMenu->addSeparator();
   gridAndSnapMenu->addAction(showGuidesAction);
   gridAndSnapMenu->addAction(snapToGuidesAction);
   snapTargetsMenu = gridAndSnapMenu->addMenu(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.snap_targets"),
           QStringLiteral("スナップ先")));
   snapTargetsMenu->setAccessibleName(QStringLiteral("Snap Targets"));
   snapTargetsMenu->setAccessibleDescription(
       QStringLiteral("Choose which alignment guides can attract viewport transforms"));
   buildSnapTargetsMenu(snapTargetsMenu);
   overlaysMenu->addAction(showRulersAction);
   auto *rulerGizmoMenu = overlaysMenu->addMenu(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.ruler_gizmo"),
           QStringLiteral("Ruler and Gizmo(&U)")));
   rulerGizmoMenu->setAccessibleName(QStringLiteral("Ruler and Gizmo"));
   rulerGizmoMenu->setAccessibleDescription(
       QStringLiteral("Ruler units, ruler origin and gizmo display size"));
   rulerGizmoMenu->addAction(rulerPercentAction);
   rulerGizmoMenu->addSeparator();
   rulerGizmoMenu->addAction(originTopLeftAction);
   rulerGizmoMenu->addAction(originCenterAction);
   rulerGizmoMenu->addAction(originBottomLeftAction);
   rulerGizmoMenu->addSeparator();
   rulerGizmoMenu->addAction(gizmoScaleDownAction);
   rulerGizmoMenu->addAction(gizmoScaleUpAction);
   overlaysMenu->addAction(showCullingStatsAction);
   overlaysMenu->addAction(showPixelGridAction);
   overlaysMenu->addAction(showOutsideCompositionAction);
   overlaysMenu->addAction(showOnionSkinAction);
   overlaysMenu->addAction(showSafeMarginsAction);
   overlaysMenu->addAction(viewportMagnifierAction);
   overlaysMenu->addAction(viewportMagnifierFollowAction);

   // P1-5: display-only viewport exposure. QWidgetAction is used instead of a
   // settings dialog because these controls must reach the active composition's
   // render controller, which the application settings page does not hold.
   auto *exposureMenu = overlaysMenu->addMenu(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.viewport_exposure"),
           QStringLiteral("露出調整(&E)")));
   exposureMenu->setAccessibleName(QStringLiteral("Viewport Exposure"));
   exposureMenu->setAccessibleDescription(
       QStringLiteral("Display-only gain, gamma and saturation. Rendered output, "
                      "the color sampler and scopes are not affected."));
   buildViewportExposureMenu(exposureMenu, menu);

   auto *rigMenu = menu->addMenu(QStringLiteral("Rig(&R)"));
   rigMenu->setAccessibleName(QStringLiteral("Rig"));
   rigMenu->setAccessibleDescription(QStringLiteral("Rig overlay display and pose tools"));
   rigMenu->addAction(showRigOverlayAction);
   rigMenu->addAction(showRigWeightMapAction);
   rigMenu->addSeparator();
   rigMenu->addAction(captureRigPoseAction);
   rigMenu->addAction(saveRigPoseSlotAction);
   rigMenu->addAction(applyRigPoseSlotAction);
   rigMenu->addAction(clearRigPoseSlotsAction);

   auto *workspaceLayoutMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.workspace_accel"), QStringLiteral("ワークスペース(&K)")));
   workspaceLayoutMenu->setAccessibleName(QStringLiteral("Workspace"));
   workspaceLayoutMenu->setAccessibleDescription(QStringLiteral("Workspace modes and layout presets"));
   workspaceLayoutMenu->addMenu(workspaceMenu);
   workspaceLayoutMenu->addMenu(workspacePresetMenu);

   openContentsViewerAction = new QAction(QStringLiteral("Contents Viewer"), menu);
   openContentsViewerAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_contents_viewer.svg")));
   openContentsViewerAction->setToolTip(QStringLiteral("Open Contents Viewer"));
   openContentsViewerAction->setStatusTip(QStringLiteral("Show the Contents Viewer panel"));
   QObject::connect(openContentsViewerAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    setDockVisible(mainWindow, QStringLiteral("Contents Viewer"), true);
    activateDock(mainWindow, QStringLiteral("Contents Viewer"));
   });

   openProjectPanelAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.project_panel"), QStringLiteral("Project パネル(&P)")), menu);
   openProjectPanelAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   openProjectPanelAction->setToolTip(QStringLiteral("Open Project Panel"));
   openProjectPanelAction->setStatusTip(QStringLiteral("Show the Project panel"));
   QObject::connect(openProjectPanelAction, &QAction::triggered, menu, [this]() {
    showProjectPanel();
   });

   openColorPaletteAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.color_palette"), QStringLiteral("カラーパレット(&P)")), menu);
   openColorPaletteAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_color_palette.svg")));
   openColorPaletteAction->setToolTip(QStringLiteral("Open Color Palette"));
   openColorPaletteAction->setStatusTip(QStringLiteral("Show the color palette panel"));
   QObject::connect(openColorPaletteAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    const QString dockTitle = QStringLiteral("Color Palette");
    if (findDockByTitle(mainWindow, dockTitle)) {
     setDockVisible(mainWindow, dockTitle, true);
     activateDock(mainWindow, dockTitle);
     return;
    }
    auto* paletteWidget = new ArtifactColorPaletteWidget(mainWindow);
    addFloatingDock(mainWindow, dockTitle, QStringLiteral("color_palette_dock"),
                    paletteWidget, QRect(120, 120, 560, 640));
   });

   openEffectPaletteAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.effect_palette"), QStringLiteral("エフェクトパレット")), menu);
   openEffectPaletteAction->setIcon(QIcon(resolveIconPath("Studio/effect_ops_generate.svg")));
   openEffectPaletteAction->setToolTip(QStringLiteral("Open Effect Palette"));
   openEffectPaletteAction->setStatusTip(QStringLiteral("Show the effect palette panel"));
   QObject::connect(openEffectPaletteAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    const QString dockTitle = QStringLiteral("Effect Palette");
    if (findDockByTitle(mainWindow, dockTitle)) {
     setDockVisible(mainWindow, dockTitle, true);
     activateDock(mainWindow, dockTitle);
     return;
    }
    auto* paletteWidget = new ArtifactEffectPalette(mainWindow);
    addFloatingDock(mainWindow, dockTitle, QStringLiteral("effect_palette_dock"),
                    paletteWidget, QRect(160, 160, 360, 600));
   });

   openColorScienceAction = new QAction(QStringLiteral("Color Science"), menu);
   openColorScienceAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_color_palette.svg")));
   QObject::connect(openColorScienceAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
    const QString dockTitle = QStringLiteral("Color Science");
    if (findDockByTitle(mainWindow, dockTitle)) {
     setDockVisible(mainWindow, dockTitle, true);
     activateDock(mainWindow, dockTitle);
     return;
    }
    auto* colorScienceWidget = new ArtifactColorSciencePanel(mainWindow);
    addFloatingDock(mainWindow, dockTitle, QStringLiteral("color_science_dock"),
                    colorScienceWidget, QRect(140, 140, 720, 720));
   });

    windowPanelsMenu = menu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.window_panel"), QStringLiteral("ウィンドウパネル(&W)")));
    windowPanelsMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
    windowPanelsMenu->setAccessibleName(QStringLiteral("Window Panels"));
    windowPanelsMenu->setAccessibleDescription(QStringLiteral("Show or hide dock panels"));

    // Dynamically rebuild the panels menu each time it opens
   QObject::connect(windowPanelsMenu, &QMenu::aboutToShow, menu, [this]() {
     rebuildWindowPanelsMenu();
    });

    menu->addSeparator();
    detachedTaskTrayAction = menu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.detached_tasks"), QStringLiteral("Detached Tasks(&D)")));
    detachedTaskTrayAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewDetachedTasks));
    detachedTaskTrayAction->setToolTip(QStringLiteral("Detached Tasks"));
    detachedTaskTrayAction->setStatusTip(QStringLiteral("Show background tasks in a separate window"));
    QObject::connect(detachedTaskTrayAction, &QAction::triggered, menu, [this]() {
      showDetachedTaskTray();
    });
    openReactiveEventEditorAction = menu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.reactive_event_editor"), QStringLiteral("リアクティブイベントエディタ(&E)...")));
    openReactiveEventEditorAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_reactive_events.svg")));
    openReactiveEventEditorAction->setToolTip(QStringLiteral("Open Reactive Event Editor"));
    openReactiveEventEditorAction->setStatusTip(QStringLiteral("Open the reactive event editor window"));
    QObject::connect(openReactiveEventEditorAction, &QAction::triggered, menu, [this]() {
    if (!mainWindow) return;
     if (!reactiveEventEditorWindow) {
      reactiveEventEditorWindow = new ArtifactReactiveEventEditorWindow(mainWindow);
      reactiveEventEditorWindow->setAttribute(Qt::WA_DeleteOnClose, true);
     }
     reactiveEventEditorWindow->present();
    });

     newBrowserAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.new_asset_browser"), QStringLiteral("新規アセットブラウザ(&A)")), menu);
     newBrowserAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_asset_browser.svg")));
     newBrowserAction->setToolTip(QStringLiteral("New Asset Browser"));
     newBrowserAction->setStatusTip(QStringLiteral("Open a new asset browser window"));
     QObject::connect(newBrowserAction, &QAction::triggered, menu, [this]() {
      if (!mainWindow) return;
      newBrowserCount_++;
      auto* browser = new ArtifactAssetBrowser(mainWindow);
      const QString title = QStringLiteral("Asset Browser (%1)").arg(newBrowserCount_);
      addFloatingDock(mainWindow, title,
                      QStringLiteral("asset_browser_%1").arg(newBrowserCount_),
                      browser, QRect(100, 100, 800, 600));
     });

     secondaryPreviewAction = new QAction(TranslationManager::instance().tr(QStringLiteral("menu.view.second_monitor_preview"), QStringLiteral("セカンドモニタープレビュー(&S)")), menu);
     secondaryPreviewAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewSecondaryPreview));
     secondaryPreviewAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_secondary_preview.svg")));
     secondaryPreviewAction->setToolTip(QStringLiteral("Second Monitor Preview"));
     secondaryPreviewAction->setStatusTip(QStringLiteral("Show the preview on a second monitor"));
     QObject::connect(secondaryPreviewAction, &QAction::triggered, menu, [this]() {
      showSecondaryPreview();
     });
     previewMenu->addSeparator();
     previewMenu->addAction(secondaryPreviewAction);
    }

void ArtifactViewMenu::Impl::buildSnapTargetsMenu(QMenu* targetMenu)
{
 if (!targetMenu) return;

 const auto addTarget = [this, targetMenu](GuideType type,
                                           const QString& key,
                                           const QString& fallback) {
  if (snapTargetControlCount_ >= static_cast<int>(snapTargetControls_.size())) {
   return;
  }
  auto* row = new QWidget(targetMenu);
  auto* rowLayout = new QHBoxLayout(row);
  rowLayout->setContentsMargins(8, 2, 8, 2);
  auto* checkBox = new ViewportClippingCheckBox(row);
  checkBox->setText(TranslationManager::instance().tr(key, fallback));
  checkBox->setAccessibleName(checkBox->text());
  checkBox->setChecked(
      SmartGuidesManager::instance()->settings().isTypeEnabled(type));
  checkBox->onChange = [this, type](bool enabled) {
   setSnapTargetEnabled(type, enabled);
  };
  rowLayout->addWidget(checkBox, 1);

  auto* raisePriorityButton = new ViewportSnapPriorityButton(row);
  raisePriorityButton->setText(QStringLiteral("↑"));
  raisePriorityButton->setFixedSize(22, 22);
  raisePriorityButton->setAccessibleName(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.snap_priority_raise_accessible"),
          QStringLiteral("スナップ優先度を上げる")));
  raisePriorityButton->onActivate = [this, type] {
   moveSnapTargetPriority(type, -1);
  };
  rowLayout->addWidget(raisePriorityButton);

  auto* lowerPriorityButton = new ViewportSnapPriorityButton(row);
  lowerPriorityButton->setText(QStringLiteral("↓"));
  lowerPriorityButton->setFixedSize(22, 22);
  lowerPriorityButton->setAccessibleName(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.snap_priority_lower_accessible"),
          QStringLiteral("スナップ優先度を下げる")));
  lowerPriorityButton->onActivate = [this, type] {
   moveSnapTargetPriority(type, 1);
  };
  rowLayout->addWidget(lowerPriorityButton);

  auto* colorButton = new ViewportCallbackButton(row);
  colorButton->setText(QStringLiteral(" "));
  colorButton->setFixedSize(30, 22);
  colorButton->setAccessibleName(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.snap_guide_color_accessible"),
          QStringLiteral("スナップガイド色を選択")));
  colorButton->onActivate = [this, type] { editSnapGuideColor(type); };
  applySnapColorButtonSwatch(
      colorButton, SmartGuidesManager::instance()->settings().colorForType(type));
  rowLayout->addWidget(colorButton);

  auto* action = new QWidgetAction(targetMenu);
  action->setDefaultWidget(row);
  targetMenu->addAction(action);
  snapTargetControls_[snapTargetControlCount_++] = {
      type, QPointer<ViewportClippingCheckBox>(checkBox),
      QPointer<ViewportSnapPriorityButton>(raisePriorityButton),
      QPointer<ViewportSnapPriorityButton>(lowerPriorityButton),
      QPointer<ViewportCallbackButton>(colorButton)};
 };

 addTarget(GuideType::LayerEdge,
           QStringLiteral("menu.view.snap_layer_edges"),
           QStringLiteral("レイヤー境界"));
 addTarget(GuideType::LayerCenter,
           QStringLiteral("menu.view.snap_layer_centers"),
           QStringLiteral("レイヤー中心"));
 addTarget(GuideType::CompEdge,
           QStringLiteral("menu.view.snap_composition_edges"),
           QStringLiteral("コンポジション境界"));
 addTarget(GuideType::CompCenter,
           QStringLiteral("menu.view.snap_composition_centers"),
           QStringLiteral("コンポジション中心"));
 addTarget(GuideType::Spacing,
           QStringLiteral("menu.view.snap_equal_spacing"),
           QStringLiteral("等間隔"));
 addTarget(GuideType::CustomGuide,
           QStringLiteral("menu.view.snap_construction_guides"),
           QStringLiteral("構築ガイド"));
 addTarget(GuideType::SafeArea,
           QStringLiteral("menu.view.snap_safe_areas"),
           QStringLiteral("セーフエリア"));

 targetMenu->addSeparator();
 auto* sensitivityPanel = new QWidget(targetMenu);
 sensitivityPanel->setAccessibleName(QStringLiteral("Snap Sensitivity"));
 auto* sensitivityLayout = new QHBoxLayout(sensitivityPanel);
 sensitivityLayout->setContentsMargins(12, 4, 12, 4);
 snapSensitivityLabel_ = new QLabel(sensitivityPanel);
 snapSensitivitySlider_ = new ViewportSnapSensitivitySlider(sensitivityPanel);
 snapSensitivitySlider_->setRange(0, 50);
 snapSensitivitySlider_->setFixedWidth(120);
 snapSensitivitySlider_->setAccessibleName(
     TranslationManager::instance().tr(
         QStringLiteral("menu.view.snap_tolerance_accessible"),
         QStringLiteral("スナップ許容距離（ピクセル）")));
 const auto initialSensitivity = static_cast<int>(std::clamp(
     SmartGuidesManager::instance()->settings().snapSensitivity, 0.0f, 50.0f));
 snapSensitivitySlider_->setValueFromModel(initialSensitivity);
 snapSensitivityLabel_->setText(
     TranslationManager::instance().tr(
         QStringLiteral("menu.view.snap_tolerance"),
         QStringLiteral("許容距離: %1 px"))
         .arg(initialSensitivity));
 sensitivityLayout->addWidget(snapSensitivityLabel_);
 sensitivityLayout->addWidget(snapSensitivitySlider_);
 snapSensitivitySlider_->onChange = [this](int value) {
  setSnapSensitivity(value);
 };
 snapSensitivitySlider_->onCommit = [](int) {
  SmartGuidesManager::instance()->saveSettings();
 };
 auto* sensitivityAction = new QWidgetAction(targetMenu);
 sensitivityAction->setDefaultWidget(sensitivityPanel);
 targetMenu->addAction(sensitivityAction);

 auto* hysteresisPanel = new QWidget(targetMenu);
 hysteresisPanel->setAccessibleName(QStringLiteral("Snap Release Hysteresis"));
 auto* hysteresisLayout = new QHBoxLayout(hysteresisPanel);
 hysteresisLayout->setContentsMargins(12, 4, 12, 4);
 snapHysteresisLabel_ = new QLabel(hysteresisPanel);
 snapHysteresisSlider_ = new ViewportSnapSensitivitySlider(hysteresisPanel);
 snapHysteresisSlider_->setRange(10, 30);
 snapHysteresisSlider_->setFixedWidth(120);
 snapHysteresisSlider_->setAccessibleName(
     TranslationManager::instance().tr(
         QStringLiteral("menu.view.snap_hysteresis_accessible"),
         QStringLiteral("スナップ解除幅の倍率")));
 const int initialHysteresis = static_cast<int>(std::lround(
     std::clamp(SmartGuidesManager::instance()->settings()
                    .snapReleaseMultiplier,
                1.0f, 3.0f) * 10.0f));
 snapHysteresisSlider_->setValueFromModel(initialHysteresis);
 snapHysteresisLabel_->setText(
     TranslationManager::instance().tr(
         QStringLiteral("menu.view.snap_hysteresis"),
         QStringLiteral("解除幅: %1×"))
         .arg(initialHysteresis / 10.0, 0, 'f', 1));
 hysteresisLayout->addWidget(snapHysteresisLabel_);
 hysteresisLayout->addWidget(snapHysteresisSlider_);
 snapHysteresisSlider_->onChange = [this](int value) {
  setSnapReleaseMultiplier(value);
 };
 snapHysteresisSlider_->onCommit = [](int) {
  SmartGuidesManager::instance()->saveSettings();
 };
 auto* hysteresisAction = new QWidgetAction(targetMenu);
 hysteresisAction->setDefaultWidget(hysteresisPanel);
 targetMenu->addAction(hysteresisAction);
}

void ArtifactViewMenu::Impl::refreshSnapTargetControls()
{
 const auto& settings = SmartGuidesManager::instance()->settings();
 for (int i = 0; i < snapTargetControlCount_; ++i) {
  const auto& control = snapTargetControls_[i];
  if (control.checkBox) {
   control.checkBox->setChecked(settings.isTypeEnabled(control.type));
  }
  const int priority = settings.priorityForType(control.type);
  if (control.raisePriorityButton) {
   control.raisePriorityButton->setEnabled(priority > 0);
   control.raisePriorityButton->setToolTip(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.snap_priority_rank"),
           QStringLiteral("Priority: %1"))
           .arg(priority + 1));
  }
  if (control.lowerPriorityButton) {
   control.lowerPriorityButton->setEnabled(
       priority < static_cast<int>(settings.snapPriorities.size()) - 1);
   control.lowerPriorityButton->setToolTip(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.snap_priority_rank"),
           QStringLiteral("Priority: %1"))
           .arg(priority + 1));
  }
  if (control.colorButton) {
   applySnapColorButtonSwatch(
       control.colorButton, settings.colorForType(control.type));
  }
 }
 if (snapSensitivitySlider_) {
  const int sensitivity = static_cast<int>(std::clamp(
      settings.snapSensitivity, 0.0f, 50.0f));
  snapSensitivitySlider_->setValueFromModel(sensitivity);
  if (snapSensitivityLabel_) {
   snapSensitivityLabel_->setText(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.snap_tolerance"),
           QStringLiteral("許容距離: %1 px"))
           .arg(sensitivity));
  }
 }
 if (snapHysteresisSlider_) {
  const int hysteresisTenths = static_cast<int>(std::lround(
      std::clamp(settings.snapReleaseMultiplier, 1.0f, 3.0f) * 10.0f));
  snapHysteresisSlider_->setValueFromModel(hysteresisTenths);
  if (snapHysteresisLabel_) {
   snapHysteresisLabel_->setText(
       TranslationManager::instance().tr(
           QStringLiteral("menu.view.snap_hysteresis"),
           QStringLiteral("解除幅: %1×"))
           .arg(hysteresisTenths / 10.0, 0, 'f', 1));
  }
 }
}

void ArtifactViewMenu::Impl::setSnapTargetEnabled(GuideType type, bool enabled)
{
 auto* manager = SmartGuidesManager::instance();
 auto settings = manager->settings();
 switch (type) {
 case GuideType::LayerEdge: settings.layerEdgesEnabled = enabled; break;
 case GuideType::LayerCenter: settings.layerCentersEnabled = enabled; break;
 case GuideType::CompEdge: settings.compEdgesEnabled = enabled; break;
 case GuideType::CompCenter: settings.compCentersEnabled = enabled; break;
 case GuideType::Spacing: settings.spacingEnabled = enabled; break;
 case GuideType::CustomGuide: settings.customGuidesEnabled = enabled; break;
 case GuideType::SafeArea: settings.safeAreasEnabled = enabled; break;
 }
 manager->setSettings(settings);
 manager->saveSettings();

 const auto widgets = QApplication::allWidgets();
 for (QWidget* widget : widgets) {
  auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget);
  if (!editor || !editor->renderController()) continue;
  if (auto* gizmo = editor->renderController()->gizmo()) {
   gizmo->setSnapTargetEnabled(type, enabled);
  }
 }
}

void ArtifactViewMenu::Impl::moveSnapTargetPriority(GuideType type, int direction)
{
 auto* manager = SmartGuidesManager::instance();
 auto settings = manager->settings();
 const auto selectedIndex = static_cast<std::size_t>(type);
 if (selectedIndex >= settings.snapPriorities.size() || direction == 0) return;
 const int currentPriority = settings.snapPriorities[selectedIndex];
 const int nextPriority = currentPriority + (direction < 0 ? -1 : 1);
 if (nextPriority < 0 ||
     nextPriority >= static_cast<int>(settings.snapPriorities.size())) {
  return;
 }
 for (std::size_t index = 0; index < settings.snapPriorities.size(); ++index) {
  if (index == selectedIndex || settings.snapPriorities[index] != nextPriority) {
   continue;
  }
  std::swap(settings.snapPriorities[selectedIndex], settings.snapPriorities[index]);
  break;
 }
 manager->setSettings(settings);
 manager->saveSettings();

 const auto widgets = QApplication::allWidgets();
 for (QWidget* widget : widgets) {
  auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget);
  if (!editor || !editor->renderController()) continue;
  if (auto* gizmo = editor->renderController()->gizmo()) {
   for (const GuideType snapType : {
            GuideType::LayerEdge, GuideType::LayerCenter,
            GuideType::CompEdge, GuideType::CompCenter,
            GuideType::Spacing, GuideType::CustomGuide,
            GuideType::SafeArea}) {
    gizmo->setSnapPriority(snapType, settings.priorityForType(snapType));
   }
  }
 }
 refreshSnapTargetControls();
}

void ArtifactViewMenu::Impl::setSnapSensitivity(int screenPixels)
{
 const int boundedPixels = std::clamp(screenPixels, 0, 50);
 auto* manager = SmartGuidesManager::instance();
 auto settings = manager->settings();
 settings.snapSensitivity = static_cast<float>(boundedPixels);
 manager->setSettings(settings);

 if (snapSensitivityLabel_) {
  snapSensitivityLabel_->setText(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.snap_tolerance"),
          QStringLiteral("許容距離: %1 px"))
          .arg(boundedPixels));
 }

 const auto widgets = QApplication::allWidgets();
 for (QWidget* widget : widgets) {
  auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget);
  if (!editor || !editor->renderController()) continue;
  if (auto* gizmo = editor->renderController()->gizmo()) {
   gizmo->setSnapSensitivity(static_cast<float>(boundedPixels));
  }
 }
}

void ArtifactViewMenu::Impl::setSnapReleaseMultiplier(int tenths)
{
 const int boundedTenths = std::clamp(tenths, 10, 30);
 auto* manager = SmartGuidesManager::instance();
 auto settings = manager->settings();
 settings.snapReleaseMultiplier = static_cast<float>(boundedTenths) / 10.0f;
 manager->setSettings(settings);
 if (snapHysteresisLabel_) {
  snapHysteresisLabel_->setText(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.snap_hysteresis"),
          QStringLiteral("解除幅: %1×"))
          .arg(boundedTenths / 10.0, 0, 'f', 1));
 }

 const auto widgets = QApplication::allWidgets();
 for (QWidget* widget : widgets) {
  auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget);
  if (!editor || !editor->renderController()) continue;
  if (auto* gizmo = editor->renderController()->gizmo()) {
   gizmo->setSnapReleaseMultiplier(settings.snapReleaseMultiplier);
  }
 }
}

void ArtifactViewMenu::Impl::editSnapGuideColor(GuideType type)
{
 auto* manager = SmartGuidesManager::instance();
 const QColor currentColor = manager->settings().colorForType(type);
 ArtifactWidgets::FloatColorPicker picker(menu_);
 picker.setWindowTitle(
     TranslationManager::instance().tr(
         QStringLiteral("menu.view.snap_guide_color"),
         QStringLiteral("スナップガイド色")));
 picker.setInitialColor(FloatColor(
     static_cast<float>(currentColor.redF()),
     static_cast<float>(currentColor.greenF()),
     static_cast<float>(currentColor.blueF()),
     static_cast<float>(currentColor.alphaF())));
 Artifact::configureFloatColorPicker(
     &picker, Artifact::ColorSelectionPurpose::Edit);
 if (picker.exec() != QDialog::Accepted) return;

 const FloatColor picked = picker.getColor();
 const QColor nextColor = QColor::fromRgbF(
     picked.r(), picked.g(), picked.b(), picked.a());
 if (!nextColor.isValid()) return;

 auto settings = manager->settings();
 switch (type) {
 case GuideType::LayerEdge: settings.layerEdgeColor = nextColor; break;
 case GuideType::LayerCenter: settings.layerCenterColor = nextColor; break;
 case GuideType::CompEdge: settings.compEdgeColor = nextColor; break;
 case GuideType::CompCenter: settings.compCenterColor = nextColor; break;
 case GuideType::Spacing: settings.spacingColor = nextColor; break;
 case GuideType::CustomGuide: settings.customGuideColor = nextColor; break;
 case GuideType::SafeArea: settings.safeAreaColor = nextColor; break;
 }
 manager->setSettings(settings);
 manager->saveSettings();

 const FloatColor nextFloatColor(
     static_cast<float>(nextColor.redF()),
     static_cast<float>(nextColor.greenF()),
     static_cast<float>(nextColor.blueF()),
     static_cast<float>(nextColor.alphaF()));
 const auto widgets = QApplication::allWidgets();
 for (QWidget* widget : widgets) {
  auto* editor = dynamic_cast<ArtifactCompositionEditor*>(widget);
  if (!editor || !editor->renderController()) continue;
  if (auto* gizmo = editor->renderController()->gizmo()) {
   gizmo->setSnapGuideColor(type, nextFloatColor);
  }
 }
 for (int i = 0; i < snapTargetControlCount_; ++i) {
  const auto& control = snapTargetControls_[i];
  if (control.type == type && control.colorButton) {
   applySnapColorButtonSwatch(control.colorButton, nextColor);
   break;
  }
 }
}

 ArtifactViewMenu::Impl::~Impl()
 {

 }

 void ArtifactViewMenu::Impl::refreshEnabledState()
 {
  auto* svc = ArtifactProjectService::instance();
  const bool hasProject = svc && svc->hasProject();
  const bool hasComp = hasProject && static_cast<bool>(svc->currentComposition().lock());
  auto* editor =
      activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
  const bool hasViewport = hasComp && editor && editor->renderController() &&
                           editor->renderController()->renderer();

  zoomInAction->setEnabled(hasComp);
  zoomOutAction->setEnabled(hasComp);
  defaultZoomAction->setEnabled(hasComp);
  fitToScreenAction->setEnabled(hasComp);
  if (showRigOverlayAction) {
    showRigOverlayAction->setEnabled(hasViewport);
    if (editor && editor->renderController()) {
      const QSignalBlocker blocker(showRigOverlayAction);
      showRigOverlayAction->setChecked(
          editor->renderController()->isShowRigOverlay());
    }
  }
  if (showRigWeightMapAction) {
    showRigWeightMapAction->setEnabled(hasViewport);
    if (editor && editor->renderController()) {
      const QSignalBlocker blocker(showRigWeightMapAction);
      showRigWeightMapAction->setChecked(
          editor->renderController()->isLineDebugKindVisible(
              LineDebugKind::RigSkin));
    }
  }
  if (showOnionSkinAction) {
    showOnionSkinAction->setEnabled(hasViewport);
    if (editor && editor->renderController()) {
      const QSignalBlocker blocker(showOnionSkinAction);
      showOnionSkinAction->setChecked(
          editor->renderController()->isShowOnionSkin());
    }
  }
  if (showSafeMarginsAction) {
    showSafeMarginsAction->setEnabled(hasViewport);
    if (editor && editor->renderController()) {
      const QSignalBlocker blocker(showSafeMarginsAction);
      showSafeMarginsAction->setChecked(
          editor->renderController()->isShowSafeMargins());
    }
  }
  if (captureRigPoseAction) {
    captureRigPoseAction->setEnabled(hasViewport);
  }
  if (saveRigPoseSlotAction) {
    saveRigPoseSlotAction->setEnabled(hasViewport);
  }
  if (applyRigPoseSlotAction) {
    applyRigPoseSlotAction->setEnabled(hasViewport);
  }
  if (clearRigPoseSlotsAction) {
    clearRigPoseSlotsAction->setEnabled(hasViewport);
  }
  if (viewportBookmarkMenu) {
   viewportBookmarkMenu->setEnabled(hasViewport);
  }
  if (viewportTemplateMenu) {
   viewportTemplateMenu->setEnabled(hasViewport);
  }
  if (compareMenu) {
   compareMenu->setEnabled(hasViewport || hasComp);
  }
  
  resolutionMenu->setEnabled(hasComp);
  if (resFullAction) {
    resFullAction->setEnabled(hasComp);
  }
  if (resHalfAction) {
    resHalfAction->setEnabled(hasComp);
  }
  if (resThirdAction) {
    resThirdAction->setEnabled(hasComp);
  }
  if (resQuarterAction) {
    resQuarterAction->setEnabled(hasComp);
  }
  qualityPresetMenu->setEnabled(hasComp);
  if (ramCacheAction) {
    ramCacheAction->setEnabled(hasComp);
  }
  if (diskCacheAction) {
    diskCacheAction->setEnabled(hasComp);
  }
  if (hasComp) {
    if (auto* settings = ArtifactCore::ArtifactAppSettings::instance()) {
      const int percent = settings->previewResolutionPercent();
      if (resFullAction) {
        resFullAction->setChecked(percent >= 88);
      }
      if (resHalfAction) {
        resHalfAction->setChecked(percent >= 42 && percent < 88);
      }
      if (resThirdAction) {
        resThirdAction->setChecked(percent >= 28 && percent < 42);
      }
      if (resQuarterAction) {
        resQuarterAction->setChecked(percent < 28);
      }
      const QString quality = settings->previewQualityText().trimmed().toLower();
      if (qualityDraftAction) {
        const QSignalBlocker blocker(qualityDraftAction);
        qualityDraftAction->setChecked(quality.contains(QStringLiteral("draft")) ||
                                       quality.contains(QStringLiteral("fast")));
      }
      if (qualityPreviewAction) {
        const QSignalBlocker blocker(qualityPreviewAction);
        qualityPreviewAction->setChecked(
            !quality.contains(QStringLiteral("draft")) &&
            !quality.contains(QStringLiteral("fast")) &&
            !quality.contains(QStringLiteral("final")));
      }
      if (qualityFinalAction) {
        const QSignalBlocker blocker(qualityFinalAction);
        qualityFinalAction->setChecked(quality.contains(QStringLiteral("final")));
      }
      if (ramCacheAction) {
        const QSignalBlocker blocker(ramCacheAction);
        ramCacheAction->setChecked(settings->previewEnableRamCache());
      }
      if (diskCacheAction) {
        const QSignalBlocker blocker(diskCacheAction);
        diskCacheAction->setChecked(settings->previewEnableDiskCache());
      }
    }
  }
  
  showGridAction->setEnabled(hasComp);
  snapToGridAction->setEnabled(hasComp);
  showGuidesAction->setEnabled(hasComp);
  snapToGuidesAction->setEnabled(hasComp);
  showRulersAction->setEnabled(hasComp);
  rulerPercentAction->setEnabled(hasComp);
  originTopLeftAction->setEnabled(hasComp);
  originCenterAction->setEnabled(hasComp);
  originBottomLeftAction->setEnabled(hasComp);
  gizmoScaleUpAction->setEnabled(hasComp);
  gizmoScaleDownAction->setEnabled(hasComp);
  showCullingStatsAction->setEnabled(hasComp);
  showPixelGridAction->setEnabled(hasComp);
  showOutsideCompositionAction->setEnabled(hasComp);
  if (showRulersAction && hasViewport) {
    const bool showRuler = QSettings().value(
        QStringLiteral("viewport/showRuler"),
        editor->renderController()->isShowViewportRuler()).toBool();
    editor->renderController()->setShowViewportRuler(showRuler);
    const QSignalBlocker blocker(showRulersAction);
    showRulersAction->setChecked(showRuler);

    auto *controller = editor->renderController();
    const bool rulerPercent = QSettings().value(
        QStringLiteral("viewport/rulerPercent"),
        controller->viewportRulerUnit() ==
            CompositionRenderController::ViewportRulerUnit::Percent).toBool();
    controller->setViewportRulerUnit(
        rulerPercent ? CompositionRenderController::ViewportRulerUnit::Percent
                     : CompositionRenderController::ViewportRulerUnit::Pixels);
    {
      const QSignalBlocker percentBlocker(rulerPercentAction);
      rulerPercentAction->setChecked(rulerPercent);
    }

    const QString originKey = QSettings()
        .value(QStringLiteral("viewport/rulerOrigin"), QStringLiteral("topLeft"))
        .toString();
    using Origin = CompositionRenderController::ViewportOriginMode;
    const Origin origin =
        originKey == QStringLiteral("center")      ? Origin::Center
        : originKey == QStringLiteral("bottomLeft") ? Origin::BottomLeft
                                                    : Origin::TopLeft;
    controller->setViewportOriginMode(origin);
    {
      const QSignalBlocker topLeftBlocker(originTopLeftAction);
      const QSignalBlocker centerBlocker(originCenterAction);
      const QSignalBlocker bottomLeftBlocker(originBottomLeftAction);
      originTopLeftAction->setChecked(origin == Origin::TopLeft);
      originCenterAction->setChecked(origin == Origin::Center);
      originBottomLeftAction->setChecked(origin == Origin::BottomLeft);
    }

    const bool showCull = QSettings().value(
        QStringLiteral("viewport/showCullingStats"),
        controller->isShowViewportCullingStats()).toBool();
    controller->setShowViewportCullingStats(showCull);
    {
      const QSignalBlocker cullBlocker(showCullingStatsAction);
      showCullingStatsAction->setChecked(showCull);
    }

    const float gizmoScale = QSettings()
        .value(QStringLiteral("viewport/gizmoScale"), controller->gizmoScale())
        .toFloat();
    controller->setGizmoScale(gizmoScale);
  }
  if (viewportMagnifierAction) {
    const auto *appSettings = ArtifactCore::ArtifactAppSettings::instance();
    const QSignalBlocker blocker(viewportMagnifierAction);
    viewportMagnifierAction->setChecked(
        appSettings && appSettings->accessibilityViewportMagnifierEnabled());
  }
  if (viewportMagnifierFollowAction) {
    const auto *appSettings = ArtifactCore::ArtifactAppSettings::instance();
    const QSignalBlocker blocker(viewportMagnifierFollowAction);
    viewportMagnifierFollowAction->setChecked(
        appSettings &&
        appSettings->accessibilityViewportMagnifierFollowCursor());
  }
  if (hasViewport) {
    {
      const QSignalBlocker blocker(showPixelGridAction);
      showPixelGridAction->setChecked(editor->renderController()->isShowPixelGrid());
    }
    {
      const QSignalBlocker blocker(showOutsideCompositionAction);
      showOutsideCompositionAction->setChecked(
          editor->renderController()->isShowOutsideComposition());
    }
  }
  if (hasViewport) {
    const auto *appSettings = ArtifactCore::ArtifactAppSettings::instance();
    const bool showGrid = appSettings
        ? appSettings->compositionShowGrid()
        : editor->renderController()->isShowGrid();
    const bool snapGrid = appSettings
        ? appSettings->compositionGridSettings().snapToGrid
        : editor->renderController()->gridSettings().snapToGrid;
    editor->renderController()->setShowGrid(showGrid);
    auto grid = editor->renderController()->gridSettings();
    grid.snapToGrid = snapGrid;
    editor->renderController()->setGridSettings(grid);
    {
      const QSignalBlocker blocker(showGridAction);
      showGridAction->setChecked(showGrid);
    }
    {
      const QSignalBlocker blocker(snapToGridAction);
      snapToGridAction->setChecked(snapGrid);
    }
    const bool showGuides = QSettings().value(
        QStringLiteral("viewport/showGuides"),
        editor->renderController()->isShowGuides()).toBool();
    editor->renderController()->setShowGuides(showGuides);
    {
      const QSignalBlocker blocker(showGuidesAction);
      showGuidesAction->setChecked(showGuides);
    }
    const bool snapGuides = QSettings().value(
        QStringLiteral("viewport/snapGuides"),
        editor->renderController()->isSnapToGuides()).toBool();
    editor->renderController()->setSnapToGuides(snapGuides);
    {
      const QSignalBlocker blocker(snapToGuidesAction);
      snapToGuidesAction->setChecked(snapGuides);
    }
  }
  if (gridSettingsMenu) {
    gridSettingsMenu->setEnabled(hasComp);
  }
  if (hasComp) {
    if (auto *settings = ArtifactCore::ArtifactAppSettings::instance()) {
      const auto grid = settings->compositionGridSettings();
      const bool percentMode = QSettings().value(
          QStringLiteral("viewport/gridIntervalPercent"), false).toBool();
      const float percentInterval = normalizedGridPercentInterval(
          QSettings().value(
              QStringLiteral("viewport/gridMajorIntervalPercent"), 10.0)
              .toFloat());
      if (hasViewport && editor->renderController()) {
        editor->renderController()->setGridIntervalPercentMode(percentMode);
        editor->renderController()->setGridMajorIntervalPercent(percentInterval);
      }
      if (gridMajorIntervalAction) {
        const QString intervalText = percentMode
            ? QStringLiteral("%1%").arg(
                  QString::number(percentInterval, 'f', 2))
            : QStringLiteral("%1 px").arg(
                  QString::number(grid.majorInterval, 'f', 2));
        gridMajorIntervalAction->setText(
            TranslationManager::instance().tr(
                QStringLiteral("menu.view.grid_major_interval_value"),
                QStringLiteral("Change Major Interval… (%1)"))
                .arg(intervalText));
      }
      if (gridSubdivisionsAction) {
        gridSubdivisionsAction->setText(
            TranslationManager::instance().tr(QStringLiteral("menu.view.grid_subdivisions_value"), QStringLiteral("分割数を変更… (%1)")).arg(grid.subdivisions));
      }
      if (gridShowMajorAction) {
        const QSignalBlocker blocker(gridShowMajorAction);
        gridShowMajorAction->setChecked(grid.showMajor);
      }
      if (gridShowMinorAction) {
        const QSignalBlocker blocker(gridShowMinorAction);
        gridShowMinorAction->setChecked(grid.showMinor);
      }
      if (gridShowAxisAction) {
        const QSignalBlocker blocker(gridShowAxisAction);
        gridShowAxisAction->setChecked(grid.showAxis);
      }
      if (gridShowNumbersAction) {
        const QSignalBlocker blocker(gridShowNumbersAction);
        gridShowNumbersAction->setChecked(grid.showNumbers);
      }
      if (gridAutoStepAction && hasViewport) {
        const QSignalBlocker blocker(gridAutoStepAction);
        const bool enabled = QSettings().value(
            QStringLiteral("viewport/gridAutoStep"),
            editor->renderController()->isGridAutoStepEnabled()).toBool();
        editor->renderController()->setGridAutoStepEnabled(enabled);
        gridAutoStepAction->setChecked(enabled);
        const float target = QSettings().value(
            QStringLiteral("viewport/gridAutoTarget"),
            editor->renderController()->gridAutoStepTargetViewportInterval()).toFloat();
        editor->renderController()->setGridAutoStepTargetViewportInterval(target);
        if (gridAutoTargetAction) {
          gridAutoTargetAction->setText(TranslationManager::instance().tr(QStringLiteral("menu.view.zoom_dependent_interval_value"), QStringLiteral("ズーム連動間隔を変更… (%1 px)"))
                                            .arg(QString::number(target, 'f', 0)));
        }
      }
      if (gridPolarAction && hasViewport) {
        const QSignalBlocker blocker(gridPolarAction);
        const bool enabled = QSettings().value(
            QStringLiteral("viewport/gridPolar"),
            editor->renderController()->isGridPolarMode()).toBool();
        editor->renderController()->setGridPolarMode(enabled);
        gridPolarAction->setChecked(enabled);
      }
      if (gridIsometricAction && hasViewport) {
        const QSignalBlocker blocker(gridIsometricAction);
        const bool enabled = QSettings().value(
            QStringLiteral("viewport/gridIsometric"),
            editor->renderController()->isGridIsometricMode()).toBool();
        editor->renderController()->setGridIsometricMode(enabled);
        gridIsometricAction->setChecked(enabled);
      }
    }
  }
  useDisplayColorManagementAction->setEnabled(hasComp);
  if (openContentsViewerAction) {
   openContentsViewerAction->setEnabled(true);
  }
  if (openProjectPanelAction) {
   openProjectPanelAction->setEnabled(static_cast<bool>(mainWindow));
  }
  if (openColorPaletteAction) {
   openColorPaletteAction->setEnabled(true);
  }
  if (openColorScienceAction) {
   openColorScienceAction->setEnabled(true);
  }
  if (openReactiveEventEditorAction) {
   openReactiveEventEditorAction->setEnabled(true);
  }
 }

 void ArtifactViewMenu::Impl::refreshWorkspaceState()
 {
  if (workspaceModeActions_.isEmpty()) {
   return;
  }

  const auto* window = qobject_cast<ArtifactMainWindow*>(mainWindow);
  const WorkspaceMode mode = window ? window->workspaceMode() : WorkspaceMode::Default;
   for (QAction *action : workspaceModeActions_) {
   if (!action) {
    continue;
   }
   const bool checked = action->data().isValid() &&
                        action->data().toInt() == static_cast<int>(mode);
   action->setChecked(checked);
  }
 }

 void ArtifactViewMenu::Impl::refreshWorkspacePresetMenu()
 {
  if (!workspacePresetMenu) {
   return;
  }

  if (!mainWindow) {
   workspacePresetMenu->clear();
   workspacePresetMenu->setEnabled(false);
   cachedWorkspacePresetNames_.clear();
   return;
  }

  ArtifactWorkspaceManager manager;
  const QStringList presets = manager.presetNames();
  workspacePresetMenu->setEnabled(true);

  if (presets == cachedWorkspacePresetNames_ && !workspacePresetMenu->actions().isEmpty()) {
   return;
  }

  cachedWorkspacePresetNames_ = presets;
  workspacePresetMenu->clear();
  saveWorkspacePresetAction =
      workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_layout"), QStringLiteral("現在のレイアウトを保存...")));
  saveWorkspacePresetAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_save_layout.svg")));
  deleteWorkspacePresetAction =
      workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets_dialog"), QStringLiteral("プリセットを削除...")));
  deleteWorkspacePresetAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_delete.svg")));
  restoreWorkspaceSessionAction =
      workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.restore_last_session"), QStringLiteral("最後のセッションを復元")));
  restoreWorkspaceSessionAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_restore_session.svg")));
  resetWorkspaceLayoutAction =
      workspacePresetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.reset_layout"), QStringLiteral("デフォルトレイアウトにリセット")));
  resetWorkspaceLayoutAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_restore_session.svg")));

  QObject::connect(saveWorkspacePresetAction, &QAction::triggered, mainWindow,
                   [mw = mainWindow]() {
                     if (!mw) {
                       return;
                     }
                     const QString defaultName = QStringLiteral("Custom");
                     bool ok = false;
                     const QString presetName = QInputDialog::getText(
                                                    mw,
                                                    TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace"), QStringLiteral("ワークスペースを保存")),
                                                    TranslationManager::instance().tr(QStringLiteral("menu.view.enter_preset_name"), QStringLiteral("プリセット名を入力してください")),
                                                    QLineEdit::Normal, defaultName,
                                                    &ok)
                                                    .trimmed();
                     if (!ok || presetName.isEmpty()) {
                       return;
                     }
                     ArtifactWorkspaceManager manager;
                     if (!manager.savePreset(presetName, mw)) {
                       QMessageBox::warning(
                           mw, TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace"), QStringLiteral("ワークスペースを保存")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.save_workspace_failed"), QStringLiteral("ワークスペースの保存に失敗しました。")));
                     }
                   });

  QObject::connect(deleteWorkspacePresetAction, &QAction::triggered,
                   mainWindow, [mw = mainWindow]() {
                     if (!mw) {
                       return;
                     }
                     ArtifactWorkspaceManager manager;
                     const QStringList presets = manager.presetNames();
                     if (presets.isEmpty()) {
                       QMessageBox::information(
                           mw, TranslationManager::instance().tr(QStringLiteral("menu.view.workspace"), QStringLiteral("ワークスペース")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.no_deletable_presets"), QStringLiteral("削除できるプリセットがありません。")));
                       return;
                     }
                     bool ok = false;
                     const QString presetName = QInputDialog::getItem(
                         mw, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.select_preset_to_delete"), QStringLiteral("削除するプリセットを選択してください")),
                         presets, 0, false, &ok);
                     if (!ok || presetName.trimmed().isEmpty()) {
                       return;
                     }
                     const QString confirmMessage =
                         TranslationManager::instance().tr(QStringLiteral("menu.view.delete_preset_confirm"), QStringLiteral("プリセット「%1」を削除しますか？")).arg(presetName);
                     if (QMessageBox::question(
                             mw, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
                             confirmMessage, QMessageBox::Yes | QMessageBox::No,
                             QMessageBox::No) != QMessageBox::Yes) {
                       return;
                     }
                     if (!manager.deletePreset(presetName)) {
                       QMessageBox::warning(
                           mw, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_presets"), QStringLiteral("プリセットを削除")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.delete_preset_failed"), QStringLiteral("プリセットの削除に失敗しました。")));
                     }
                   });

  QObject::connect(restoreWorkspaceSessionAction, &QAction::triggered,
                   mainWindow, [mw = mainWindow]() {
                     if (!mw) {
                       return;
                     }
                     ArtifactWorkspaceManager manager;
                     if (!manager.restoreSession(mw)) {
                       QMessageBox::information(
                           mw, TranslationManager::instance().tr(QStringLiteral("menu.view.restore_workspace"), QStringLiteral("ワークスペースを復元")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.no_session_to_restore"), QStringLiteral("復元できるセッションがありません。")));
                     }
                   });

  QObject::connect(resetWorkspaceLayoutAction, &QAction::triggered,
                   mainWindow, [mw = mainWindow]() {
                     auto *typedMw = qobject_cast<ArtifactMainWindow*>(mw);
                     if (!typedMw) {
                       return;
                     }
                     if (!typedMw->resetDockManagerStateToDefault()) {
                       QMessageBox::information(
                           typedMw, TranslationManager::instance().tr(QStringLiteral("menu.view.workspace"), QStringLiteral("ワークスペース")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.reset_layout_failed"), QStringLiteral("デフォルトレイアウトを復元できません。")));
                     }
                   });

  workspacePresetMenu->addSeparator();

  if (presets.isEmpty()) {
   QAction* empty = workspacePresetMenu->addAction("(no presets)");
   empty->setIcon(QIcon(resolveIconPath("Studio/viewmenu_empty_state.svg")));
   empty->setEnabled(false);
   return;
  }

  for (const QString& preset : presets) {
   QAction* action = workspacePresetMenu->addAction(preset);
   action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_presets.svg")));
   action->setToolTip(QStringLiteral("Apply workspace preset: %1").arg(preset));
   action->setStatusTip(QStringLiteral("Restore the saved workspace layout"));
   QObject::connect(action, &QAction::triggered, mainWindow,
                    [mw = mainWindow, preset]() {
                     ArtifactWorkspaceManager manager;
                     if (!manager.restorePreset(preset, mw)) {
                      QMessageBox::warning(mw,
                                           TranslationManager::instance().tr(QStringLiteral("menu.view.workspace"), QStringLiteral("ワークスペース")),
                                           TranslationManager::instance().tr(QStringLiteral("menu.view.restore_preset_failed"), QStringLiteral("プリセットの復元に失敗しました。")));
                     }
                    });
  }
 }

 W_OBJECT_IMPL(ArtifactViewMenu)

 ArtifactViewMenu::ArtifactViewMenu(QWidget* parent/*=nullptr*/):QMenu(parent),impl_(new Impl(this))
 {
  setTitle(TranslationManager::instance().tr(QStringLiteral("menu.view.label"), QStringLiteral("表示(&V)")));
  setTearOffEnabled(false);
  impl_->refreshEnabledState();
 }

 ArtifactViewMenu::~ArtifactViewMenu()
 {
  delete impl_;
 }

 void ArtifactViewMenu::registerView(const QString& name, QWidget* view)
 {
  if (!impl_ || !impl_->windowPanelsMenu || !view) return;

  QAction* action = impl_->windowPanelsMenu->addAction(name);
  action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
  action->setCheckable(true);
  action->setChecked(view->isVisible());
  action->setToolTip(QStringLiteral("Toggle panel: %1").arg(name));
  action->setStatusTip(QStringLiteral("Show or hide the panel window"));

  QPointer<QWidget> guardedView(view);
  QObject::connect(action, &QAction::toggled, this, [guardedView](bool checked) {
   if (!guardedView) return;
   guardedView->setVisible(checked);
   if (checked) {
    guardedView->raise();
    guardedView->activateWindow();
   }
  });

  QObject::connect(view, &QWidget::destroyed, this, [this, action]() {
   if (impl_ && impl_->windowPanelsMenu && action) {
    impl_->windowPanelsMenu->removeAction(action);
   }
   if (action) {
    action->deleteLater();
   }
  });

  auto syncAction = [action, guardedView]() {
   if (!action || !guardedView) return;
   const bool vis = guardedView->isVisible();
   if (action->isChecked() != vis) {
    action->setChecked(vis);
   }
  };

  if (view->isWindow()) {
   QObject::connect(view, &QWidget::windowTitleChanged, this, [action](const QString& t) {
    if (action && !t.isEmpty()) action->setText(t);
   });
  }

  QObject::connect(action, &QAction::hovered, this, [syncAction]() mutable {
   syncAction();
  });
 }

 void ArtifactViewMenu::setMainWindow(QWidget* mw)
 {
  impl_->mainWindow = mw;
  if (impl_) {
   impl_->cachedWorkspacePresetNames_.clear();
   impl_->cachedDockTitles_.clear();
   impl_->refreshWorkspaceState();
  }
 }

CompositionRenderController* ArtifactViewMenu::Impl::exposureController() const
{
  auto* editor = activeCompositionEditor(
      mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
  return editor ? editor->renderController() : nullptr;
}

void ArtifactViewMenu::Impl::refreshViewportExposurePanel()
{
  if (!viewportExposurePanel_) {
    return;
  }
  auto* controller = exposureController();
  swapViewportLookButton_->setEnabled(
      controller && viewportLookController_.data() == controller);
  if (!controller) {
    viewportExposurePanel_->setEnabled(false);
    return;
  }
  viewportExposurePanel_->setEnabled(true);
  // Block signals so reading the controller does not write the values back.
  const QSignalBlocker gainBlocker(viewportExposureGainSlider_);
  const QSignalBlocker gammaBlocker(viewportExposureGammaSlider_);
  const QSignalBlocker saturationBlocker(viewportExposureSaturationSlider_);
  const QSignalBlocker enabledBlocker(viewportExposureEnabledCheckBox_);
  viewportExposureGainSlider_->setValue(
      qRound(controller->viewportExposureGain()));
  viewportExposureGammaSlider_->setValue(
      qRound(controller->viewportExposureGamma() * 10.0f));
  viewportExposureSaturationSlider_->setValue(
      qRound(controller->viewportExposureSaturation() * 10.0f));
  viewportClippingWarningsCheckBox_->setChecked(
      controller->isViewportClippingWarningsEnabled());
  viewportClippingUnderSlider_->setValueFromModel(
      qRound(controller->viewportClippingUnderThreshold() * 1000.0f));
  viewportClippingOverSlider_->setValueFromModel(
      qRound(controller->viewportClippingOverThreshold() * 1000.0f));
  viewportExposureEnabledCheckBox_->setChecked(
      controller->isViewportExposureEnabled());
  viewportExposureGainValueLabel_->setText(
      QStringLiteral("%1").arg(controller->viewportExposureGain(), 0, 'f', 1));
  viewportExposureGammaValueLabel_->setText(
      QStringLiteral("%1").arg(controller->viewportExposureGamma(), 0, 'f', 2));
  viewportExposureSaturationValueLabel_->setText(QStringLiteral("%1").arg(
      controller->viewportExposureSaturation(), 0, 'f', 2));
  viewportClippingUnderValueLabel_->setText(QStringLiteral("%1").arg(
      controller->viewportClippingUnderThreshold(), 0, 'f', 3));
  viewportClippingOverValueLabel_->setText(QStringLiteral("%1").arg(
      controller->viewportClippingOverThreshold(), 0, 'f', 3));
  const bool enabled = controller->isViewportExposureEnabled();
  viewportExposureGainSlider_->setEnabled(enabled);
  viewportExposureGammaSlider_->setEnabled(enabled);
  viewportExposureSaturationSlider_->setEnabled(enabled);
  const bool clippingEnabled = controller->isViewportClippingWarningsEnabled();
  viewportClippingUnderSlider_->setEnabled(clippingEnabled);
  viewportClippingOverSlider_->setEnabled(clippingEnabled);
}

void ArtifactViewMenu::Impl::buildViewportExposureMenu(QMenu* exposureMenu,
                                                        QMenu* owner)
{
  if (!exposureMenu || !owner) {
    return;
  }
  auto* panel = new QWidget(owner);
  panel->setObjectName(QStringLiteral("viewportExposurePanel"));
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(8, 6, 8, 6);
  viewportExposurePanel_ = panel;

  auto* note = new QLabel(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.viewport_exposure.note"),
          QStringLiteral("表示のみ。出力・カラーSampler・スコープには影響しません。")),
      panel);
  note->setWordWrap(true);
  layout->addWidget(note);

  auto* lookRow = new QHBoxLayout();
  auto* saveLookButton = new ViewportCallbackButton(panel);
  saveLookButton->setText(TranslationManager::instance().tr(
      QStringLiteral("menu.view.viewport_look.save"), QStringLiteral("比較用ルックを記憶")));
  lookRow->addWidget(saveLookButton);
  swapViewportLookButton_ = new ViewportCallbackButton(panel);
  swapViewportLookButton_->setText(TranslationManager::instance().tr(
      QStringLiteral("menu.view.viewport_look.swap"), QStringLiteral("現在と記憶を切り替え")));
  lookRow->addWidget(swapViewportLookButton_);
  layout->addLayout(lookRow);
  saveLookButton->onActivate = [this] {
    if (auto* controller = exposureController()) {
      viewportLookController_ = controller;
      viewportReferenceLook_ = captureViewportLook(*controller);
    }
    refreshViewportExposurePanel();
  };
  swapViewportLookButton_->onActivate = [this] {
    auto* controller = exposureController();
    if (!controller || viewportLookController_.data() != controller) {
      refreshViewportExposurePanel();
      return;
    }
    const auto reference = viewportReferenceLook_;
    viewportReferenceLook_ = captureViewportLook(*controller);
    controller->setViewportExposureGain(reference.gain);
    controller->setViewportExposureGamma(reference.gamma);
    controller->setViewportExposureSaturation(reference.saturation);
    controller->setViewportExposureEnabled(reference.enabled);
    refreshViewportExposurePanel();
  };

  viewportExposureEnabledCheckBox_ = new QCheckBox(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.viewport_exposure.enabled"),
          QStringLiteral("露出調整を有効化")),
      panel);
  viewportExposureEnabledCheckBox_->setAccessibleName(
      QStringLiteral("Enable viewport exposure"));
  viewportExposureEnabledCheckBox_->setAccessibleDescription(
      QStringLiteral("Turn the display-only exposure stage on or off"));
  layout->addWidget(viewportExposureEnabledCheckBox_);

  // gain is in stops (-6..+6); gamma (0..5) and saturation (0..4) use integer
  // slider tenths so the neutral value 1.0 is exactly representable.
  const auto addRow = [this, panel, layout](const QString& text,
                                           const QString& accessibleName,
                                           const QString& description,
                                           int minimum, int maximum,
                                           int defaultValue, QSlider*& slider,
                                           QLabel*& valueLabel) {
    auto* row = new QHBoxLayout();
    auto* label = new QLabel(text, panel);
    label->setMinimumWidth(72);
    row->addWidget(label);
    slider = new QSlider(Qt::Horizontal, panel);
    slider->setRange(minimum, maximum);
    slider->setValue(defaultValue);
    slider->setSingleStep(1);
    slider->setPageStep(1);
    slider->setAccessibleName(accessibleName);
    slider->setAccessibleDescription(description);
    slider->setToolTip(description);
    row->addWidget(slider, 1);
    valueLabel = new QLabel(panel);
    valueLabel->setMinimumWidth(44);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // gain defaults to 0 stops; gamma and saturation default to the neutral 1.0.
    valueLabel->setText(defaultValue == 0 ? QStringLiteral("0.0")
                                          : QStringLiteral("1.00"));
    row->addWidget(valueLabel);
    layout->addLayout(row);
  };

  addRow(QStringLiteral("Gain"), QStringLiteral("Viewport exposure gain"),
         QStringLiteral("Display gain in stops, from -6 to +6"),
         -6, 6, 0, viewportExposureGainSlider_, viewportExposureGainValueLabel_);
  addRow(QStringLiteral("Gamma"), QStringLiteral("Viewport exposure gamma"),
         QStringLiteral("Display gamma from 0 to 5, 1 is neutral"),
         0, 50, 10, viewportExposureGammaSlider_, viewportExposureGammaValueLabel_);
  addRow(QStringLiteral("Saturation"),
         QStringLiteral("Viewport exposure saturation"),
         QStringLiteral("Display saturation from 0 to 4, 1 is neutral"),
         0, 40, 10, viewportExposureSaturationSlider_,
         viewportExposureSaturationValueLabel_);

  viewportClippingWarningsCheckBox_ =
      new ViewportClippingCheckBox(panel);
  viewportClippingWarningsCheckBox_->setText(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.viewport_clipping_warnings.enabled"),
          QStringLiteral("クリッピング警告を表示")));
  viewportClippingWarningsCheckBox_->setAccessibleName(
      QStringLiteral("Viewport clipping warnings"));
  viewportClippingWarningsCheckBox_->setAccessibleDescription(
      QStringLiteral("Show underexposed areas in blue and overexposed areas in red"));
  viewportClippingWarningsCheckBox_->setToolTip(
      QStringLiteral("Display-only false-color warning; does not change output or sampled values"));
  layout->addWidget(viewportClippingWarningsCheckBox_);
  auto* clippingThresholdNote = new QLabel(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.viewport_clipping_warnings.note"),
          QStringLiteral("青は暗部、赤は明部。閾値は線形値です。")),
      panel);
  clippingThresholdNote->setWordWrap(true);
  layout->addWidget(clippingThresholdNote);

  const auto addThresholdRow = [panel, layout](
                                   const QString& labelText,
                                   const QString& accessibleName,
                                   const QString& description,
                                   int maximum, int defaultValue,
                                   ViewportPreferenceSlider*& slider,
                                   QLabel*& valueLabel) {
    auto* row = new QHBoxLayout();
    auto* label = new QLabel(labelText, panel);
    label->setMinimumWidth(72);
    row->addWidget(label);
    slider = new ViewportPreferenceSlider(panel);
    slider->setRange(0, maximum);
    slider->setValue(defaultValue);
    slider->setSingleStep(1);
    slider->setPageStep(10);
    slider->setAccessibleName(accessibleName);
    slider->setAccessibleDescription(description);
    slider->setToolTip(description);
    row->addWidget(slider, 1);
    valueLabel = new QLabel(panel);
    valueLabel->setMinimumWidth(44);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    valueLabel->setText(QStringLiteral("%1").arg(defaultValue / 1000.0, 0, 'f', 3));
    row->addWidget(valueLabel);
    layout->addLayout(row);
  };
  addThresholdRow(TranslationManager::instance().tr(
                      QStringLiteral("menu.view.viewport_clipping_warnings.under"),
                      QStringLiteral("Under")),
                  QStringLiteral("Underexposure warning threshold"),
                  QStringLiteral("Blue warning for luminance at or below this linear value"),
                  1000, 10, viewportClippingUnderSlider_,
                  viewportClippingUnderValueLabel_);
  addThresholdRow(TranslationManager::instance().tr(
                      QStringLiteral("menu.view.viewport_clipping_warnings.over"),
                      QStringLiteral("Over")),
                  QStringLiteral("Overexposure warning threshold"),
                  QStringLiteral("Red warning for any linear color channel at or above this value"),
                  4000, 1000, viewportClippingOverSlider_,
                  viewportClippingOverValueLabel_);

  // Resolve the controller on every interaction so switching compositions does
  // not leave the panel bound to a stale controller.
  QObject::connect(viewportExposureEnabledCheckBox_, &QCheckBox::toggled, owner,
                   [this](bool checked) {
                     if (auto* controller = exposureController()) {
                       controller->setViewportExposureEnabled(checked);
                     }
                   });
  QObject::connect(
      viewportExposureGainSlider_, &QSlider::valueChanged, owner,
      [this](int value) {
        if (auto* controller = exposureController()) {
          controller->setViewportExposureGain(static_cast<float>(value));
        }
        viewportExposureGainValueLabel_->setText(
            QStringLiteral("%1").arg(static_cast<double>(value), 0, 'f', 1));
      });
  QObject::connect(
      viewportExposureGammaSlider_, &QSlider::valueChanged, owner,
      [this](int value) {
        if (auto* controller = exposureController()) {
          controller->setViewportExposureGamma(
              static_cast<float>(value) / 10.0f);
        }
        viewportExposureGammaValueLabel_->setText(
            QStringLiteral("%1").arg(value / 10.0, 0, 'f', 2));
      });
  QObject::connect(
      viewportExposureSaturationSlider_, &QSlider::valueChanged, owner,
      [this](int value) {
        if (auto* controller = exposureController()) {
          controller->setViewportExposureSaturation(
              static_cast<float>(value) / 10.0f);
        }
        viewportExposureSaturationValueLabel_->setText(
            QStringLiteral("%1").arg(value / 10.0, 0, 'f', 2));
      });

  viewportClippingWarningsCheckBox_->onChange = [this](bool enabled) {
    if (auto* controller = exposureController()) {
      controller->setViewportClippingWarningsEnabled(enabled);
    }
    viewportClippingUnderSlider_->setEnabled(enabled);
    viewportClippingOverSlider_->setEnabled(enabled);
  };
  viewportClippingUnderSlider_->onChange = [this](int value) {
    const float threshold = static_cast<float>(value) / 1000.0f;
    if (auto* controller = exposureController()) {
      controller->setViewportClippingUnderThreshold(threshold);
    }
    viewportClippingUnderValueLabel_->setText(
        QStringLiteral("%1").arg(threshold, 0, 'f', 3));
  };
  viewportClippingOverSlider_->onChange = [this](int value) {
    const float threshold = static_cast<float>(value) / 1000.0f;
    if (auto* controller = exposureController()) {
      controller->setViewportClippingOverThreshold(threshold);
    }
    viewportClippingOverValueLabel_->setText(
        QStringLiteral("%1").arg(threshold, 0, 'f', 3));
  };

  auto* panelAction = new QWidgetAction(exposureMenu);
  panelAction->setDefaultWidget(panel);
  exposureMenu->addAction(panelAction);
  exposureMenu->addSeparator();

  // Reset is a plain QAction, so it needs no new signal/slot wiring.
  auto* resetAction = exposureMenu->addAction(
      TranslationManager::instance().tr(
          QStringLiteral("menu.view.viewport_exposure.reset"),
          QStringLiteral("露出調整をリセット(&R)")));
  resetAction->setToolTip(QStringLiteral("Reset exposure to neutral"));
  QObject::connect(resetAction, &QAction::triggered, owner, [this] {
    if (auto* controller = exposureController()) {
      controller->setViewportExposureGain(0.0f);
      controller->setViewportExposureGamma(1.0f);
      controller->setViewportExposureSaturation(1.0f);
      controller->setViewportClippingWarningsEnabled(false);
      controller->setViewportClippingUnderThreshold(0.01f);
      controller->setViewportClippingOverThreshold(1.0f);
    }
    refreshViewportExposurePanel();
  });

  QObject::connect(exposureMenu, &QMenu::aboutToShow, owner,
                   [this] { refreshViewportExposurePanel(); });

  refreshViewportExposurePanel();
}

void ArtifactViewMenu::Impl::rebuildWindowPanelsMenu()
{
 if (!windowPanelsMenu || !mainWindow) return;

  const auto* artifactWindow = asArtifactMainWindow(mainWindow);
  const QStringList titles = dockTitles(mainWindow);
  const QStringList dockIds = artifactWindow ? artifactWindow->dockIds() : titles;
  const auto displayTitle = [artifactWindow](const QString& dockId) {
    if (!artifactWindow) return dockId;
    const QString title = artifactWindow->dockDisplayTitle(dockId);
    return title.isEmpty() ? dockId : title;
  };
  const auto normalizeDockIds = [artifactWindow, &dockIds](
                                   const QStringList& storedIds) {
    QStringList normalized;
    for (const QString& storedId : storedIds) {
      const QString dockId = artifactWindow
                                 ? artifactWindow->resolveDockId(storedId)
                                 : (dockIds.contains(storedId) ? storedId : QString{});
      if (!dockId.isEmpty() && !normalized.contains(dockId)) {
        normalized.append(dockId);
      }
    }
    return normalized;
  };
  cachedDockTitles_ = titles;
  windowPanelsMenu->clear();

  // Commands that can create a utility surface on demand live beside the
  // registry-backed panel controls, rather than crowding View's top level.
  auto *utilityPanelsMenu = windowPanelsMenu->addMenu(
      TranslationManager::instance().tr(QStringLiteral("menu.view.utility_panel"), QStringLiteral("ユーティリティパネル")));
  if (openContentsViewerAction) utilityPanelsMenu->addAction(openContentsViewerAction);
  if (openProjectPanelAction) utilityPanelsMenu->addAction(openProjectPanelAction);
  if (openColorPaletteAction) utilityPanelsMenu->addAction(openColorPaletteAction);
  if (openEffectPaletteAction) utilityPanelsMenu->addAction(openEffectPaletteAction);
  if (openColorScienceAction) utilityPanelsMenu->addAction(openColorScienceAction);
  if (newBrowserAction) {
    utilityPanelsMenu->addSeparator();
    utilityPanelsMenu->addAction(newBrowserAction);
  }
  windowPanelsMenu->addSeparator();

  QSettings dockSettings;
  const QString favoriteKey = QStringLiteral("Workspace/FavoriteDockIds");
  const QString recentKey = QStringLiteral("Workspace/RecentDockIds");
  const QStringList storedFavorites = dockSettings.value(favoriteKey).toStringList();
  const QStringList favorites = normalizeDockIds(storedFavorites);
  if (favorites != storedFavorites) {
    dockSettings.setValue(favoriteKey, favorites);
  }
  const QStringList storedRecent = dockSettings.value(recentKey).toStringList();
  const QStringList recent = normalizeDockIds(storedRecent);
  if (recent != storedRecent) {
    dockSettings.setValue(recentKey, recent);
  }

  auto *recentMenu = windowPanelsMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.recent_panels_list"), QStringLiteral("最近使ったパネル")));
  auto *favoriteMenu = windowPanelsMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.favorite"), QStringLiteral("お気に入り")));
  recentMenu->setAccessibleName(QStringLiteral("Recently used panels"));
  recentMenu->setAccessibleDescription(QStringLiteral("Activate a recently used registered dock panel"));
  favoriteMenu->setAccessibleName(QStringLiteral("Favorite panels"));
  favoriteMenu->setAccessibleDescription(QStringLiteral("Activate or favorite registered dock panels"));
  const auto addActivationAction = [this, displayTitle](QMenu* target,
                                                          const QString& dockId) {
    const QString title = displayTitle(dockId);
    QAction* action = target->addAction(title);
    action->setToolTip(QStringLiteral("Show panel: %1").arg(title));
    action->setStatusTip(QStringLiteral("Show and activate the dock panel"));
    QObject::connect(action, &QAction::triggered, mainWindow,
                     [mw = mainWindow, dockId]() {
                       setDockVisible(mw, dockId, true);
                       activateDock(mw, dockId);
                       QSettings settings;
                       QStringList ids = settings.value(
                           QStringLiteral("Workspace/RecentDockIds")).toStringList();
                       ids.removeAll(dockId);
                       ids.prepend(dockId);
                       while (ids.size() > 8) ids.removeLast();
                       settings.setValue(QStringLiteral("Workspace/RecentDockIds"), ids);
                     });
  };
  int recentCount = 0;
  for (const auto& dockId : recent) {
    if (dockIds.contains(dockId) && recentCount++ < 8) {
      addActivationAction(recentMenu, dockId);
    }
  }
  if (recentMenu->actions().isEmpty()) {
    recentMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_empty"), QStringLiteral("(なし)")))->setEnabled(false);
  }
  for (const auto& dockId : dockIds) {
    const QString title = displayTitle(dockId);
    QAction* action = favoriteMenu->addAction(title);
    action->setCheckable(true);
    action->setChecked(favorites.contains(dockId));
    action->setToolTip(QStringLiteral("Favorite panel: %1").arg(title));
    action->setStatusTip(QStringLiteral("Toggle whether the panel is a favorite"));
    QObject::connect(action, &QAction::triggered, mainWindow,
                     [dockId](bool checked) {
                       QSettings settings;
                       QStringList ids = settings.value(
                           QStringLiteral("Workspace/FavoriteDockIds")).toStringList();
                       ids.removeAll(dockId);
                       if (checked) ids.append(dockId);
                       settings.setValue(QStringLiteral("Workspace/FavoriteDockIds"), ids);
                     });
  }
  if (favoriteMenu->actions().isEmpty()) {
    favoriteMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_empty"), QStringLiteral("(なし)")))->setEnabled(false);
  }
  windowPanelsMenu->addSeparator();

  auto *addPanelMenu = windowPanelsMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.add_panel"), QStringLiteral("パネルを追加／再表示")));
  addPanelMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
  addPanelMenu->setAccessibleName(QStringLiteral("Add or restore panel"));
  addPanelMenu->setAccessibleDescription(QStringLiteral("Show and activate a registered dock panel"));
  const auto categoryForDock = [](const QString& title) {
    const QString lower = title.toLower();
    if (lower.contains(QStringLiteral("project")) || lower.contains(QStringLiteral("asset"))) return QStringLiteral("Project / Assets");
    if (lower.contains(QStringLiteral("inspector")) || lower.contains(QStringLiteral("property")) || lower.contains(QStringLiteral("component")) || lower.contains(QStringLiteral("effect"))) return QStringLiteral("Editing");
    if (lower.contains(QStringLiteral("timeline")) || lower.contains(QStringLiteral("dope")) || lower.contains(QStringLiteral("curve"))) return QStringLiteral("Animation");
    if (lower.contains(QStringLiteral("render")) || lower.contains(QStringLiteral("preview")) || lower.contains(QStringLiteral("profiler")) || lower.contains(QStringLiteral("debug"))) return QStringLiteral("Render / Diagnostics");
    return QStringLiteral("Other");
  };
  QHash<QString, QMenu*> categoryMenus;
  for (const QString& dockId : dockIds) {
   const QString title = displayTitle(dockId);
   const QString category = categoryForDock(title);
   QMenu* categoryMenu = categoryMenus.value(category, nullptr);
   if (!categoryMenu) {
    categoryMenu = addPanelMenu->addMenu(category);
    categoryMenu->setAccessibleName(QStringLiteral("Panels: %1").arg(category));
    categoryMenu->setAccessibleDescription(QStringLiteral("Show panels in this category"));
    categoryMenus.insert(category, categoryMenu);
   }
   QAction* addAction = categoryMenu->addAction(title);
   addAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   addAction->setToolTip(QStringLiteral("Show and activate %1").arg(title));
   addAction->setToolTip(QStringLiteral("Add panel: %1").arg(title));
   addAction->setStatusTip(QStringLiteral("Show and activate the dock panel"));
   QObject::connect(addAction, &QAction::triggered, mainWindow,
                    [mw = mainWindow, dockId]() {
                      setDockVisible(mw, dockId, true);
                      activateDock(mw, dockId);
                    });
  }
  if (dockIds.isEmpty()) {
   QAction* none = addPanelMenu->addAction("(no panels)");
   none->setEnabled(false);
  }
  windowPanelsMenu->addSeparator();

  for (const QString& dockId : dockIds) {
   const QString title = displayTitle(dockId);
   QAction* action = windowPanelsMenu->addAction(title);
   action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   action->setCheckable(true);
   action->setChecked(isDockVisible(mainWindow, dockId));
   action->setToolTip(QStringLiteral("Toggle panel: %1").arg(title));
   action->setStatusTip(QStringLiteral("Show or hide the dock panel"));

   QObject::connect(action, &QAction::triggered, mainWindow, [mw = mainWindow, dockId](bool checked) {
    setDockVisible(mw, dockId, checked);
    if (checked) {
     activateDock(mw, dockId);
    }
   });
  }

  auto *pinMenu = windowPanelsMenu->addMenu(TranslationManager::instance().tr(QStringLiteral("menu.view.pin"), QStringLiteral("ピン留め")));
  pinMenu->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
  pinMenu->setAccessibleName(QStringLiteral("Pin Panels"));
  pinMenu->setAccessibleDescription(QStringLiteral("Pin or unpin dock panels"));
  for (const QString &dockId : dockIds) {
   const QString title = displayTitle(dockId);
   QAction *pinAction = pinMenu->addAction(title);
   pinAction->setCheckable(true);
   pinAction->setChecked(isDockPinned(mainWindow, dockId));
   pinAction->setToolTip(QStringLiteral("Pin panel: %1").arg(title));
   pinAction->setStatusTip(QStringLiteral("Pin or unpin the dock panel"));
   QObject::connect(pinAction, &QAction::toggled, mainWindow,
                    [mw = mainWindow, dockId](bool pinned) {
                      setDockPinned(mw, dockId, pinned);
                    });
  }

  if (dockIds.isEmpty()) {
   QAction* none = windowPanelsMenu->addAction("(no panels)");
   none->setIcon(QIcon(resolveIconPath("Studio/viewmenu_empty_state.svg")));
   none->setEnabled(false);
  }
}

void ArtifactViewMenu::Impl::refreshViewportBookmarkMenu()
{
  if (!viewportBookmarkMenu || !menu_) {
  return;
  }

 viewportBookmarkMenu->clear();
 saveViewportBookmarkAction =
     viewportBookmarkMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_camera"), QStringLiteral("現在のカメラを保存...")));
 saveViewportBookmarkAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_save.svg")));
 saveViewportBookmarkAction->setToolTip("Store the current camera / viewport state under a name");
 saveViewportBookmarkAction->setToolTip(QStringLiteral("Save Current Camera as Bookmark"));
 saveViewportBookmarkAction->setStatusTip(QStringLiteral("Store the current camera and viewport state under a name"));
 deleteViewportBookmarkAction =
     viewportBookmarkMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.delete_camera_bookmark_dots"), QStringLiteral("カメラブックマークを削除...")));
 deleteViewportBookmarkAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_delete.svg")));
 deleteViewportBookmarkAction->setToolTip("Remove a saved camera / viewport bookmark");
 deleteViewportBookmarkAction->setToolTip(QStringLiteral("Delete Camera Bookmark"));
 deleteViewportBookmarkAction->setStatusTip(QStringLiteral("Remove a saved camera and viewport bookmark"));

 QObject::connect(saveViewportBookmarkAction, &QAction::triggered, menu_,
                   [this]() {
                    QWidget* dialogParent = mainWindow
                                                ? static_cast<QWidget*>(mainWindow)
                                                : static_cast<QWidget*>(menu_);
                   if (!dialogParent) {
                    return;
                   }
                   auto* editor = activeCompositionEditor(dialogParent);
                   const auto comp = currentViewportComposition(editor);
                   if (!editor || !comp) {
                    QMessageBox::information(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_not_found"), QStringLiteral("保存先のコンポジションまたは viewport が見つかりません。")));
                    return;
                   }

                   const auto state = currentViewportBookmarkState(editor);
                   if (!state) {
                    QMessageBox::warning(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_state_not_found"), QStringLiteral("現在の viewport 状態を取得できませんでした。")));
                    return;
                   }

                   bool ok = false;
                   const QString defaultName = QStringLiteral("Bookmark");
                   const QString bookmarkName = QInputDialog::getText(
                       dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.save_camera_bookmark"), QStringLiteral("Camera ブックマークを保存")),
                       TranslationManager::instance().tr(QStringLiteral("menu.view.enter_bookmark_name"), QStringLiteral("ブックマーク名を入力してください")), QLineEdit::Normal,
                       defaultName, &ok)
                                                    .trimmed();
                   if (!ok || bookmarkName.isEmpty()) {
                    return;
                   }

                   ViewportBookmarkEntry entry = *state;
                   entry.name = bookmarkName;
                   ViewportBookmarkStore store;
                   if (!store.saveBookmark(comp->id().toString(), entry)) {
                    QMessageBox::warning(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.save_bookmark_failed"), QStringLiteral("ブックマークの保存に失敗しました。")));
                   }
                  });

 QObject::connect(deleteViewportBookmarkAction, &QAction::triggered, menu_,
                   [this]() {
                    QWidget* dialogParent = mainWindow
                                                ? static_cast<QWidget*>(mainWindow)
                                                : static_cast<QWidget*>(menu_);
                   if (!dialogParent) {
                    return;
                   }
                   const auto comp = currentViewportComposition(
                       activeCompositionEditor(dialogParent));
                   if (!comp) {
                    QMessageBox::information(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.composition_not_found"), QStringLiteral("削除対象のコンポジションが見つかりません。")));
                    return;
                   }

                   ViewportBookmarkStore store;
                   const QStringList names = store.bookmarkNames(comp->id().toString());
                   if (names.isEmpty()) {
                    QMessageBox::information(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.no_deletable_bookmarks"), QStringLiteral("削除できるブックマークがありません。")));
                    return;
                   }

                   bool ok = false;
                   const QString bookmarkName = QInputDialog::getItem(
                       dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark_delete"), QStringLiteral("Camera ブックマークを削除")),
                       TranslationManager::instance().tr(QStringLiteral("menu.view.select_bookmark_to_delete"), QStringLiteral("削除するブックマークを選択してください")), names, 0, false,
                       &ok);
                   if (!ok || bookmarkName.trimmed().isEmpty()) {
                    return;
                   }

                   const QString confirmMessage =
                       TranslationManager::instance().tr(QStringLiteral("menu.view.delete_bookmark_confirm"), QStringLiteral("ブックマーク「%1」を削除しますか？")).arg(bookmarkName);
                   if (QMessageBox::question(
                           dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark_delete"), QStringLiteral("Camera ブックマークを削除")),
                           confirmMessage, QMessageBox::Yes | QMessageBox::No,
                           QMessageBox::No) != QMessageBox::Yes) {
                    return;
                   }

                   if (!store.deleteBookmark(comp->id().toString(), bookmarkName)) {
                    QMessageBox::warning(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.delete_bookmark_failed"), QStringLiteral("ブックマークの削除に失敗しました。")));
                   }
                  });

 const auto editor =
     activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
 const auto comp = currentViewportComposition(editor);
 const QString compositionId = comp ? comp->id().toString() : QString();
 ViewportBookmarkStore store;
 const QStringList names =
     comp ? store.bookmarkNames(compositionId) : QStringList{};

 viewportBookmarkMenu->addSeparator();

 if (!editor || !comp || names.isEmpty()) {
  QAction* empty = viewportBookmarkMenu->addAction("(no bookmarks)");
  empty->setIcon(QIcon(resolveIconPath("Studio/viewmenu_empty_state.svg")));
  empty->setEnabled(false);
  return;
 }

 for (const QString& bookmarkName : names) {
  QAction* action = viewportBookmarkMenu->addAction(bookmarkName);
  action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
  action->setToolTip(QStringLiteral("Restore camera bookmark: %1").arg(bookmarkName));
  action->setStatusTip(QStringLiteral("Restore the saved camera and viewport state"));
  QObject::connect(action, &QAction::triggered, menu_,
                    [this, bookmarkName, compositionId]() {
                     QWidget* dialogParent = mainWindow
                                                 ? static_cast<QWidget*>(mainWindow)
                                                 : static_cast<QWidget*>(menu_);
                    if (!dialogParent) {
                     return;
                    }
                    auto* editor = activeCompositionEditor(dialogParent);
                    if (!editor) {
                     QMessageBox::information(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.restore_viewport_not_found"), QStringLiteral("復元先の viewport が見つかりません。")));
                     return;
                    }
                    ViewportBookmarkStore store;
                    const auto entry = store.bookmark(compositionId, bookmarkName);
                    if (!entry) {
                     QMessageBox::warning(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.load_bookmark_failed"), QStringLiteral("ブックマーク「%1」を読み込めませんでした。"))
                             .arg(bookmarkName));
                     return;
                    }
                   if (!applyViewportBookmarkState(editor, *entry)) {
                     QMessageBox::warning(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.camera_bookmark"), QStringLiteral("Camera ブックマーク")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.restore_bookmark_failed"), QStringLiteral("ブックマーク「%1」の復元に失敗しました。"))
                             .arg(bookmarkName));
                    }
                   });
 }
}

void ArtifactViewMenu::Impl::refreshViewportTemplateMenu()
{
 if (!viewportTemplateMenu || !menu_) {
  return;
 }

 viewportTemplateMenu->clear();
 saveViewportTemplateAction =
     viewportTemplateMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_view_settings"), QStringLiteral("現在のビュー設定を保存...")));
 saveViewportTemplateAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_save.svg")));
 saveViewportTemplateAction->setToolTip(QStringLiteral("Save Current View Settings"));
 saveViewportTemplateAction->setStatusTip(QStringLiteral("Store the current view settings under a name"));
 deleteViewportTemplateAction =
     viewportTemplateMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.delete_view_settings"), QStringLiteral("ビュー設定を削除...")));
 deleteViewportTemplateAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_delete.svg")));
 deleteViewportTemplateAction->setToolTip(QStringLiteral("Delete View Settings Template"));
 deleteViewportTemplateAction->setStatusTip(QStringLiteral("Remove a saved view settings template"));

 QObject::connect(saveViewportTemplateAction, &QAction::triggered, menu_,
                   [this]() {
                    QWidget* dialogParent = mainWindow
                                                ? static_cast<QWidget*>(mainWindow)
                                                : static_cast<QWidget*>(menu_);
                    if (!dialogParent) {
                     return;
                    }
                    auto* editor = activeCompositionEditor(dialogParent);
                    const auto comp = currentViewportComposition(editor);
                    if (!editor || !comp) {
                     QMessageBox::information(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_not_found"), QStringLiteral("保存先のコンポジションまたは viewport が見つかりません。")));
                     return;
                    }

                    const auto state = currentViewportTemplateState(editor);
                    if (!state) {
                     QMessageBox::warning(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.viewport_settings_not_found"), QStringLiteral("現在の viewport 設定を取得できませんでした。")));
                     return;
                    }

                    bool ok = false;
                    const QString defaultName = QStringLiteral("Template");
                    const QString templateName = QInputDialog::getText(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.save_view_template"), QStringLiteral("View Template を保存")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.enter_template_name"), QStringLiteral("テンプレート名を入力してください")), QLineEdit::Normal,
                        defaultName, &ok)
                                                    .trimmed();
                    if (!ok || templateName.isEmpty()) {
                     return;
                    }

                    ViewportTemplateEntry entry = *state;
                    entry.name = templateName;
                    ViewportTemplateStore store;
                    if (!store.saveTemplate(comp->id().toString(), entry)) {
                     QMessageBox::warning(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.save_view_settings_failed"), QStringLiteral("ビュー設定の保存に失敗しました。")));
                    }
                   });

 QObject::connect(deleteViewportTemplateAction, &QAction::triggered, menu_,
                   [this]() {
                    QWidget* dialogParent = mainWindow
                                                ? static_cast<QWidget*>(mainWindow)
                                                : static_cast<QWidget*>(menu_);
                    if (!dialogParent) {
                     return;
                    }
                    const auto comp = currentViewportComposition(
                        activeCompositionEditor(dialogParent));
                    if (!comp) {
                     QMessageBox::information(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.composition_not_found"), QStringLiteral("削除対象のコンポジションが見つかりません。")));
                     return;
                    }

                    ViewportTemplateStore store;
                    const QStringList names = store.templateNames(comp->id().toString());
                    if (names.isEmpty()) {
                     QMessageBox::information(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.no_deletable_view_settings"), QStringLiteral("削除できるビュー設定がありません。")));
                     return;
                    }

                    bool ok = false;
                    const QString templateName = QInputDialog::getItem(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_view_template"), QStringLiteral("View Template を削除")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.select_template_to_delete"), QStringLiteral("削除するテンプレートを選択してください")), names, 0,
                        false, &ok);
                    if (!ok || templateName.trimmed().isEmpty()) {
                     return;
                    }

                    const QString confirmMessage =
                        TranslationManager::instance().tr(QStringLiteral("menu.view.delete_view_settings_confirm"), QStringLiteral("ビュー設定「%1」を削除しますか？")).arg(templateName);
                    if (QMessageBox::question(
                            dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.delete_view_template"), QStringLiteral("View Template を削除")),
                            confirmMessage, QMessageBox::Yes | QMessageBox::No,
                            QMessageBox::No) != QMessageBox::Yes) {
                     return;
                    }

                    if (!store.deleteTemplate(comp->id().toString(), templateName)) {
                     QMessageBox::warning(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.delete_view_settings_failed"), QStringLiteral("ビュー設定の削除に失敗しました。")));
                    }
                   });

 const auto editor =
     activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
 const auto comp = currentViewportComposition(editor);
 const QString compositionId = comp ? comp->id().toString() : QString();
 ViewportTemplateStore store;
 const QStringList names =
     comp ? store.templateNames(compositionId) : QStringList{};

 viewportTemplateMenu->addSeparator();

 if (!editor || !comp || names.isEmpty()) {
  QAction* empty = viewportTemplateMenu->addAction("(no templates)");
  empty->setIcon(QIcon(resolveIconPath("Studio/viewmenu_empty_state.svg")));
  empty->setEnabled(false);
  return;
 }

 for (const QString& templateName : names) {
  QAction* action = viewportTemplateMenu->addAction(templateName);
  action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_presets.svg")));
  action->setToolTip(QStringLiteral("Apply view template: %1").arg(templateName));
  action->setStatusTip(QStringLiteral("Apply the saved view settings"));
  QObject::connect(action, &QAction::triggered, menu_,
                    [this, templateName, compositionId]() {
                     QWidget* dialogParent = mainWindow
                                                 ? static_cast<QWidget*>(mainWindow)
                                                 : static_cast<QWidget*>(menu_);
                    if (!dialogParent) {
                     return;
                    }
                    auto* editor = activeCompositionEditor(dialogParent);
                    if (!editor) {
                     QMessageBox::information(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.restore_viewport_not_found"), QStringLiteral("復元先の viewport が見つかりません。")));
                     return;
                    }
                    ViewportTemplateStore store;
                    const auto entry = store.templateEntry(compositionId, templateName);
                    if (!entry) {
                     QMessageBox::warning(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.load_view_settings_failed"), QStringLiteral("ビュー設定「%1」を読み込めませんでした。"))
                             .arg(templateName));
                     return;
                    }
                   if (!applyViewportTemplateState(editor, *entry)) {
                     QMessageBox::warning(
                         dialogParent, QStringLiteral("View Template"),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.restore_view_settings_failed"), QStringLiteral("ビュー設定「%1」の復元に失敗しました。"))
                             .arg(templateName));
                    }
                   });
 }
}

void ArtifactViewMenu::Impl::refreshCompareMenu()
{
 if (!compareMenu || !menu_ || !compareGroup) {
  return;
 }

 compareMenu->clear();
 compareGroup->setExclusive(true);

 compareSurfaceAction = compareMenu->addAction("A/B Surface in Contents Viewer");
 compareSurfaceAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_contents_viewer.svg")));
 compareSurfaceAction->setToolTip(QStringLiteral("Show A/B Surface"));
 compareSurfaceAction->setStatusTip(QStringLiteral("Open the A/B comparison surface in the Contents Viewer"));
 QObject::connect(compareSurfaceAction, &QAction::triggered, menu_,
                   []() { openContentsViewerCompareSurface(); });

 compareMenu->addSeparator();

 const auto bindCompareAction = [this](QAction* action, CompositionCompareMode mode) {
  if (!action) {
   return;
  }
  action->setCheckable(true);
  compareGroup->addAction(action);
  QObject::connect(action, &QAction::triggered, menu_, [this, mode]() {
   auto* editor = activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
   auto* controller = editor ? editor->renderController() : nullptr;
   if (!controller) {
    return;
   }
   controller->setCompareMode(mode);
  });
 };

 compareOffAction = compareMenu->addAction("Compare: Off");
 compareOffAction->setToolTip(QStringLiteral("Compare Off"));
 compareOffAction->setStatusTip(QStringLiteral("Turn off A/B comparison"));
 compareAAction = compareMenu->addAction("Compare: A");
 compareAAction->setToolTip(QStringLiteral("Show Comparison A"));
 compareAAction->setStatusTip(QStringLiteral("Show comparison side A"));
 compareBAction = compareMenu->addAction("Compare: B");
 compareBAction->setToolTip(QStringLiteral("Show Comparison B"));
 compareBAction->setStatusTip(QStringLiteral("Show comparison side B"));
 compareDiffAction = compareMenu->addAction("Compare: Diff");
 compareDiffAction->setToolTip(QStringLiteral("Show Comparison Difference"));
 compareDiffAction->setStatusTip(QStringLiteral("Show the difference between A and B"));
   compareReferenceAction = compareMenu->addAction("Reference Pin");
   compareReferenceAction->setCheckable(true);
 compareReferenceAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
 compareReferenceAction->setToolTip(QStringLiteral("Reference Pin"));
 compareReferenceAction->setStatusTip(QStringLiteral("Pin the current frame as the comparison reference"));
   compareMenu->addSeparator();
   auto& shortcuts = ShortcutBindings::instance();
   xRayAction = compareMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.xray"), QStringLiteral("X-Ray (透過)")));
   xRayAction->setCheckable(true);
   xRayAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_color_palette.svg")));
   xRayAction->setToolTip(
       QStringLiteral("Show selected layer through occlusion (%1)")
           .arg(shortcuts.shortcutText(ShortcutId::ViewToggleXRay)));
   xRayAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewToggleXRay));
   xRayAction->setToolTip(QStringLiteral("X-Ray View"));
   xRayAction->setStatusTip(QStringLiteral("Show the selected layer through occlusion"));
   isolationAction = compareMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.isolation"), QStringLiteral("Isolation (選択のみ)")));
   isolationAction->setCheckable(true);
   isolationAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_panels.svg")));
   isolationAction->setToolTip(
       QStringLiteral("Show only the selected layer (%1)")
           .arg(shortcuts.shortcutText(ShortcutId::ViewToggleIsolation)));
   isolationAction->setShortcut(shortcuts.shortcut(ShortcutId::ViewToggleIsolation));
   isolationAction->setToolTip(QStringLiteral("Isolate Selected Layer"));
   isolationAction->setStatusTip(QStringLiteral("Show only the selected layer"));

 bindCompareAction(compareOffAction, CompositionCompareMode::Off);
 bindCompareAction(compareAAction, CompositionCompareMode::A);
 bindCompareAction(compareBAction, CompositionCompareMode::B);
 bindCompareAction(compareDiffAction, CompositionCompareMode::Diff);

  QObject::connect(compareReferenceAction, &QAction::toggled, menu_, [this](bool checked) {
  auto* editor = activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
  auto* controller = editor ? editor->renderController() : nullptr;
  if (!controller) {
   return;
  }
  controller->setReferencePinned(checked);
  if (checked) {
   if (auto* playback = ArtifactPlaybackService::instance()) {
    controller->setReferenceFrame(static_cast<int>(playback->currentFrame().framePosition()));
   }
  }
 });

 QObject::connect(xRayAction, &QAction::toggled, menu_, [this](bool checked) {
  auto* editor = activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
  auto* controller = editor ? editor->renderController() : nullptr;
  if (!controller) {
   return;
  }
  controller->setShowXRayOverlay(checked);
  if (editor->window()) {
   editor->window()->update();
  }
 });

 QObject::connect(isolationAction, &QAction::toggled, menu_, [this](bool checked) {
  auto* editor = activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
  auto* controller = editor ? editor->renderController() : nullptr;
  if (!controller) {
   return;
  }
  controller->setShowIsolationOverlay(checked);
  if (editor->window()) {
   editor->window()->update();
  }
 });

 const auto editor =
     activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
 const auto controller = editor ? editor->renderController() : nullptr;
 const auto composition = currentViewportComposition(editor);
 const auto stateLabel = [&composition](const QString& stateId) {
  if (stateId.isEmpty()) {
   return QStringLiteral("Baseline");
  }
  if (composition) {
   const auto states = composition->stateVariants();
   const auto found = std::find_if(
       states.cbegin(), states.cend(), [&stateId](const auto& state) {
         return state.stateId == stateId;
       });
   if (found != states.cend()) {
    return found->displayName.trimmed().isEmpty()
               ? found->stateId
               : found->displayName;
   }
  }
  return stateId;
 };
 if (composition) {
  compareAAction->setText(
      QStringLiteral("Compare: A — %1")
          .arg(stateLabel(composition->stateComparisonAId())));
  compareBAction->setText(
      QStringLiteral("Compare: B — %1")
          .arg(stateLabel(composition->stateComparisonBId())));
  compareOffAction->setToolTip(
      QStringLiteral("Leave state comparison and restore the state active before comparison."));
 }
 const auto mode = controller ? controller->compareMode() : CompositionCompareMode::Off;
 const bool pinned = controller && controller->isReferencePinned();
 const bool hasControl = controller != nullptr;

 compareSurfaceAction->setEnabled(editor != nullptr && composition);
 compareOffAction->setChecked(mode == CompositionCompareMode::Off);
 compareAAction->setChecked(mode == CompositionCompareMode::A);
 compareBAction->setChecked(mode == CompositionCompareMode::B);
 compareDiffAction->setChecked(mode == CompositionCompareMode::Diff);
 compareReferenceAction->setChecked(pinned);
 compareOffAction->setEnabled(hasControl);
 compareAAction->setEnabled(hasControl);
 compareBAction->setEnabled(hasControl);
 compareDiffAction->setEnabled(hasControl);
 compareReferenceAction->setEnabled(hasControl);
 xRayAction->setChecked(hasControl && controller->isShowXRayOverlay());
 isolationAction->setChecked(hasControl && controller->isShowIsolationOverlay());
 xRayAction->setEnabled(hasControl);
 isolationAction->setEnabled(hasControl);

 compareMenu->addSeparator();
 compareMenu->setEnabled(true);
}

void ArtifactViewMenu::Impl::refreshSelectionSetMenu()
{
 if (!selectionSetMenu || !menu_) {
  return;
 }

 selectionSetMenu->clear();
 saveSelectionSetAction =
     selectionSetMenu->addAction(TranslationManager::instance().tr(QStringLiteral("menu.view.save_selection"), QStringLiteral("現在の選択を保存...")));
 saveSelectionSetAction->setIcon(QIcon(resolveIconPath("Studio/viewmenu_save.svg")));
 saveSelectionSetAction->setToolTip(QStringLiteral("Save Current Selection as Set"));
 saveSelectionSetAction->setStatusTip(QStringLiteral("Store the current layer selection under a name"));

 QObject::connect(saveSelectionSetAction, &QAction::triggered, menu_,
                   [this]() {
                    QWidget* dialogParent = mainWindow
                                                ? static_cast<QWidget*>(mainWindow)
                                                : static_cast<QWidget*>(menu_);
                    if (!dialogParent) {
                     return;
                    }
                    auto* app = ArtifactApplicationManager::instance();
                    auto* selection = app ? app->layerSelectionManager() : nullptr;
                    auto comp = selection ? selection->activeComposition() : ArtifactCompositionPtr{};
                    if (!selection || !comp) {
                     QMessageBox::information(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_title"), QStringLiteral("Selection セット")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.destination_not_found"), QStringLiteral("保存先のコンポジションまたは選択が見つかりません。")));
                     return;
                    }
                    auto state = currentSelectionSetState();
                    if (!state) {
                     QMessageBox::warning(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_title"), QStringLiteral("Selection セット")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.selection_not_found"), QStringLiteral("現在の選択を取得できませんでした。")));
                     return;
                    }

                    bool ok = false;
                    const QString name = QInputDialog::getText(
                        dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.save_selection_set"), QStringLiteral("Selection セットを保存")),
                        TranslationManager::instance().tr(QStringLiteral("menu.view.enter_set_name"), QStringLiteral("セット名を入力してください")), QLineEdit::Normal,
                        QStringLiteral("Selection Set"), &ok).trimmed();
                    if (!ok || name.isEmpty()) {
                     return;
                    }

                    state->name = name;
                    SelectionSetStore store;
                    if (!store.saveSelectionSet(comp->id().toString(), *state)) {
                     QMessageBox::warning(
                         dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_title"), QStringLiteral("Selection セット")),
                         TranslationManager::instance().tr(QStringLiteral("menu.view.save_selection_set_failed"), QStringLiteral("Selection set の保存に失敗しました。")));
                    }
                   });

 selectionSetMenu->addSeparator();

 const auto editor = activeCompositionEditor(mainWindow ? mainWindow : (menu_ ? menu_->window() : nullptr));
 const auto comp = currentViewportComposition(editor);
 const QString compositionId = comp ? comp->id().toString() : QString();
 SelectionSetStore store;
 const QStringList names = comp ? store.selectionSetNames(compositionId) : QStringList{};

 if (!editor || !comp || names.isEmpty()) {
  QAction* empty = selectionSetMenu->addAction("(no selection sets)");
  empty->setIcon(QIcon(resolveIconPath("Studio/viewmenu_empty_state.svg")));
  empty->setEnabled(false);
  return;
 }

 for (const QString& name : names) {
  QAction* action = selectionSetMenu->addAction(name);
  action->setIcon(QIcon(resolveIconPath("Studio/viewmenu_bookmarks.svg")));
  action->setToolTip(QStringLiteral("Restore selection set: %1").arg(name));
  action->setStatusTip(QStringLiteral("Restore the saved layer selection"));
  QObject::connect(action, &QAction::triggered, menu_,
                    [this, name, compositionId]() {
                     QWidget* dialogParent = mainWindow
                                                 ? static_cast<QWidget*>(mainWindow)
                                                 : static_cast<QWidget*>(menu_);
                     if (!dialogParent) {
                      return;
                     }
                     auto* app = ArtifactApplicationManager::instance();
                     auto* selection = app ? app->layerSelectionManager() : nullptr;
                      auto comp = selection ? selection->activeComposition() : ArtifactCompositionPtr{};
                     if (!selection || !comp) {
                      return;
                     }
                     SelectionSetStore store;
                     const auto entry = store.selectionSet(compositionId, name);
                     if (!entry) {
                      QMessageBox::warning(
                          dialogParent, TranslationManager::instance().tr(QStringLiteral("menu.view.selection_set_title"), QStringLiteral("Selection セット")),
                          TranslationManager::instance().tr(QStringLiteral("menu.view.load_selection_set_failed"), QStringLiteral("Selection set「%1」を読み込めませんでした。")).arg(name));
                      return;
                     }
                     selection->clearSelection();
                     const auto layers = comp->allLayer();
                     for (const QString& idText : entry->layerIds) {
                      const LayerID id(idText);
                      for (const auto& layer : layers) {
                       if (layer && layer->id() == id) {
                        selection->addToSelection(layer);
                        break;
                       }
                      }
                     }
                     if (entry->frame >= 0) {
                      if (auto* playback = ArtifactPlaybackService::instance()) {
                       playback->goToFrame(FramePosition(entry->frame));
                      }
                     }
                    });
 }
}

void ArtifactViewMenu::Impl::showProjectPanel()
{
 if (!mainWindow) {
  return;
 }

 const QString dockTitle = QStringLiteral("Project");
 if (findDockByTitle(mainWindow, dockTitle)) {
  setDockVisible(mainWindow, dockTitle, true);
  activateDock(mainWindow, dockTitle);
  return;
 }

 QMessageBox::information(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.project_panel_title"), QStringLiteral("Project パネル")),
                          TranslationManager::instance().tr(QStringLiteral("menu.view.project_panel_not_found"), QStringLiteral("Project パネルが見つかりません。")));
}

void ArtifactViewMenu::Impl::refreshSecondaryPreview()
{
 if (!secondaryPreviewWindow || !secondaryPreviewWindow->isVisible()) {
  return;
 }

 auto* playback = ArtifactPlaybackService::instance();
 if (!playback || !playback->currentComposition()) {
  secondaryPreviewWindow->updatePreviewImage(QImage());
  secondaryPreviewWindow->setStatusMessage(
      QStringLiteral("RAM preview: unavailable"));
  return;
 }

 const auto currentFrame = playback->currentFrame().framePosition();
 const auto range = playback->frameRange();
 const auto currentComp = playback->currentComposition();
 const QString compName = currentComp ? currentComp->settings().compositionName().toQString()
                                      : QString();
 const auto state = playback->ramPreviewFrameState(currentFrame);
 const QString stateReason = ramPreviewNotReadyReason(state);

 secondaryPreviewWindow->updateFrameInfo(currentFrame, range.duration(), compName);
 secondaryPreviewWindow->setStatusMessage(
     QStringLiteral("RAM preview: frame %1 / %2 | %3%4")
         .arg(currentFrame)
         .arg(range.duration())
         .arg(state.playable ? QStringLiteral("ready") : stateReason)
         .arg(compName.isEmpty() ? QString() : QStringLiteral(" | %1").arg(compName)));

 ArtifactCore::ImageF32x4_RGBA previewImage;
 if (playback->tryGetRamPreviewFrameImage(currentFrame, previewImage)) {
  secondaryPreviewWindow->updatePreviewImage(previewImage.toQImage());
 } else {
  secondaryPreviewWindow->updatePreviewImage(QImage());
  if (!state.playable) {
    secondaryPreviewWindow->setStatusMessage(
        QStringLiteral("RAM preview: frame %1 / %2 | %3")
            .arg(currentFrame)
            .arg(range.duration())
            .arg(stateReason));
  }
 }
}

void ArtifactViewMenu::Impl::showSecondaryPreview()
{
 if (!mainWindow) {
  return;
 }

 const auto screens = QGuiApplication::screens();
 if (screens.size() < 2) {
  QMessageBox::information(mainWindow, TranslationManager::instance().tr(QStringLiteral("menu.view.second_monitor_preview_title"), QStringLiteral("セカンドモニタープレビュー")),
                           TranslationManager::instance().tr(QStringLiteral("menu.view.second_monitor_not_found"), QStringLiteral("2つ目のモニターが検出されていません。\nマルチディスプレイ環境でご利用ください。")));
  return;
 }

  if (!secondaryPreviewWindow) {
  secondaryPreviewWindow = new ArtifactSecondaryPreviewWindow(mainWindow);
  secondaryPreviewWindow->setAttribute(Qt::WA_DeleteOnClose, false);
 }

 secondaryPreviewWindow->showOnScreen(1);
 refreshSecondaryPreview();
 }

void ArtifactViewMenu::Impl::showDetachedTaskTray()
 {
  if (!mainWindow) return;
  if (!detachedTaskTray) {
   detachedTaskTray = new ArtifactDetachedTaskTray(mainWindow);
   detachedTaskTray->setAttribute(Qt::WA_DeleteOnClose, false);
  }
  detachedTaskTray->showTray();
 }

} // namespace Artifact

extern "C++" QMenu*
Artifact::applicationCreateViewMenuForWindow(QWidget* mainWindow, QWidget* parent)
{
 auto* menu = new Artifact::ArtifactViewMenu(parent);
 menu->setMainWindow(mainWindow);
 return menu;
}
