# No.19 profile-configurable-fluid-solver

LogFPS出力のRenderGraphFrameに、流体シーンの設定とDXGI LOCAL CurrentUsage/Budget（bytes）を追加。ログ取得時だけ実施し、GPU readbackは追加しない。

統合版Debug x64ビルド成功。RTX3090にて粒子数6144〜49152、PIC格子32×24×20〜64×48×40の15条件と基準PT再測定を実施。14条件と再測定が完走。64×48×40、49152粒子のPTでGPU時間約2.46秒、Runtimeエラー停止、nvlddmkm ID153を確認。検証プロセス終了済み。初期状態のメモリ予算確認を通過しており、原因は未確定。SSFRは同条件で完走。親リポジトリのdocs/codex/profile-configurable-fluid-solver.mdに詳細を記録。

変更: App/RtPbrSurveyApp.cpp、本文。
