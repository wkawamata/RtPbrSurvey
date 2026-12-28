# NRD Alpha MASK

透過材を含まない、Alpha MASK単体のNRD RELAX検証シーン。

- 左: OPAQUEの対照面。texture alphaを無視する。
- 中央: 青いMASK面。alpha 0/64/128/255、cutoff 0.5。
- 右: 橙色で粗さの低いMASK面。
- 奥: 照明される格子面。MASKの穴越しに見える。

presetはPT Radiance、1 spp/フレーム、ピクセル中心サンプル、距離ガイド有効、
NRD preview有効。NRD SDKを有効にしたビルドで、固定カメラとカメラ移動時の
境界、深度、法線、モーションベクトル、履歴を確認する。

自動検証は次で実行する。

```powershell
python Tests/PathTracing/validate_nrd_alpha_mask.py --exe bin/x64/Release/RtPbrSurvey.exe --output bin/PathTracingValidation/nrd-alpha-mask
```

薄膜透過とvolumeはこのシーンに含めず、引き続きNRD対象外とする。
Bistro NightのNRD有効化は、透過条件を含めて別に判定する。

自作geometryは `Tests/PathTracing/alpha_mask_fixture.py --nrd-review` で生成する。
