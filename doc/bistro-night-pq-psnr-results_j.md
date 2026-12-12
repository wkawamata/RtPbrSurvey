# Bistro Night の HDR10 PQ 画質比較

ST 2084 PQ PSNR では、PT+RR が全6時点で最も高かった。Frame 256 では PT+RR が **25.66 dB**、Native PT 累積が **19.91 dB** だった。線形 HDR PSNR では両者の順位が逆転したため、このレポートでは PQ PSNR を見た目の比較の主指標、線形 HDR PSNR を参考値とする。

## 計測条件

GT は Bistro Night の起動時カメラで撮影した 1920×1080 の Native PT 4096 spp。全候補で seed 1、1 spp/frame、`emissiveSamplingMode=2`、`throughputThreshold=0.01` を使用した。Frame 1〜8 は追加撮影で検証した。Frame 0 は有効な描画出力が得られない。PT+RR の Frame はログで確認した RR 処理完了回数。

GT と全候補に露出1.0、Reinhard、ペーパーホワイト300 nit、表示ピーク1000 nit を共通適用した。線形 Rec.709 RGB を Rec.2020 RGB に変換して ST 2084 で符号化し、量子化前の PQ RGB の全画素・全チャネルの MSE から共通ピーク1.0で PSNR を求めた。線形 HDR PSNR の共通ピークは1217.21。数値の順位は各指標内で比較する。

[画質テスト仕様](bistro-night-quality-test-spec_j.md) · [HDR シェーダー](../Shaders/shaders_ToneMap.hlsl)

## PSNR 比較表

各セルは **線形 HDR / ST 2084 PQ** の PSNR（dB）。

| Frame | Native PT 累積 | PT+NRD RELAX | PT+SVGF | PT+RR |
| ---: | ---: | ---: | ---: | ---: |
| 8 | 54.00 / 11.52 | 51.09 / 16.29 | 51.10 / 12.47 | 45.20 / 24.32 |
| 16 | 57.04 / 12.56 | 51.54 / 16.06 | 51.28 / 12.46 | 45.31 / 24.62 |
| 32 | 60.10 / 13.91 | 51.79 / 16.24 | 51.46 / 12.38 | 45.32 / 24.93 |
| 64 | 63.47 / 15.63 | 51.87 / 16.55 | 51.21 / 12.53 | 45.37 / 25.21 |
| 128 | 66.51 / 17.67 | 51.88 / 16.72 | 51.80 / 12.64 | 45.60 / 25.47 |
| 256 | 70.05 / 19.91 | 51.92 / 16.83 | 50.82 / 12.67 | 45.52 / 25.66 |

## Frame 0〜8 の追加計測

同じ条件で再撮影した HDR10 PQ PSNR（dB）。Frame 0 を指定した検証では有効な候補出力がなく、スコアは欠損値とした。Frame 8 は全4方式で既存の値と小数第2位まで一致した。

| Frame | Native PT 累積 | PT+NRD RELAX | PT+SVGF | PT+RR |
| ---: | ---: | ---: | ---: | ---: |
| 0 | — | — | — | — |
| 1 | 9.58 | 16.00 | 11.74 | 23.78 |
| 2 | 10.04 | 16.58 | 13.41 | 23.97 |
| 3 | 10.40 | 16.73 | 13.48 | 24.03 |
| 4 | 10.69 | 17.03 | 12.42 | 24.10 |
| 5 | 10.93 | 16.66 | 12.39 | 24.15 |
| 6 | 11.15 | 16.51 | 12.43 | 24.21 |
| 7 | 11.34 | 16.39 | 12.44 | 24.27 |
| 8 | 11.52 | 16.29 | 12.47 | 24.32 |

[追加計測 CSV（線形 HDR の参考値も含む）](images/bistro-night-pq/early-pq-psnr.csv)

## Frame 1〜256 の HDR10 PQ PSNR

横軸はフレーム数の底2の対数目盛り。Frame 8 は両計測で一致を確認し、1点にまとめた。破線は夜の静止画の主判定線 18.00 dB。PT+RR は 23.78 から 25.66 dB、Native PT 累積は 9.58 から 19.91 dB に上昇した。

![夜 Bistro の Frame 1〜256 の HDR10 PQ PSNR 推移](images/bistro-night-pq/bistro-night-pq-psnr-frames-1-256.png)

