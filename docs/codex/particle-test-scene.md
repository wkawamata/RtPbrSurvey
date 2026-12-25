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

## profile-debug-grid

- 予定: 格子OFF、75本、1,323本、既定上限1万本付近のGPU時間を同じカメラと格子外寸で比較する。
- 実施: RTX 3090、Debug x64、1920×1080、Deferred、IBL OFF、Skybox OFF、UI非表示。原点中心で半径1ワールド単位、線幅1.5 px。Half extentを2、10、28、間隔をそれぞれ0.5、0.1、1/28とした。各条件は120フレームのウォームアップ後、300フレームで収集した。
- 計測: WorkMeterと同じGPUタイムスタンプの隣接チェックポイント間の差を、既存のベンチマークレポートで集計した。最初の試行はベンチマークの描画経路が格子を除外したため破棄し、通常の格子パスを有効にした一時ビルドで再計測した。遅延して届く最新の完了GPUフレームを各描画フレームで採用する方式のため、300サンプルがすべて異なるGPUフレームである保証はない。

| 条件 | 格子パス平均 (µs) | 最小 (µs) | 最大 (µs) |
| --- | ---: | ---: | ---: |
| OFF | パス未実行 | — | — |
| 75本 | 1.53 | 1.02 | 2.05 |
| 1,323本 | 14.26 | 12.29 | 18.43 |
| 9,747本 | 184.28 | 136.19 | 2,587.65 |

- 所見: この視点では1,323本は平均0.014 ms。9,747本は平均0.184 ms、最大2.588 msで、上限付近の負荷は平均だけでは判断できない。カメラ位置や画面上で格子が占める面積を変えた場合は未測定。
- 終了: 各計測プロセスの終了を待ってから次の条件を起動した。計測用の一時変更を戻し、通常のDebug x64を再ビルドした。

## define-fluid-build-layout

- 予定: RtFluidEngineの配置、公開API、Visual Studioビルド、RtPbrSurveyとの接続方法を決め、基盤作成の承認に出す。
- 実施: Phase 0資料と現行のRtPbrSurveyのMSBuild・CMake構成を照合した。既存のMSBuildは単独EXEを作る。CMakeには外部ホスト用の静的ライブラリ RtPbrSurvey::SceneRenderer があるため、統合ホストはこのターゲットを使う。

### 配置と公開ヘッダー

| 親リポジトリ内のパス | 役割 |
| --- | --- |
| CMakeLists.txt、CMakePresets.json | VS用生成設定と統合オプション。 |
| RtFluidEngine/CMakeLists.txt | C++20の静的ライブラリ RtFluidEngine と別名 RtFluid::Engine を定義。 |
| RtFluidEngine/Include/RtFluid/ | 利用側が参照するヘッダー。最小構成では FluidEngine.h と FluidTypes.h。 |
| RtFluidEngine/Source/、RtFluidEngine/Shaders/ | DX12実装、内部ヘッダー、計算用HLSL。 |
| Application/FluidDebugViewer/ | 将来の統合EXE。シーン、入力、粒子描画への接続を担当。 |
| RtPbrSurvey/ | 固定コミットを参照するGitサブモジュール。 |
| docs/codex/ | ブランチ別の作業予定と実施状況。 |

- 公開APIは初期化、固定時間刻みの計算コマンド記録、リセット、出力バッファ参照を扱う予定。公開型は標準C++型と必要最小限のD3D12インターフェースに絞る。具体的な粒子レイアウト、リソース状態、寿命は design-particle-buffer-handoff で決める。
- 初回はホストが持つDeviceとDIRECT Queueを使い、ホストが実行順と完了Fenceを管理する。統合時は同一Device上のバッファを利用する。描画側への変換や接続はホストに置き、CPUへの粒子読み戻しは行わない。既存の SetParticleSystem だけで外部GPUバッファを直接描けるかは確認が必要。

### Visual Studioと参照方法

- CMakeをビルド定義の正本とし、Visual Studio 2022のジェネレーターでx64・v143のソリューションを生成する。DebugとReleaseに対応する。生成された .sln、.vcxproj、ビルド出力はGit管理外とする。生成設定とビルド手順は後続タスクで記録する。
- 初回の既定構成はRtFluidEngine単体。サブモジュールがなくても構成でき、Windows SDKのD3D12ヘッダーを使う。計算シェーダーが必要になる段階で、Engine側のDXC取得方法と出力先を定義する。
- 統合構成を有効にしたときだけ、親のCMakeから RtPbrSurvey を add_subdirectory し、FluidDebugViewer が RtFluid::Engine と RtPbrSurvey::SceneRenderer を PRIVATE でリンクする。描画側のシェーダー・DLLの配置は既存の rtpbrsurvey_copy_runtime_files を使用候補とし、アセット探索とSDKの復元を統合ビルド時に確認する。
- RtFluidEngineにはRtPbrSurveyのヘッダー、ターゲット、アセット、パッケージパスを渡さない。RtPbrSurveyの単独ビルドも維持する。依存方向は FluidDebugViewer → RtFluidEngine、および FluidDebugViewer → RtPbrSurvey::SceneRenderer。
- 完了条件: 承認後の scaffold-fluid-engine で、サブモジュール未取得の状態からVS 2022 x64のDebug・Releaseを構成し、RtFluidEngineをビルドできること。統合ホストとサブモジュール追加は別途承認対象。
- 検証: 既存ソースとビルド定義の確認まで。新規プロジェクトの生成・ビルド・実行は未実施。
