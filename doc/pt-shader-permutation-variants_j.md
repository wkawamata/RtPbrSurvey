# PTシェーダー permutation variant追加チェックリスト

Path Tracingシェーダーは、コンパイル時defineの組み合わせ（permutation）で
複数のCSOを生成している。現行構成は `shaders_PathTracing` と
`shaders_PathTracingThinShadows` の2本 × 通常 / Classified / Native /
NativeClassified の4 variant = 8 CSO。

- Classified: `RTPBRSURVEY_CLASSIFIED_PATH_RAYS=1`
- Native: `RTPBRSURVEY_PT_NATIVE_RADIANCE_ONLY=1`（ガイド出力を含まない）
- NativeClassified: 上記2つの組み合わせ

CMakeとVisual Studio（vcxproj）の両ビルド経路で同じ8 CSOを生成する。
variantを増やすときは、両経路とランタイムの3者を揃える。

## CMake（1箇所で2本分）

- `CMakeLists.txt` の `foreach(path_tracing_shader ...)` ループ内に
  `rtpbrsurvey_add_shader(...)` を1つ追加する。`OUTPUT_SUFFIX` と
  `DEFINITIONS` を指定すれば、2本のHLSL両方に適用される。
- 依存 `.hlsli` は `path_tracing_shader_inputs` と
  `rtpbrsurvey_add_shader` 関数側の共通 `DEPENDS` で渡している。
  新しい `.hlsli` をincludeしたら、どちらかに追加する。

## vcxproj（2ファイル × Debug/Release）

- `RtPbrSurvey.vcxproj` の `shaders_PathTracing.hlsl` と
  `shaders_PathTracingThinShadows.hlsl` の各 `CustomBuild` で、
  DebugとReleaseの両方の `Command` にdxc呼び出しを1行追加し、
  両方の `Outputs` に新しいCSO名を追加する
  （計 Command 4箇所 + Outputs 4箇所）。
- `Outputs` に書き忘れると、Visual Studioが古いCSOを再利用して
  「変更が効かない」状態になる。
- `AdditionalInputs` は末尾の `%(AdditionalInputs)` で
  ItemDefinitionGroup既定値（`Material.hlsli`、
  `VolumeAbsorptionParameters.hlsli`）を継承している。
  新しい `.hlsli` をincludeしたら、両CustomBuildの
  `AdditionalInputs` に明示追加する。

## ランタイム

- `Engine/RtPbrSurveyEngine.cpp` のCSOファイル名選択
  （現行はClassified有無で分岐する4箇所）に新variantの分岐を追加し、
  対応するPSOを作成・選択する。
- CSO名の命名は `<HLSL名><Suffix>_CSMain.cso` で、
  CMake / vcxproj / ランタイムの3者を揃える。

## 非対称の前例

PR #180（頂点packing実験）はvcxproj側だけにvariant指定があり、
CMake側になかった。実験ブランチでは許容されても、mainに入れる
variantは両ビルド経路で揃える。
