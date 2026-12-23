# Dam Breakの初期設定、再生・撮影操作とメニュー整理

## 実装内容

- Top MenuのSaved ScenesとShadow Testを既定で閉じるTreeNodeに変更。Fluid ONビルドでは既定で開くRtFluidSurveyノードにDam Breakを配置。Evaluation Casesとの互換性のため内部シーン名はFluid Particle Testを維持。
- Evaluation CasesのFluid02からFreeLookカメラの位置 (-0.030105235, 1.064844251, 4.180840969)、回転 (0.135436386, -3.150922775, -0.000000053274306) rad、up、垂直FOV 50度を初期設定に転記。水面はSSFR、Particles OFF、初回はPause、0ステップ。既存の単発CLIキャプチャは自動再生を維持。
- Start、Step、Reset、AutoCapture、Waitを同じ行に配置。AutoCaptureは既存のCapture Session開始処理（F8と共通）を呼ぶ。Wait ON時だけPlayback speedの下にWait Frameスライダーを表示（既定ON、60、範囲0～600）。キャプチャ中は受理済み撮影フレーム数で待機し、撮影なしの場合は描画フレームで待機する。待機中の計算を停止し、完了後にPlayingへ移行する。待機中のStepと待機パラメーターの変更を無効化。撮影に失敗した場合は停止状態を維持する。
- VSyncをTop Menuと実行時Debugの最上部に表示。既存のBasic Settings内のVSyncを移動し、同一のエンジン設定とPresentのsyncIntervalに接続。CLIの既定OFFとEnableVSync指定を維持。
- GPU回帰確認用に-CheckFluidCaptureWaitを追加。GUIと共通の再生開始処理を使用し、実際のCapture Sessionで待機中の計数0、60フレーム受理後のPlaying、65フレーム時点までの計算開始を検証する。

## 実機確認（2026-12-23）

VS2022統合版 RtFluidSurvey.sln、Debug x64、Fluid ON、1920x1080。ローカルGPUで実行。

| 確認項目 | 結果 |
|---|---|
| 最終ビルド | PASS（終了コード0） |
| 初期SSFR・カメラ・水柱 | PASS（初期画像を確認） |
| Step/Reset | PASS（0→1→2→0を既存CheckFluidSimulationControlsで確認。初期とReset後のPNGがSHA-256一致） |
| VSync既定OFF・EnableVSync | PASS（両CLI条件で実行・PNG出力、終了コード0。GUI操作は未確認） |
| AutoCaptureの待機と再生開始 | PASS（最終版で70フレーム受理・保存、drop 0、最初の60枚がSHA-256一致、61枚目から変化。ステップ数の内部検証もPASS） |
| D3D12 Debug Layer | ERROR/CORRUPTION/DEVICE_REMOVEDの該当なし。既存のリソース初期状態WARNINGあり |
| 起動した検証プロセス | 全件終了を確認 |
| GUI手動操作 | 未確認。computer-use/skyとCUAの起動がos error 267（The directory name is invalid）で失敗。TreeNode、チェックボックス、スライダーの実際のクリックとF8のGUI連動、AutoCapture OFF時の待機は今後のGUI確認項目 |

Capture Sessionの回帰確認では、実際の撮影開始はCLIで行い、GUIと共通の再生開始メソッドをテストから呼び出した。ROIはFluid02のスクリーンショットに合わせて (639,305,640,480)。F8の物理キー入力は未実施。

再現コマンド（統合版exeのディレクトリで実行。出力先は新規ディレクトリを指定）

```powershell
.\RtPbrSurvey.exe -CheckFluidCaptureWait -WindowSize 1920 1080 -CaptureSessionOutputDir C:\work\RtFluidSurvey\out\capture-wait-check -CaptureSessionBaseName auto-wait -CaptureSessionFormat png -CaptureSessionFps 60 -CaptureSessionFrames 70 -CaptureSessionClock fixed-step -CaptureSessionRoi 639 305 640 480 -LogToFile C:\work\RtFluidSurvey\out\capture-wait-check.log -ExitAfterCapture
```

記録画像・ログは親リポジトリの `out/dam-break-controls-validation` に保存（Git管理対象外）。最終結果は `wait-final.log` と `wait-final/auto-wait_000000.png`～`auto-wait_000069.png`。初期画面は `initial.png`。

## 変更ファイル

- App/SceneSelectUi.cpp
- App/DebugUi.cpp
- App/RtPbrSurveyApp.cpp
- App/fluid/FluidParticleTest.cpp / .h
- Platform/CommandLineOptions.cpp / .h
