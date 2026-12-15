# Sand, dust and smoke preview

In SandSim2D set `sandSim.sandSmoke` to 1 and paint the starting grid. This selects solver mode 2. Mode 0 uses the cellular solver and mode 1 uses FLIP. In mode 2, Smoke and Fire are continuous sources. Sand falls. Other filled cells are fixed obstacles. Existing mode 2 projects with Fire paint now emit heat and smoke.

`sandSim.moisture` is an integer art control from 0 to 100, saved as `sandMoisture`. It controls local slide clearance, release delay, grain darkening and dust yield. The dust multiplier is the square of one minus normalized moisture. The value does not measure actual water content. Updating it rebuilds the simulation from the initial paint grid.

The solver advances at 60 ticks per second. A grain carries color and fall distance. Impact dust, smoke and heat share a velocity field. A cooling source drives soot and buoyancy. A pair of separable exponential filters approximates light spreading through the plume. These are visual approximations. There is no fuel consumption or calibrated temperature scale. Obstacles block advection. The directional lighting approximation can soften shadows.

## Headless validation

From the Artifact root with assertions enabled, run:

```sh
g++ -std=c++20 -O2 tests/Layer/SandSmoke2DTest.cpp -o sand-test
./sand-test
g++ -std=c++20 -O3 tests/Layer/SandFireCapture.cpp -o sand-fire
./sand-fire | ffmpeg -f rawvideo -pix_fmt rgb24 -s 512x960 -r 30 -i - -pix_fmt yuv420p -c:v libx264 study.mp4
```

The capture contains three vertically stacked 512 by 320 surfaces with dry sand, moisture 80 and fire. Each sand scene starts with 2,280 grains. The test checks particle conservation, pile spread, dust suppression, wall isolation, heat transport and exact same-build replay. Check save/reload, timeline scrubbing and alternate modes separately in the Windows application.
