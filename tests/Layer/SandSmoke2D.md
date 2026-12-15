# Sand, dust and smoke preview

In SandSim2D set `sandSim.sandSmoke` to 1 and paint the starting grid. This selects solver mode 2. Mode 0 uses the cellular solver and mode 1 uses FLIP. In mode 2, Smoke and Fire are continuous sources. Sand falls. Wood is breakable when enabled. Other filled cells are fixed obstacles. Existing mode 2 projects with Fire paint now emit heat and smoke.

`sandSim.moisture` is an integer art control from 0 to 100, saved as `sandMoisture`. It controls local slide clearance, release delay, grain darkening and dust yield. The dust multiplier is the square of one minus normalized moisture. The value does not measure actual water content. Updating it rebuilds the simulation from the initial paint grid.

The solver advances at 60 ticks per second. A grain carries color and fall distance. Impact dust, smoke and heat share a velocity field. A cooling source drives soot and buoyancy. A pair of separable exponential filters approximates light spreading through the plume. These are visual approximations. There is no fuel consumption or calibrated temperature scale. Obstacles block advection. The directional lighting approximation can soften shadows.

## Breakable boards

Set `sandSim.fractureStrength` to 65, paint Wood above a Stone floor, then add Sand with enough room to fall. The integer range is 0 to 1000. Zero keeps existing boards fixed. Higher positive values require more accumulated impact. The JSON key is `sandFractureStrength`.

The solver partitions wood into connected grid pieces at reset. Damage propagates between neighbors. Released pieces translate, rotate and can trigger further fractures. Off-center impulses use the footprint mass and moment of inertia. Three integer shears rotate the footprint without merging cells. The discrete collision grid can cause visible stepping and does not guarantee exact angular momentum conservation. They block sand and gas, and impacts emit dust. This is a stylized grid model with no calibrated material units. Paint and strength edits invalidate playback.

Use `sandSim.debrisFriction` (default 48) to limit tangential contact impulses and `sandSim.debrisBounce` (default 28) to control rebound. Both accept integers from 0 to 100. Slow contacts suppress rebound to reduce jitter.

To reproduce the comparison at half speed, use a 30 fps encoder with the 60 Hz simulation frames.

```sh
g++ -std=c++20 -O3 tests/Layer/SandFractureCapture.cpp -o board-capture
./board-capture | ffmpeg -f rawvideo -pix_fmt rgb24 -s 512x768 -r 30 -i - -pix_fmt yuv420p -c:v libx264 boards.mp4
```

## Headless validation

From the Artifact root with assertions enabled, run:

```sh
g++ -std=c++20 -O2 tests/Layer/SandSmoke2DTest.cpp -o sand-test
./sand-test
g++ -std=c++20 -O2 tests/Layer/DebrisMotionTest.cpp -o motion-test
./motion-test
g++ -std=c++20 -O3 tests/Layer/SandFireCapture.cpp -o sand-fire
./sand-fire | ffmpeg -f rawvideo -pix_fmt rgb24 -s 512x960 -r 30 -i - -pix_fmt yuv420p -c:v libx264 study.mp4
```

The capture contains three vertically stacked 512 by 320 surfaces with dry sand, moisture 80 and fire. Each sand scene starts with 2,280 grains. The test checks particle conservation, pile spread, dust suppression, wall isolation, heat transport and exact same-build replay. Check save/reload, timeline scrubbing and alternate modes separately in the Windows application.

## Sand detail and smoke lighting

Grain bevels follow local pixel coordinates above scale 2. The fill light travels from the upper right using one row of transmittance. Smoke gradients increase local vorticity confinement. This changes smoke trajectories. Older projects may render differently.

Each checkpoint stores the awake rows of the grain lattice. Position changes wake up to four rows above the vacated grain and the destination row. Delayed slides remain awake. Moving wood wakes the whole lattice. This only skips sand work. Gas pressure and rendering still cover the full grid.

Build SandDetailCapture.cpp as for SandFractureCapture.cpp and use 512x384 RGB24 input at 30 fps. SandRowBench.cpp times 400 ticks of a falling stream over a static bed at 512 by 384, before impact. It excludes reset, rendering and gas. Compile both versions with the same flags and compare median times across seven runs.

## Repose and two-grid projection

Set `sandSim.sandFriction` from 0 (loose) to 100 (steep). This is a discrete slope control, not a calibrated angle. It combines with moisture by taking the larger threshold. Save key is `sandFriction`.

SmokePressure uses four fine sweeps, restriction of the residual, twelve coarse sweeps, bilinear correction and five fine sweeps on clear even grids at least 64 by 64. Interior solids including packed sand, small grids and odd sizes keep the original 16-sweep limit. Eligibility is evaluated each tick. Smoke and dust lighting add a density-weighted neighbor contribution to approximate a second scatter. This changes RGB only.

Compile SmokePressureTest.cpp with C++20 and -O3 to compare 30 solves per field at 256 by 192. Columns are field (smooth, point, oscillatory), two-grid flag, mean solve time and relative L2 residual. This excludes eligibility, advection and rendering. SandPressureCapture.cpp emits 512 by 384 RGB24 frames with separate 64 by 96 simulations. Left uses friction 78 and right uses an unobstructed smoke plume.

## Grain finish and runout

At scale 4 and above, each occupied site samples up to four jittered grain centres. Exposed edges use fractional coverage over the gas layer. At small scales the solver keeps opaque grain sites. Jitter follows the grain seed. Packed sites remain opaque.

Dry grains supported by sand can roll one extra site when the path is clear. Higher friction reduces runout and raises the local slide threshold. With breakable wood present, the previous slide rule is retained to preserve fracture timing. Re-render cached dry-sand clips after upgrading.

At scale 4 or higher a single Jacobi pass offsets visible centres in continuous coordinates using adjacent grain contacts. Neighbours above and to the left cast stronger contact shadows. Edge coverage extends into nearby unoccupied sites. Static walls and debris take priority. These offsets affect only rendering. Physics and checkpoints remain on the grain grid. Render scratch storage includes four floats per grain site, two integers per grain row and one rolling row of transmittance.

At scale 4 and above the renderer uses a local power diagram to vary apparent radii. Squared distances are biased by a grain-specific weight. The same visual seed also anchors filtered specular highlights. A downward pass attenuates directional light through stacked grains, resetting at gaps. These are surface shading approximations. Mass, collision sites and the number of simulated grains do not change.
