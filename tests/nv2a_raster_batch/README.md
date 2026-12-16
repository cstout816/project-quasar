# NV2A raster batch regression

This test was adapted from XboxRecomp commit `0f69fa7` (MIT-licensed; attribution and license notice are in the source and `LICENSES/XboxRecomp-MIT.txt`). It submits many overlapping pixel-aligned quads through one pushbuffer batch, then checks every framebuffer pixel against the expected last-draw-wins result. This catches missing row ownership and out-of-order overlapping triangles.

The harness compiles the pinned XboxRecomp runtime source, so configure it after preparing the dependency checkout with the project's documented patches:

```powershell
cmake -S tests/nv2a_raster_batch -B build/nv2a-raster-batch -DXBOXRECOMP_SOURCE_DIR=local-tools/xboxrecomp
cmake --build build/nv2a-raster-batch --config Release
ctest --test-dir build/nv2a-raster-batch -C Release --output-on-failure
```

The test defaults to four threads. Run the built executable with `RECOMP_RASTER_THREADS=1`, `4`, and `8` to check correctness at each setting. `RECOMP_RASTER_TEST_REPEATS` repeats the same batch for timing comparisons; this synthetic workload is for relative scaling only, not a proxy for the full game.

This is a deterministic raster correctness check. It does not measure game FPS, frame pacing, or GPU scene utilization.

The Mission 00 fixtures use the prepared Windows workspace and Visual Studio Build Tools. They compile ordinary test executables in a temporary directory.

```powershell
python tests/nv2a_raster_batch/run_mission_render_fixtures.py cockpit
python tests/nv2a_raster_batch/run_mission_render_fixtures.py dxt
python tests/nv2a_raster_batch/run_mission_render_fixtures.py blend
python tests/nv2a_raster_batch/run_mission_render_fixtures.py composite
python tests/nv2a_raster_batch/run_mission_render_fixtures.py depth
python tests/nv2a_raster_batch/run_mission_render_fixtures.py vertices
```

The cockpit fixture compares the specialized and generic combiner through the real eight-worker queue. The DXT fixture compares that queue with the actual Vulkan presenter callback at 640×480, including geometry setup, transfers, synchronization and readback. It checks complete color and depth buffers and the raster report counters. The DXT workload matches the measured draw group's approximate size, with deterministic synthetic geometry and texture content.

The blend fixture tests the 512×512 offscreen draw with a 128×128 swizzled texture, wrapped bilinear sampling and a shared triangle edge. It compares the full ARGB output and Z-pass counts and exhaustively checks source-alpha blend rounding for all source, destination and alpha byte values.

The composite fixture compares the exact three-texture cockpit program on eight CPU workers and through the Vulkan backend. It covers projective coordinates, independent source pitches, negative bilinear taps on a wrapped 20×20 source, full color and Z-pass parity, a point-sampled third-stage fallback and the small 256×256 CPU fallback. Set `QUASAR_TEST_COMPOSITE_AFFINE=1` for the affine variant.

The depth fixture compares the scalar and SSE2 depth-only paths through the eight-worker queue. It checks every depth value, Z-pass count and rejection count across repeated overlapping batches with both winding orders and scalar tails.

The vertex fixture compares the serial and eight-worker paths for 1,023 to 4,096 inputs. It checks full vertex outputs, the shared pool handoff between vertex and raster jobs, ordered constant writes and missing-program fallback.
