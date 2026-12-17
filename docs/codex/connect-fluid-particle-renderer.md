# connect-fluid-particle-renderer

ブランチ: codex/connect-fluid-particle-renderer（両リポジトリ）

## 予定と実施状況

- 予定: RtFluidEngineの箱内粒子を、RtPbrSurveyのParticle TestでGPUバッファから直接描画する。
- 実施: RtFluidEngineの計算シェーダーが32バイトの状態から64バイトのビルボード要素と16バイトの間接描画引数を生成する。RtPbrSurveyは既存のUAV対応バッファを所有し、DIRECTコマンドリストで更新、出力、状態遷移、ExecuteIndirectを順に記録する。描画経路に粒子や個数のCPU読み戻しはない。
- Particle Test: RtFluid連携を有効にしたビルドで512粒子と箱を表示する。Reset GPU particlesで初期配置に戻る。連携を指定しないビルドのParticle Testは従来の経路を使用する。

## VS 2022での確認

1. C:/work/RtFluidSurvey で cmake --preset vs2022-x64 と cmake --build --preset debug を実行する。Releaseを使う場合は release プリセットを使う。
2. Developer PowerShellで `$env:RtFluidRoot = 'C:\work\RtFluidSurvey'` を設定し、同じシェルから `devenv RtPbrSurvey.sln` で別のVSインスタンスを開く。MSBuildなら `/p:RtFluidRoot=C:\work\RtFluidSurvey` を渡せる。
3. 両方をDebug x64にそろえてRtPbrSurveyをビルドし、起動後に Particle Test を開く。

## 結果

- RtFluidEngineのDebug／Release x64、RtPbrSurvey.slnの統合Debug x64が成功。BoxSimulationCheckで落下、床反発、512粒子のリセット一致がPASS。
- 実機のParticle Testをアプリ内キャプチャで撮影した。起動引数は -AutoSelectParticleTest -CaptureAfterFrames N -CapturePath <png> -ExitAfterCapture。撮影時は1描画フレームにつき1計算ステップとし、N=2、48、57、66を記録した。画像で初期配置から床付近までの落下と、最下段が先に反発して上から落ち続ける粒子と重なる様子を確認した。
- 撮影に起動した4プロセスは終了コード0で終了した。画像のキャプチャは描画結果の保存であり、粒子バッファ受け渡しには使っていない。
- 粒子同士の衝突は実装範囲外。統合版のRelease、別キュー運用、D3D12 Debug Layerによる統合検証は未実施。
