# No.22ex03 implement-gpu-apic

Dam Breakの `Fluid Simulation → Simulation settings → Velocity transfer` にAPICを追加した。PIC、FLIP、APICを選んでApplyすると、カメラと水面設定を保持したまま0ステップ・Pauseで初期化する。既定はPIC、FLIPのみ混合率を表示する。APICの48 B/粒子のバッファをApply時のメモリ見積もりとDXGIログに含めた。

RTX 3090、統合版Debug x64で実機CLI回帰を実施。APIC→FLIP→PICとFLIP→APIC→PICのApply、APICでのPause・Step・Reset、SSFRと高解像度PT、GPU描画数を確認した。Fluid OFFのビルドと従来Particle Testの起動も成功。D3D12エラーは0で、テスト用アプリは終了済み。Windows画面操作ヘルパーの起動エラー（os error 267）によりGUIのクリック確認は未実施。ソルバー検証と計測値は親リポジトリの `docs/codex/implement-gpu-apic.md` に記録した。

変更ファイルは `App/RtPbrSurveyApp.cpp`、`App/fluid/FluidParticleTest.cpp`、`Platform/CommandLineOptions.cpp`、`Platform/CommandLineOptions.h`、`doc/cli-flags.md` とこの記録。
