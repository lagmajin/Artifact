module;


#include "../ArtifactCore/include/Define/DllExportMacro.hpp"
#include <QSize>
#include <QString>
export module Composition.Settings;







import Color.Float;
import Core.AspectRatio;
import Utils.String.UniString;


export namespace ArtifactCore {


 class LIBRARY_DLL_API  CompositionSettings {
 private:
  class Impl;
  Impl* impl_;
 public:
  CompositionSettings();
  CompositionSettings(const CompositionSettings& settings);
  ~CompositionSettings();
  UniString compositionName() const;
  void setCompositionName(const UniString& string);
  QSize compositionSize() const;
  void setCompositionSize(const QSize& size);


 };







};
