# PR #168 SVGF Windows スモークテスト結果

[PR #168](https://github.com/wkawamata/RtPbrSurvey/pull/168) は検証で見つかった2件を修正し、`1d26ab6` として main にマージ済み。検証した PR のコミットは `39ba187`。

## 検証条件と結果

Windows Release、GeForce RTX 3090、NRD SDK 無効。付属の固定カメラの検証シーンと Bistro Night を、各60フレーム描画して撮影した。

| 対象 | 結果 |
| --- | --- |
| Windows ビルド | SVGF の Temporal・À-trous シェーダーを含む Release ビルド成功 |
| 自動テスト | `RtPbrSurvey.PathTracingReconstructionPolicy` と `RtPbrSurvey.Screenshot` の2件が成功 |
| SVGF Stable Radiance、640×360 | Native PT と SVGF を撮影。SVGF はログで `reconstructionOutput=svgf`、`reconstructionStatus=ready`。PNG と EXR の両方で黒画面が解消したことを確認 |
| Bistro Night、1280×720 | SVGF は `ready`。Temporal と À-trous の GPU 時間が記録され、PNG にシーンが描画された |

付属シーンの EXR は、Native PT が32ビット浮動小数点、SVGF が16ビット浮動小数点だった。両方を読み戻し、RGB が有限で、SVGF 出力に非ゼロの画素があることを確認した。

## 検証中に修正した問題

1. SVGF の出力状態変数が NRD 専用のコンパイル条件内にあり、NRD SDK を無効にするとビルドに失敗した。変数を条件の外へ移した。
2. 付属シーンで、ログ上は SVGF が `ready` でも PNG と EXR は黒画面だった。GPU ディスクリプタのリングは8組だったが、Temporal と最大5回の À-trous で1フレームに6組使う。実行中の2フレーム分を確保するため12組に拡張し、再撮影で黒画面が解消した。

## 証跡と未検証項目

ローカルの `build/pr168-validation-fixed` に、付属シーンの `stable-native.exr`、`stable-svgf.exr`、`stable-svgf.png`、Bistro Night の `bistro-night-svgf.png` と対応するログを保存した。

カメラ移動時の残像、GT に対する画質、長時間の安定性は未検証。
