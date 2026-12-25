# No.17 configure-fluid-simulation

Dam Breakを開く前の旧実装では、Top Menu → RtFluidSurvey → Simulation settingsで粒子数、XYZ計算格子数、セル幅、重力XYZ、時間刻みを変更できる。計算領域は等方セル幅×XYZ格子数で決まり、変更値は次のシーンロード時に適用する。箱、初期カメラの距離、デバッグ格子、表示範囲、粒子バッファ容量、ステップ計数と時間表示を設定と連動。Resetは同じ設定の初期水柱を再生成する。Close Scene時のGPU完了待ちを経て、異なる設定でシーンを開いたときにPICバッファを再生成する。

既定の6144粒子・32×24×20・0.05m・重力(0,-9.81,0)・1/120秒を維持。SSFR、PTのMarching Cubes、PIC格子・粒子・格子フィールド・密度場デバッグが可変設定に対応する（初期実装のPT制約は後続の変更で解消）。

CLI: `-FluidConfig 4097 24 18 16 0.06 0 -6 0 0.005555556`（粒子数、XYZ格子数、セル幅m、重力XYZ m/s²、固定ステップ秒）。`-ShowFluidGrid`、`-FluidDebugMask`等と併用可能。

VS2022統合版 Debug x64ビルド成功。CLIで既定のStep/Reset、非既定のStep/Reset・格子、粒子/速度矢印、SSFR、既定PT、非既定PT指定時のSSFRを実機撮影して画像を確認。6条件の終了コード0、エラー該当なし、検証アプリ終了済み。GUI手動操作と設定をUIから変更して再ロードする試験は未実施。画像とログは親のout/configure-fluid-simulation。詳細なソルバー検証は親のdocs/codex/configure-fluid-simulation.mdを参照。

変更ファイル: App/RtPbrSurveyApp.cpp、App/SceneSelectUi.cpp、App/fluid/FluidParticleTest.cpp/.h、Platform/CommandLineOptions.cpp/.h。

## 実行中のFluid Simulationウィンドウへ移動

Simulation settingsをTop MenuからDam Break実行中のFluid Simulationウィンドウ（従来のParticle Testウィンドウ）へ移動。初回の既定設定は6144粒子、32×24×20、0.05m、重力(0,-9.81,0)、1/120秒。編集値は別に保持し、Restore defaultsは編集値を既定値に戻す。Applyで実行中のシーンを更新する。新しいPICリソースを先に確保し、シーンの再ロードでGPUの完了を待ってから旧リソースを置換。箱、初期カメラ、描画容量、格子とフィールドの表示範囲を更新し、流体を初期水柱へ戻してPause、Steps=0、Time=0、待機と未処理ステップを解除する。既存のデバッグ表示設定を保持する。撮影処理中はApplyを無効化し、リソース再生成との競合を避ける。Apply後も選択中のSSFR/PT方式を維持する。

実機回帰確認用に-CheckFluidApplyを追加。GUIのApplyと共通の処理を呼び出し、通常のCLI自動再生からframe 6で4097粒子、24×18×16、0.06m、重力Y=-6、1/180秒へ変更。Pause・Steps=0、frame 10のStep後にSteps=1、frame 20で既定値へ再ApplyしてPause・Steps=0を確認。VS2022統合版Debug x64ビルド成功。frame 8、18、28のPNGと既存CheckFluidSimulationControlsの28フレーム確認の4件が終了コード0、ERROR/CORRUPTION/DEVICE_REMOVED該当なし。画像で箱・格子・粒子の変更と復元を確認。検証アプリはすべて終了済み。GUI直接操作は接続エラーos error 267（The directory name is invalid）で未確認。画像とログは親のout/configure-fluid-simulation-apply。

再現: `RtPbrSurvey.exe -CheckFluidApply -ShowFluidGrid -FluidDebugMask 3 -CaptureAfterFrames 28 -CapturePath <png> -LogToFile <log> -ExitAfterCapture`。

