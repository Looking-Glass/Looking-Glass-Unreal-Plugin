# Live quilt preview on Unreal Engine 5

Use **Batch Live Quilt Views** for interactive work on Windows with DirectX 12, Shader Model 6 and the deferred renderer. Build the plugin from this revision or install a matching binary that includes this option. Existing cameras and projects keep their usual rendering path until you enable it.

## Try it

1. Open the Looking Glass toolbar menu. Under **Performance Mode**, choose **Realtime Mode**, then turn on **Batch Live Quilt Views**.
2. Start the Looking Glass window. Without a display, use the debug window to inspect the quilt. Keep **Play in 2D Mode** off.
3. Switch the option off to compare against your camera's original **Single View Mode** setting. The console commands are `LookingGlass.LiveQuilt 1` and `LookingGlass.LiveQuilt 0`.

**Lumen, screen-space global illumination, adaptive exposure and global ray-traced shadows use the camera's regular capture layout.** UE 5.8 limits Lumen to two views per non-cube view family. Screen-space global illumination (SSGI) uses prior scene color, which differs between independent batches. Automatic exposure also depends on the order of the views. Updating multiple exposure histories independently produced brightness differences across angles. Live batching supports manual exposure and locked brightness bounds. The sample map has both bounds set to 1.

The plugin checks the final settings for each angle, including post-process volumes. If any angle requests Lumen global illumination, Lumen reflections, SSGI, variable auto exposure or an exposure compensation curve, the camera renders the entire quilt with its regular settings. The plugin also uses regular capture when hardware ray tracing is active for the capture and `r.RayTracing.Shadows` is enabled. Ray tracing can stay enabled for the Movie Render Queue Path Tracer. Check per-light shadow overrides in your own scene, since the plugin checks the global shadow setting. Keep **Single View Mode** on for the original result in those scenes. Expect the original frame rate during fallback.

The toolbar switch applies to the current process. To enable the feature in a packaged game, add the following to the project's `Config/DefaultEngine.ini`. Merge the line into an existing section with the same name.

```ini
[SystemSettings]
LookingGlass.LiveQuilt=1
```

**Adaptive Mode** can still show a 2D image while editing, and **Non-realtime Mode** still controls when the preview refreshes. Quilt screenshots and movie capture use the original camera settings.

UE 5.3–5.5 use the engine's normal frame pacing. In UE 5.6 and later, live preview also limits queued GPU work by default. After submitting a quilt, the render thread checks whether the GPU has finished the preceding quilt. It waits only if that work is still pending. If your device already handles pacing, compare `LookingGlass.LiveQuiltPacing 0` and `LookingGlass.LiveQuiltPacing 1`. This control only affects batched preview.

## Movie Render Queue

