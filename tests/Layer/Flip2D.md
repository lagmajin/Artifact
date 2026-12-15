# SandSim2D liquid preview

Set the integer property `sandSim.liquidFlip` to 1 on a SandSim2D layer. The default 0 keeps the cellular simulation. Paint water and stone at frame zero. Every occupied material except water becomes a stationary obstacle. Painting edits the initial state and invalidates playback. Switching back to 0 resumes the underlying grid, without converting liquid particles to cells.

The layer saves material IDs and dimensions in liquid mode. Velocity and pressure are reconstructed from the seed. Playback uses local frame time rounded to 120 Hz. A repeated draw at the same tick reuses particle state. Backward seeks restore the nearest available checkpoint and simulate forward. Checkpoints are local to the layer and spaced 60 ticks apart. Uncached long seeks are synchronous. Start with small grids.

## Pressure and lighting controls

The default projection uses a two-level correction from 1,024 active equations upward. Two fine sweeps precede 16 sweeps on 2 by 2 aggregates and up to ten fine sweeps follow. Diagonally separated fluid corners receive no coarse correction. Smaller domains use the single-level solver. The convergence test can terminate either path early. The sweep counter reports fine sweeps only. Previous renders may change because pressure updates change particle trajectories.

Set `sandSim.liquidLighting` to 1 (default) for four short directional intervals plus eight longer directional sweeps at half the grid resolution. The approximation uses scalar incident light and a fixed sky. Use 0 for direct lighting and lower rendering cost. The lighting switch does not alter particle state. The project JSON key is `liquidLighting`.

## Headless checks

From the Artifact repository root, run with assertions enabled.

```sh
g++ -O3 -std=c++20 -Isrc/Layer/Fluid tests/Layer/Flip2DBenchmark.cpp -o flip-bench
./flip-bench
g++ -O2 -std=c++20 tests/Layer/Flip2DTest.cpp -o flip-test
./flip-test
g++ -O3 -std=c++20 tests/Layer/Flip2DCapture.cpp -o flip-capture
./flip-capture | ffmpeg -f rawvideo -pix_fmt rgb24 -s 512x640 -r 30 -i - -c:v libx264 -pix_fmt yuv420p flip.mp4
```

The capture stacks a dam break (9,776 particles) and drop impact (13,700 particles). Both use 128 by 80 cells, four particles per filled cell, a 28-sweep pressure budget and 95% FLIP. Each output advances three ticks. Encoding at 30 fps gives 0.75x playback. The surface uses compact particle kernels, depth attenuation, edge lighting and a velocity tint. Foam transport, physical refraction and two-way sediment coupling remain open.

## Integration checks for Windows

- Compare a paused frame after forward playback, reverse seek and project reload.
- Verify the 0 mode on old projects, seed edits, property persistence and alpha compositing over a checkerboard.
- Profile timeline stalls and checkpoint memory before using high resolutions. The tests above exercise the CPU solver and rasterizer independently of Qt and Diligent.
