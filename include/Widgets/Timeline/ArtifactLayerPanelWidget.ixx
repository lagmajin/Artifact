module;
#include <wobjectdefs.h>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QWidget>
#include <QVector>
#include <QFocusEvent>
#include <QWheelEvent>
#include <QPushButton>

export module Artifact.Widgets.LayerPanelWidget;

import Utils.Id;
import Artifact.Layer.Abstract;

export namespace Artifact
{
 using namespace ArtifactCore;

 enum class SearchMatchMode
 {
  AllVisible,
  HighlightOnly,
  FilterOnly
 };

  enum class TimelineLayerDisplayMode
  {
   AllLayers,
   SelectedOnly,
   AnimatedOnly,
   ImportantAndKeyframed,
   KeyframesOnly,
   AudioOnly,
   VideoOnly,
   ModifiedProperties
  };

  enum class TimelineLayerHierarchyFilter
  {
   AllLayers,
   ParentLayers,
   ChildLayers,
   RootLayers
  };

  enum class TimelineRowKind
  {
   Layer,
   Container,
   Group,
   Property,
   // A timeline-owned relationship row. It intentionally has no layer
   // switches or layer identity: transitions are not layers.
   Transition,
   MaskStack,
   Mask,
   MatteStack,
   Matte
  };

  enum class LayerPresentationBadgeTone
  {
   Neutral,
   Container,
   Media,
   Motion,
   Special
  };

  struct TimelineRowDescriptor
  {
   LayerID layerId;
   QString nodeId;
   TimelineRowKind kind = TimelineRowKind::Layer;
   QString label;
   QString propertyPath;
   QString auxiliaryText;
   LayerPresentationBadgeTone auxiliaryTone = LayerPresentationBadgeTone::Neutral;
   QString stateText;
   LayerPresentationBadgeTone stateTone = LayerPresentationBadgeTone::Neutral;
   QString transitionId;
  };

  struct LayerPresentationDescriptor
  {
   QString typeText;
   QString timelineBadgeText;
   QString propertySummaryTitle;
   QString inspectorTypeLabel;
   QString capabilitySummaryText;
   LayerPresentationBadgeTone badgeTone = LayerPresentationBadgeTone::Neutral;
  };

  LayerPresentationDescriptor describeLayerPresentation(const ArtifactAbstractLayerPtr& layer);
  QString describeLayerType(const ArtifactAbstractLayerPtr& layer);
 	
    class ArtifactLayerPanelHeaderWidget :public QWidget
   {
    W_OBJECT(ArtifactLayerPanelHeaderWidget)
   private:
    class Impl;
    Impl* impl_;
  protected:
   void mousePressEvent(QMouseEvent* event) override;
   void mouseMoveEvent(QMouseEvent* event) override;
   void mouseReleaseEvent(QMouseEvent* event) override;
   void leaveEvent(QEvent* event) override;
   void dragEnterEvent(QDragEnterEvent* event) override;
   void dragMoveEvent(QDragMoveEvent* event) override;
   void dropEvent(QDropEvent* event) override;

   public:
    explicit ArtifactLayerPanelHeaderWidget(QWidget* parent = nullptr);
    ~ArtifactLayerPanelHeaderWidget();

    void setPropertyColumnWidth(int width);
    int propertyColumnWidth() const;
    QPushButton* selectionMenuButton() const;

    // Get button dimensions for layout synchronization
    int buttonSize() const;  // Returns fixed button size (e.g., 28)
    int iconSize() const;    // Returns icon size used in buttons (e.g., 16)
    int totalHeaderHeight() const;  // Returns total header height

   public /*signals*/:
   void lockClicked() W_SIGNAL(lockClicked);
   void soloClicked() W_SIGNAL(soloClicked);
   void shyToggled(bool hidden) W_SIGNAL(shyToggled, hidden);
   void propertyColumnWidthChanged(int width) W_SIGNAL(propertyColumnWidthChanged, width);
   };


