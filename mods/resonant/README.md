# Aberrant: stereoscopic 3D for CONTROL Resonant

Test version 0.4.2, for the Steam version of the game (build 27132321; with any other build the mod stays off). It draws every frame once per eye and puts both side by side. Off until you turn it on.

## Before the first start

In the game's display settings:

| Setting | For 3D |
|---|---|
| Resolution | the 3D display's own, such as 3840x2160: a rescaled picture spoils the two halves. Ultrawide sizes haven't been tried |
| Upscaler | **DLSS**, any quality. With FSR the picture is noisy in 3D |
| Frame generation | off, or the game's own **DLSS** Frame Generation, a fixed factor or dynamic (see *Frame generation in 3D*). **FSR's doesn't work** in 3D |
| Ray tracing, path tracing | off, or as you like with the mod's option *Ray tracing in both eyes* (next section) |
| Ray Reconstruction | off without ray tracing, **on** with it |
| HDR | can stay on: it passed in the lab at 3840x2160, not yet on a real desktop. Turning it off isn't known to prevent the hang described below; start without it once if you want to be cautious |

If one of them stands in the way, you get the normal flat picture over the whole screen, and `aberrant.log` says which one and what to change.

Depth of field, motion blur, film grain, lens distortion and vignette can stay as you like them.

Then set **3D mode** to *Side by side* on the mod's Options page in Quiver. It works while the game runs.

**Telling Hyprland that the window is 3D.** The mod tells Quiver, and the mod's own message to Hyprland can't get out of Steam's container. Until Quiver passes it on for Steam games, tag the window yourself, once 3D is on:

```sh
hyprctl dispatch 'hl.dsp.window.tag({ tag = "+stereo-hsbs", window = "class:steam_app_3669870" })'
```

The same with `-stereo-hsbs` takes the tag off again. Do that when you turn 3D off, or the flat picture is treated as two halves.

## Path tracing in 3D

Only tried on one RTX 5090 so far. Save your work elsewhere before the first time: it asks a lot more of the graphics card than 3D alone.

1. On the mod's Options page turn on **Ray tracing in both eyes** and **Half width per eye**.
2. In the game: path tracing on, Ray Reconstruction on, DLSS on **Performance**. Leave frame generation off until this works.
3. Turn on 3D once you are in the game and the flat picture looks right.

Measured in one corridor at 3840x2160 with HDR and half width per eye, in frames per second: DLSS Ultra Performance 84, **Performance 65**, Quality 50. Other places will differ. Ray tracing without path tracing was no faster there (50 to 63 with everything on and Ray Reconstruction).

Without Ray Reconstruction the game may clean up ray tracing with a method (NRD) that 3D can't use; `aberrant.log` says so then.

## Frame generation in 3D

New in 0.4.0. The mod has no frame generation of its own: it makes the game's **DLSS Frame Generation** work for two eyes. Each eye gets generated pictures made from its own pictures, and both always get the same number.

1. Get 3D running without it first.
2. Turn on DLSS Frame Generation in the game's display settings: a fixed factor (2x and up) or dynamic. Dynamic picks the factor itself, aiming at your display's refresh rate or at the target set in the game. That is all: the mod's option *Frame generation in 3D* is on already.

