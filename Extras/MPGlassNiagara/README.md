# MPGlass Niagara · 0.14.0

Optional GPU debris for MPGlass and Unreal Engine 5.8. Copy this folder into the project's Plugins directory alongside MPGlass. Enable Niagara, MPGlass and MPGlassNiagara, rebuild and set a pane's **Fragment Mode** to **Niagara** or **Hybrid**. The project needs a GPU simulation capable platform and Niagara Data Channels.

For a volley sent through `ShootBatch`, the renderer writes particles from consecutive panes in the same world into one Niagara Data Channel batch. Each pane retains its own slot and generation so resetting one pane leaves the others intact. Custom renderers can override `PublishBatch` or keep using the default per-pane `Publish` implementation. Rebuild both plugins together after updating the renderer interface.

Include these runtime-loaded assets in the cook. The sample project uses this entry in Config/DefaultGame.ini.

```ini
[/Script/UnrealEd.ProjectPackagingSettings]
+DirectoriesToAlwaysCook=(Path="/MPGlassNiagara")
```

For explosions, use **Shatter Instant** or **Shatter In Radius** on the server. These calls use the particle budget even when ordinary bullets use Native. Without this plugin the blast still opens the window and skips debris. See the [explosion API](https://github.com/hutler/MPGlass#explosions).

The world subsystem loads NS_MPGlass and NDC_MPGlass on demand. A typed writer publishes only new fragments to a shared channel. The GPU emitter consumes the previous frame, selects one of three chip meshes, integrates launch velocity and gravity against the pane's horizontal floor, then fades each chip out by 1.6 seconds after contact. A generation counter for each pane invalidates particles after reset or removal. No collision queries, per-particle actors or network messages are involved.

The meshes approximate shards. Use Native for exact fractured contours and persistent floor debris. Hybrid keeps larger shards in Native. A shared system reduces draw calls but shares bounds and submits the native and Niagara passes together in Hybrid. Inspect fill rate, frame time and memory on your target hardware.

The original plugin code and assets are covered by the [MPGlass MIT license](LICENSE). Unreal Engine and Niagara are supplied by Epic separately.