  class ArtifactLayerPanelWidget :public QWidget
  {
   W_OBJECT(ArtifactLayerPanelWidget)
  private:
   class Impl;
   Impl* impl_;
  protected:
   void mousePressEvent(QMouseEvent* event) override;
   void mouseDoubleClickEvent(QMouseEvent* event) override;
   void mouseMoveEvent(QMouseEvent* event) override;
   void mouseReleaseEvent(QMouseEvent* event) override;
   void focusInEvent(QFocusEvent* event) override;
   void focusOutEvent(QFocusEvent* event) override;
   void keyPressEvent(QKeyEvent* event) override;
   void wheelEvent(QWheelEvent* event) override;
   void leaveEvent(QEvent* event) override;
   void paintEvent(QPaintEvent* event) override;
   void dragEnterEvent(class QDragEnterEvent* event) override;
   void dragMoveEvent(class QDragMoveEvent* event) override;
   void dropEvent(class QDropEvent* event) override;
   void dragLeaveEvent(class QDragLeaveEvent* event) override;
   bool wouldCreateCycle(const LayerID& childId, const LayerID& parentId) const;
   public:
   explicit ArtifactLayerPanelWidget(QWidget* parent = nullptr);

  ~ArtifactLayerPanelWidget();
 
  // Set the composition to display layers for
  void setComposition(const CompositionID& id);
  void setCollaborationLockedLayers(const QVector<LayerID>& layerIds);
  void setShyHidden(bool hidden);
  void setDisplayMode(TimelineLayerDisplayMode mode);
  TimelineLayerDisplayMode displayMode() const;
  void setHierarchyFilter(TimelineLayerHierarchyFilter filter);
  TimelineLayerHierarchyFilter hierarchyFilter() const;
  void setRowHeight(int rowHeight);
  int rowHeight() const;
  void setPropertyColumnWidth(int width);
  int propertyColumnWidth() const;
  void setVerticalOffset(double offset);
  double verticalOffset() const;
  enum class PropertyChannelFilter { All, Transform, Audio, Effect };
  void setFilterText(const QString& text);
  void setPropertyChannelFilter(PropertyChannelFilter filter);
  void setSearchMatchMode(SearchMatchMode mode);
  SearchMatchMode searchMatchMode() const;
  void setLayerNameEditable(bool enabled);
  bool isLayerNameEditable() const;
  void updateLayout();
  QVector<LayerID> matchingTimelineRows() const;
  QVector<LayerID> visibleTimelineRows() const;
  QVector<TimelineRowDescriptor> visibleTimelineRowDescriptors() const;
  int layerRowIndex(const LayerID& id) const;
  void editLayerName(const LayerID& id);
  void scrollToLayer(const LayerID& id);
  LayerID selectedLayerId() const;
  QString currentPropertyPath() const;
  bool deleteSelectedMask();
  // 選択中の構成要素だけを削除する。Mask / Text Animator に対応し、
  // 選択が構成要素でないときだけ false を返してレイヤー削除へ委譲する。
  bool deleteSelectedComponent();
  void propertyFocusChanged(const LayerID& layerId, const QString& propertyPath);

 private:
  void performUpdateLayout();

 };

 class ArtifactLayerTimelinePanelWrapper :public QWidget
 {
  W_OBJECT(ArtifactLayerTimelinePanelWrapper)
 private:
  class Impl;
  Impl* impl_;
 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 public:
  explicit ArtifactLayerTimelinePanelWrapper(QWidget* parent = nullptr);
  ArtifactLayerTimelinePanelWrapper(const CompositionID& id, QWidget* parent = nullptr);
  ~ArtifactLayerTimelinePanelWrapper();
  void setComposition(const CompositionID& id);
  void setCollaborationLockedLayers(const QVector<LayerID>& layerIds);
  void setFilterText(const QString& text);
  void setPropertyChannelFilter(ArtifactLayerPanelWidget::PropertyChannelFilter filter);
  void setSearchMatchMode(SearchMatchMode mode);
  SearchMatchMode searchMatchMode() const;
  void setDisplayMode(TimelineLayerDisplayMode mode);
  TimelineLayerDisplayMode displayMode() const;
  void setRowHeight(int rowHeight);
  int rowHeight() const;
  void setPropertyColumnWidth(int width);
  int propertyColumnWidth() const;
  void setVerticalOffset(double offset);
  double verticalOffset() const;
  QVector<LayerID> matchingTimelineRows() const;
  QVector<LayerID> visibleTimelineRows() const;
  QVector<TimelineRowDescriptor> visibleTimelineRowDescriptors() const;
  void setLayerNameEditable(bool enabled);
  bool isLayerNameEditable() const;
  void scrollToLayer(const LayerID& id);
  LayerID selectedLayerId() const;
  QString currentPropertyPath() const;
  bool deleteSelectedMask();
  // 選択中の構成要素だけを削除する。Mask / Text Animator に対応し、
  // 選択が構成要素でないときだけ false を返してレイヤー削除へ委譲する。
  bool deleteSelectedComponent();

  };

};
