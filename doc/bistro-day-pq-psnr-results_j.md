# 昼 Bistro の HDR10 PQ 画質比較

ST 2084 PQ PSNR はフレーム 1〜8 の追加計測を含む全13点で PT + RR が最高だった。フレーム 1 は **30.07 dB**。フレーム 256 では PT + RR が **35.92 dB**、Native PT 累積が **34.55 dB** だった。

## 計測条件

GT は昼 Bistro の起動時カメラで撮影した 1920×1080 の Native PT 4096 spp。全候補で seed 1、1 spp/frame、`emissiveSamplingMode=2`、`throughputThreshold=0.01` を使用した。RR のフレーム数はログで確認した処理完了数。

GT と候補に露出 1.0、Reinhard、ペーパーホワイト 300 nit、表示ピーク 1000 nit を共通適用した。Rec.709 から Rec.2020 に変換し、量子化前の ST 2084 PQ RGB をピーク 1.0 で評価した。参考の線形 HDR PSNR は昼 GT の RGB 最大値を丸めた 138.83 を共通ピークとした。

[夜 Bistro の画質テスト仕様](bistro-night-quality-test-spec_j.md) · [HDR シェーダー](../Shaders/shaders_ToneMap.hlsl)

## PSNR 比較表

各セルは **線形 HDR / ST 2084 PQ** の PSNR（dB）。

| フレーム | Native PT 累積 | PT + NRD RELAX | PT + SVGF | PT + RR |
| ---: | ---: | ---: | ---: | ---: |
| 8 | 54.26 / 17.82 | 54.67 / 23.19 | 53.18 / 18.54 | 55.46 / 32.40 |
| 16 | 53.30 / 21.09 | 54.80 / 24.04 | 53.12 / 18.51 | 55.91 / 33.35 |
| 32 | 56.73 / 24.54 | 54.87 / 24.90 | 53.21 / 18.26 | 56.48 / 34.23 |
| 64 | 57.52 / 28.01 | 54.87 / 25.29 | 52.87 / 18.21 | 56.96 / 34.97 |
| 128 | 56.70 / 31.34 | 54.87 / 25.13 | 52.89 / 18.22 | 56.88 / 34.18 |
| 256 | 60.65 / 34.55 | 54.88 / 24.97 | 53.15 / 18.23 | 57.92 / 35.92 |

## フレーム 0〜8 の追加計測

同じ条件で再撮影した HDR10 PQ PSNR（dB）。フレーム 0 は有効な候補出力が得られず欠損値とした。 フレーム 8 は全4方式で既存値と小数第2位まで一致した。 PT + RR はフレーム 1 の 30.07 dB から全時点で最高だった。

| フレーム | Native PT 累積 | PT + NRD RELAX | PT + SVGF | PT + RR |
| ---: | ---: | ---: | ---: | ---: |
| 0 | — | — | — | — |
| 1 | 10.57 | 21.18 | 16.20 | 30.07 |
| 2 | 12.43 | 21.70 | 18.23 | 31.09 |
| 3 | 13.81 | 22.15 | 18.63 | 31.30 |
| 4 | 14.90 | 22.66 | 18.24 | 31.57 |
| 5 | 15.80 | 22.67 | 18.34 | 31.77 |
| 6 | 16.56 | 22.87 | 18.46 | 32.01 |
| 7 | 17.23 | 23.04 | 18.53 | 32.22 |
| 8 | 17.82 | 23.19 | 18.54 | 32.40 |

![昼 Bistro のフレーム 0〜8 の HDR10 PQ PSNR 推移](images/bistro-day-pq/bistro-day-pq-psnr-frames-0-8.png)

[追加計測 CSV（線形 HDR の参考値も含む）](images/bistro-day-pq/early-pq-psnr.csv)

## 8〜256 フレームの HDR10 PQ PSNR

横軸はフレーム数の底2の対数目盛り。PT + RR は 32.40 から 35.92 dB、Native PT 累積は 17.82 から 34.55 dB に上昇した。

![昼 Bistro の HDR10 PQ PSNR 推移](images/bistro-day-pq/bistro-day-hdr10-pq-psnr-frames.png)

## 256 フレームの画像比較

各段は左から 4096 spp GT、候補、PQ RGB 平均二乗誤差。左と中央は共通の HDR 表示変換を SDR プレビュー化したもの。右は全方式共通の対数スケール（10⁻⁶〜10⁻¹）で、黄色ほど誤差が大きい。

### Native PT 累積 · PQ PSNR 34.55 dB

![Native PT 累積 の GT・候補・差分比較](images/bistro-day-pq/gt-vs-native256-pq-panels.png)

### PT + NRD RELAX · PQ PSNR 24.97 dB

![PT + NRD RELAX の GT・候補・差分比較](images/bistro-day-pq/gt-vs-nrd256-pq-panels.png)

### PT + SVGF · PQ PSNR 18.23 dB

![PT + SVGF の GT・候補・差分比較](images/bistro-day-pq/gt-vs-svgf256-pq-panels.png)

### PT + RR · PQ PSNR 35.92 dB

![PT + RR の GT・候補・差分比較](images/bistro-day-pq/gt-vs-rr256-pq-panels.png)

[全24点の CSV](images/bistro-day-pq/pq-psnr-frames.csv) · [256 フレームの CSV](images/bistro-day-pq/frame256-pq-psnr.csv)
