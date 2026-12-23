# No.17 configure-fluid-simulation

Dam BreakのTop Menu → RtFluidSurvey → Simulation settingsで粒子数、XYZ計算格子数、セル幅、重力XYZ、時間刻みを変更できる。計算領域は等方セル幅×XYZ格子数で決まり、変更値は次のシーンロード時に適用する。箱、初期カメラの距離、デバッグ格子、表示範囲、粒子バッファ容量、ステップ計数と時間表示を設定と連動。Resetは同じ設定の初期水柱を再生成する。Close Scene時のGPU完了待ちを経て、異なる設定でシーンを開いたときにPICバッファを再生成する。

既定の6144粒子・32×24×20・0.05m・重力(0,-9.81,0)・1/120秒を維持。SSFRとPIC格子・粒子・格子フィールド描画は可変設定に対応。Marching Cubesおよび密度場デバッグはレンダラーが固定粒子数と固定範囲を前提とするため、6144粒子かつ領域1.6×1.2×1.0mでのみ選択可能。範囲外ではSSFRを使用する。将来の可変密度場対応は別の作業として検討する。

CLI: `-FluidConfig 4097 24 18 16 0.06 0 -6 0 0.005555556`（粒子数、XYZ格子数、セル幅m、重力XYZ m/s²、固定ステップ秒）。`-ShowFluidGrid`、`-FluidDebugMask`等と併用可能。

VS2022統合版 Debug x64ビルド成功。CLIで既定のStep/Reset、非既定のStep/Reset・格子、粒子/速度矢印、SSFR、既定PT、非既定PT指定時のSSFRを実機撮影して画像を確認。6条件の終了コード0、エラー該当なし、検証アプリ終了済み。GUI手動操作と設定をUIから変更して再ロードする試験は未実施。画像とログは親のout/configure-fluid-simulation。詳細なソルバー検証は親のdocs/codex/configure-fluid-simulation.mdを参照。

変更ファイル: App/RtPbrSurveyApp.cpp、App/SceneSelectUi.cpp、App/fluid/FluidParticleTest.cpp/.h、Platform/CommandLineOptions.cpp/.h。
