module;
#include <utility>
#include <wobjectimpl.h>
#include <QObject>
#include <QDebug>
#include <memory>

namespace Artifact {
class ArtifactToolManager;
}

module Artifact.Service.Application;

import Artifact.Application.Manager.Access;
import Artifact.Application.ActiveContextAccess;
import Artifact.Service.ClipboardManager;
import Artifact.Tool.Service;

namespace Artifact {

W_OBJECT_IMPL(ApplicationService)

class ApplicationService::Impl {
public:
 bool initialized_ = false;
 std::unique_ptr<ArtifactClipboardService> clipboardService_;
 std::unique_ptr<ArtifactToolService> toolService_;
};

ApplicationService* ApplicationService::instance()
{
 static ApplicationService s_instance(nullptr);
 return &s_instance;
}

ApplicationService::ApplicationService(QObject* parent)
 : QObject(parent), impl_(new Impl())
{
}

ApplicationService::~ApplicationService()
{
 if (impl_->initialized_) {
  shutdown();
 }
 delete impl_;
}

bool ApplicationService::initialize()
{
 if (impl_->initialized_) {
  qWarning() << "[ApplicationService] already initialized";
  return true;
 }

 // Create owned services
 impl_->clipboardService_ = std::make_unique<ArtifactClipboardService>();
 impl_->toolService_ = std::make_unique<ArtifactToolService>();

 // Bind tool service to existing tool manager if available
 if (auto* toolMgr = applicationToolManagerOpaque()) {
  impl_->toolService_->setToolManager(
      static_cast<ArtifactToolManager*>(toolMgr));
 }

 connectServices();

 impl_->initialized_ = true;
 qDebug() << "[ApplicationService] initialized";
 return true;
}

void ApplicationService::shutdown()
{
 if (!impl_->initialized_) return;

 impl_->toolService_.reset();
 impl_->clipboardService_.reset();

 impl_->initialized_ = false;
 qDebug() << "[ApplicationService] shutdown";
}

bool ApplicationService::isInitialized() const
{
 return impl_->initialized_;
}

ArtifactApplicationManager* ApplicationService::applicationManager() const
{
 return static_cast<ArtifactApplicationManager*>(applicationManagerOpaque());
}

ArtifactProjectService* ApplicationService::projectService() const
{
 return static_cast<ArtifactProjectService*>(applicationProjectServiceOpaque());
}

ArtifactActiveContextService* ApplicationService::activeContextService() const
{
 return applicationActiveContextService();
}

ArtifactClipboardService* ApplicationService::clipboardService() const
{
 return impl_->clipboardService_.get();
}

ArtifactToolService* ApplicationService::toolService() const
{
 return impl_->toolService_.get();
}

QString ApplicationService::applicationVersion() const
{
 return QStringLiteral(ARTIFACT_VERSION_STRING);
}

bool ApplicationService::isProjectOpen() const
{
 return projectService() != nullptr;
}

void ApplicationService::connectServices()
{
 // Tool changes now flow through EventBus directly from ArtifactToolManager.
}

}
