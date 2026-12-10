# Bistro Night Particles (validation scene)

Validation scene for the Phase 1 particle rendering pass
(`Renderer/ParticleRenderPass`).

The scene reuses the Bistro Night camera and night environment and adds a
`particles` block to the scene document: 3000 additive particles placed by
the deterministic sphere generator in a radius-6 sphere around
(23.2, 2.4, -56.9), between the camera and the first street lamps, with a
warm firefly/dust color (1.0, 0.75, 0.35, 0.55) and 0.06 m billboards.
Buffer capacity is 4096 so an external producer could add more particles
through the UAV interface without recreating the buffer.

How to check:

1. Open `scene.json` from the GUI (File > Open Scene) or a scene list that
   includes file scenes.
2. Warm additive specks should be visible around the lamps in front of the
   camera, depth-tested against the scene (occluded by walls and props).
3. Switching to a scene without a `particles` block must remove them.

Scope notes:

- The render preset uses the Deferred raster path (`renderingPath: 1`).
  Phase 1 particles render into the lighting render target after the
  lighting pass and before tone mapping; they do not participate in path
  tracing, so they are not visible on the PathTracing path.
- Particles are static in Phase 1: no simulation, no sorting. Additive
  blending is order independent, which is why this scene uses it.
- Windows validation: Debug x64 on an RTX 3090, Deferred Lit at 1024 × 576. The capture with 3000 additive particles showed warm billboards. A matching capture with the particles block removed showed no billboards. Both runs exited after capture with no D3D12 errors and six initial buffer-state warnings each.
