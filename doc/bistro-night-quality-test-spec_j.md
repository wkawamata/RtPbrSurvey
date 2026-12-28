# Bistro Night 画質テスト仕様

specVersion: 4（2026-12-13）

RTXGI と揃え、GT と画質評価候補のスループット打ち切り閾値は 0.01 とする。
画質の主指標は HDR10 表示条件での ST 2084 PQ PSNR とし、線形 HDR PSNR は参考値として保存する。
v4 では、既存の較正結果に基づき夜 Bistro の静止画の主判定線を 18.00 dB に固定した。

## 目的

現状のNRDと独自デノイザ（SVGF）は夜シーンの画質ゲートに合格しない見込みである。
テストを「スモーク（動くか）」「画質判定（合格するか）」「比較表（数値を並べる）」の
3層に分け、PT+RRとPT+accumulation（多フレーム蓄積）が合格する画質ゲートを
現状の実力に基づいて決め、固定する。

画質の物差しは「目標 PQ PSNR への到達時間」とする。フレーム数は候補間で揃えない。
各候補について目標PSNRを超える最小フレーム数を測り、フレーム時間と掛けて
到達時間で比較する。性能が上がれば必要フレーム数が減り、到達時間が短くなる。
回帰試験ではこの到達時間（と必要フレーム数）の悪化を検出する。

先例: Muller et al. 2021 "Real-time Neural Radiance Caching for Path Tracing"
（ACM Trans. Graph. 40(4), Article 36）のTable 2 "Time to converge to equal MRSE"は、
提案法1フレームの誤差にベースラインが到達するまでのフレーム数と時間を測り、
speedupを出している（Bistro: PT+ReSTIR 8フレーム・110.7 ms 対
PT+ReSTIR+NRC 1フレーム・14.6 ms、7.6倍）。本仕様は指標をMRSEから固定PSNR線に
置き換えた変種である。

## 1. 層の分離

| 層 | 問い | 対象 | 不合格の扱い |
|---|---|---|---|
| スモーク | 起動・描画・提示backend・dispatchが正しいか | 全候補 | ブロッカー |
| 画質判定 | 目標PSNRに上限フレーム内で到達するか | PT+RR、PT+acc（合格必須）／NRD、SVGF（現状は不合格見込み） | RR/accはブロッカー。NRD/SVGFは既知の不合格として記録し、合否を偽らない |
| 比較表 | PQ PSNR・到達時間・必要フレーム数・参考指標を並べる | 全候補 | 合否なし。注記（fallback率、EXR精度）を付ける |

NRD/SVGFの画質不合格はスモーク不合格ではない。

## 2. 固定条件（データ仕様）

- シーン: Bistro Night 起動時カメラ、1920x1080。
- GT: Native PT 4096 spp、seed 1、1 spp/frame、デノイザなし、
  emissiveSamplingMode 2、throughputThreshold 0.01、globe emissive scale 0.29、
  bulb emissive 0、emissive multiplier 10.4。
  float OpenEXR（`Tests/PathTracing/References/BistroNight/bistro-night-gt-4096.exr`）。
  8192 spp版はノイズフロア確認用に保持する。
- 候補は全てGTと同一のintegrator条件（emissiveSamplingMode 2、
  throughputThreshold 0.01、seed 1）で撮る。FPS既定
  （emissiveSamplingMode 0、throughputThreshold 0.01）は比較表の別行のみとし、
  画質判定には使わない。
- 候補: PT+acc（Native accumulation）、PT+RR（DLSS Ray Reconstruction）、
  NRD、SVGF。Native単体は比較基準として併記する。
- フレーム数系列: 8 / 16 / 32 / 64 / 128 / 256。各点でPSNRを測り、
  PQ PSNR の目標線との交点を補間で求める。上限256フレームで未達の場合は「>256」と記録する。
  Frame 0〜7 は未キャプチャ。8で到達済みの場合は「≤8」と記録する。
  Native PT、NRD、SVGF の横軸は PT の累積サンプル数（1 spp/frame）、
  PT+RR の横軸はログの `ptRr.completedCount` で確認した RR 処理完了回数。
  今回の RR 撮影ではフレーム数の2倍を `-CaptureAfterFrames` に指定し、
  `outputVerified` と完了回数の一致を検証した。
- キャプチャ: pre-tonemap linear HDR EXR。提示backendと一致するコピー元であること。
  SVGFはRGBA16F由来のhalf EXR、他はfloat EXR。この精度差はmanifestと比較表に明記する。
- NRD行はper-pixel Native fallback率（現状約9.2%）を必ず併記する。

## 3. 指標の定義

### 主指標の ST 2084 PQ PSNR

1. 1920×1080 の GT と各候補の pre-tonemap linear HDR EXR を同じ画素位置で比較する。
2. 全画像に露出1.0、Reinhard、ペーパーホワイト300 nit、表示ピーク1000 nit を適用する。
   画像ごとの露出補正や最大値での正規化は行わない。
3. アプリの HDR シェーダーに合わせて、各線形 RGB 成分を `x = max(RGB, 0)`、
   `t = x / (1 + x)` とし、`t ≤ 0.5` では `600 × t` nit、
   それより上では `300 + 1400 × (t - 0.5)` nit に写像する。
   0〜1000 nit に制限し、線形 Rec.709 RGB から Rec.2020 RGB へ変換してから
   ST 2084 で符号化する。PQ 符号値 1.0 は 10,000 nit に対応する。
   [HDR シェーダー](../Shaders/shaders_ToneMap.hlsl)
