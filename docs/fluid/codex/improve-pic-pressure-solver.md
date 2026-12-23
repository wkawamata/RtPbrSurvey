# No.21 improve-pic-pressure-solver

Simulation settingsに設定から求めた内部サブステップ数・内部dt、圧力sweep数を表示し、内部サブステップ上限到達を警告する。ホストの時間刻み・Step操作は既存の仕様を維持する。

統合版Debug x64ビルド成功。RTX3090で49,152粒子、64×48×40、1/120秒のSSFR、圧力デバッグ、Pause/Step/Reset、20,736粒子のPT描画をCLI確認。各終了コード0、D3D12 ERROR/CORRUPTIONなし、アプリ終了確認済み。高解像度PTはNo.19の停止問題があるためNo.22で調査。親のout/improve-pic-pressure-solverに画像とログを保存。

変更: App/fluid/FluidParticleTest.cpp、本文。
