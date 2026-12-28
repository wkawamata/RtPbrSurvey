
#pragma once

// Renderer-only reconstruction lattice: 1.5x the PIC grid resolution.
#define WATER_RECONSTRUCTION_NX 51
#define WATER_RECONSTRUCTION_NY 39
#define WATER_RECONSTRUCTION_NZ 33
#define WATER_RECONSTRUCTION_SPACING (1.0f / 30.0f)
#define WATER_RECONSTRUCTION_ISO 3.5f
#define WATER_RECONSTRUCTION_SUPPORT 0.075f
#define WATER_RECONSTRUCTION_QUALITY 1
#define WATER_MESH_TRIANGLES_PER_CELL 10
#define WATER_MESH_CELLS_PER_CHUNK 65536
// Conventional DXR requires a CPU-provided primitive count. Bound each BLAS
// independently; the GPU regenerates a coarser complete mesh on overflow.
#define WATER_MESH_TRIANGLES_PER_CHUNK 65536
#define WATER_RECONSTRUCTION_OFFSET_X 0.8f
#define WATER_RECONSTRUCTION_OFFSET_Z 0.5f

// Runtime density buffer header: dimensions, spacing, world-to-local offset, reserved.
#define WATER_DENSITY_HEADER_UINTS 8
