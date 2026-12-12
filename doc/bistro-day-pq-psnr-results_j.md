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

[追加計測 CSV（線形 HDR の参考値も含む）](images/bistro-day-pq/early-pq-psnr.csv)

## 1〜256 フレームの HDR10 PQ PSNR

横軸はフレーム数の底2の対数目盛り。Frame 0 は有効な出力がなく欠損扱い。Frame 8 は両計測の一致を確認し、1点にまとめた。PT + RR は 30.07 から 35.92 dB、Native PT 累積は 10.57 から 34.55 dB に上昇した。

![昼 Bistro の HDR10 PQ PSNR 推移](images/bistro-day-pq/bistro-day-pq-psnr-frames-1-256.png)

## 静止画の主判定線

昼 Bistro の静止画は **HDR10 PQ PSNR 31.00 dB 以上、上限 256 フレーム**を合格とする。PT + RR の Frame 3（31.30 dB）と Frame 4（31.57 dB）は、目視では見分けがつかなかった。統合グラフの破線はこの判定線を示す。

| 方式 | 最初に判定線へ到達した実測点 |
| --- | --- |
| Native PT 累積 | Frame 128（31.34 dB） |
| PT + NRD RELAX | 256 フレームまで未達 |
| PT + SVGF | 256 フレームまで未達 |
| PT + RR | Frame 2（31.09 dB） |

Frame 2 の合格は数値上の判定。目視比較を実施したのは Frame 3 と 4。

## 画質の参照画像 · PT+RR Frame 3

**PQ PSNR 31.30 dB**。昼 Bistro の主判定線 31.00 dB に合格した Frame 3 の出力。今後、NRD RELAX、SVGF などの画質改善では、この画像を目視の参照とし、同じ撮影・表示条件で主判定線への到達を目標とする。画像は共通の HDR 表示変換を使った SDR プレビュー。

![昼 Bistro の PT+RR Frame 3](images/bistro-day-pq/bistro-day-rr-frame3.png)

## 8〜256 フレームの SSIM

全画面の線形 HDR 輝度を、昼の 4096 spp GT に対して比較した参考指標。縦軸は 0.995〜1.000 を拡大して表示。収録した SSIM の測定点は 8、16、32、64、128、256 フレーム。

| フレーム | Native PT 累積 | PT + NRD RELAX | PT + SVGF | PT + RR |
| ---: | ---: | ---: | ---: | ---: |
| 8 | 0.99792 | 0.99838 | 0.99673 | 0.99934 |
| 16 | 0.99882 | 0.99851 | 0.99651 | 0.99946 |
| 32 | 0.99931 | 0.99860 | 0.99611 | 0.99956 |
| 64 | 0.99958 | 0.99861 | 0.99581 | 0.99962 |
| 128 | 0.99970 | 0.99860 | 0.99572 | 0.99956 |
| 256 | 0.99980 | 0.99860 | 0.99581 | 0.99968 |

![昼 Bistro の4方式の SSIM 推移](images/bistro-day-pq/bistro-day-ssim-frames-8-256.png)

## 主観評価（カメラ静止・移動）

| 方式 | 静止カメラ | 移動カメラ |
| --- | --- | --- |
| PT + Acc | 問題なし。14 FPS | 問題なし。14 FPS |
| PT + RR | 問題なし。7 RR FPS | 問題なし。7 RR FPS |
| PT + NRD | おおむね良好。20 FPS | ガラスにノイズが残り、影にボイリングが出る |
| PT + SVGF | 影が暗い。30 FPS | エッジに白い点状ノイズが出る |

RR の数値は新しい RR 画像の提示頻度。NRD と SVGF の移動時 FPS は未記録。

## NRD のノイズ分析 GIF

以下はノイズの原因調査で取得した短い診断系列。PQ PSNR 表の静止画とは撮影条件が異なる。

### 昼 Bistro の最終表示

全画面をバイリニアで縮小した静止カメラの系列。

![昼 Bistro の最終表示](images/bistro-day-pq/bistro-day-fullscreen-bilinear.gif)

### 昼 Bistro のエッジ ROI の NRD 入出力と最終表示

拡散・鏡面の入出力と最終表示を同じ ROI で比較。

![昼 Bistro のエッジ ROI の NRD 入出力と最終表示](images/bistro-day-pq/edge-nrd-rgb-and-display.gif)

### 昼 Bistro のエッジ ROI の NRD ガイド

モーションベクトルやヒット距離などの入力を着色表示。

![昼 Bistro のエッジ ROI の NRD ガイド](images/bistro-day-pq/edge-nrd-guides.gif)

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