4. 量子化前の 0〜1 の PQ 符号値で、RGB 全画素・全チャネルの MSE を求める。
   共通ピークは 1.0 とし、`PQ PSNR = -10 × log10(MSE_PQ)`（dB）とする。

### 参考指標の線形 HDR PSNR

- 同じ EXR の線形 RGB 全画素・全チャネルから MSE を求める。
  今回の 4096 spp GT の RGB 最大値を丸めた 1217.21 を全候補共通のピークとして、
  `Linear HDR PSNR = 10 × log10(1217.21² / MSE_linear)`（dB）を保存する。
- 夜 Bistro では GT の明るい上位0.1%の画素に RGB 二乗信号電力の約97.1%が集中する。
  高輝度灯具の誤差に強く左右され、主観評価と乖離したため参考値として扱う。
  旧式の `10 × log10(mean(GT²) / MSE)` は信号電力基準の SNR として区別する。

### 画質判定と補助指標

- 夜の静止画の主判定線は **PQ PSNR 18.00 dB 以上**。上限は 256 フレーム。
  較正では PT+acc が 256 フレームで 19.91 dB に達し、主判定線に対して 1.91 dB の余裕がある。
  PT+RR は最初の有効出力で 23.78 dB。旧計測の 35 / 40 dB 参照線は PQ に引き継がない。
- 到達時間 = 交点フレーム数（補間値）x 全体フレーム時間のmedian。
  フレーム時間はデノイザ込みの全体フレーム時間とし、候補ごとに別runで測る
  （`-LogFPS 1`、VSync OFF、median / p95を記録）。
- 併記指標: ΔE76 mean / median / p95、SSIM、輝度比（候補/GT）。
  ROI別ΔEは定義済み矩形がある場合のみ。
- フリッカ指標: 静止系列の最後30フレームにおけるフレーム間ΔE76平均。
  当面は記録のみとし、閾値は較正runの分布を見てから決める。

## 4. 較正と凍結

1. 較正runを1回行う: 全候補についてフレーム数系列の PQ PSNR 曲線とフレーム時間を測る。
2. 初回の夜の主判定線は本仕様の v4 で凍結した。
   第7節と[計測レポート](bistro-night-pq-psnr-results_j.md)の静止画較正結果を根拠とする。
3. 以後の閾値変更はspecVersionを上げ、変更理由を測定前に記録する。
   結果を見てから閾値を緩めない。
4. NRD/SVGFは同じ目標線で判定し、不合格なら不合格と記録する。
   合格必須化は、設定変更や実装改善で到達が見えた時点で別途判断する。

## 5. manifest（1 run = 1 JSON）

必須フィールド:

- specVersion
- commit、exeビルド構成（Release、NRD SDK有無と版）、GPU、ドライバ
- scene、解像度、カメラが起動時であることの確認方法
- GTファイル名とSHA-256、scene_configスナップショットのSHA-256
- 候補名、reconstructionRequested / reconstructionOutput / reconstructionStatus、
  nrdFailure、dispatchCount、fallback率（NRDのみ）
- accumulatedSamples、randomSeed、emissiveSamplingMode、throughputThreshold
- フレーム数系列の各点の PQ PSNR と参考の線形 HDR PSNR、それぞれの共通ピーク、
  露出、トーンマップ、ペーパーホワイトと表示ピーク、PQ 符号化前の色空間変換
- 交点フレーム数、到達時間、EXR精度（half / float）
- ΔE76 mean / median / p95、SSIM、輝度比、フリッカ指標
- フレーム時間 median / p95

ログ由来の値は検証スクリプト側で照合し、manifestと食い違えばrun無効とする。

## 6. スモークゲート（全候補共通）

- `[ERROR]` / `[CORRUPTION]` がない。
- reconstructionOutputが候補と一致する（Nativeフォールバックの混入がない）。
  NRDはstatus ready、nrdFailureが空、dispatchCount > 0。
- accumulatedSamples、seed、emissiveSamplingMode、throughputThresholdが仕様どおり。
- 静止系列で履歴resetが継続しない（frameIndexが増え、reset=falseが続く）。
- EXRが提示backendのコピー元と一致する（trap check）。

## 7. 今回の PQ PSNR 計測結果

| Frame | Native PT 累積 | PT+NRD RELAX | PT+SVGF | PT+RR |
| ---: | ---: | ---: | ---: | ---: |
| 8 | 11.52 | 16.29 | 12.47 | 24.32 |
| 16 | 12.56 | 16.06 | 12.46 | 24.62 |
| 32 | 13.91 | 16.24 | 12.38 | 24.93 |
| 64 | 15.63 | 16.55 | 12.53 | 25.21 |
| 128 | 17.67 | 16.72 | 12.64 | 25.47 |
| 256 | 19.91 | 16.83 | 12.67 | 25.66 |

単位は dB。今回のグラフは横軸を Frame（底2の対数目盛り）、縦軸を PQ PSNR とした。
Frame 256 の比較画像は左から GT、候補、PQ 符号値の画素ごとの RGB 平均二乗誤差。
ヒートマップは全方式で共通の対数スケール（10⁻⁶〜10⁻¹）を用いた。
左と中央のプレビューには共通の表示用トーンマップを適用した。

## 8. 未決事項

- ROI矩形（街灯・ガラス・暗部など）はGT画像から決める。推測で置かない。
- フリッカ指標の閾値（較正run後）。
- scene 41のΔE76ゲートは本仕様とは別に、不透明対照の採点で
  「alpha MASK固有かRELAX一般か」を分けてから扱いを決める。
