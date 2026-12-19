![MPGlass mascot striking a glass pane with a sledgehammer](Docs/MPGlass.png)

# MPGlass

**Breakable glass for Unreal Engine 5.8.** Each hit draws a new web of cracks. Cracks meet, unsupported pieces fall, and the next shot can pass through the opening.

[**Create your first pane · PDF**](Docs/MPGlass-EN.pdf) &nbsp; / &nbsp; [**Как создать стекло · PDF**](Docs/MPGlass-RU.pdf) &nbsp; / &nbsp; [C++ API](Source/MPGlass/Public/MPGlassPane.h) &nbsp; / &nbsp; [MIT license](LICENSE)

## Features

| | What you can do |
|---|---|
| **Procedural fracture** | Shoot anywhere on a rectangular pane. Each impact creates radial cracks and connecting arcs that interact with earlier damage. |
| **Progressive collapse** | Break the last connection to the frame to release the entire unsupported section. |
| **Hole-aware shooting** | Query intact glass with `TraceGlass`, fire with `ShootGlass` and restore the pane with `ResetGlass`. |
| **Glass and shards** | Adjust tint, reflection and refraction. Shards spin in flight, land on a floor plane and leave a configurable amount of debris. |
| **Blueprint and C++** | Place a pane in the editor, make a reusable Blueprint or submit multiple shots from C++ using `ShootBatch`. |
| **Four visual LODs** | Adjust detail with distance, pane size and field of view while preserving the same damage and holes. |
| **Shared rendering** | Combine neighbouring panes in a custom Scene Proxy. Reuse GPU buffers and append new shard data when possible. |

The runtime uses a planar fracture model and GPU vertex animation. It works without Chaos Destruction, Geometry Collections or ProceduralMeshComponent.

![Three impacts on the middle pane in MPGlassLab](Docs/ThreeHits.png)

*Three hits on the middle pane. The adjacent panes are intact. The test range and its HUD are separate from the plugin.*

## Quick start

1. Clone the repository into `YourProject/Plugins/MPGlass`. If you download a ZIP, rename the extracted `MPGlass-main` folder to `MPGlass`. Check that `Plugins/MPGlass/MPGlass.uplugin` exists.
2. Enable **MPGlass** in your project and build its Editor target with an Unreal Engine 5.8 C++ toolchain. The [four materials](Content) are included. Version 0.11.0 was tested on Windows with D3D12.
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
- Run the `MPGlass.` automation tests in the Editor to check fracture, packed geometry, incremental updates and group partitioning.
- The [material scripts and HLSL](Extras/Materials) are optional authoring tools. Run the scripts in the Unreal Editor Python environment on a working copy, as they write material assets. The runtime has no Python dependency.

## License

[MIT](LICENSE) covers the original plugin code, material assets and tools in this repository. Unreal Engine and its built-in resources are separate dependencies and are not included.
