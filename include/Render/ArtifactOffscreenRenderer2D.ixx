module;
#include <QImage>

export module Artifact.Render.Offscreen;

import Size;
import Core.Point2D;
import Color.Float;
import Memory.SharedPtr;

export namespace Artifact
{
 using namespace ArtifactCore;

 class OffscreenRenderer2D
 {
 private:
  class Impl;
  Impl* impl_ = nullptr;

 public:
  OffscreenRenderer2D();
  OffscreenRenderer2D(const Size_2D& size);
  ~OffscreenRenderer2D();

  void resize(const Size_2D& size);
  void resize(int width, int height);

  void setImageWriterPool();

  void addLayer();
  void addLayer(float x, float y, const QImage& image);


  void renderStart();
  void renderFrame(double time);
  void drawSolidRect(const FloatColor& color);
  void drawImage(float x, float y, const QImage& image);
  void drawPoint(const Point2DF& point);
  QImage toImage() const;
 };



 typedef SharedPtr<OffscreenRenderer2D> OffscreenRenderer2DPtr;


 class Renderer2DFactory
 {
 private:

 public:
  Renderer2DFactory();
  ~Renderer2DFactory();
  OffscreenRenderer2DPtr create(const Size_2D& size) const;
 };


};
