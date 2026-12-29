# Aberrant: stereoscopic 3D for CONTROL Resonant

First test version (0.2.0), for the Steam version of the game (build 27132321; with any other build the mod stays off). It draws every frame once per eye and puts both side by side. Off until you turn it on.

## Before the first start

In the game's display settings:

- **DLSS on** as the upscaler, any quality. With FSR the picture is noisy in 3D.
- **Off:** path tracing, ray tracing, Ray Reconstruction, frame generation. With any of them on you get the normal flat picture over the whole screen, and `aberrant.log` says which one it was.
- **HDR** can stay on: in the lab it passed with 3D at 3840x2160 (a short run in a test setup, not on a real desktop). Turning it off isn't known to prevent the hang described next; start without it once if you want to be cautious.

Depth of field, motion blur, film grain, lens distortion and vignette can stay as you like them.

Then set **3D mode** to *Side by side* on the mod's Options page in Quiver. It works while the game runs.

**Telling Hyprland that the window is 3D.** The mod tells Quiver, and the mod's own message to Hyprland can't get out of Steam's container. Until Quiver passes it on for Steam games, tag the window yourself, once 3D is on:

```sh
hyprctl dispatch 'hl.dsp.window.tag({ tag = "+stereo-hsbs", window = "class:steam_app_3669870" })'
```

The same with `-stereo-hsbs` takes the tag off again. Do that when you turn 3D off, or the flat picture is treated as two halves.

## The first start: the game can hang the graphics card, with or without this mod

On at least one Linux desktop (Hyprland, NVIDIA) the game has hung the graphics card several times **without the mod** (`Xid 109` in the kernel log). The cause isn't known, and nothing is proven to prevent it. The mod wasn't tested against it: the hang never came up in the test setup. So, for the first start:

- Pick a moment when a reboot would be acceptable, and save your work elsewhere first.
- Pause a video wallpaper before you start. It was running during one of the hangs, and hours of play with it paused had none. That is a suspicion, not proof.
- X11 instead of Wayland is worth a try: no hang is on record there, but the game was only played that way for a short time. In Quiver, set the game's window system to *X11*. HDR isn't available that way on a normal desktop.

**3D on X11:** half side-by-side works; the mod's tests ran that way, inside gamescope. On a Hyprland desktop (XWayland) it hasn't been tried. With several monitors, choose the 3D display under *Play on* in Quiver, and check that the game runs at the display's full resolution: a rescaled picture spoils the two halves. *Full side-by-side* needs Wayland (`PROTON_ENABLE_WAYLAND=1`) and a Proton that allows larger swapchains; it is untested.

## Options

| Option | Default | |
|---|---|---|
| 3D mode | Off | Side by side = 3D |
| Output | Half side-by-side | Full is twice as wide, untested and not for X11; read at launch |
| Eye separation | 32.5 mm | Per eye. Less = flatter and easier on the eyes |
| Screen distance | 4 m | Nearer things come out of the screen, farther ones lie behind it |
| Close-up limit | 3 % | When a face or object comes closer than that, the whole picture gets less depth until it fits. 0 = no limit |
| Swap eyes | Off | If near and far look the wrong way round |

The Development page is for testing; leave it as it is.

## Known limits

- About half the frame rate of 2D. Measured in one corridor on an RTX 5090 at 3840x2160 (half side-by-side, DLSS Quality, no ray tracing): 113 frames per second in 2D, 57 in 3D.
- No 3D with ray tracing, path tracing, Ray Reconstruction or frame generation.
- Tried at 1920x1080, 1280x720 and, briefly, 3840x2160; not on an ultrawide screen.
- When a scene cuts to an extreme close-up, there can be too much depth for about a third of a second before the limit catches up.
- Some effects may play too fast.
- Conversations, videos in the world and long fights in 3D haven't been checked.
- Saves are the game's own; the mod doesn't touch them.

`aberrant.log` in the game's folder says why there is no 3D, if there isn't.
