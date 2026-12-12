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

## Frame 8〜256 の HDR10 PQ PSNR

縦軸は PSNR（dB）、横軸は Frame（底2の対数目盛り）。PT+RR は 24.32 → 25.66 dB、Native PT 累積は 11.52 → 19.91 dB だった。Native PT 累積の伸びが4方式で最も大きかった。

![夜 Bistro の HDR10 PQ PSNR 推移](images/bistro-night-pq/bistro-night-hdr10-pq-psnr-frames.png)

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

![夜 Bistro の Frame 0〜8 の HDR10 PQ PSNR 推移](images/bistro-night-pq/bistro-night-pq-psnr-frames-0-8.png)

[追加計測 CSV（線形 HDR の参考値も含む）](images/bistro-night-pq/early-pq-psnr.csv)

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
