module;


#include <QString>
#include <QList>
export module Artifact.Engine.DAG.CompositionGraphBuilder;

import Memory.SharedPtr;




import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Engine.DAG.Graph;
import Artifact.Engine.DAG.Node;
import Artifact.Engine.DAG.Connection;

export namespace Artifact {

    // ─────────────────────────────────────────────────────────
    //  CompositionGraphBuilder
    //
    //  コンポジション全体のレイヤー、トランスフォーム、エフェクトの
    //  依存関係を解析し、単一の巨大な有向非巡回グラフ (DAG) を構築する。
    //  これにより、DAGExecutor を用いた全自動の並列評価が可能になる。
    // ─────────────────────────────────────────────────────────

    class CompositionGraphBuilder {
    public:
        // コンポジションから評価・レンダリング用グラフを構築
        static SharedPtr<EffectGraph> build(ArtifactAbstractComposition* comp);
    };

}
