# PT頂点属性パック化の先行検証

[検証計画のPR #179](https://github.com/wkawamata/RtPbrSurvey/pull/179)に沿って、[SNORM8試作のPR #178](https://github.com/wkawamata/RtPbrSurvey/pull/178)と同じベースから4つのReleaseビルドを作成した。Bistroの開始視点、RTX 3090、1920×1080、Native PT、1 spp/frame、最大8バウンスで、同じシード・蓄積数の線形HDRを比較した。

MSBuildで `/p:Configuration=Release /p:Platform=x64 /p:PtVertexExperiment=<値>` を指定する。実行ファイルは `build/pt-packing-comparison/variants/<値>` に生成される。Bistroの先行確認では、すべての構成でDEFAULTヒープを確認した。

| 値 | 構成 | ストライド | Bistroで追加確保した頂点バッファ |
| --- | --- | ---: | ---: |
| 0 | 現行の共有FP32を対照に使用 | 52 B | 0 B |
| 1 | PT専用FP32 | 52 B | 211,877,888 B |
| 2 | PT専用SNORM8 | 32 B | 130,351,104 B |
| 3 | PT専用SNORM16 | 40 B | 162,988,032 B |

BistroのPT頂点は4,073,339個。対象ビューのジオメトリではcorner tangentの再生成がなく、全構成がインデックスを共有した。従来の頂点バッファは全構成に含まれる。フォーマット3で環境変数 `RTPBRSURVEY_PT_VERTEX_ANGLE_DIAGNOSTICS=1` を設定すると、アップロード直前の頂点データから次の診断が出る。

| 項目 | 最大方向角誤差 | 有効ベクトル | ゼロ | 理論範囲超過 |
| --- | ---: | ---: | ---: | ---: |
| 法線 | 0.0014974° | 4,073,339 | 0 | 0 |
| 接線 | 0.0015062° | 3,900,517 | 172,822 | 0 |

接線wの±1の符号不一致は0。PT専用FP32と共有FP32は、全試行で相対HDR RMSEが0.000001%未満だった。浮動小数点画素のビット単位では差があった。

| 蓄積 | シード | SNORM16の全画面相対RMSE | SNORM8の全画面相対RMSE |
| --- | ---: | ---: | ---: |
| 256 spp | 1 | 1.60% | 10.20% |
| 256 spp | 7 | 1.93% | 9.50% |
| 1024 spp | 1 | 3.51% | 未計測 |
| 1024 spp | 7 | 1.13% | 未計測 |

4試行すべてでSNORM16は暫定上限の1.0%を超えた。1024 spp・シード1では、差の大きい上位10画素に二乗誤差の96.6%が集中した。FP32同士の異なるシードにも、高輝度画素の差が見られた。蓄積数を増やしたときの差の変化はシードによって異なり、系統的な画質劣化の有無はこの結果だけでは判定できない。

先行確認の後、下記の画質検証を追加した。

## pt-pack-02 追加の画質検証

比較元はPT専用FP32。RTX 3090のNative PTで各シードを1 spp/frameずつ蓄積し、PFMに出力した線形RGBを比較した。相対RMSEは、比較範囲内のRGB二乗誤差の合計をFP32のRGB二乗和で割り、平方根を取った値。ガラス、光沢球、ヘルメット、ミラーUVは960×540、128 spp、シード1と7。Bistroは1920×1080で、既に収録済みの画像に分析用の領域を設定した。他のシーンはFP32の基準画像で領域を固定してからSNORM16とSNORM8を取得した。

| シーン | 比較領域 | SNORM16の最大領域RMSE | SNORM8の最大領域RMSE |
| --- | --- | ---: | ---: |
| Warm Glass Thin Shadows | グラスの縁、薄い着色板、厚い板の縁 | 0.000% | 0.000% |
| Static glossy reflection | 金属球の反射、誘電体球の縁 | 0.0255% | 1.6273% |
| Helmet Reflection | バイザー、ノーマルマップ付き外装 | 0.0283% | 0.8654% |
| ミラーUVの2三角形 | 共有エッジの上下 | 0.00047% | 0.1437% |

ガラスの選定領域はFP32と一致した。ヘルメットとミラーUVの試験では、corner tangentを再生成した専用頂点・インデックスがDEFAULTヒープに配置されていることをログで確認した。シード1の領域画像を同じ表示変換で見比べ、光沢の輪郭、ヘルメット表面、UV境界に新たな崩れは確認できなかった。

<details>
<summary>比較領域とミラーUVの条件</summary>

座標は画像左上を原点とした x, y, 幅, 高さ。

| シーン | 領域と座標 |
| --- | --- |
| Bistro | ひさし (1220, 223, 660, 192)、日陰の舗装 (1040, 880, 350, 105) |
| Warm Glass Thin Shadows | グラスの縁 (177, 151, 281, 27)、着色板 (490, 142, 124, 202)、厚い板 (634, 141, 145, 211) |
| Static glossy reflection | 金属球 (528, 303, 90, 63)、誘電体球 (591, 148, 32, 78) |
| Helmet Reflection | バイザー (407, 193, 149, 104)、ノーマルマップ付き外装 (363, 332, 236, 79) |
| ミラーUV | 境界の上下 (395, 255, 170, 30) |

ミラーUVは、頂点 (-1.6,0,0)、(1.6,0,0)、(0,1.55,0)、(0,-1.55,0) をインデックス 0,1,2 と 0,3,1 で使用。UVは (0.1,0.2)、(0.9,0.35)、(0.45,0.9)、(0.45,0.9)。法線は +Z、接線は頂点に含めず、法線テクスチャはRGB (180,100,240) の1画素。点光源で両方の接線フレームの違いが境界の明暗に出ることを確認した。

</details>

### Bistroの蓄積数と高輝度画素の影響

| 蓄積 | シード | 全画面RMSE | 誤差上位10画素の二乗誤差の割合 | 上位10画素を除いたRMSE | ひさしRMSE | 日陰の舗装RMSE |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 spp | 1 | 1.596% | 60.2% | 1.008% | 0.902% | 1.134% |
| 256 spp | 7 | 1.927% | 67.0% | 1.106% | 0.751% | 1.536% |
| 1024 spp | 1 | 3.508% | 96.6% | 0.648% | 0.398% | 2.186% |
| 1024 spp | 7 | 1.127% | 65.8% | 0.659% | 2.732% | 0.679% |
| 4096 spp | 1 | 1.951% | 89.4% | 0.636% | 0.619% | 0.602% |
| 4096 spp | 7 | 1.872% | 91.3% | 0.552% | 0.783% | 0.636% |

4096 sppでも全画面RMSEは両シードで1.0%を超えた。上位10画素を除いた値は誤差の集中を調べるために使い、合否は全画面RMSEで判定する。同じ4096 sppのFP32同士を異なるシードで比べると13.68%で、こちらも上位10画素に95.3%の二乗誤差が集中した。SNORM16とFP32の同一シード比較では、4096 sppの全画面平均輝度差はシード1が +0.00024%、シード7が +0.00056%だった。数画素の高輝度差がRMSEを大きく動かしている。高輝度の光路に系統差があるかはこの検証では確定できない。

pt-pack-02では、追加4シーンの比較領域は3%の目安を満たし、Bistroの全画面は1.0%の暫定基準に未達。SNORM16の採用は保留し、結果を実験PRに残す。比較は独立プロセスの静止画キャプチャで、一部を他の描画アプリの稼働中に実行した。この画質検証と独立にpt-pack-03の性能比較を行った。

## pt-pack-03 同一プロセスでの性能比較

Bistro開始位置、RTX 3090、Release、1920×1080、Native PT、1 spp、最大8バウンス、透過ON、VSync OFF、シード1、Throughput Threshold 0.01。薄い透過影用の分類済みシェーダーを全区間で使用した。4構成の頂点バッファをDEFAULTヒープへ一度アップロードし、AとBはFP32のPSOを共有した。通常の影と薄い透過影のそれぞれにFP32、SNORM16、SNORM8のPSOを事前に作成するため、比較対象のシェーダーとPSOは各6個。各240フレーム区間の先頭120を除き、後半120のGPUタイムスタンプを使用する。各形式に同じサンプル番号を割り当て、区間を切り替えるときだけGPUを待機する。

計測順は ABDC、BCAD、CDBA、DACB、DCAB。各区間でクロック、温度、電力、GPUとメモリの稼働率を250 ms間隔で記録した。組内のグラフィックスクロック中央値の幅が5%を超えた組は無効とする。p95は120フレームの最近順位法。各比較の差は同じ組のPT専用FP32（B）を引いた値で、負なら短縮。

<details>
<summary>実行方法</summary>

前節の方法で値0、2、3のReleaseビルドを作る。値0は実験順を環境変数で受け取り、未設定時は従来のFP32対照として起動する。値3と値2の出力から以下のCSOを値0の出力フォルダーへコピーする。

| ソースの値 | ソースのCSO | 値0でのファイル名 |
| --- | --- | --- |
| 3 | shaders_PathTracingNativeClassified_CSMain.cso | PtPackSnorm16NativeClassified.cso |
| 3 | shaders_PathTracingThinShadowsNativeClassified_CSMain.cso | PtPackSnorm16ThinNativeClassified.cso |
| 2 | shaders_PathTracingNativeClassified_CSMain.cso | PtPackSnorm8NativeClassified.cso |
| 2 | shaders_PathTracingThinShadowsNativeClassified_CSMain.cso | PtPackSnorm8ThinNativeClassified.cso |

Bistroの試験用プロファイルを隔離したAPPDATAへ置き、Accumulation OFF、放射輝度出力、1 spp、最大8バウンスにする。`RTPBRSURVEY_PT_VERTEX_BENCHMARK_ORDER=ABDCBCADCDBADACBDCAB` を実行環境に設定する。値0の実行ファイルを次の引数で起動し、終了までの標準エラーとフレームログを保存する。

```text
-AutoSelectGltfAsset Bistro -WindowSize 1920 1080 -EnablePathTracing
-PathTracingReconstruction native -PathTracingClassifiedPathRays -PathTracingClassifiedShadows
-DisableVSync -DisableD3D12DebugLayer -PathTracingSeed 1 -PathTracingThroughputThreshold 0.01
-LogToFile <絶対パス> -LogFPS 1
```

標準エラーの `[PT Vertex Bench]` は計測開始・終了パケットを示す。各範囲の `[RenderGraphFrame]` の `gpuPacket` と `[GPU Pass] PathTracingPass` を対応づける。

</details>

### 結果

5組すべてが有効。グラフィックスクロックの組内の幅は2.04〜4.13%、各区間の温度中央値は60.5〜65.9 °C、電力中央値は244.6〜245.1 W。ディスプレイとローカルセッションを固定し、同一プロセスで連続した20区間の120フレーム分を取得した。

| 構成 | PT中央値の組間中央値 | Bに対する中央値の差 | Bに対するp95差の中央値 | 短縮した組 | 専用頂点の追加確保 |
| --- | ---: | ---: | ---: | ---: | ---: |
| A 共有FP32 | 10.830 ms | +0.009 ms | +0.035 ms | 1/5 | 0 MiB |
| B PT専用FP32 | 10.821 ms | 基準 | 基準 | 基準 | 202.1 MiB |
| C PT専用SNORM16 | 10.847 ms | +0.026 ms | +0.469 ms | 0/5 | 155.4 MiB |
| D PT専用SNORM8 | 10.473 ms | −0.348 ms | −0.233 ms | 5/5 | 124.3 MiB |

差の列は組内差を先に計算し、その5組の中央値を示す。実験プロセスでは4構成を切り替えるため専用頂点3本を同時に確保した。表の追加確保は各形式を単独採用する場合の値。全形式で元の頂点とインデックスを保持している。

| 組 | 順序 | Cの中央値差 | Cのp95差 | Dの中央値差 | Dのp95差 |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | ABDC | +0.060 ms | −0.288 ms | −0.325 ms | −0.233 ms |
| 2 | BCAD | +0.026 ms | +0.487 ms | −0.325 ms | −0.332 ms |
| 3 | CDBA | +0.017 ms | +0.469 ms | −0.348 ms | +0.143 ms |
| 4 | DACB | +0.019 ms | +0.095 ms | −0.356 ms | −0.326 ms |
| 5 | DCAB | +0.030 ms | +0.560 ms | −0.348 ms | +0.041 ms |

`nvidia-smi` の `utilization.memory` の区間中央値を形式ごとにまとめると、Bは55%、Cは54%、Dは53%だった。同じ集計のグラフィックスクロックはBが1440 MHz、Cが1470 MHz、Dが1485 MHz。読み取り帯域や待ちの内訳は未計測で、SNORM8の短縮のうち、パック化とクロック差がそれぞれ寄与した量は特定していない。

SNORM16は中央値・p95の性能条件を満たさなかった。SNORM8は中央値が5組すべてで短縮したものの、p95が1組で0.10 msを超えて増加し、画質差も大きかった。PT専用FP32も、Bistroではストリーム複製の費用に見合う短縮を確認できなかった。この試作では採用候補を選ばず、pt-pack-04の回帰確認は保留とする。

本計測のEXE SHA-256は `94a293c519a7f164b1defda8a1ffe0b3483df49e6eb5daa5787c2487c479ed77`。実行引数、シェーダーのハッシュ、GPUテレメトリ、2400フレーム分の計測結果をWork4の `build/pt-packing-comparison/runtime-five-groups` に保存した。
