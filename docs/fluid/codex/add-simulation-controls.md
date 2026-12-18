# add-simulation-controls

ブランチ: codex/add-simulation-controls

- 予定: Fluid Particle Testに一時停止、1ステップ、リセットを揃え、停止中の操作1回につき流体を1/120秒だけ進める。
- 実施: Pause simulation、Step 1/120 s、Reset GPU particles とステップ数・経過時間を追加。停止時に累積時間を破棄し、停止中は1ステップ要求だけを消費する。リセットは初期配置と計数を戻し、停止状態を保つ。
- ビルド: 親の統合版 RtFluidSurvey.sln をVS 2022 Debug x64でビルドした。
- 実機検証: -CheckFluidSimulationControls でUIと共通の操作メソッドを呼び出し、複数の描画フレームを挟みながら計数が0 → 1 → 2 → 0になることを確認した。frame 2とリセット後のframe 28の画像はSHA-256が一致し、1ステップ後のframe 11の画像は異なった。D3D12のERROR／CORRUPTIONはなく、検証用の3プロセスは終了コード0で終了した。
- 検証範囲: デスクトップ操作ツールを起動できなかったため、ボタンのクリック自体は未確認。統合版Releaseは未検証。

実機で再現するには統合版exeに -CheckFluidSimulationControls -CaptureAfterFrames 28 -CapturePath <png> -LogToFile <log> -ExitAfterCapture を指定する。停止やステップ数が想定と異なる場合は失敗として終了する。
