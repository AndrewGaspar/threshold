# Aberrant: stereoscopic 3D for CONTROL Resonant

First test version (0.2.0), for the Steam version of the game (build 27132321; with any other build the mod stays off). It draws every frame once per eye and puts both side by side. Off until you turn it on.

## Before the first start

In the game's display settings:

- **DLSS on** as the upscaler, any quality. With FSR the picture is noisy in 3D.
- **Off:** path tracing, ray tracing, Ray Reconstruction, frame generation. With any of them on you get the normal flat picture, and `aberrant.log` says which one it was.
- **HDR off** for now: HDR in 3D hasn't been tried in the game.

Depth of field, motion blur, film grain, lens distortion and vignette can stay as you like them.

Then set **3D mode** to *Side by side* on the mod's Options page in Quiver. It works while the game runs. Your display has to be in half side-by-side mode; if Hyprland runs the display, the mod tells it.

## Options

| Option | Default | |
|---|---|---|
| 3D mode | Off | Side by side = 3D |
| Output | Half side-by-side | Full is twice as wide and untested; read at launch |
| Eye separation | 32.5 mm | Per eye. Less = flatter and easier on the eyes |
| Screen distance | 4 m | Nearer things come out of the screen, farther ones lie behind it |
| Close-up limit | 3 % | When a face or object comes closer than that, the whole picture gets less depth until it fits. 0 = no limit |
| Swap eyes | Off | If near and far look the wrong way round |

The Development page is for testing; leave it as it is.

## Known limits

- About twice the work for the graphics card. How many frames per second that costs hasn't been measured.
- No 3D with ray tracing, path tracing, Ray Reconstruction or frame generation.
- Tried at 1920x1080 and 1280x720 only, not on an ultrawide screen.
- When a scene cuts to an extreme close-up, there can be too much depth for about a third of a second before the limit catches up.
- Some effects may play too fast.
- Conversations, videos in the world and long fights in 3D haven't been checked.
- Saves are the game's own; the mod doesn't touch them.

`aberrant.log` in the game's folder says why there is no 3D, if there isn't.
