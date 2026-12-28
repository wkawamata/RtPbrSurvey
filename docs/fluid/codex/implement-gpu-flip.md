# No.22ex02 implement-gpu-flip

Dam BreakのSimulation settingsにVelocity transfer（PIC/FLIP）とFLIP ratio（0〜1）を追加。既定PIC、FLIPの初期比率0.95。Applyはメモリ予算にFLIP履歴を加え、既存のカメラと水面モードを保った初期化を利用する。現在の方式と比率はFluid Simulationの上部に表示する。

RTX 3090の統合版Debug x64で、CLI回帰によるPIC→FLIP→PIC、Pause/Step/Reset、SSFR/PT、49,152粒子PTの120フレームとメッシュ検査を確認した。D3D12エラー0、検証アプリは終了済み。Fluid OFFのビルドと従来Particle Testも正常終了。GUIのクリック確認はWindows操作ツールの起動エラー（os error 267）により未実施。親の `docs/codex/implement-gpu-flip.md` にソルバー検証・実機ログ・GPU時間の詳細を記録した。

変更: App/RtPbrSurveyApp.cpp、App/fluid/FluidParticleTest.cpp、Platform/CommandLineOptions.cpp/.h、CLIドキュメントと本文。
