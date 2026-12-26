# FlyRender

**The fast Minecraft world renderer for macOS.** Open a map tens of thousands of blocks wide in under a second, see all of it at once, fly through it at 120 fps, and path-trace a 4K still in about a minute.

![Sunset over a city map](docs/images/sunset-old-town.jpg)

[한국어 README](README.ko.md) · [Sponsor](https://github.com/sponsors/oljh9)

## Speed

Measured on an M4 Pro MacBook Pro with a 464,000-chunk Java Edition world, in a 1512×920 window.

| | |
|---|---|
| First frame, world already cached | **0.4 s** |
| Whole map ready, first time the world is opened | 6–9 s |
| Free flight with clouds, shadows and mist on | **111–120 fps** average |
| Scene render, 1920×1080, 64 samples | **5 s** |
| Scene render, 3840×2160, 256 samples | **about 1 minute** |
| Path tracing throughput | 20–38 million samples per second |

There is no render distance. Far terrain is drawn from a level-of-detail cache built once per region, and nearby terrain is meshed with the real block models as you approach.

## What it does

- **Reads worlds directly.** Point it at a save folder. Worlds are opened read-only and nothing is ever written to them.
- **Free flight** with WASD and the mouse, from a whole-map overview down to street level.
- **Render mode** keeps every block within 10,000 blocks in memory for uninterrupted flying.
- **Time of day** with sunrise, sunset and night. At night, light-emitting blocks light their surroundings.
- **Volumetric clouds, water mist, sun shadows and water reflections.**
- **Infinite sea or plain** to fill the void around a map.
- **Photos** of the current view at 3840 px or wider, one key press.
- **Scene render.** Save camera positions as scenes and path-trace them at up to 8K, with per-scene time of day, sun and sky strength, light-block strength, exposure and depth of field.

| | |
|---|---|
| ![Skyline at sunset](docs/images/sunset-skyline.jpg) | ![Airliner over the city](docs/images/airliner.jpg) |
| ![Lake at night](docs/images/night-lake.jpg) | ![Above the clouds at sunrise](docs/images/above-clouds.jpg) |

![Campus at night, lit by its own light blocks](docs/images/night-campus.jpg)

## Install

Requirements: an Apple Silicon Mac on macOS 14 or later, and a local Minecraft Java Edition installation. FlyRender reads block models and textures from your own installation at run time. No Minecraft assets are included.

Download `FlyRender.zip` from [Releases](https://github.com/oljh9/FlyRender/releases), unzip it and move the app to Applications. The app is not notarized, so the first time you open it, right-click it and choose Open.

To build from source you need the Xcode command line tools:

    make
    open build/FlyRender.app

## Use

Everything is in the sidebar and the menu bar. The keyboard is only needed for flying.

- Choose a map from the sidebar list, or drop a world folder on the window.
- Click the view to start flying and press Esc to release the mouse. WASD moves, Space and Shift go up and down, and holding Ctrl or Command flies 8 times faster.
- Add a scene with "＋", set its resolution and samples, and press the render button. Photos and renders are saved to `~/Pictures/FlyRender`.

The interface is in English. Korean is available under View › Language.

## Limits

- macOS only (Metal). There is no Windows or Linux build.
- A scene render path-traces a grid of about 1,000 blocks around the camera (coarser cells when the camera is high up). Terrain and clouds beyond that come from the real-time view. There is no denoiser, so night scenes need more samples.
- Entities such as item frames and armor stands, and sign text, are not drawn. Chests, banners and heads are simplified. Modded blocks are drawn as stone.
- Worlds older than 1.16 have not been tested.

## License

MIT. FlyRender is not affiliated with Mojang or Microsoft. Minecraft is a trademark of Mojang AB.
