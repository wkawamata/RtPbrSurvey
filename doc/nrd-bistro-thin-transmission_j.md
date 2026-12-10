# Bistro Night の薄い透過材と NRD RELAX

薄い透過材を含むシーンでも NRD RELAX を実行する。カメラレイの最初の確定ヒットが薄い透過面の場合は、そのピクセルを NRD の入力から除外し、合成で Native PT を表示する。ボリューム透過材を含むシーンの制限は維持する。

## Windows 実機結果

Windows Release、GeForce RTX 3090、NRD SDK 4.17.3。Work2 で Bistro Night の既定設定を読み込み、NRD RELAX、Pixel Center Primary、Denoiser Distance Diagnostics を有効にした。1280×720、1サンプル/フレーム、静止60フレームで採取した。実行ログは `reconstructionOutput=nrd`、`reconstructionStatus=ready`、`nrdPresentation=NRD RELAX diagnostic (per-pixel Native fallback)`。

`PathTracing.NrdConversionDiagnostics` の X が 14 のピクセルを薄い透過面として集計し、`PathTracing.NrdCompositionDiagnostics` の X が 1 のピクセルと照合した。

| 出力 | ピクセル数 |
| --- | ---: |
| NRD（壁、路面を含む） | 836,065 |
| Native PT（薄い透過材） | 84,710 |
| Native PT（その他の既存除外条件） | 825 |
| 合計 | 921,600 |

薄い透過面と NRD 適用範囲の重複は0ピクセルだった。起動に必要な Bistro の Git LFS アセット447件は、既存の実体とポインターの SHA-256 を照合して復旧した。

## カメラ移動

同じカメラ軌道を履歴維持有効と無効で各30フレーム撮った。ガラス枠が二重になる明瞭な残像は、確認したフレームでは見当たらなかった。枠周辺の明るさには差があり、ガラス内部の粒状ノイズは両方に残った。停止後の履歴収束はこの撮影の範囲外。

実機キャプチャには、作業ツリー上の連続履歴時のサンプル列維持と NRD EXR のコピー元修正も含まれていた。ここで集計した診断バッファと比較 GIF はそれぞれ PTBUF と表示出力を使った。
