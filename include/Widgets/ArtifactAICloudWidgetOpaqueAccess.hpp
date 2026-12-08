#pragma once

#include <QWidget>

namespace Artifact {

template <class Widget>
Widget* applicationAICloudWidgetFromWindowWidget(QWidget* widget) {
  return qobject_cast<Widget*>(widget);
}

} // namespace Artifact
