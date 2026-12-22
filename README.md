# Looking Glass Plugin for Unreal Engine

The Looking Glass Plugin for Unreal Engine lets you create holographic still images, videos, and live previews for Looking Glass displays.

To try real-time preview on **Windows with DirectX 12, SM6 and deferred rendering**, build the plugin from this revision. In the Looking Glass toolbar menu, choose **Realtime Mode** and **Batch Live Quilt Views** under **Performance Mode**. The console command for batching is `LookingGlass.LiveQuilt 1`.

The preview renders every camera angle at the selected tile resolution. Batching supports manual or locked exposure. Lumen, screen-space global illumination, adaptive exposure and globally enabled ray-traced shadows use the regular camera layout. In UE 5.3–5.6 Shipping builds, hardware occlusion queries also trigger regular capture with motion blur or screen-space reflections. [See setup, performance measurements and limitations](docs/live-quilt.md).

For more information on how to use the plugin, check out our [docs site](https://docs.lookingglassfactory.com/developer-tools/index-2)!

## Supported Unreal Engine versions

This source tree builds on Win64 for UE 5.3 through 5.9. Choose a plugin build that matches your exact Unreal Engine minor version. On UE 5.3 and 5.4, install the plugin in a project created with that version of Unreal. The repository's sample map was saved with UE 5.5.

**Unreleased** — UE 5.9 support is available from source. [Build a 5.9 package](#how-to-package-the-plugin) to use it in a 5.9 project.

## What's new in 2.2.0

- Adds a Movie Render Queue quilt pass, including Path Tracing support.
- Adds automatic presets for 27-inch Gen 3 portrait (`LKG-N`) and landscape (`LKG-R`) light field displays.
- Supports Unreal Engine 5.3 through 5.8 from one shared source tree, including the input, scene-capture, rendering, and HTTP API changes across those releases.

## Version 2.0 migration

Version 2.0 intentionally changes the Looking Glass camera API. The user-facing `ULookingGlassCameraComponent` now inherits from Unreal's `UCameraComponent`; `ULookingGlassSceneCaptureComponent2D` remains only as the plugin's internal quilt capture driver.

- Existing `LookingGlassCapture` assets migrate their serialized camera and post-process values when loaded in the Unreal Editor.
- Sequencer tracks bound directly to the legacy `RenderCamera` component or its properties are not redirected. Rebind or recreate those tracks on `LookingGlassCamera`; use standard camera properties such as `FieldOfView` where applicable.
- C++ and Blueprint code that directly used the legacy scene-capture component or removed pre-2.0 properties must migrate to `ULookingGlassCameraComponent`.

## Obtaining the source code

`git clone git@github.com:Looking-Glass/Looking-Glass-Unreal-Plugin.git`
- `cd Looking-Glass-Unreal-Plugin`

Alternatively you may get the snapshot of the repository using downloading of zip file from GitHub instead of using `git clone`.

![](https://github.com/Looking-Glass/Unreal/blob/main/docs/docs-divider-gradient-stroke.png)

## How to build the plugin from the source code

- Looking Glass Bridge 2.5.1 or higher
- Visual Studio with the C++ tools recommended by your Unreal Engine installation. For UE 5.9.0, use Visual Studio 2022 version 17.14 or Visual Studio 2026 with a [compatible MSVC toolchain](#how-to-package-the-plugin).
- UE 5.5.4 prefers MSVC v143 14.38.33130. A UE 5.5.4 package also built with MSVC 14.51.36248, which UnrealBuildTool flagged as non-preferred.
- Unreal Engine 5.3 and 5.4 contain an optional AddressSanitizer header probe that fails with newer MSVC toolchains. The plugin's Win64 release build rules disable that probe for those two engine versions; use Epic's preferred compiler if you need an AddressSanitizer build.
- Download the project from Github (see above).
- Find the UnrealSDK.uproject file in the root folder of repository.
- If you have multiple Unreal engine versions installed, right click on this file, select "Switch unreal engine version" option and select the one which you want to use with this plugin.
- Right click on .uproject file again, choose "Generate Visual Studio project files". After this, you'll find UnrealSDK.sln file right next to the .uproject file.
- Open the .sln file (e.g. by double-clicking on it), you'll have Visual Studio started, with the solution file loaded.
- Now, you may build the project, or run it directly from Visual Studio.

![](https://github.com/Looking-Glass/Looking-Glass-Unreal-Plugin/blob/main/docs/docs-divider-gradient-stroke.png)

## How to use pre-built version of the plugin

- As a pre-requisite, you should have an existing project for Unreal Engine.
- Download the latest release for your exact Unreal Engine minor version [here](https://github.com/Looking-Glass/Looking-Glass-Unreal-Plugin/releases).
- Create Plugins folder in your project (it may already exist if you have any project-level plugins).
- Extract the plugin so its descriptor is at `Plugins/LookingGlass/LookingGlass.uplugin`. If the archive already contains a `LookingGlass` folder, extract it directly into `Plugins`.
- Now you may run your project. The Looking Glass plugin should be automatically enabled, unless if it was explicitly disabled before. You may see the "Looking Glass" button on the editor's toolbar.
- If the button didn't appear, go to the menu, Edit | Plugins | Project | Light Field Display | LookingGlass, and check the "Enabled" option. The engine will prompt to restart the editor after that.

![](https://github.com/Looking-Glass/Looking-Glass-Unreal-Plugin/blob/main/docs/docs-divider-gradient-stroke.png)

## Movie Render Queue quilt rendering

The plugin includes a Movie Render Queue render pass for outputting Looking Glass quilts from a `Looking Glass Camera`.

**Batch Live Quilt Views** only accelerates the interactive preview. You can leave it enabled when queuing a render. The **Looking Glass Quilt** pass uses its own tile layout, view histories and sample settings for both deferred rendering and Path Tracing.

- Add a Looking Glass camera or capture actor to your sequence and bind it in the Camera Cuts track.
- In Movie Render Queue, choose `+ Setting > Rendering > Looking Glass Quilt`.
- Remove or disable `Deferred Rendering` unless you also want a regular 2D render.
- Set the MRQ output resolution to match the selected quilt preset. For example, Looking Glass Go uses `4092 x 4092`.
- The render pass output identifier is `LookingGlassQuilt`, so `{render_pass}` resolves to that name in MRQ output paths.
- The camera's optical aspect controls projection. Quilt tile pixel aspect is a packing detail, so a rendered view may be scaled when it is copied into its tile.

Path Tracing is supported by the Looking Glass Quilt pass. In Unreal Engine 5.5 on Windows, Path Tracing requires DirectX 12, SM6 shader formats, Support Hardware Ray Tracing, Path Tracing, and Compute Skin Cache if Unreal prompts for it. The pass defaults to 8 path-traced samples per quilt tile because total work is `tile count x samples per tile`; increasing this value increases render time and can trigger a GPU watchdog reset. Larger quilt presets are the main driver of retained GPU memory. The pass reuses one Path Tracer state across tiles instead of retaining one full accumulation history per view.

`Decorrelate Path Tracer Views` is enabled by default. It advances the temporal ray sequence between quilt views so structured noise differs from view to view and can be reduced by the display's lenticular blending.

MRQ anti-aliasing spatial and temporal samples do not control this pass. Leave both at 1 when rendering only the quilt pass, and use `PathTracerSamplesPerView` in the Looking Glass Quilt settings for Path Tracing sample count.

![](https://github.com/Looking-Glass/Looking-Glass-Unreal-Plugin/blob/main/docs/docs-divider-gradient-stroke.png)

## How to package the plugin

Run `BuildPlugin.bat 5.9` from the repository root, replacing `5.9` with your Unreal Engine minor version. Without an argument the script defaults to 5.5. It finds Windows installations through the registry or Epic Games Launcher and writes each Win64 package to a fresh directory under `%LOCALAPPDATA%\LG`. To choose another output drive, use a short path such as `BuildPlugin.bat 5.9 D:\LG`. Some engine versions limit intermediate file paths to 260 characters. Copy the resulting `LookingGlass` folder into your project's `Plugins` directory.

**UE 5.9.0** rejects MSVC 14.51 because of an optimizer bug. It also rejects early builds of 14.50 and 14.44. In Visual Studio Installer, select the x64/x86 C++ build tools for one of the following compiler ranges.

| Visual Studio | Preferred MSVC builds for UE 5.9.0 |
| --- | --- |
| 2026 | 14.50.35723 or newer within 14.50 |
| 2022 version 17.14 | 14.44.35211 or newer within 14.44 |

We tested UE 5.9.0 with MSVC 14.50.35737 supplied through Unreal AutoSDK. UE 5.9.0 lists its preferred and rejected compiler versions in `Engine/Config/Windows/Windows_SDK.json`.

Alternatively, package the plugin from the editor: go to Edit | Plugins | Project | Light Field Display | LookingGlass, then choose `Package`.
