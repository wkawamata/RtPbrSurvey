# NRD RELAX の Alpha Mask 対応

Alpha Mask 単体の難易度は中。Bistro Night には透過材もあり、NRD の別の適用条件に触れる可能性があるため、シーン全体の対応は中〜高。まず Alpha Mask 単体で検証し、Bistro Night で残る条件を特定する。

## これまでの作業

| UID | 作業内容 | 作業難度 | 推奨モデル | わかったこと | 重要なこと | 方針の分岐 |
| --- | --- | --- | --- | --- | --- | --- |
| trace-mask-gates | [x] PT の交差判定と NRD の適用条件を確認した。 | 中 | GPT-6.2 Sol High | PT ガイドは Alpha Mask 判定を通過した交差を使う。 | NRD には表示判定とパス実行の両方に制限がある。 | — |

## 現状

透過なしscene 41、自動検証、Alpha Mask制限3箇所の解除まで実装済み。Windows実機検証は未実施。

## 今後の作業

| UID | 作業内容 | 作業難度 | 推奨モデル | わかったこと | 重要なこと | 方針の分岐 |
| --- | --- | --- | --- | --- | --- | --- |
| create-mask-fixture | [x] 穴のある遮蔽物と奥の面を配置し、Native PT で穴・境界・奥の面を識別できる検証シーンを作る。 | 中 | GPT-6.2 Sol High | scene 41を追加。左OPAQUE、中央・右MASK、奥は照明される格子。 | 透過材なしで Alpha Mask の影響を切り分ける。 | — |
| enable-nrd-mask | [x] 検証ブランチで Alpha Mask による一律の制限を外し、ログで NRD の処理と出力を確認する。 | 中 | GPT-6.2 Sol High | 表示判定、reconstruction surface、履歴resetの3箇所を解除。自動検証でログとdispatchを確認する。 | 既存の透過制限は維持する。 | フォールバック → ログから残る適用条件を特定する。 |
| validate-static-guides | 固定カメラで深度・法線と出力画像を比較し、穴越しのガイドが奥の面を指し、縁に色にじみが出ないことを確認する。 | 中 | GPT-6.2 Sol High | — | マスク境界と背景が新たに見える領域を確認する。 | ガイド不整合 → HLSL の交差判定とガイド生成を調査する。 |
| validate-motion-history | カメラを動かしてモーションベクトルと履歴を確認し、奥の面が現れた箇所に手前の色や残像が残らないことを確認する。 | 高 | GPT-6.2 Astra High | — | 固定カメラでの確認を先に済ませる。 | 残像あり → ガイドと履歴の棄却条件を調査する。 |
| run-nrd-regression | 不透明シーンと Bistro Night を実機で確認し、既存挙動と Bistro Night の NRD 適用可否を記録する。 | 高 | GPT-6.2 Sol High | Bistro の素材には Alpha Mask と透過拡張がある。 | NRD が実際に出力されたかをログで確認する。 | 透過でフォールバック → Alpha Mask 対応の結果と残る透過の課題を記録する。 |

## Alpha Mask 単体の合格条件

- **実行** — NRD SDK を有効にしたビルドで、同じ構図の不透明版を先に確認する。両方とも PT Radiance、1 spp/フレーム、ピクセル中心サンプル、距離ガイド有効とする。撮影時に `reconstructionOutput=nrd`、`reconstructionStatus=ready`、空の `nrdFailure`、`nrdFailureCount=0`、実記録の `dispatchCount > 0` を確認する。
- **画質** — 同じカメラ・照明・サンプリング条件の4096 spp Native PT EXRをGTとする。Native PT と NRD を同じフレーム数で撮り、画像全体とマスク境界ROIの平均 ΔE76・SSIM を記録する。ROI は計測前に固定し、遮蔽物側と穴越しに見える奥の面を含める。
- **暫定の数値基準** — 固定カメラの全体・境界ROIの両方で、NRD の平均 ΔE76 は同フレームの Native PT 以下、SSIM は Native PT 以上とする。移動直後のフレームも同じカメラ位置のGTに対して計測し、境界をまたぐ残像がないことを画像で確認する。基準を変更する場合は、計測前に根拠を記録する。
- **移動時の履歴** — `-NrdContinuousCameraHistory` を有効にし、投影設定を維持してカメラを動かす。履歴がリセットされたフレームと区別して、新たに露出した面を確認する。

## 変更対象と Bistro Night の到達点

Alpha Mask による除外は、`ResolvePathTracingNrdPresentation()` の `UnsupportedAlphaMask`、`SupportsPathTracingReconstructionSurfaces()` の表面条件、フレームパス構築時に NRD 履歴をリセットする条件の3箇所を確認する。薄膜透過と volume の制限は維持する。

Alpha Mask 単体の合格と Bistro Night の NRD 有効化には別の完了条件を設ける。Bistro Night が透過条件で Native PT にフォールバックした場合は、その理由を記録する。Bistro Night で NRD と SVGF を比較するには、その場合は透過への対応も別途必要になる。
