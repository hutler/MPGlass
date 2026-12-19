![MPGlass mascot striking a glass pane with a sledgehammer](Docs/MPGlass.png)

# MPGlass · 0.12.0

**Breakable glass for Unreal Engine 5.8.** A C++ runtime plugin for Blueprint and C++ projects. Each hit draws a new web of cracks. Cracks meet, unsupported pieces fall, and the next shot can pass through the opening.

**New in 0.12** · [Listen server multiplayer](#listen-server) shares hits and collapse while keeping shards local. [Glass profiles](#glass-profiles) let you reuse crack and debris settings across panes. Existing `MPGlassPane` actors stay local by default.

[**Create your first pane · PDF**](Docs/MPGlass-EN.pdf) &nbsp; / &nbsp; [**Как создать стекло · PDF**](Docs/MPGlass-RU.pdf) &nbsp; / &nbsp; [C++ API](Source/MPGlass/Public/MPGlassPane.h) &nbsp; / &nbsp; [MIT license](LICENSE)

## Features

| Feature | What you can do |
|---|---|
| **Procedural fracture** | Shoot anywhere on a rectangular pane. Each impact creates radial cracks and connecting arcs that interact with earlier damage. |
| **Progressive collapse** | Break the last connection to the frame to release the entire unsupported section. |
| **Hole-aware shooting** | Query intact glass with `TraceGlass`, fire with `ShootGlass` and restore the pane with `ResetGlass`. |
| **Glass and shards** | Adjust tint, reflection and refraction. Shards spin in flight, land on a floor plane and leave a configurable amount of debris. |
| **Blueprint and C++** | Place a pane in the editor, make a reusable Blueprint or submit multiple shots from C++ using `ShootBatch`. |
| **Four visual LODs** | Adjust detail with distance, pane size and field of view while preserving the same damage and holes. |
| **Shared rendering** | Combine neighbouring panes in a custom Scene Proxy. Reuse GPU buffers and append new shard data when possible. |
| **Listen server** | Use `MPGlassReplicatedPane` to share confirmed hits, collapse and resets. Each player simulates their own debris. |
| **Reusable profiles** | Tune crack patterns and debris in Details or Blueprints and share a preset through a Data Asset. |

The runtime uses a planar fracture model and GPU vertex animation. It works without Chaos Destruction, Geometry Collections or ProceduralMeshComponent.

![Three impacts on the middle pane in MPGlassLab](Docs/ThreeHits.png)

*Three hits on the middle pane. The adjacent panes are intact. The test range and its HUD are separate from the plugin.*

## Quick start

From the folder containing your `.uproject`, run

```sh
git clone https://github.com/hutler/MPGlass.git Plugins/MPGlass
```

1. If you use **Download ZIP** instead, extract the repository into `Plugins/MPGlass`. Check that `Plugins/MPGlass/MPGlass.uplugin` exists.
2. Enable **MPGlass** in your project and build its Editor target with an Unreal Engine 5.8 C++ toolchain. The [four materials](Content) are included.
3. Create a Blueprint Class derived from **MPGlassPane**. Drag an instance into the level. Set **Location** to `(0, 0, 110)`, **Rotation** to zero and **Scale** to one. Keep the default size of 124 × 220 cm and **Floor World Z** at 0.
4. In the Level Blueprint, reference the placed pane. Connect a key's **Pressed** pin to **Shoot Glass** with that reference as **Target**. Set **Start** to `(0, -300, 110)`, **End** to `(0, 300, 110)` and **Energy** to `1.0`.
5. Play the level and press the key. Fire again through the opening, then try a different point. Connect another key to **Reset Glass** to start over.

The pane is centered on its actor in the local XZ plane. **Size.X** sets width and **Size.Y** sets height in centimetres. Call **Reset Glass** after changing size or seed at runtime.

## Integrate with a weapon

Add `"MPGlass"` to your module dependencies in `Build.cs`. Pass world coordinates to the pane. For a weapon ray, clip the endpoint at the nearest blocking obstacle and test candidate panes in distance order.

```cpp
#include "MPGlassPane.h"

bool FireThroughPane(AMPGlassPane* Pane, const FVector& Start, const FVector& End)
{
    return IsValid(Pane) && Pane->ShootGlass(Start, End, 1.0f);
}
```

`TraceGlass` checks the segment without damaging the pane. `ShootGlass` returns true for a hit on remaining glass. For simultaneous shots use `AMPGlassPane::ShootBatch` on the game thread. Independent panes can be processed in parallel. Repeated hits on the same pane keep their input order.

**Collision limits.** The pane does not block standard collision traces or characters. Shards land on a horizontal plane and do not collide with furniture or each other.

## Glass profiles

Edit **Web** and **Shards** on a pane, or create a **Data Asset** of class **MPGlassProfile** and set **Profile** on several panes. With a profile assigned, enable **Override Web** or **Override Shards** to use the pane's entire local group. Without a profile both local groups work directly.

| Group | Parameters and defaults | When applied |
|---|---|---|
| Web | 32 initial rays, 24 follow-up rays, ring spacing and jitter multipliers of 1, up to 16 follow-up radii in cm | On creation or **Reset Glass** |
| Web | Collapse below 8% support or 14% remaining area | On creation or **Reset Glass** |
| Shards | Cluster limits of 8 cells, 420 cm² and 29 cm radius. Keep one in three before extra culling and LOD. Speed, scatter and delay multipliers of 1 | On the next hit |

Use **Get Active Web** and **Get Shard Settings** to inspect the effective settings. Size, seed, debris mode, scale, extra culling and distance remain on the actor. See the [profile definitions](Source/MPGlass/Public/MPGlassProfile.h) for ranges.

## Listen server

1. Use **MPGlassReplicatedPane** for stationary networked panes. Place one in the level or spawn it on the server. **MPGlassPane** remains local by default.
2. Send the fire request through a pawn, controller or weapon owned by the shooter. Validate the shot and blocking geometry on the server, then call **Shoot Glass** or `ShootBatch` there. Client attempts to damage or reset a replicated pane are ignored.
3. Read **Get Glass Phase**, **Get Impact Count** and **Get Glass Generation**. The server decides whether a shot hit remaining glass and whether the opening is clear. Use server-side **Trace Glass** for gameplay.
4. Call **Reset Glass** on the server to restore a pane or apply a new web preset. Size, seed and effective web settings travel with the generation. Assign cosmetic settings locally or on shared Blueprint defaults.

The latest hit includes a count, phase, local point, energy and side. Several hits can arrive as one update. A late joiner sees the final opening or approximate damage around the latest hit without replaying old debris. Partial holes and cracks can differ across peers. Shard transforms, LOD, materials and render groups stay local.

### Multiplayer test results

MPGlass 0.12.0 was tested on Windows with three UE 5.8 processes on one machine. A listen host and two clients ran headless at a 60 FPS cap. One client joined after the first hit. All three peers agreed on seven confirmed hits and an open pane, even though their local shard counts were 362, 11 and 350.

In a separate stress step the host broke 50 one-hit panes in a single `ShootBatch` call. Both clients also recovered all 50 openings after the panes left and re-entered network relevancy, with no replay of old shards.

| UE packet simulation | Open panes per peer | Host CPU time in `ShootBatch` | Peak host traffic, idle | Peak host traffic, burst |
|---|---:|---:|---:|---:|
| Off | 50/50 | 4.75 ms | 110 B/tick | 2,080 B/tick |
| 80 ms simulated lag, 5% loss | 50/50 | 4.74 ms | 110 B/tick | 2,188 B/tick |

Each row is one run. Peaks are the largest per-tick increases in `OutTotalBytes` over two seconds, summed across both connections including engine traffic. The CPU timing covers the host call only. These NullRHI tests exclude GPU rendering. The multiplayer test harness is part of the separate MPGlassLab range.

## Rendering and tuning

**Debris** controls which shards are emitted. `SparseFlight` limits the initial burst. `FullFlight` emits the full burst and keeps a subset on the floor. `Adaptive` switches between these behaviours with camera distance.

**Render grouping** is independent of debris. Call `GroupRenderingAdaptive` once with 2–16 visible, initialized, stationary neighbours in spatial order. They must share a world, rotation, unit scale and the same glass and edge materials. The most detailed member limits the group size.

| Visual detail | LOD0 | LOD1 | LOD2 | LOD3 |
|---|---:|---:|---:|---:|
| Maximum panes per proxy | 2 | 5 | 10 | 10 |

The plugin checks the row every 0.125 game seconds and preserves shard launch times when groups change. Use `GroupRendering` for one fixed group and `GetRenderGroupSize` to check the current width. Zero means independent rendering.

Moving, hiding or removing a member, or changing its material, releases the row. Register it again after the change if needed. Grouping affects culling and translucent sorting. Smaller groups can increase draw calls when the entire wall is visible.

## Development

- Use `mp.Glass.ForceLOD` with values 0–3 to inspect each level and -1 to restore automatic selection.
- Run `Automation RunTests MPGlass.` in the Editor console to check fracture, profile limits, packed geometry, incremental updates and group partitioning.
- The [material scripts and HLSL](Extras/Materials) are optional authoring tools. Run the scripts in the Unreal Editor Python environment on a working copy, as they write material assets. The runtime has no Python dependency.

## License

[MIT](LICENSE) covers the original plugin code, material assets and tools in this repository. Unreal Engine and its built-in resources are separate dependencies and are not included.
