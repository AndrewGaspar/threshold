"""On rayblaster: gives the lab instance the person's renderer.ini, but for what 3D and the lab need. Theirs is only read.
  settings.py INSTANCE [WIDTHxHEIGHT [hdr] [rays] [half] [nograin] [fg] [asis]]
default 1920x1080, SDR; hdr: HDR as they have it; rays: ray tracing, path tracing and Ray Reconstruction too (3D stays off then, but
for the option ray_tracing); half: DLSS renders at half the size (Performance), not at two thirds; nograin: without film grain;
fg: DLSS frame generation in dynamic mode from the first picture, as after choosing it in the game's menu (needs stereo.frame_gen);
asis: the settings of their 3D profile in Quiver (its own copy, not Steam's), with their render size, V-Sync and target rate"""
import glob, json, os, sys

os.chdir(os.path.expanduser("~"))
at = "drive_c/users/steamuser/AppData/Local/Remedy/CONTROLResonant/renderer.ini"
lab = f"Games/quiver-lab/instances/{sys.argv[1]}/prefix/{at}"
profile = f".local/share/quiver/mods/steam-3669870/profiles/pxpkgc8/prefix/{at}"
theirs = json.load(open(profile if "asis" in sys.argv else f".local/share/Steam/steamapps/compatdata/3669870/pfx/{at}"))
new = dict(theirs)
# 3D doesn't work with these.
for k in theirs:
    if k == "m_eFSRFGMode" or k == "m_eDLSSFGMode" and "fg" not in sys.argv or "rays" not in sys.argv and (k.startswith(("m_eRT", "m_ePT")) or k == "m_DLSSRR"):
        new[k] = type(theirs[k])(0)
# The lab's display. DLSS renders at two thirds, as theirs does, or at half.
w, h = map(int, (sys.argv[2] if len(sys.argv) > 2 else "1920x1080").split("x"))
part = 1 / 2 if "half" in sys.argv else 2 / 3
if "fg" in sys.argv:
    new["m_eDLSSFGMode"] = 6
if "nograin" in sys.argv:
    new["m_bFilmGrain"] = False
new.update(m_iOutputResolutionX=w, m_iOutputResolutionY=h, m_iRenderResolutionX=int(w * part), m_iRenderResolutionY=int(h * part),
           m_iLastWindowSizeX=1280, m_iLastWindowSizeY=720, m_eVSync=0)
if "asis" in sys.argv:
    new.update({k: theirs[k] for k in ("m_iRenderResolutionX", "m_iRenderResolutionY", "m_eVSync")})
if "hdr" not in sys.argv[3:]:
    new["m_eHdrQuality"] = 0
elif not theirs.get("m_eHdrQuality"):
    sys.exit("the person has HDR off")
os.makedirs(os.path.dirname(lab), exist_ok=True)  # a new instance: the game has never run there
with open(lab + ".new", "w", newline="") as f:
    json.dump(new, f, indent="\t")
old = json.load(open(lab)) if os.path.exists(lab) else {}
os.replace(lab + ".new", lab)
print("changed in the lab:", {k: (old.get(k), v) for k, v in new.items() if old.get(k) != v} or "nothing")
print("unlike the person's:", {k: (theirs.get(k), v) for k, v in new.items() if theirs.get(k) != v})
print("the picture:", {k: new.get(k) for k in ("m_bDepthOfField", "m_eMotionBlur", "m_bFilmGrain", "m_bLensDistortion", "m_bVignette", "m_eHighQualityPost")})