**What you see when you change it** (in the tests the setting was changed through the game's own function, not yet by hand in its menu):

- 3D stays on. Turning frame generation on or off rebuilds the game's output, so the picture can stand still for a moment: the first time after a start for about a second, later times under a third of a second. Going from one factor to another doesn't do that.
- The menus are one picture for both eyes, and nothing is generated for them. Frame generation goes on when you are back in the game.

**These give you the flat picture instead of 3D**, and `aberrant.log` says why:

- FSR's frame generation.
- Another upscaler than DLSS, together with frame generation.
- The option *Frame generation in 3D* turned off, while frame generation is on in the game.
- Frame generation that NVIDIA's Streamline refuses for two eyes. That hasn't happened; switching 3D off and on tries again.

With *Full side-by-side* it is the other way round: 3D stays, and the mod keeps the game's frame generation off, whatever the menu says.

Measured in one place on an RTX 5090, at 3840x2160 with HDR, path tracing, Ray Reconstruction and DLSS Performance, on a 240 Hz output. The first number is frames drawn per second (both eyes), the second is frames shown:

| | Off | 2x | Dynamic |
|---|---|---|---|
| Full width per eye | 41 / 41 | 36 / 72 | 30 / 182 |
| Half width per eye | 65 / 65 | 54 / 109 | 45 / 225 |

The game answers your input at about the first number, not the second, and that one goes **down** with frame generation. How much delay it adds wasn't measured. So use *Half width per eye* with it, and if dynamic feels slow, try 2x.

**Starting the game with it already on** works: in the test, with dynamic, the logo screens were flat for about 16 seconds, then 3D came on by itself and stayed on in the world. `aberrant.log` says meanwhile that the game is still starting frame generation. There is nothing to do.

Not checked yet: choosing it by hand in the game's menu while in 3D, whether the game remembers it for the next start, and fights, cutscenes and fast movement with path tracing. If a start goes wrong, turn it off in the game, or set 3D mode to *Off* in Quiver, and start again.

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
| Ray tracing in both eyes | Off | Off: no 3D while ray tracing, path tracing or Ray Reconstruction is on in the game. It doesn't change the game's settings |
| Frame generation in 3D | On | Lets the game's DLSS Frame Generation work in 3D; it doesn't turn it on. Off: no 3D while frame generation is on in the game |
| Half width per eye | Off | Each eye is drawn at the width the display shows of it: about 1.4 times the frame rate in one test, a little less fine. Nothing changes with full side-by-side |
| Output | Half side-by-side | Full is twice as wide, untested and not for X11; read at launch |
| Eye separation | 32.5 mm | Per eye. Less = flatter and easier on the eyes |
| Screen distance | 4 m | Nearer things come out of the screen, farther ones lie behind it |
| Close-up limit | 3 % | When a face or object comes closer than that, the whole picture gets less depth until it fits. 0 = no limit |
| Markers at their place | On | Waypoints, interaction and jump markers, enemies' health bars and the like sit at the depth of what they mark. The rest of the HUD stays on the screen |
| Reticle at its target | On | It sits at the depth of what it points at, never nearer than 2 m. Aiming doesn't change |
| Markers behind something | In front | What a marker does while its place is hidden: come forward in front of what hides it, fade at its own depth, or both |
| Fade of hidden markers | 60 % | For the two faded choices |
| Pictures within pictures | One for each eye, and an endless hallway | For effects that draw their own last picture into the next one: the endless hallway, travel doors, trails, the Hiss. The hallway was checked in the game, the others not yet. If one of them looks wrong in 3D, try *As in the game* |
| Swap eyes | Off | If near and far look the wrong way round |

The Development page is for testing; leave it as it is.

## Known limits

- About half the frame rate of 2D. Measured in one corridor on an RTX 5090 at 3840x2160 (half side-by-side, DLSS Quality, no ray tracing): 113 frames per second in 2D, 57 in 3D. *Half width per eye* wins a good part of that back.
- Frame generation in 3D: DLSS's only, not with full side-by-side, and only tried on one RTX 5090.
- Tried at 1920x1080, 1280x720 and, briefly, 3840x2160; not on an ultrawide screen.
- When a scene cuts to an extreme close-up, there can be too much depth for about a third of a second before the limit catches up.
- Some effects may play too fast.
- Markers held at the edge of the screen, because their place is out of view, stay at the screen's depth.
- Markers at their place, the reticle at its target, and the fix for a second, wider copy of an effect with *Half width per eye* are new in 0.3.1.
- New in 0.3.2: the icon beside a prompt sits with its words, the endless hallway has depth, and small black specks on figures in the left eye are gone (checked in one place).
- New in 0.4.2: a title in a menu no longer stands in front of the screen because a place in the world happens to lie behind it. Nor do pieces of the round map and of the ability tiles (these two not seen in the game yet).
- Known in 0.4.2: in cutscenes and conversations, health bars of enemies farther than about 20 m stay at the depth of the screen.
- New in 0.4.2: with *Frame generation in 3D*, the depth that markers and the close-up limit go by is no longer read from a picture that is still being drawn. That could also have crashed the game, though no crash is known.
- New in 0.4.1: the key shown beside a prompt no longer stands at the screen's depth for a moment after the camera stops (not seen in the game yet), and *Frame generation in 3D* can be switched while playing.
- New in 0.4.0: DLSS Frame Generation in 3D.
- Conversations, videos in the world and long fights in 3D haven't been checked, least of all with path tracing.
- Saves are the game's own; the mod doesn't touch them.

`aberrant.log` in the game's folder says why there is no 3D, if there isn't.