## 静止画の主判定線

主判定線は **HDR10 PQ PSNR 18.00 dB 以上、上限 256 フレーム**。Native PT 累積の 256 フレーム時点に 1.91 dB の余裕を持たせた。

| 方式 | 256 フレームの PQ PSNR | 判定線への到達 |
| --- | ---: | --- |
| Native PT 累積 | 19.91 dB | 合格。最初の実測到達は 256。128 と 256 の線形補間では約 147 フレーム |
| PT+NRD RELAX | 16.83 dB | 未達 |
| PT+SVGF | 12.67 dB | 未達 |
| PT+RR | 25.66 dB | 合格。最初の有効出力で 23.78 dB |

フレーム数は静止画の較正結果。到達時間は別途、実時間の計測が必要。

## NRD の点滅

薄い透過材があるシーンで、RELAX の履歴を毎フレームリセットしていた不具合は PR #177 で修正した。静止系列のローカル比較では、NRD 適用領域の平均輝度のピーク間変動が約 9.13% から約 0.18% に低下した。

修正後も局所的なちらつきは残る。夜のグローブを不透明にした比較でも NRD 適用領域の揺れが残り、別の局所キャプチャでは鏡面入力の一過性の高輝度が RELAX 出力と最終画像に伝わった例を確認した。薄い透過材で Native PT が使われるガラス内部の粒状ノイズも残る。これらの観測から、残るちらつき全体の主因や解消までは確定していない。18.00 dB は静止画の判定線で、時間方向の合否はフリッカ指標を較正してから決める。

[薄い透過材と NRD の実機検証](nrd-bistro-thin-transmission_j.md)

## NRD のノイズ分析 GIF

以下はノイズの原因調査で取得した短い診断系列。PQ PSNR 表の静止画とは撮影条件が異なる。

### NRD 履歴リセット修正の前後

静止時の履歴リセット修正前後を比較。

![NRD 履歴リセット修正の前後](images/bistro-night-pq/before-after.gif)

### 夜 Bistro の最終表示

全画面をバイリニアで縮小した静止カメラの系列。

![夜 Bistro の最終表示](images/bistro-night-pq/bistro-night-fullscreen-bilinear.gif)

### 夜 Bistro の左下 ROI の最終表示

1280×720 の左下 ROI（x=0、y=400、幅480、高さ320）を拡大。

![夜 Bistro の左下 ROI の最終表示](images/bistro-night-pq/bistro-night-lower-left-roi.gif)

### 夜 Bistro の左下 ROI の NRD 入出力

同じ付近の拡散・鏡面入力と RELAX 出力を比較。

![夜 Bistro の左下 ROI の NRD 入出力](images/bistro-night-pq/bistro-night-lower-left-nrd-ab.gif)

### 夜 Bistro の NRD 入力輝度ヒートマップ

拡散・鏡面入力の高輝度画素を着色表示。

![夜 Bistro の NRD 入力輝度ヒートマップ](images/bistro-night-pq/bistro-night-roi-input-luminance.gif)

## Frame 256 の画像比較

各画像は左から GT（4096 spp）、候補、ST 2084 PQ 差分ヒートマップ。左と中央には共通の表示用トーンマップを適用した。右は PQ 符号値の画素ごとの RGB 平均二乗誤差で、全方式共通の 10⁻⁶〜10⁻¹ の対数スケール。黄色ほど誤差が大きい。

### Native PT 累積 · PQ PSNR 19.91 dB

![Native PT 累積と GT の比較](images/bistro-night-pq/gt-vs-native256-pq-comparison.png)

### PT+NRD RELAX · PQ PSNR 16.83 dB

![NRD RELAX と GT の比較](images/bistro-night-pq/gt-vs-nrd256-pq-comparison.png)

### PT+SVGF · PQ PSNR 12.67 dB

![SVGF と GT の比較](images/bistro-night-pq/gt-vs-svgf256-pq-comparison.png)

### PT+RR · PQ PSNR 25.66 dB

![RR と GT の比較](images/bistro-night-pq/gt-vs-rr256-pq-comparison.png)

[Frame 256 計測値 CSV](images/bistro-night-pq/frame256-pq-psnr.csv)
