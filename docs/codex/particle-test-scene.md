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

### 実機確認結果

- Debug x64の修正版を起動し、Particle TestでCell spacing 0.50、Half extent 2、線幅1.5 px、上限10000を設定。UIで75本と表示され、遮蔽物の周囲に複数のセルが見えた。
- Show gridをOFFにすると格子だけが消え、ONに戻すと再表示された。
- ホイールでカメラを近づけ、格子が画面の大部分に拡大する距離まで確認した。その範囲では修正前のような異常な線の伸びを確認しなかった。
- 描画モード、IBL、Skyboxの個別設定値と、カメラが格子を通過するときの挙動は未確認。
- 通常視点、OFF、近距離の画像をチャットで共有。撮影用に起動したプロセスが終了したことを確認した。

## set-particle-test-defaults

- 予定: Particle Testを開いたときにDeferred、IBL OFF、Show Skybox OFFを適用し、起動時のUIで確認する。
- 実施: App/RtPbrSurveyApp.cppのシーン開始処理で、保存設定を読んだ後にParticle Testの初期値を適用した。Deferredの表示はLitから開始し、明示されたコマンドライン指定は後から適用する。
- ビルド: Visual Studio 2022 Debug x64成功。既存のMSB4011とMSB8029の警告あり。
- 実機: 新規起動してParticle Testを開き、設定値を操作せずにRenderingとImage Based Lightingを展開した。DeferredとLitの選択、IBL EnabledとShow Skyboxのチェックが外れていることを確認し、撮影した。
- 終了: 確認用アプリを閉じ、プロセスが終了したことを確認した。
