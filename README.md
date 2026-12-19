# MPGlass

Runtime glass fracture for Unreal Engine 5.8. Each hit creates a new crack pattern that interacts with existing cracks and openings. Unsupported regions fall away, leaving holes that subsequent shots can pass through.

MPGlass uses a planar fracture model, a custom Scene Proxy and GPU vertex animation for falling shards. It runs without Chaos Destruction, Geometry Collections or ProceduralMeshComponent. Version 0.11.0 was tested on Windows with D3D12.

## Install

1. Place this repository in `YourProject/Plugins/MPGlass`. The descriptor should be at `YourProject/Plugins/MPGlass/MPGlass.uplugin`.
2. Enable MPGlass in the project and build your project's Editor target with an Unreal Engine 5.8 C++ toolchain. The four materials in [Content](Content) are ready to use.
3. Place an **MPGlassPane** actor. The glass occupies its local XZ plane and is centered on the actor. Set **Size** in centimetres and **Floor World Z** to the height of the landing surface. Keep actor scale at one.

## Shoot a pane

In Blueprint, call **Shoot Glass** on the pane with a world space start and end point. It returns true when the segment hits intact glass. Use **Trace Glass** for a query without damage and **Reset Glass** to restore the pane. Call reset after changing size or seed at runtime.

For C++, add `"MPGlass"` to your module dependencies in `Build.cs` and include [MPGlassPane.h](Source/MPGlass/Public/MPGlassPane.h).

```cpp
#include "MPGlassPane.h"

bool FireThroughPane(AMPGlassPane* Pane, const FVector& Origin, const FVector& Direction)
{
    const FVector End = Origin + Direction.GetSafeNormal() * 10000.0;
    return IsValid(Pane) && Pane->ShootGlass(Origin, End, 1.0f);
}
```

The caller controls ray selection and occlusion. Clip the shot to the nearest solid obstacle and check candidate panes in distance order. The pane does not block standard collision traces or characters. Shards land on a horizontal plane and do not collide with furniture or each other.

## Rendering and performance

- `ShootBatch` accepts multiple shots on the game thread. Independent panes can prepare fracture geometry in parallel. Hits on one pane retain input order.
- `GroupRenderingAdaptive` accepts 2–16 stationary neighbours in spatial order. Pass visible, initialized panes from the same world with matching rotation, unit scale and identical glass and edge materials. Call it once after setting up the row.
- Each group shares one Scene Proxy. The most detailed pane limits the group size to 2 on LOD0, 5 on LOD1 and 10 on LOD2 or LOD3. The plugin checks the row every 0.125 game seconds and preserves the launch time of shards in flight.
- `GroupRendering` makes a fixed group. `GetRenderGroupSize` returns the current width or zero for independent rendering. Moving, hiding, removing or changing the material of a member releases the row. Register it again after the change if needed.
- Grouping affects culling and translucent sorting. Smaller groups can increase draw calls when the entire wall is in view. Use `mp.Glass.ForceLOD` with values 0–3 to inspect each level and -1 to restore automatic selection.

**SparseFlight** limits debris at emission. **FullFlight** emits the full burst and keeps a subset on the floor. **Adaptive** switches between these behaviours with distance. This debris setting is independent of render grouping.

## Development

Run the `MPGlass.` automation tests in the Unreal Editor to check fracture, packed geometry, incremental updates and group partitioning. The optional [material authoring scripts and HLSL](Extras/Materials) are for the Unreal Editor Python environment. The runtime has no Python dependency. The scripts write material assets, so use a working copy when editing them.

## License

[MIT](LICENSE) covers the original plugin code, material assets and tools in this repository. Unreal Engine and its built-in resources are separate dependencies and are not included.
