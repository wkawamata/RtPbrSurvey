# organize-fluid-particle-test

ブランチ: codex/organize-fluid-particle-test。RtPbrSurveyの codex/connect-fluid-particle-renderer から分岐。

## 作業予定と実施状況

- 流体専用の箱、GPU粒子の更新と出力、リセット操作を App/fluid/FluidParticleTest に移した。汎用の粒子パスと格子パスは既存の場所にある。
- Fluid ONではTop MenuのDemo Scenesに Fluid Particle Test を追加する。OFFでは専用シーンを登録せず、流体のソースコンパイル、ヘッダー探索、ライブラリへのリンクも行わない。Particle Test は両方の構成で選択できる。
- キャプチャ用の -AutoSelectParticleTest はONで Fluid Particle Test、OFFで Particle Test を選択する。

## ビルド設定

- Visual Studio / MSBuildの既定はOFF。ONにするには RtPbrEnableFluid=true と RtFluidRoot にRtFluidSurveyのルートを設定し、同じ構成の RtFluidEngine.lib を先にビルドする。OFFは RtPbrEnableFluid=false。
- このPCでは追跡対象外の Directory.Build.props で ON と C:/work/RtFluidSurvey を指定している。同じ RtPbrSurvey.sln を開き、Debug x64 でビルドする。コマンドラインの /p:RtPbrEnableFluid=false はローカル設定より優先する。
- CMakeでは RTPBRSURVEY_ENABLE_FLUID が既定OFF。ONの場合は RTPBRSURVEY_BUILD_APP=ON と RTPBRSURVEY_RTFLUID_ROOT を指定する。親ビルドですでに RtFluid::Engine が定義されている場合は、そのターゲットを再利用する。

## 検証結果

- VS 2022の RtPbrSurvey.sln でDebug x64のON・OFFがともにビルド成功。OFFは RtFluidRoot を空にしてビルドし、流体の翻訳単位はコンパイルされなかった。CMakeのONはVSソリューション生成まで確認した。
- 実機キャプチャで、ONは箱内のGPU粒子が初期配置から落下・反発した状態へ変化し、OFFは従来の十字マーカーと格子が描画された。メニュー分離後のON・OFF画像は、それぞれ分離前の同一条件で撮影したPNGとハッシュが一致した。Top Menuの分岐はシーン登録と、登録済みシーンを列挙するコードで確認した。
- ON・OFFともにD3D12ログにERRORやCORRUPTIONはなく、撮影用プロセスは正常終了した。既存の環境警告は残る。
