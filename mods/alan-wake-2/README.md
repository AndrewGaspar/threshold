# Overlap: stereoscopic 3D for Alan Wake II

Test version (0.2.0), for the Epic version of the game (build 1.2.11; with any other build the mod stays off). It draws every frame once per eye and puts both side by side. Off until you turn it on.

## Before the first start

In the game's display settings:

- **DLSS on** as the upscaler, any quality.
- **Ray tracing, path tracing (with Ray Reconstruction) and frame generation** each need their option in the mod too; without it you get the game's normal picture while they are on. The preset *3D with path tracing and frame generation* sets all of them. Not tested all together yet.

Then set **3D mode** to *Side by side* on the mod's Options page in Quiver. It works while the game runs. 3D starts with the first picture of the game's world; the menus before that are normal.

Under Hyprland you don't have to switch the display: while 3D is on, the mod puts the tag `stereo-hsbs` on the game's window, and a 3D display that Hyprland drives (the Odyssey 3D in its `sr` mode) shows both eyes. Any other 3D display has to be set to half side by side by hand.

## Options

| Option | Default | |
|---|---|---|
| 3D mode | Off | Side by side = 3D |
| Output | Half side-by-side | Full is twice as wide and untested; read at launch |
| Eye separation | 32.5 mm | Per eye. Less = flatter and easier on the eyes |
| Screen distance | 4 m | Nearer things come out of the screen, farther ones lie behind it |
| Close-up limit | 3 % | When a face or object comes closer than that, the whole picture gets less depth until it fits. 0 = no limit |
| Frame generation in 3D | Off | Lets the game's DLSS frame generation (2x to 4x) run for both eyes |
| Ray tracing in 3D | Off | Not path tracing |
| Path tracing in 3D | Off | Together with Ray Reconstruction |
| Half width per eye | Off | Much less work for the graphics card, a little less sharp |
| Swap eyes | Off | If near and far look the wrong way round |

If something in the picture looks wrong, change *Side-by-side test stage* on the Development page from f to e: that is the older, simpler way, with distortion, lamp glow and lens flares in one eye only.

## Known limits

- About twice the work for the graphics card. Measured in one place (forest, camera still) on an RTX 5090 at 3840x2160 with DLSS from 1920x1080: 110 fps without 3D, 58 with it (version 0.1.6).
- Path tracing in 3D works with Ray Reconstruction only. FSR's frame generation doesn't work in 3D. Path tracing was tested for about 20 minutes on GE-Proton11-19 with NVIDIA's cluster structures off, up to 4K HDR.
- Once 3D is on, menus, the loading screen and prerendered videos are flat, the same in both halves.
- The mouse pointer in the menus belongs to the full-width picture: it isn't where the squeezed entry is. The keyboard or a controller is easier.
- Some effects may play too fast (not decided yet).
- Tested for about an hour in all, in a few places of the game. Combat hasn't been tested.
- `overlap.log` in the game's folder says why there is no 3D, if there isn't.
