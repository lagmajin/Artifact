module;

#include <QWidget>

#include <atomic>
#include <functional>

export module Artifact.Widgets.LayerEditor.RenderScheduler;

import Core.ArtifactFunction;

export namespace Artifact {

class LayerEditorRenderScheduler {
public:
 void request(QWidget* receiver, ArtifactCore::ArtifactFunction<void()> execute);
 void cancel() noexcept;

private:
 void schedule(QWidget* receiver);

 std::atomic_bool pending_{false};
 bool scheduled_ = false;
 ArtifactCore::ArtifactFunction<void()> execute_;
};

}
