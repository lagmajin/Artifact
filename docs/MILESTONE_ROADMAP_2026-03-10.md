# Artifact Milestone Roadmap (2026-03-10)

**最終更新:** 2026-03-11

## Active

1. [v0.2 Production Path](./MILESTONE_V0_2_PRODUCTION_PATH_2026-03-10.md)
- 目的: 編集体験の安定化と出力導線の実用化
- 現在の主タスク:
  - RenderQueue に `FPS/Bitrate` 編集追加
  - RenderQueue の `Rerun Selected / Rerun Done-Failed` 導線追加
  - タイムライン境界バグの残件整理
  - メニュー有効条件の統一

2. [v0.3 Editor Core](./MILESTONE_V0_3_EDITOR_CORE_2026-03-10.md)
- 目的: Undo/Redo・選択同期・削除依存確認の完成
- 現在の主タスク:
  - 削除依存確認の文言/導線を Service 経由へ統一
  - Inspector Effects 操作性改善
  - View同期の取りこぼし解消

3. [v0.6 Effects Pipeline Usability](./MILESTONE_V0_6_EFFECTS_PIPELINE_USABILITY_2026-03-11.md)
- 目的: エフェクト編集導線を実運用可能なUXへ改善
- 現在の主タスク:
  - Effect 並び替え導線（Up/Down）の運用固定
  - Effect 選択と Property 表示同期の完成
  - Effect 操作の Service 経由化を継続

## Next

1. [v0.4 Pipeline Foundation](./MILESTONE_V0_4_PIPELINE_FOUNDATION_2026-03-10.md)
- 目的: 保存/出力/バックエンド抽象化/回帰テストの基盤整備

2. [v0.5 Playable Editor](./MILESTONE_V0_5_PLAYABLE_EDITOR_2026-03-11.md)
- 目的: 実作業で回せる編集安定性と運用導線の完成

3. [v0.7 Execution Loop](./MILESTONE_V0_7_EXECUTION_LOOP_2026-03-11.md)
- 目的: 編集から出力までの制作ループを運用可能レベルへ固定

4. [v0.8 RC Foundation](./MILESTONE_V0_8_RC_FOUNDATION_2026-03-11.md)
- 目的: リリース候補品質の安定性・復旧性・可観測性を固める

5. [v0.9 Operations and Diagnostics](./MILESTONE_V0_9_OPERATIONS_AND_DIAGNOSTICS_2026-03-11.md)
- 目的: 実運用での復旧・診断・保守導線を完成させる

6. [v1.0 Production Readiness](./MILESTONE_V1_0_PRODUCTION_READINESS_2026-03-11.md)
- 目的: 日常運用できる制作ワークフローを固定し、1.0 の完成条件を満たす

7. [v1.1 Rendering Dual Backend](./MILESTONE_V1_1_RENDERING_DUAL_BACKEND_2026-03-11.md)
- 目的: Diligent と Software/OpenCV の二重描画経路を運用可能にし、Vulkan準備へ接続する

8. [v1.2 Toolchain and Module Hardening](./MILESTONE_V1_2_TOOLCHAIN_AND_MODULE_HARDENING_2026-03-11.md)
- 目的: C++23 / import std / C++ Modules のビルド安定化を段階的に完了する

9. [v1.3 Layer API Migration](./MILESTONE_V1_3_LAYER_API_MIGRATION_2026-03-11.md)
- 目的: Layer API の新旧互換を固定し、段階移行でビルド破壊を防ぐ

## Suggested Delivery Rhythm

1. 週前半: v0.2 残件の実装
2. 週後半: v0.3 先行タスク（Undo/Redo と View同期）の着手
3. 並行: v0.4 に向けた backend 抽象化の小スパイクを継続

## Operating Rule

- UI層からは `*Service` 経由のみを許可
- 破壊操作（削除/上書き）は必ず確認導線を持つ
- 新機能追加時は同時に「失敗時表示」を実装する
