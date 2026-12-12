# Bistro Night 画質テスト仕様

specVersion: 1（2026-12-12）

## 目的

現状のNRDと独自デノイザ（SVGF）は夜シーンの画質ゲートに合格しない見込みである。
テストを「スモーク（動くか）」「画質判定（合格するか）」「比較表（数値を並べる）」の
3層に分け、PT+RRとPT+accumulation（多フレーム蓄積）が合格する画質ゲートを
現状の実力に基づいて決め、固定する。

画質の物差しは「目標PSNRへの到達時間」とする。フレーム数は候補間で揃えない。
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
| 比較表 | 到達時間・必要フレーム数・ΔE/SSIMを並べる | 全候補 | 合否なし。注記（fallback率、EXR精度）を付ける |

NRD/SVGFの画質不合格はスモーク不合格ではない。

## 2. 固定条件（データ仕様）

- シーン: Bistro Night 起動時カメラ、1920x1080。
- GT: Native PT 4096 spp、seed 1、1 spp/frame、デノイザなし、
  emissiveSamplingMode 2、throughputThreshold 0、globe emissive scale 0.29、
  bulb emissive 0、emissive multiplier 10.4。
  float OpenEXR（`Tests/PathTracing/References/BistroNight/bistro-night-4096.exr`）。
  8192 spp版はノイズフロア確認用に保持する。
- 候補は全てGTと同一のintegrator条件（emissiveSamplingMode 2、
  throughputThreshold 0、seed 1）で撮る。FPS既定
  （emissiveSamplingMode 0、throughputThreshold 0.01）は比較表の別行のみとし、
  画質判定には使わない。
- 候補: PT+acc（Native accumulation）、PT+RR（DLSS Ray Reconstruction）、
  NRD、SVGF。Native単体は比較基準として併記する。
- フレーム数系列: 8 / 16 / 32 / 64 / 128 / 256。各点でPSNRを測り、
  目標線との交点を補間で求める。上限256フレームで未達の場合は「>256」と記録する。
- キャプチャ: pre-tonemap linear HDR EXR。提示backendと一致するコピー元であること。
  SVGFはRGBA16F由来のhalf EXR、他はfloat EXR。この精度差はmanifestと比較表に明記する。
- NRD行はper-pixel Native fallback率（現状約9.2%）を必ず併記する。

## 3. 指標の定義

- PSNR: linear HDRのまま、GT信号電力に対する相対MSEで定義する。
  `PSNR = -10 * log10(MSE / mean(GT^2))`。ピーク値の置き方で数値が動かない形とする。
- 目標線:
  - 参照線として35 dBと40 dBを常に記録する（到達可否と到達時間）。
    昼Bistroは40 dBでも到達可能な見込みである。
  - 夜Bistroは35 dBに到達できない場合がある。夜の主判定線は較正runの実力を見て決める。
    決め方: PT+accとPT+RRが上限フレーム内で余裕を持って到達できる水準に置く。
    主判定線を下げても参照線（35 / 40 dB）は動かさない。
- 到達時間 = 交点フレーム数（補間値）x 全体フレーム時間のmedian。
  フレーム時間はデノイザ込みの全体フレーム時間とし、候補ごとに別runで測る
  （`-LogFPS 1`、VSync OFF、median / p95を記録）。
- 併記指標: ΔE76 mean / median / p95、SSIM、輝度比（候補/GT）。
  ROI別ΔEは定義済み矩形がある場合のみ。
- フリッカ指標: 静止系列の最後30フレームにおけるフレーム間ΔE76平均。
  当面は記録のみとし、閾値は較正runの分布を見てから決める。

## 4. 較正と凍結

1. 較正runを1回行う: 全候補についてフレーム数系列のPSNR曲線とフレーム時間を測る。
2. 夜の主判定線を上記の決め方で置き、較正runのmanifestとともに本仕様書へ追記して凍結する。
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
- フレーム数系列の各点のPSNR、交点フレーム数、到達時間、EXR精度（half / float）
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

## 7. 未決事項

- 夜の主判定線の具体値（較正run後）。
- ROI矩形（街灯・ガラス・暗部など）はGT画像から決める。推測で置かない。
- フリッカ指標の閾値（較正run後）。
- scene 41のΔE76ゲートは本仕様とは別に、不透明対照の採点で
  「alpha MASK固有かRELAX一般か」を分けてから扱いを決める。
