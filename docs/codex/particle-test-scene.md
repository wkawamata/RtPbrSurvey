# Particle Test の3D格子

ブランチ: codex/particle-test-scene

## fix-grid-projection

- 予定: XYZ格子をGPUで生成し、指定ピクセル幅で描画する。カメラ近傍で線分を切り、既存のシーン深度で遮蔽する。
- 実施: Particle Testの格子設定、レンダリングパス、HLSLを追加。線分のクリッピング補間と、転置済みカメラ行列の読み方を修正した。
- ビルド: Visual Studio 2022 Debug x64成功。格子HLSLを再コンパイルした。
- 実機: 修正版を新規起動し、間隔1.00、Half extent 10でXYZ方向の複数の線を撮影した。撮影用プロセスは終了した。
- 変更ファイルと経緯: [実装メモ](../../doc/branch/feature/particle-test-procedural-grid.md)

## verify-grid-regression

- 予定: Deferred、IBL OFF、Show Skybox OFFで、間隔0.50、Half extent 2の75本設定を確認する。
- 完了条件: 格子のセルが見え、Show gridで表示を切り替えられ、カメラ近傍で線が異常に伸びない。確認画面を撮影し、起動したテストアプリを終了する。
- 実施状況: 75本設定とカメラ近傍での修正後の動作は未確認。