Bind the capture actor to **Camera Cuts** in Sequencer and add the [Looking Glass Quilt pass](../README.md#movie-render-queue-quilt-rendering). Set the queue's output resolution to the quilt size you select on the pass. Leave live batching on or off as needed for editing.

The preview and the queue use the same camera geometry and depth-of-field settings. The queue renders its views individually into separate targets. It keeps one history per view for deferred rendering and resets Path Tracer accumulation at each new angle. Preview settings do not change the queue's resolution, view count, sample count or denoiser. If a camera cut has no Looking Glass component, the pass looks for an active camera in the job's own world. An open preview in another world cannot supply that fallback.

### Repeat the checks

Run `LookingGlass.Rendering` in the editor's Automation window. The layout test checks all 256 grid sizes from 1 × 1 through 16 × 16. The camera selection test separates the preview and queue worlds and checks that a destroyed camera is ignored. On a supported renderer, the capture test renders two objects at different depths into separate original and live quilts with motion blur off and on. It checks contrast and a minimum 99.9% mean absolute RGB similarity for each view. It also checks fallback for Lumen, screen-space GI, variable exposure and, on ray tracing hardware, global ray-traced shadows. Finally it switches back to regular capture. Use D3D12 with SM6 and wait for shader compilation to finish.

To test Movie Render Queue in a new blank project, enable Looking Glass, Movie Render Queue, Python Editor Script Plugin and Sequencer Scripting. Use the deferred renderer with Lumen off. For the Path Tracer test, also enable hardware ray tracing, Compute Skin Cache and Path Tracing. In the test project's `Config/DefaultEngine.ini`, add these settings to their corresponding sections.

```ini
[/Script/LookingGlassRuntime.LookingGlassSettings]
CustomSettings=(TilesX=5,TilesY=3,QuiltW=1048,QuiltH=628,Aspect=1.0,bTilingEditable=True,Name="Custom")
LookingGlassEditorSettings=(PerformanceMode=Realtime)
LookingGlassWindowSettings=(PlacementMode=AlwaysDebugWindow,LastExecutedPlayModeType=PlayMode_InSeparateWindow,bLockInMainViewport=False)
LookingGlassRenderingSettings=(bRender2D=False)

[SystemSettings]
LookingGlass.LiveQuilt=0
```

With the editor closed, run the [test scene generator](../Scripts/Tests/CreateQuiltSequence.py) once. The following PowerShell example assumes you're in the repository root. Change the editor and project paths for your installation.

```powershell
$editor = 'D:\Unreal Engine\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$project = 'D:\QuiltCheck\QuiltCheck.uproject'
$script = (Resolve-Path 'Scripts/Tests/CreateQuiltSequence.py').Path
& $editor $project -unattended -NullRHI -run=pythonscript "-script=$script"
```

Run the two jobs below. Save a copy of `Saved/Quilts` from the test project, change `LookingGlass.LiveQuilt` to `1` and repeat the jobs. Each job overwrites the previous images of its type.

```powershell
foreach ($preset in 'Raster', 'Path') {
    & $editor $project /Game/QuiltTest/QuiltMap -game -dx12 -unattended -RenderOffScreen -deterministic -fps=24 `
        '-LevelSequence=/Game/QuiltTest/Sweep.Sweep' "-MoviePipelineConfig=/Game/QuiltTest/$preset.$preset" `
        '-LogCmds=LookingGlassLogRender Verbose'
    if ($LASTEXITCODE -ne 0) { throw "Render failed for $preset" }
}
```

Each job should produce three 1048 × 628 PNGs showing the camera's changing size and field of view. Compare corresponding images with preview off and on in the same engine. Inspect all 15 views, starting at the bottom left. Each should be 209 × 209, leaving one unused row at the top and three columns on the right. Look for `Live quilt rendered` in the preview log and `LookingGlassQuilt: Path Tracing` in the Path log. A fallback to deferred rendering does not test the Path Tracer. For additional checks on UE 5.6 and newer, run the jobs with `-rhivalidation`. UE 5.3 can report a swap-chain ensure with `-RenderOffScreen`, including with the original queue pass. UE 5.4's validation layer can report duplicate frame markers during startup and an open `SceneDepthZ` allocation on shutdown. Both also appeared with the original queue pass. Repeat with the normal flags above when comparing output.

With Python 3 and Pillow installed outside Unreal, compare the saved reference directory and the second run. The [comparison script](../Scripts/Tests/CompareQuiltSequences.py) checks the resolution, padding, opacity, contrast, adjacent views and camera motion. It reports the lowest mean absolute RGB similarity per frame and exits with an error if any view scores below 99.9%. For these 8-bit PNGs it divides the mean absolute channel difference by 255.

```powershell
python Scripts/Tests/CompareQuiltSequences.py D:\QuiltCheck\ReferenceQuilts D:\QuiltCheck\Saved\Quilts
```

## What changes

The plugin computes the full set of off-axis camera transforms every frame. It draws up to eight views together into one reusable 10-bit texture. UE 5.8 uses an eight-bit visibility mask for dynamic meshes. Each view starts on an eight-pixel boundary in the texture. The GPU copies only the requested tile rectangle into the shared quilt, keeping the original resolution, bottom-left view order and any top or right padding.

The renderer splits the camera sweep into short runs. Each batch draws the next angle from each run. After a frame, the temporal history for the last angle in each run passes to its neighbor. This keeps adjacent angles together for effects such as screen-space reflections. The live renderer uses separate histories from screenshots and movies. When switching back to the regular single-view camera, the plugin renders up to four angles at the end of the sweep once to rebuild its history before rendering view zero. Those preparatory views never enter the saved quilt.

Live captures disable hardware occlusion queries to prevent an object hidden at one angle from disappearing at the next one. UE 5.3–5.6 compile that switch out of Shipping builds. With hardware queries enabled, these builds reset visibility before each live draw. If the camera uses motion blur or screen-space reflections, they use regular capture to preserve the history those effects need.

On those older Shipping builds you can keep batching with motion blur or screen-space reflections by setting `r.AllowOcclusionQueries=0` under `[SystemSettings]`. This disables hardware occlusion queries for the **whole project**, which can increase rendering work in other views. Profile the trade-off before adopting it. This setting has no effect on the fallback for SSGI. When logging is enabled, the plugin reports the reason for each fallback once.

If the camera enables motion blur, the plugin makes one extra batch for motion history. It renders the preceding angle of each interior run at the current simulation time. Unreal's motion blur shader uses each pixel's position in the scratch texture to choose its sample pattern. For sweeps of 16 views or fewer, the renderer stacks two tiles vertically and gives each history a longer run of neighboring angles. Larger sweeps use a padded four-column layout. The tile positions keep the sampling pattern close to an individual capture. The selected tiles keep their original sizes.

No views are interpolated or carried forward from a previous quilt. Temporal effects, exposure, dithering and reflections can still differ between single-view and batched rendering. Check those effects in your scene, including the first frame after a change of capture mode. For a reference, enable **Single View Mode** on the camera and set `LookingGlass.LiveQuilt=0` in the INI before launching the scene. The editor can apply a console command after the first draw. Starting live for even one frame changed the history compared with starting in original mode.

The Go preset uses about 7.8 MiB for the 3008 × 682 scratch texture, or about 10.5 MiB for the 1880 × 1466 motion blur layout. The engine can hold up to eight extra view histories per active camera alongside its regular capture histories. The plugin checks post-processing as it builds the views. It stops at the first incompatible view and keeps the scratch texture and any allocated histories for reuse while batching is enabled. On the next regular preview draw with the switch off, the camera releases its live histories and drops its reference to the scratch texture. GPU memory reclamation can be deferred.

## RTX 3090 sample settings

The following optional lines in the same `[SystemSettings]` section tune scheduling for the small views in the bundled map. These affect the entire project. The toolbar switch only controls the Looking Glass renderer.

```ini
r.ParallelBasePass=0
r.ParallelPrePass=0
r.ParallelShadows=0
r.ParallelTranslucency=0
r.RDG.TransientAllocator=0
```

The first four settings reduce the overhead of splitting small draw lists into parallel jobs. The last changes how Unreal allocates temporary GPU resources and can increase VRAM use. Profile your project with and without them, especially for large scenes or a high-resolution main viewport. Remove all five overrides to restore the engine defaults.

## Checks on a 15-view camera sweep

A separate UE 5.8.4 Shipping test used the 1048 × 628 scene above with a moving camera, D3D12 hardware ray tracing enabled and no display connected. The test compared the 10-bit GPU textures with preview batching off and on after 20 warm-up frames and 45 timed frames. The scores use the same mean absolute RGB metric as the bundled map tests below.

| Camera setting | Views per batch or fallback | Quilts compared | Lowest individual view |
| --- | --- | ---: | ---: |
| Locked exposure | Up to eight views | 12 | 99.9046% |
| Motion blur at 0.5 | Up to two views | 48 | 99.9092% |
| Screen-space reflections | Up to eight views | 3 | 99.9105% |
| Screen-space GI | Regular | 6 | 100% |
| Variable exposure | Regular | 3 | 99.9466% |
| Global ray-traced shadows | Regular | 6 | 100% |

In the same test on UE 5.6.1 Shipping, regular capture preserved the reference pixels with hardware occlusion queries on and either motion blur or screen-space reflections enabled. With `r.AllowOcclusionQueries=0`, batching ran for both. The lowest angles scored 99.9073% in 24 motion-blur frames and 99.9127% in four reflection frames. Screen-space GI used regular capture and matched the reference pixels with either setting.

These tests cover one scene. Some effects depend on the lighting and materials in view. Enable **Single View Mode** and turn batching off when you need the original sweep history from the first frame.

## Measurements on the bundled map

These are offscreen Win64 **Shipping** results for UE 5.8.4, D3D12 SM6 deferred rendering, a 24 GiB RTX 3090 (driver 617.24) and a Ryzen 9 5900X. The camera moved through `LookingGlassDefaultMap` with a 54° view cone. The game and separate debug viewport were both active. No Looking Glass display was connected. These numbers measure quilt production before Bridge. Editor performance, physical display throughput and latency can differ.

The Go preset renders 66 views of 372 × 682 pixels into a 4092 × 4092 quilt. Live preview renders eight batches of eight and a final pair. The reference uses **Single View Mode**. Both use the same camera transforms and tile sizes.

| Go preview | Timed frames | Average FPS | Median interval | 95th percentile | Intervals over 33.3 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original, project defaults | 360 | 11.78 | 80.3 ms | 105.8 ms | 100% |
| Original with Single View Mode off, project defaults | 600 | 27.29 | 35.4 ms | 44.1 ms | 93.7% |
| Live, project defaults | 900 | 30.50 | 32.1 ms | 38.5 ms | 21.2% |
| Live, project defaults, repeat | 900 | 30.43 | 32.0 ms | 38.9 ms | 20.6% |
| Original, sample settings | 360 | 12.25 | 77.6 ms | 103.8 ms | 100% |
| Original with Single View Mode off, sample settings | 600 | 32.29 | 29.9 ms | 37.8 ms | 16.0% |
| Live, sample settings | 900 | 36.21 | 26.3 ms | 35.5 ms | 9.7% |
| Live, sample settings, repeat | 900 | 38.45 | 25.7 ms | 30.0 ms | 0.7% |
| Live, sample settings and moving objects | 3,600 | 35.99 | 26.6 ms | 35.6 ms | 9.8% |
| Live, sample settings and extra synchronization | 900 | 36.38 | 26.4 ms | 34.8 ms | 8.0% |

Each run warmed up for 120 frames. A GPU drain at each end of the timed interval ensured the average included completed work. The percentiles describe wall-clock intervals between frame submissions. The last row adds a render-thread and RHI wait each frame to approximate part of the device handoff. It excludes interlacing and display presentation. The sample exceeded 30 FPS on average, with occasional stalls. Short runs after startup could fall below 30 FPS. In a separate 240-frame Development Editor test launched with `-game` and the sample settings, the average rose from 6.88 to 20.70 FPS. A repeat averaged 20.48 FPS. Play In Editor was not measured.

The 600-frame tests using the sample settings averaged 58.63 FPS on Portrait, 56.56 FPS on the 16 inch 4K preset and 36.66 FPS on 27 inch Portrait. The 7680 × 4320 preset showed the largest pacing benefit. Its 95th-percentile interval was 108.7 ms with the queue limit off and 28.7 ms with it on. One 7680 × 4320 and three Go frames were identical with pacing on and off. During a separate 7680 × 4320 screenshot test, the largest of 11 Windows GPU memory readings for the entire game process was 2,488 MiB. Different scenes can require more.

### Checks on the integrated build

After the exposure, camera transition and motion blur changes, a fresh Shipping build reproduced all 12 primary live readbacks and both depth-of-field readbacks byte for byte. These longer runs used the sample settings. The last two enabled motion blur at 0.5 and animated the same three objects as the Go motion test.

| Capture | Timed frames | Average FPS | 95th percentile | Intervals over 33.3 ms |
| --- | ---: | ---: | ---: | ---: |
| Go | 900 | 38.39 | 30.6 ms | 1.9% |
| Go with moving objects | 900 | 35.72 | 35.6 ms | 10.9% |
| 27 inch Portrait | 600 | 36.50 | 28.6 ms | 0% |
| Go with motion blur | 900 | 30.54 | 38.6 ms | 20.1% |
| 27 inch Portrait with motion blur | 600 | 28.37 | 36.7 ms | 99.2% |

### Larger quilts and additional layouts

These live results use the same moving camera, sample settings, 120-frame warm-up and 600 timed frames per preset. The 8192 × 8192 single-view reference averaged 16.44 FPS for 45 angles and 10.72 FPS for 72 angles with stock settings over 360 frames each. Full-resolution square 8K quilts stayed below 30 FPS on this GPU.

| Preset | Quilt | Views | Live FPS | 95th percentile | Intervals over 33.3 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| 32 inch (8K) | 8192 × 8192 | 45 | 26.41 | 39.2 ms | 99.2% |
| 65 inch | 8192 × 8192 | 72 | 23.20 | 44.4 ms | 99.3% |
| Kiosk | 4096 × 4096 | 66 | 38.08 | 30.8 ms | 2.0% |
| 16 inch Portrait | 5995 × 6000 | 66 | 29.97 | 35.0 ms | 44.5% |
| 16 inch Landscape | 5999 × 5999 | 49 | 38.20 | 27.4 ms | 0.0% |
| 32 inch Portrait | 8184 × 8184 | 66 | 21.60 | 47.9 ms | 99.3% |
| 32 inch Landscape | 8190 × 8190 | 49 | 24.68 | 41.8 ms | 99.3% |
| 27 inch Landscape | 7680 × 4320 | 48 | 40.43 | 26.0 ms | 0.0% |

### Image comparisons

With the Go preset and the project defaults, live batching scored at least 99.9393% across nine frames, including three frames with moving objects. The lowest of the 594 view comparisons was 99.9274%. At frame 120 the camera's existing multi-view layout with **Single View Mode** off scored 99.8665% with either set of project settings. For the original single-view path, three frames captured with the optional settings matched the default settings byte for byte. Each run started in the requested mode.

The comparison used the original renderer with default settings and live capture with the optional sample settings. Separate runs advanced simulation at a fixed 1/60 second per frame. The first readback was at frame 120, with additional captures 23 frames apart. The motion test also moved and rotated a cube and two cylinders. The values below are minima across the sampled frames for each case.

| Case | Quilt | Views | Frames | RGB similarity | Luma SSIM | Lowest view similarity |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Go | 4092 × 4092 | 66 | 6 | 99.9393% | 0.999260 | 99.9317% |
| Go with moving objects | 4092 × 4092 | 66 | 3 | 99.9397% | 0.999229 | 99.9274% |
| Portrait | 3360 × 3360 | 48 | 1 | 99.9336% | 0.999083 | 99.9106% |
| 16 inch (4K) | 4096 × 4096 | 45 | 1 | 99.9501% | 0.999476 | 99.9457% |
| 27 inch Portrait | 7680 × 4320 | 48 | 1 | 99.9411% | 0.999054 | 99.9376% |

RGB similarity is `100 × (1 − mean absolute RGB error / 1023)` using all 10-bit channels of all actual view pixels. Top and right padding are excluded. Luma SSIM uses non-overlapping 8 × 8 blocks within each tile and weights edge blocks by their pixel count. In these 12 quilts the mean absolute error ranged from 0.51 to 0.68 levels out of 1023. Exact three-channel matches ranged from 26.0% to 28.7% of pixels. These results describe the tested frames. For content with different lighting, materials or animation, compare your own captures before choosing a preview mode.

### Wider coverage

The full test set includes 49 accelerated comparisons across all 16 preset selections, covering 2,933 angle pairs and 1,109,707,807 view pixels. This includes the primary comparison above, 12 additional preset checks at frame 120, nine consecutive moving frames, two depth-of-field tests and 14 motion-blur tests. Some selections use the same tile layout. The totals exclude the two adaptive-exposure fallbacks.

The lowest whole-quilt similarity across these samples was **99.9332%**, the lowest individual angle was **99.9106%** and the lowest whole-quilt luma SSIM was **0.999044**. The fraction of pixels matching exactly on all channels ranged from 24.95% to 28.66%. Between 99.02% and 99.82% of pixels stayed within four 10-bit levels in every channel. Large local differences are possible even with a high average score.

### Movement and effects

Nine consecutive Go frames with the camera and three objects moving scored at least 99.9371%. The lowest individual view was 99.9285%. For each adjacent pair, the test also compared the RGB changes in the two sequences. The mean absolute difference in that change was between 0.76 and 0.78 levels out of 1023. This measures variation in the quilt before interlacing.

The depth-of-field check used f/1.4 and moved the focal plane 40 cm closer. The lowest full-quilt score was 99.9355%. Across 14 quilts with motion blur enabled, the lowest full-quilt score was 99.9332% and the lowest individual angle was 99.9188%.

An earlier trial with independent adaptive exposure histories fell to 99.7965%. After routing those views through regular capture, the two Shipping exposure comparisons scored at least 99.9960%. The separate editor-game check requesting Lumen GI, Lumen reflections and adaptive exposure scored 99.9907%.

### Switching to capture

After 15 live frames in the editor-game test, the next quilt screenshot matched the first movie frame byte for byte. Compared with the same moment in continuously regular capture, the screenshot scored 99.9481% and the lowest individual angle scored 99.9439%. All three sampled movie frames scored at least 99.9480%. The plugin keeps rendering the full camera sweep for each recorded frame. A project that needs the exact same history as an uninterrupted offline capture should start in regular mode.