変更ファイル: App/RtPbrSurveyApp.cpp/.h、App/SceneSelectUi.cpp、App/fluid/FluidParticleTest.cpp/.h、Platform/CommandLineOptions.cpp/.h。

## Apply時のカメラ保持

Applyでシーンの箱を再生成する際に、既存のCameraStateを保存・復元し、DebugCameraControllerの操作モードとArcballの内部状態を維持する。粒子と格子は従来どおりPause、0ステップに初期化する。-CheckFluidApplyを拡張し、FreeLookで位置・FOVを変更して非既定設定をApply、Arcballで位置・角度を変更して既定設定を再Applyした際に、シーンとレンダラーのカメラ位置、回転、注視点、up、投影とFOV、レンズシフト、near/far、操作モードの一致を確認。

ユーザーが通常のRtPbrSurvey.exeを使用中だったため、統合版はコンパイル成功後にLNK1168で停止。生成vcxprojの一時コピーから別名検証exeへリンクし、既存の依存DLLを使用して実機テストを実行。別名ビルドのpost-buildによる使用中DLLの再コピーは失敗したが、exeのリンクは完了し、回帰確認の終了コード0、ERROR/CORRUPTION/DEVICE_REMOVED該当なし。検証用exeは終了済み。通常のexeの更新はユーザーが終了した後に再ビルドが必要。ログと画像: 親のout/configure-fluid-simulation-apply/camera-preserved.log/.png。GUI直接操作は未実施。

## 粒子数・格子数変更時のデバッグ描画容量修正

原因: デバッグ描画の各ParticleRenderPassが初回表示時にだけバッファを生成し、Applyで粒子数または格子数が増えても旧容量を使用していた。PIC出力の間接描画数は容量で制限されるため、計算粒子すべてが表示対象にならなかった。

修正: SetFluidDebugGlyphsで、表示有効かつ既存バッファの容量と設定容量が異なるフィールドを検出。変更時のみ一度GPU完了を待って、該当バッファを再生成し、出力キャッシュを無効にする。既存PSOは再利用し、通常フレームでは同期・再確保・readbackを行わない。無効な表示は再度有効化した時点で容量を確認する。

-CheckFluidDebugCountsを追加。既存Apply回帰確認を利用し、6144粒子・32×24×20から12289粒子・40×30×24へ増加させ、既定値へ再Apply。Particles、Grid velocity、Pressure、Divergence、Liquid cells、Particle velocityの6バッファ容量を確認。検証時だけGPU間接描画引数をreadbackし、Slice OFF、stride 1で全粒子が出力されることを確認。

| 検証時点 | 計算粒子数 | 確保容量 | 間接描画InstanceCount |
|---|---:|---:|---:|
| frame 4 | 6144 | 6144 | 6144 |
| frame 8（増加後） | 12289 | 12289 | 12289 |
| frame 22（復元後） | 6144 | 6144 | 6144 |

6種類の表示容量も期待値に一致（粒子系6144→12289→6144、格子系15360→28800→15360）。VS2022統合版Debug x64の通常exeビルド成功。18/28フレームの撮影2条件が終了コード0、ERROR/CORRUPTION/DEVICE_REMOVED該当なし、アプリ終了済み。CLIのGPU実機検証でありGUI直接操作は未実施。Sliceや間引きによる意図的な表示数制限は従来どおり。ログと画像: 親のout/configure-fluid-debug-counts/increased.log/.png、restored.log/.png。

再現: `RtPbrSurvey.exe -CheckFluidDebugCounts -ShowFluidGrid -CaptureAfterFrames 28 -CapturePath <png> -LogToFile <log> -ExitAfterCapture`。

## 可変粒子数・領域に対応したMarching CubesとPT

