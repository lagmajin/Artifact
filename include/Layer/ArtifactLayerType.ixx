export module Artifact.Layer.Type;

export namespace Artifact {

enum class LayerType {
  Unknown = 0,
  None,
  Null,
  Solid,      // 単色レイヤー
  Image,      // 静止画像（PNG/JPGなど）
  Adjustment, // 調整レイヤー
  Text,       // テキストレイヤー
  Shape,      // シェイプレイヤー
  Precomp = 8,    // プリコンポジション
  Audio = 9,      // 音声レイヤー
  Video = 10,     // 映像・音声フッテージ
  Camera = 11,
  Light = 12,
  Group = 13,
  Folder = 14,
  Particle = 15,   // パーティクルレイヤー
  Clone = 16,      // クローンレイヤー (Cloner)
  SDF = 17,        // SDFレイマーチングレイヤー
  Model3D = 18,    // 3Dモデルレイヤー
  Construction = 19, // 作業用の非レンダー設計レイヤー
  CompositionBackground = 20, // コンポ背景を視覚化する特別レイヤー
  MaterialContainer = 21,     // 複数素材を保持する配列型レイヤー
  FormParticle = 22,          // 独立した Form 風グリッド粒子レイヤー
  Procedural3D = 23,          // Terrain / Path Tube procedural source
  SandSim2D = 24,              // 2D falling-sand cellular automaton
  ParametricComposition = 25,   // Parametric composition with slots
  EnvironmentMap = 26,          // HDRI / Skybox environment map layer
  Switch = 27,                  // Switch layer (Moho-style pose switching)
  Paint = 28,                   // Paint layer (frame-by-frame raster)
  SpatialAudio = 29,            // 3D spatial audio source
  Noise = 30,                   // Procedural noise source layer
  Particle3D = 31,              // 3D camera/depth particle layer
  Accumulator = 32,             // Temporal composition-space feedback operator
  MpmSand2D = 33,                // 2D granular sand using material point method
  GaussianSplat = 34,            // 3D Gaussian splatting (.ply) source layer
};

} // namespace Artifact
