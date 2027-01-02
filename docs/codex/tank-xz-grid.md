# Tank向けXZ格子

- 予定: TankPhysicsSandboxの固定版を起点に、RtPbrSurveyのGPU格子を移植し、XZ平面を描画できるようにする。
- 実装: SceneRendererから設定を受け、シーン深度を参照するパスでXYZ格子またはXZ平面を描画する。XZでは同じ高さにX方向とZ方向の線をGPUで生成する。
- ビルド設定: CMakeのランタイムシェーダー一覧に頂点・ピクセルシェーダーを追加した。
- 実機確認: Tank側の作業記録に比較結果を記載する。
