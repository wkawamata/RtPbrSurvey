# No.22 validate-configurable-water-rendering

## 実装

- WaterMeshPass: 65,536再構成セル単位のBLAS分割、チャンク最大65,536三角形の予算、共有BLASバッファとscratch、TLAS InstanceIDによる共有頂点参照。毎回の全頂点クリアを新しく未使用になった末尾の無効化に変更。
- GPU上で予算超過を検出し、全領域を同一の粗い格子で再生成。細かい密度の最大値を集約し、薄層の欠落を抑える。粗格子の最大三角形数が総容量を超えない。通常描画はCPU読み戻しなし。
- SSFR: 1.4×初期粒子間隔の半径、シミュレーション領域との交差による深度・厚さクリップ。
- FluidParticleTest: 設定GUIに半径、PT密度格子、BLAS数・三角形予算・フォールバックstride、事前メモリ見積もりを実際のgeometry layoutに連動。
- -CheckFluidWaterMesh: 検証専用全頂点読み戻し・NaN末尾チェック。-FluidMeshBudget: 80〜65536の試験用縮小予算。

## 実機確認

RTX3090、統合Debug x64およびFluid OFF独立ビルド成功。Fluid OFFの通常Particle Test起動・撮影・終了コード0、D3D12エラーなし。SSFR/PT各6条件120フレーム完走。以前停止した49152粒子・64×48×40のPTは全GPU中央値6.223ms、p95 6.741ms、BLAS/TLAS中央値1.654ms、ローカルVRAM389.4MiB。262144粒子・64³格子でもPT全GPU12.345ms、p95 12.767ms。通常予算での三角形検証は不正0・フォールバック0。2048/チャンクの強制フォールバックでは3時点すべてフォールバック1、不正0、水面あり。高解像度からApplyによる49152→12289→6144、SSFR/PT切替、GPU粒子描画数一致を確認。全検証アプリ終了、D3D12 ERROR/CORRUPTIONなし。高解像度SSFRの粒子列由来の凹凸、PTの1 sppノイズ、フォールバックの形状近似は残る。

変更: App/RtPbrSurveyApp.cpp、App/fluid/FluidParticleTest.cpp/.h、Engine/RtPbrSurveyEngine.cpp/.h、Platform/CommandLineOptions.cpp/.h、Renderer/fluid/WaterMeshPass.cpp/.h、WaterSurfacePass.cpp/.h、Shaders/fluid/WaterMeshConfig.h、shaders_WaterMesh.hlsl、shaders_WaterSurface.hlsl、Shaders/shaders_PathTracing.hlsl、CLIドキュメント、本文。親docs/codex/validate-configurable-water-rendering.mdに詳細と比較表。
