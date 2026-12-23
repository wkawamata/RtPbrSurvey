# No.17 configure-fluid-simulation

Dam Breakを開く前の旧実装では、Top Menu → RtFluidSurvey → Simulation settingsで粒子数、XYZ計算格子数、セル幅、重力XYZ、時間刻みを変更できる。計算領域は等方セル幅×XYZ格子数で決まり、変更値は次のシーンロード時に適用する。箱、初期カメラの距離、デバッグ格子、表示範囲、粒子バッファ容量、ステップ計数と時間表示を設定と連動。Resetは同じ設定の初期水柱を再生成する。Close Scene時のGPU完了待ちを経て、異なる設定でシーンを開いたときにPICバッファを再生成する。

既定の6144粒子・32×24×20・0.05m・重力(0,-9.81,0)・1/120秒を維持。SSFRとPIC格子・粒子・格子フィールド描画は可変設定に対応。Marching Cubesおよび密度場デバッグはレンダラーが固定粒子数と固定範囲を前提とするため、6144粒子かつ領域1.6×1.2×1.0mでのみ選択可能。範囲外ではSSFRを使用する。将来の可変密度場対応は別の作業として検討する。

CLI: `-FluidConfig 4097 24 18 16 0.06 0 -6 0 0.005555556`（粒子数、XYZ格子数、セル幅m、重力XYZ m/s²、固定ステップ秒）。`-ShowFluidGrid`、`-FluidDebugMask`等と併用可能。

VS2022統合版 Debug x64ビルド成功。CLIで既定のStep/Reset、非既定のStep/Reset・格子、粒子/速度矢印、SSFR、既定PT、非既定PT指定時のSSFRを実機撮影して画像を確認。6条件の終了コード0、エラー該当なし、検証アプリ終了済み。GUI手動操作と設定をUIから変更して再ロードする試験は未実施。画像とログは親のout/configure-fluid-simulation。詳細なソルバー検証は親のdocs/codex/configure-fluid-simulation.mdを参照。

変更ファイル: App/RtPbrSurveyApp.cpp、App/SceneSelectUi.cpp、App/fluid/FluidParticleTest.cpp/.h、Platform/CommandLineOptions.cpp/.h。

## 実行中のFluid Simulationウィンドウへ移動

Simulation settingsをTop MenuからDam Break実行中のFluid Simulationウィンドウ（従来のParticle Testウィンドウ）へ移動。初回の既定設定は6144粒子、32×24×20、0.05m、重力(0,-9.81,0)、1/120秒。編集値は別に保持し、Restore defaultsは編集値を既定値に戻す。Applyで実行中のシーンを更新する。新しいPICリソースを先に確保し、シーンの再ロードでGPUの完了を待ってから旧リソースを置換。箱、初期カメラ、描画容量、格子とフィールドの表示範囲を更新し、流体を初期水柱へ戻してPause、Steps=0、Time=0、待機と未処理ステップを解除する。既存のデバッグ表示設定を保持する。撮影処理中はApplyを無効化し、リソース再生成との競合を避ける。PT非対応の設定では従来どおりSSFRへ切替。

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
