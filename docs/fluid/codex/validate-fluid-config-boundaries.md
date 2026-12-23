# No.18 validate-fluid-config-boundaries

## 実装

- Simulation settingsに項目別の入力エラー、セル数、重力と時間刻みに関する警告を表示。無効値ではApply無効。
- Apply直前とCLIの明示設定でDXGIのローカルメモリ予算・現在使用量を取得。PIC、粒子および格子デバッグ、密度、Marching Cubes最大頂点、DXRのBLAS/TLASとscratchを見積もる。DXRのサイズはGetRaytracingAccelerationStructurePrebuildInfoから取得し、残予算の20%を確保する。
- メモリ予算不足又は取得失敗ではApplyを拒否し、理由を表示。PIC初期化失敗では現在のシーンを変更する前に戻り、E_OUTOFMEMORYの場合には設定の縮小を案内。
- 見積もりは既存のリソース使用量を差し引いた残予算に新規一式を比較する保守的な方法。後続の描画資源割り当て失敗や実行時の予算変動まで保証するものではない。

## 確認

統合版 Debug x64 ビルド成功。RTX 3090で -CheckFluidApply -CheckFluidWaterApply -CheckFluidDebugCounts による実機確認成功（6144→12289→6144、GPU描画数一致、カメラ維持、SSFR/PT切替）。D3D12 ERROR/CORRUPTIONなし、終了コード0。既存のリソース初期状態警告あり。画像・ログは親の out/validate-fluid-config-boundaries。アプリ終了確認済み。予算不足分岐を実際のメモリ枯渇で発生させる試験とGUI手動操作は未実施。

変更: App/RtPbrSurveyApp.cpp、App/fluid/FluidParticleTest.cpp、App/fluid/FluidParticleTest.h。
