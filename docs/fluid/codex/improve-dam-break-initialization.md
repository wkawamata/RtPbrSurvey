# No.20 improve-dam-break-initialization

Fluid SimulationのSimulation settingsにInitial water（公称水柱寸法）、Initial spacing（目標粒子間隔）、Particles per liquid cell (avg)を表示。平均1未満を疎な配置として警告する。水面メッシュの密度正規化はRtFluidEngineのInitialWaterVolumeから取得し、水柱の公称体積と粒子数を共有する。

VS2022統合Debug x64ビルド成功。RTX3090で4097粒子のReset後初期配置・SSFR崩壊、49152粒子・dt 1/240秒のSSFR、20736粒子のPTを撮影、全4条件終了コード0、ERROR/CORRUPTIONなし。検証アプリ終了を確認。GUI手動操作は未検証。親のout/improve-dam-break-initializationに画像・ログを保存。親docs/codex/improve-dam-break-initialization.mdに初期配置8条件と時間刻みの比較を記録。

変更: App/fluid/FluidParticleTest.cpp、本文。