- WaterMeshSettingsを導入し、粒子数、XYZノード数、セル幅、物理領域、世界座標から密度場へのオフセット、密度スケールを設定する。密度場のノード数はceil(PICセル数×1.5)+3、セル幅はPICセル幅/1.5、supportは再構成セル幅×2.25。境界の頂点は実際の領域へclampする。
- 参照水柱の密度に合わせ、粒子数、領域体積、supportの体積からカーネル和を正規化する。固定小数点の粒子ごとの寄与をGPUで加算してから正規化し、高粒子密度で寄与が丸めによって消えることを避ける。密度場先頭8 uintにXYZノード数、セル幅、座標変換を格納し、PTのWaterField/WaterNormalが同じメタデータを参照する。PTルートシグネチャの追加は不要。
- 設定変更時にGPU完了を待ち、密度・スクラッチ・頂点・BLAS/TLAS・ASスクラッチ・インスタンス・密度デバッグバッファを無効化し、必要になった時点で新しい容量に再作成する。既存のMarching Cubes方式とGPU上のBLAS更新を維持し、頂点スロットの上限はセル数×30。64×64×64のPIC格子では頂点スロットが約2824万になるため、ディスパッチを2次元に分割してD3D12の65535グループ/軸制約を守る。通常のGPU計算・描画にCPU readbackを追加しない。
- Fluid SimulationのWater surfaceには常にOff、SSFR、Marching Cubes (Path Tracing)の選択肢を表示。Apply後も選択中の方式とカメラを維持してPause、0ステップへ初期化。密度ノード、密度格子、Slice範囲と間引きも可変設定に連動。
- -CheckFluidWaterApplyを追加。既定PTから12289粒子・40×30×24・0.06mの設定にApplyし、frame 8でSSFR、frame 12でPTへ切替、frame 20で既定設定へ再Applyする。既存のPause、Step、カメラ維持・設定一致検証も実行する。

### 実機確認

RTX 3090、VS2022 Debug x64、Fluid ON、通常の統合版exeを最終ビルド。CLI経由の描画確認で下記条件は終了コード0、ログのERROR/CORRUPTION/DEVICE_REMOVED該当なし。検証アプリは終了済み。

| 条件 | 結果画像 | 結果 |
|---|---|---|
| 既定PT | default-pt.png | PASS |
| 16384粒子、48×36×32、0.04m、PTと密度デバッグ（75×57×51ノード、頂点スロット6216000の2次元ディスパッチ） | large-pt-density.png | PASS |
| 12289粒子にApply後のSSFR | apply-ssfr.png | PASS |
| 12289粒子にApply後、PTへ再切替 | final-apply-pt.png | PASS（最終版で再確認） |
| 既定値へ再ApplyしPT・密度デバッグを再生成 | final-apply-density.png | PASS（最終版で再確認） |
| 4097粒子、24×18×16、0.06m、65フレームの水柱崩壊PT | configured-flow-pt.png | PASS |
| 65536粒子、8×6×6、0.2m、高密度の水柱をPTで初期表示 | final-high-particle-pt.png | PASS（最終版） |

共有WaterReconstruction.hlsliの従来型単体検証についてもWaterPathTracingCheckを実行した。0/30/60/120ステップの三角形数1208/1412/2052/2992、D3D12 debug PASS、終了コード0。最終版の変更は動的密度スケールを加算後に移すもので、単体側の非動的分岐は従来の加算を維持して再ビルド済み。

画像・ログ: 親リポジトリのout/configure-fluid-water-pt。実機動作は自動検証経由で、GUI直接クリック、全設定上限のGPUメモリ・時間測定、Fluid OFFの再ビルドは未実施。SSFR/PTの適用・切替・カメラ保持・ステップ確認は上記CLIで実施。

再現: `RtPbrSurvey.exe -CheckFluidWaterApply -FluidDebugMask 384 -FluidStride 4 -CaptureAfterFrames 28 -CapturePath <png> -LogToFile <log> -ExitAfterCapture`。
