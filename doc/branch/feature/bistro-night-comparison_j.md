# Bistro Night Comparison — ThreeRT と条件を揃える比較表の設計

ThreeRT の `docs/COMPARE.md`（Milestone 1: Bistro night）の計測条件に RtPbrSurvey を
合わせ、同じ土俵で Native PT / DLSS RR / NRD を測るための設計メモ。
数値の出典: ThreeRT COMPARE.md（main, 2026-12-03 取得）。

## 1. 揃える条件（ThreeRT 側の定義）

| 項目 | ThreeRT の条件 | RtPbrSurvey での対応 |
|---|---|---|
| シーン | Bistro（夜） | Bistro の夜ライティング版を用意する（現在は RTXGI 比較用の昼 sun/sky が主流） |
| 解像度 | 1280 x 720 | 1280 x 720 に固定（README の 1080p スクリーンショットとは別計測） |
| 露出 | EV100 2 | 露出を EV100 2 相当に固定し、自動露出は切る |
| カメラ | シーン FBX の最初のポーズ | 対応する固定カメラを定義する（RTXGI 整合済みの 45° FOV を流用できるか要確認） |
| 静止画の取り方 | 静止カメラで 64 フレーム蓄積後 | PT 蓄積 64 フレーム時点の画像で ΔE / SSIM を測る |
| 参照画像 | 自前オフライン PT、4096 spp、278 s/frame、クランプなし・デノイザなし | Native PT をデノイザなしで高 spp（4096 spp 相当）まで蓄積したものを参照にする |
| ノイズフロア | 参照 1024 spp 版と 4096 spp の差（ΔE 1.8 / SSIM 0.932） | 同じく低 spp 版を1行入れ、指標の下限として明示する |
| フレームコスト | GPU 時間。ライブは動的解像度（内部 scale を併記）、フル解像度も別行 | WorkMeter の GPU 時間。DLSS の内部解像度（scale）を必ず併記する |

## 1.5 ThreeRT リポジトリから得られた正確な条件（scenes/bistro.ts）

ThreeRT のシーン定義ファイル `scenes/bistro.ts`（2026-12-03 取得）に、
夜 Bistro の全パラメータが数値で入っていた。手合わせは不要で、これを
そのまま RtPbrSurvey 側に写せば条件が一致する。

- 夜の正体: ORCA Bistro は「解析ライティングと環境マップなしで描くと
  夜になる」シーン。変換時に FBX の太陽は落とされ、光源は emissive のみ。
- 環境（夜空のグロー）: SkyColor RGB (0.35, 0.45, 0.8)、強度 0.04
  （約 0.02 nits の青いグロー）。
- Emissive スケール: EMISSIVE_POWER = 1000（Falcor の emissive テクスチャ
  値をそのまま nits に。街灯グローブは約 420 nits、約 370 lm / 個）。
- カメラ（FBX 最初のポーズ、glTF 座標系・Y-up・メートル）:
  - position [24.823, 3.161, -61.648]
  - target [21.639, 2.578, -52.187]
  - vertical FOV 33.97°（RTXGI 整合の 45° とは別物である点に注意）
  - near 0.05 / far 1000
- 露出: manual exposure EV100 = 2（`camera.setManualExposure(2)`）。
- 解像度: 1280 x 720。

RtPbrSurvey 側の対応作業は「太陽なし＋この SkyColor 相当の環境＋
emissive スケール 1000＋このカメラと露出のプリセット」を Bistro の
評価プリセットとして用意することになる。

## 2. 比較表テンプレート（列は ThreeRT と同一）

| renderer | frame cost | ΔE | SSIM | left facade | shop and lamp | street | square | right | luminance vs reference |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Native PT (live, 1 spp + accumulation) | | | | | | | | | |
| Native PT + NRD (RELAX) | | | | | | | | | |
| Native PT + DLSS RR | | | | | | | | | |
| Native PT offline 1024 spp (reference noise) | — | | | | | | | | |
| (reference) Native PT offline 4096 spp | — | 0 | 1.000 | 0 | 0 | 0 | 0 | 0 | 1.000 |

- ΔE は参照に対する平均 ΔE76（小さいほど近い）。領域別 ΔE の5列は ThreeRT と同じ
  切り分け（left facade / shop and lamp / street / square / right）を使う。
  カメラポーズが ThreeRT と一致すれば、そのまま比較できる。
- luminance vs reference は平均輝度の比（1.000 が一致）。露出のズレと
  ライティングのズレを分けて見るために入れる（ThreeRT の Part 2 と同じ考え方）。
- カメラ移動時の p50 / p95（ThreeRT は 6 秒・60 ポーズで併記）は任意の追加行。
  RR の時間安定性を見るなら価値がある。

## 3. 参考: ThreeRT の公表値（Apple M5、同じ夜 Bistro・同条件）

| renderer | frame cost | ΔE | SSIM |
|---|---|---:|---:|
| ThreeRT live | 15.52 ms GPU (scale 0.55) | 3.4 | 0.826 |
| ThreeRT full resolution | 40.28 ms GPU | 3.1 | 0.853 |
| three.js strongest (WebGPU + SSGI + SSR + TRAA) | 34.66 ms | 10.1 | 0.663 |
| ThreeRT offline 1024 spp (reference noise) | 71 s | 1.8 | 0.932 |

注意: ハードが Apple M5 と RTX 3090 / 4090 で異なるため、フレームコストの
直接比較はできない。ΔE / SSIM は「参照への近さ」なので、参照の作り方が
同等（無バイアス・高 spp）であれば、指標同士の比較には意味がある。

## 4. 埋めるために必要な準備（RtPbrSurvey 側）

1. Bistro 夜ライティング版（昼の RTXGI 比較とは別のバリアントとして用意）
2. EV100 2 の露出固定と、FBX first pose 相当の固定カメラ
3. 参照レンダリング: Native PT をデノイザなし・4096 spp 相当まで蓄積して保存
   （+ ノイズフロア用の 1024 spp 版）
4. ΔE76 / SSIM の計測スクリプト（現状リポジトリに無し）。
   線形 HDR 画像同士を比較し、全体 ΔE・SSIM・領域別 ΔE・平均輝度比を出す小物。
   Python (numpy + 画像読み込み) で足りる
5. 各構成（Native PT / +NRD / +DLSS RR）の静止 64 フレーム画像と GPU 時間の記録

## 5. 既存の RtPbrSurvey 実測（条件が違う参考値）

- Native PT, Bistro（昼）: RTX 3090、960 x 540、17.46 ms avg
  （specular-glossiness 修正後 19.18 ms）。出典: doc/branch/feature/bistro-rtxgi-lighting.md
- RTX 4090 での Bistro PT + DLSS RR のフレーム時間はドキュメント未記録。
  ΔE / SSIM の計測自体が今回新設になる。
