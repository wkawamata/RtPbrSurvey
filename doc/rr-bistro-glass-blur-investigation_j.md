# 昼 Bistro のガラス像が DLSS Ray Reconstruction でぼける現象の調査

2026年12月15日時点の検証記録。対象は RtPbrSurvey の昼 Bistro で、店外から窓をアップで見た評価ケース `window close shot`。検証ブランチは `codex/rr-glass-sharpness`。

## 1. 目視での発見

静止画でも、PT+RR は窓枠やガラスの装飾線を保つ一方、ガラス内に見える石壁の目地や細かな模様をぼかす。PT+ACC の手動撮影には粒状ノイズが残るものの、目地を識別できる。以下は現象を見つけたときの画像。後述する4096 sppのGTは別途撮り直した。

| PT+RR | PT+ACC |
| --- | --- |
| ![手動撮影したPT+RR](images/rr-bistro-glass/observed-rr.png) | ![手動撮影したPT+ACC](images/rr-bistro-glass/observed-pt-acc.png) |

## 2. RR 入力・出力と GT の比較

Evaluate Cases に保存したカメラ、露出、切り出し範囲を使って再撮影した。RR 入力は `PathTracing.RrColor` の HDR バッファ、RR 出力はトーンマップ前の EXR。GT は Native PT の4096 spp累積を EXR に保存した。RR 入力と出力は同じ条件の別実行で取得し、撮影時のログで両方とも RR 処理完了64回、状態 `ready` を確認した。RR 入力はその時点のノイジーな1フレームで、64フレームの平均画像ではない。

| 項目 | 設定 |
| --- | --- |
| シーンとケース | Bistro（昼）、`window close shot` |
| 解像度と切り出し | 1920 × 1080、左上 (394, 20) から 997 × 908 px |
| 表示用変換 | 3画像に共通の露出 1.0、ACES RRT/ODT、sRGB |
| パストレーシング | 1 spp/frame、8バウンス、seed 1、`emissiveSamplingMode = 0`、`throughputThreshold = 0.01` |

左から RR 入力、RR 出力、PT+ACC GT。

![同じ窓のRR入力・RR出力・4096 spp GT](images/rr-bistro-glass/window-close-shot-full.png)

![窓内に見える石壁3か所を拡大した比較](images/rr-bistro-glass/window-close-shot-details.png)

RR 出力では、GT にある目地の細部が失われている。単発の RR 入力では粒状ノイズが強く、目地の信号量は判定できなかった。複数の RR 入力を線形 HDR で平均する撮影は未完了。ガラス内には反射像と透過像が重なるため、この合成画像から各成分の寄与を個別に確定することもできない。

## 3. 反射ヒット距離の試作

従来は、薄いガラスで透過をサンプリングしたフレームでは、その画素の反射ヒット距離が RR に渡らない。試作では、平滑な薄ガラスを対象に、サンプルが選んだ反射・透過の分岐から独立して鏡面方向をトレースし、その距離を RR のガイドに使った。ノイジーな色の生成経路は共通で、変更した入力は鏡面ヒット距離。

同じ窓を RR 処理完了64回で再撮影した。左から従来の RR、反射ヒット距離を追加した RR、PT+ACC GT。

![反射ヒット距離の変更前後と4096 spp GT](images/rr-bistro-glass/window-reflection-guide-preview.png)

石壁の目地は改善しなかった。窓全体の表示画像 PSNR は、従来と試作の両方で **31.22 dB**。この数値は共通のトーンマップと sRGB 変換を適用した8ビット表示画像を GT と比較したもので、HDR10 PQ PSNR とは異なる。移動時の残像と追加レイの GPU コストは未計測。

## 4. 次に切り分けること

1. 同じ静止カメラで複数の RR 入力を取得し、線形 HDR で平均する。石壁の目地が入力に含まれているかを GT と比較する。
2. 平面窓を対象に、反射先の仮想位置から深度とモーションを作る Primary Surface Replacement（PSR）を試す。同じ色入力で現行ガイド・反射優先・透過優先を比較する。
3. 同じカメラ軌道で窓枠の残像、窓の奥と反射像の鮮明さ、GPU 時間を確認する。

今回の試作は鏡面ヒット距離まで。PSR の仮想位置・深度・モーションの生成は、次の検証対象とする。

- [NVIDIA の PSR と反射・屈折の解説](https://developer.nvidia.com/blog/rendering-perfect-reflections-and-refractions-in-path-traced-games)
- [NVIDIA RTXPT の経路分離と RR ガイド生成](https://github.com/NVIDIA-RTX/RTXPT/blob/main/Docs/Design.md#path-trace-pre-pass-v-buffer-and-path-decomposition)
