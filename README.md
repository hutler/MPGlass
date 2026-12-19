![MPGlass mascot striking a glass pane with a sledgehammer](Docs/MPGlass.png)

# MPGlass · 0.14.0

**Breakable glass for Unreal Engine 5.8** · C++ runtime plugin · Blueprint API · MIT

Each bullet creates a web of cracks that meets earlier fractures. Unsupported glass falls away, leaving holes you can shoot through. For explosions, open a whole window or a row of panes at once and give the blast a fixed Niagara particle budget.

[Install](#quick-start) · [Shoot glass](#integrate-with-a-weapon) · [Explosions](#explosions) · [Debris and sound](#local-effects) · [Multiplayer](#listen-server) · [Rendering](#rendering-and-tuning) · [50-pane test](Docs/Benchmarks.md)

[**Create your first pane · PDF**](Docs/MPGlass-EN.pdf) &nbsp; / &nbsp; [**Как создать стекло · PDF**](Docs/MPGlass-RU.pdf) &nbsp; / &nbsp; [C++ API](Source/MPGlass/Public/MPGlassPane.h) &nbsp; / &nbsp; [MIT license](LICENSE)

## What's new since 0.12

- **Instant destruction** for individual windows and radial blasts, with optional GPU debris.
- **Four fragment modes** and six Blueprint events for damage, collapse, landing and reset. A spatial audio preset and five synthesized sounds are included.
- **Rendering updates** for Hybrid groups, partial D3D12 uploads and three additional optical presets. Grouped native actors share landing checks. Single hits can prepare surviving surfaces asynchronously.

## Features

| Feature | What you can do |
|---|---|
| **Procedural fracture** | Shoot anywhere on a rectangular pane. Each impact creates radial cracks and connecting arcs that interact with earlier damage. |
| **Progressive collapse** | Break the last connection to the frame to release the entire unsupported section. |
| **Hole-aware shooting** | Query intact glass with `TraceGlass`, fire with `ShootGlass` and restore the pane with `ResetGlass`. |
| **Instant blast** | Open a pane or every pane within a radius. The blast skips fracture generation and shares a particle budget across the affected windows. |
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
2. Enable **MPGlass** in your project and build its Editor target with an Unreal Engine 5.8 C++ toolchain. The [materials and audio assets](Content) are included. Native shards work with the core plugin alone.
3. Create a Blueprint Class derived from **MPGlassPane**. Drag an instance into the level. Set **Location** to `(0, 0, 110)`, **Rotation** to zero and **Scale** to one. Keep the default size of 124 × 220 cm and **Floor World Z** at 0.
4. In the Level Blueprint, reference the placed pane. Connect a key's **Pressed** pin to **Shoot Glass** with that reference as **Target**. Set **Start** to `(0, -300, 110)`, **End** to `(0, 300, 110)` and **Energy** to `1.0`.
5. Play the level and press the key. Fire again through the opening, then try a different point. Connect another key to **Reset Glass** to start over.

The pane is centered on its actor in the local XZ plane. **Size.X** sets width and **Size.Y** sets height in centimetres. Call **Reset Glass** after changing size or seed at runtime.

### Optional Niagara installation

Copy [Extras/MPGlassNiagara](https://github.com/hutler/MPGlass/tree/main/Extras/MPGlassNiagara) into your project's `Plugins` folder **beside MPGlass**. Enable **Niagara** and **MPGlassNiagara** and rebuild. Verify the two descriptor paths.

```text
Plugins/MPGlass/MPGlass.uplugin
Plugins/MPGlassNiagara/MPGlassNiagara.uplugin
```

For packaged builds, add the runtime-loaded effects to `Config/DefaultGame.ini`. Include the audio directory if your preset is not already referenced by cooked content.

```ini
[/Script/UnrealEd.ProjectPackagingSettings]
+DirectoriesToAlwaysCook=(Path="/MPGlassNiagara")
+DirectoriesToAlwaysCook=(Path="/MPGlass/Audio")
```

**Upgrading from 0.12 or 0.13** — Update the core plugin and any installed copy of MPGlassNiagara together. A Git pull updates the copy under `Extras` only. Rebuild the editor, server and clients before joining a session. The replicated hit structure has changed.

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

## Explosions

Call either node on the server or in standalone play. Both open the pane immediately, clear previous debris and cancel pending surface updates. Blast effects are independent of the bullet **Fragment Mode**.

| Blueprint node | Use | Default particle limit | Return value |
|---|---|---:|---|
| **Shatter Instant** | A selected pane | 32, up to 128 | True if the pane opened |
| **Shatter In Radius** | Windows touching a sphere | 512 shared, up to 32 per pane | Number of newly opened panes |

```cpp
// In the explosion actor on the server
const int32 Opened = AMPGlassPane::ShatterInRadius(this, GetActorLocation(), 350.f, 1.f, 512);
```

The arguments are world context, origin, radius in centimetres, strength and particle budget. Strength must be positive and caps at 3. The maximum shared budget is 4,096 per call. Every affected pane opens even with a zero budget or without MPGlassNiagara. Gameplay events still fire.

**Occlusion** — The radial call scans the world's panes and tests the closest point of each rotated rectangle. Walls do not block this test. If cover matters, filter the targets in your game and call `Pane->ShatterInstant(Origin, 1.f, 32)` on each selected pane.

The blast skips the fracture graph and native floor mesh. Check `IsFullyShattered()` for an opening. An intact pane can open with zero detached cells. A live blast sends direction, strength and a particle allowance to replicas. Joining or returning to network relevancy restores the opening without replaying debris.

![A single radial blast opening 50 panes in the test range](Docs/Blast50.png)

*One blast, 50 openings and 512 Niagara particles in MPGlassLab. [Test conditions and measurements](Docs/Benchmarks.md)*

## Glass profiles

Edit **Web** and **Shards** on a pane, or create a **Data Asset** of class **MPGlassProfile** and set **Profile** on several panes. With a profile assigned, enable **Override Web** or **Override Shards** to use the pane's entire local group. Without a profile both local groups work directly.

| Group | Parameters and defaults | When applied |
|---|---|---|
| Web | 32 initial rays, 24 follow-up rays, ring spacing and jitter multipliers of 1, up to 16 follow-up radii in cm | On creation or **Reset Glass** |
| Web | Collapse below 8% support or 14% remaining area | On creation or **Reset Glass** |
| Shards | Cluster limits of 8 cells, 420 cm² and 29 cm radius. Keep one in three before extra culling and LOD. Speed, scatter and delay multipliers of 1 | On the next hit |

Use **Get Active Web** and **Get Shard Settings** to inspect the effective settings. Size, seed, debris mode, scale, extra culling and distance remain on the actor. See the [profile definitions](Source/MPGlass/Public/MPGlassProfile.h) for ranges.

## Local effects

Choose **Fragment Mode** on the pane. The selection applies to subsequent hits and stays local to each player. Damage, traces and replication work in every mode.

| Mode | Debris |
|---|---|
| Native (default) | MPGlass draws actual fragment geometry and can retain pieces on the floor. |
| Niagara | The optional MPGlassNiagara plugin draws temporary GPU particles with three mesh shapes. |
| Hybrid | Keep the largest fragments in Native and send the rest to Niagara. |
| Disabled | Skip debris. The remaining pane, its cracks and hit events still work. |

For the GPU modes, follow the [Niagara installation steps](#optional-niagara-installation). Call `PreloadGlassEffects` on a pane configured for Niagara or Hybrid before firing. If initialization fails, bullet hits fall back to Native on rendering clients. Explosions skip particles in that case.

**Use Effect LOD** modifies Hybrid on each impact. LOD0 keeps the configured native share (35% by default), LOD1 halves it, LOD2 sends everything to Niagara and LOD3 omits debris. Turn this off to keep a constant mix. The usual debris and distance settings still control the initial selection. `GetActiveFragmentMode` reports the last decision after a hit. `GetShardCount` and `GetNiagaraShardCount` count emitted fragments, including expired particles. Reset clears them. An instant blast replaces them with the new burst count.

Bind **OnGlassHit**, **OnGlassCracked**, **OnGlassChipped**, **OnGlassShattered**, **OnGlassDebrisLanded** or **OnGlassReset** in Blueprint. See [FMPGlassEventData](Source/MPGlass/Public/MPGlassEffects.h) for the impact, direction, energy, detached area, remaining fraction, shard count and remote flag. Landing events aggregate predicted floor contacts per pane. They use ballistic estimates and require no particle readback. Reset cancels queued landings. Late snapshots restore the pane silently. Live client updates may combine shots, so use the authority for gameplay.

Assign `/MPGlass/Audio/DA_GlassAudio` as **Audio Profile** or create an MPGlassAudioProfile Data Asset. It has slots for impact, crack, chip, collapse and landing, plus volume, pitch variation, attenuation, concurrency and a landing interval. Collapse takes the place of crack and chip sounds on the final hit. Leave the profile unset when routing all sound through events. Reference the preset from a cooked asset or include `/MPGlass/Audio` in the cook.

## Listen server

1. Use **MPGlassReplicatedPane** for stationary networked panes. Place one in the level or spawn it on the server. **MPGlassPane** remains local by default.
2. Send the fire request through a pawn, controller or weapon owned by the shooter. Validate the shot and blocking geometry on the server, then call **Shoot Glass** or `ShootBatch` there. Client attempts to damage or reset a replicated pane are ignored.
3. Read **Get Glass Phase**, **Get Impact Count** and **Get Glass Generation**. The server decides whether a shot hit remaining glass and whether the opening is clear. Use server-side **Trace Glass** for gameplay.
4. Call **Reset Glass** on the server to restore a pane or apply a new web preset. Size, seed and effective web settings travel with the generation. Assign cosmetic settings locally or on shared Blueprint defaults.

The latest hit includes a count, phase, local point, energy and side. Several hits can arrive as one update. A late joiner sees the final opening or approximate damage around the latest hit without replaying old debris. Partial holes and cracks can differ across peers. Shard transforms, LOD, materials and render groups stay local.

In a rendered listen-server test with 80 ms simulated lag and 5% packet loss, the host and both clients opened all 50 panes. Each rendered 512 particles locally. Returning clients saw the open windows without a second burst. [Test details](Docs/Benchmarks.md)

## Rendering and tuning

**Optics** · Use `SetGlassOptics` before grouping or creating a material instance. The function returns false during native or Niagara flight and on a grouped pane. The original material is the default.

| Pair | Intended use |
|---|---|
| Original | Switch between the studio fallback and a reflection cube with HasEnvironment. |
| Sky | Use the studio fallback without a cube sample. |
| Probe | Bind a GlassEnvironment cube. The shader omits the fallback calculation. |
| Far | Bind a cube and skip screen refraction. |

To enable automatic far optics, choose Probe, set **Far Optics**, assign a shared instance with a valid cube to **Glass Material** and call `ResetGlass` before grouping. LOD2 and LOD3 use Far. A shared proxy waits until all its panes qualify. Hysteresis limits switching and refraction switches in one step. Leave this option off for custom shaders. `IsUsingFarOptics` reports the individual pane's automatic selection.

**Local damage** · Surface and crack sections retain immutable geometry for 12 regions. On D3D12, local edits can reuse stable vertex and index ranges, with up to 12.5% extra vertex space requested on allocation. Changed ranges use ordered RHI writes. Large edits use a compact discard when more than half of a group's members change together. Other RHIs keep compact uploads. `-GlassCompact` disables the new region path. `-GlassForceRanges` forces the D3D12 path even for dense batches. Use it for diagnostics only, since staging large uploads can increase peak residency.

**Trace and LOD** · A 12 × 12 grid is built after 32 queries on sheets of 256 cells or more. Candidate IDs stay in generation order. `-GlassLinear` selects the reference lookup. Newly damaged panes spread their first camera checks over eight phases, using the same phase within a pre-existing proxy. Use `-GlassImmediate` for the previous shared cadence. Shots always evaluate distance immediately.

**Async Surface** · Off by default. Enable on a pane for single-shot preparation of surviving geometry on a worker. Hit checks, damage, network state, flight, events and final collapse stay synchronous. A second valid hit can wait for an outstanding reader before editing the graph. The previous visual may remain until the next frame. Resets, superseding hits and actor removal invalidate queued publications. Independent multipane batches still use parallel preparation. `-GlassAsync` forces the option for testing.

**Debris** controls which shards are emitted. `SparseFlight` limits the initial burst. `FullFlight` emits the full burst and keeps a subset on the floor. `Adaptive` switches between these behaviours with camera distance.

**Render grouping** is independent of debris. Call `GroupRenderingAdaptive` once with 2–16 visible, initialized, stationary neighbours in spatial order. They must share a world, rotation, unit scale and the same glass and edge materials. The most detailed member limits the group size.

| Visual detail | LOD0 | LOD1 | LOD2 | LOD3 |
|---|---:|---:|---:|---:|
| Maximum panes per proxy | 2 | 5 | 10 | 10 |

Adaptive rows can also group up to 10 panes at LOD1 when every pane uses Hybrid with SparseFlight, the native fraction is at most 0.5 and a fragment renderer is available. The next group check restores the standard limits if a damaged pane falls back to Native. This changes proxy width only. It preserves the near limit, damage, LOD transitions and fragment counts. Use `-GlassNarrowHybrid` to compare standard widths in scenes with partial visibility or overlapping translucent surfaces.

The plugin checks the row every 0.125 game seconds and preserves shard launch times when groups change. Use `GroupRendering` for one fixed group and `GetRenderGroupSize` to check the current width. Zero means independent rendering.

Moving, hiding or removing a member, or changing its material, releases the row. Register it again after the change if needed. Grouping affects culling and translucent sorting. Smaller groups can increase draw calls when the entire wall is visible.

Grouped instances of the base MPGlassPane class process landings in the shared world update. They only scan outstanding batches when the next landing is due. If the row breaks apart during flight, the remaining panes resume individual ticks. Standalone panes and subclasses, including Blueprints, keep their actor ticks during flight. Use `GetFlyingBatchCount()` to check for airborne debris regardless of the tick mode.

## Development

- Use `mp.Glass.ForceLOD` with values 0–3 to inspect each level and -1 to restore automatic selection.
- Run `Automation RunTests MPGlass.` in the Editor console to check fracture, profile limits, packed geometry, incremental updates and group partitioning.
- The [material scripts and HLSL](Extras/Materials) are optional authoring tools. Run the scripts in the Unreal Editor Python environment on a working copy, as they write material assets. The runtime has no Python dependency.

## License

[MIT](LICENSE) covers the original plugin code, material assets and tools in this repository. Unreal Engine and its built-in resources are separate dependencies and are not included.
