module;
#include <QShowEvent>
#include <QWidget>

export module Artifact.Widgets.DeliveryReadinessWidget;

export namespace Artifact {

class ArtifactDeliveryReadinessWidget : public QWidget {
public:
  explicit ArtifactDeliveryReadinessWidget(QWidget* parent = nullptr);
  ~ArtifactDeliveryReadinessWidget() override;

  void refresh();

protected:
  void showEvent(QShowEvent* event) override;

private:
  class Impl;
  Impl* impl_ = nullptr;

  void rebuildRows();
  void applyFilters();
  void updateSelectedJob();
};

} // namespace Artifact
