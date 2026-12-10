# NRD Alpha Mask の Windows 検証結果

[PR #177](https://github.com/wkawamata/RtPbrSurvey/pull/177) の `ed9a759` を NRD SDK 4.17.3 有効の Windows Release でビルドした。GPU は GeForce RTX 3090。指定の `validate_nrd_alpha_mask.py` を既定値で実行した。解像度は640×360、候補は60フレーム、GTは4096フレーム。

## 結果

- ステータスは `failed`、終了コードは `1`。
- 不透明版とマスク版の静止 NRD、Native PT、NRD EXR、4096 spp GT、法線・粗さ、ViewZ の7件を検証スクリプトが受理した。
- 8件目の `mask-motion-nrd` はキャプチャに成功した。ログは `reconstructionOutput=nrd`、`reconstructionStatus=ready`、`accumulatedSamples=1`。スクリプトが期待する60と一致せず停止した。
- `metrics` は未出力。スクリプトは全キャプチャの検査後に画質を計測する。

`report.json` の `failures`:

```json
["accumulatedSamples mismatch"]
```

## 切り分けと修正案

移動キャプチャの `.ptbuf` では、NRD の `frameIndex=60`、`dispatchCount=10`、`continuousCameraHistory=true`、`reset=false`、`recorded=true` を確認した。前回と今回のビュー行列も異なっており、撮影時にカメラが移動していた。

カメラの移動で Native PT の Accumulation はリセットされるが、連続カメラ履歴を有効にした NRD は履歴を維持できる。現行テストの `assess_log` は固定時と移動時の両方で `accumulatedSamples == frames` を要求するため、今回の移動キャプチャを誤って失敗として扱う。

固定カメラのサンプル数検査は維持する。移動カメラでは Native PT の累積サンプル数と要求フレーム数の一致を要求せず、NRD のフレーム進行、実ディスパッチ、履歴維持、リセットなしをメタデータで検証する。修正後は新しい出力フォルダで全ケースを再実行し、モーションベクトルと画質指標を確認する。

## 修正

上記の修正案を `validate_nrd_alpha_mask.py` に適用した。移動キャプチャでは `accumulatedSamples` の一致を要求せず、NRD の `frameIndex`、`dispatchCount`、連続履歴、リセットなしを検証する。静止画質の `metrics` は移動キャプチャ前に `report.json` へ記録するよう順序も変更した。新しい出力フォルダでの再実行待ち。
