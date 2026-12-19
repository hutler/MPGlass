# MPGlass test results

[Back to the plugin](../README.md) · [Explosion API](../README.md#explosions) · [Network setup](../README.md#listen-server)

## 0.14.0 · Breaking 50 windows

The test range uses a fully visible wall of 50 panes. A bullet test fires seven simultaneous volleys of 50 hits. A blast opens the whole wall in one call to `ShatterInRadius`. Both tests finish with 50 clear openings. The blast skips crack construction, native debris and persistent floor geometry.

| Scenario | Native shards | Niagara particles | MPGlass buffers, peak MiB | Process VRAM, peak MiB | Scene draws in flight / peak |
|---|---:|---:|---:|---:|---:|
| Hybrid bullets | 4,400 | 8,100 | 52.31 | 428.99 | 50 / 70 |
| Niagara bullets | 0 | 12,500 | 47.10 | 430.99 | 23 / 75 |
| Radial blast | 0 | 512 | 0.10 | 429.68 | 23 / 40 |

![A radial blast across 50 panes](Blast50.png)

*The range and HUD are part of the separate MPGlassLab test project.*

The blast used a 512-particle budget shared by the wall. The two measured calls took 0.337 and 0.284 ms on the CPU, including the world search and submission to Niagara. These figures exclude subsequent rendering. Use the blast when the whole window should disappear at once. For persistent damage or precise shard outlines, use normal hits.

### How to read these numbers

- Windows, UE 5.8 Development Editor in game mode, D3D12, 1920 × 1080 offscreen, Ryzen 9 7845HX and RTX 4070. Sound and VSync were off.
- One warm-up round followed by two measured rounds of 166 frames per configuration. Bullet settings used LOD1, SparseFlight, 2× shard scale, 20% extra culling and original optics. Hybrid used a fixed 35% native share.
- Draws are RHI counts for the entire scene. The flight column is the median across frames 54–83 and the peak comes from all measured frames. The blast occurs at frame 10. The final bullet volley is at frame 46.
- MPGlass buffers count the plugin's vertex and index capacity, including its reuse pool. They exclude Niagara's internal resources. Process VRAM is DXGI local memory usage for the whole application. These counters have different scopes and should not be added together.
- Another application was using the GPU during these short profiles. Timing varied across runs, so these measurements do not establish a Render Thread speedup or a frame rate target.

### Listen server with GPU effects

With simulated 80 ms lag and 5% packet loss, a listen host and two clients each opened all 50 windows and emitted 512 local particles. The host's blast call took 0.58 ms in this network test. Both clients left and re-entered network relevancy. All openings returned without replaying debris or damage events.

## 0.12.0 · Earlier network test

MPGlass 0.12.0 was tested on Windows with three UE 5.8 processes on one machine. A listen host and two clients ran headless at a 60 FPS cap. One client joined after the first hit. All three peers agreed on seven confirmed hits and an open pane, even though their local shard counts were 362, 11 and 350.

In a separate stress step the host broke 50 one-hit panes in a single `ShootBatch` call. Both clients also recovered all 50 openings after the panes left and re-entered network relevancy, with no replay of old shards.

| UE packet simulation | Open panes per peer | Host CPU time in `ShootBatch` | Peak host traffic, idle | Peak host traffic, burst |
|---|---:|---:|---:|---:|
| Off | 50/50 | 4.75 ms | 110 B/tick | 2,080 B/tick |
| 80 ms simulated lag, 5% loss | 50/50 | 4.74 ms | 110 B/tick | 2,188 B/tick |

Each row is one run. Peaks are the largest per-tick increases in `OutTotalBytes` over two seconds, summed across both connections including engine traffic. The CPU timing covers the host call only. These NullRHI tests exclude GPU rendering. The multiplayer test harness is part of the separate MPGlassLab range.
