"""On rayblaster: gives the lab instance the person's renderer.ini, but for what 3D and the lab need. Theirs is only read."""
import glob, json, os, sys

os.chdir(os.path.expanduser("~"))
at = "drive_c/users/steamuser/AppData/Local/Remedy/CONTROLResonant/renderer.ini"
lab = f"Games/quiver-lab/instances/{sys.argv[1]}/prefix/{at}"
theirs = json.load(open(f".local/share/Steam/steamapps/compatdata/3669870/pfx/{at}"))
new = dict(theirs)
# 3D doesn't work with these.
for k in theirs:
    if k.startswith(("m_eRT", "m_ePT")) or k in ("m_DLSSRR", "m_eFSRFGMode", "m_eDLSSFGMode"):
        new[k] = type(theirs[k])(0)
# The lab's display.
new.update(m_iOutputResolutionX=1920, m_iOutputResolutionY=1080, m_iRenderResolutionX=1280, m_iRenderResolutionY=720,
           m_iLastWindowSizeX=1280, m_iLastWindowSizeY=720, m_eVSync=0, m_eHdrQuality=0, m_eDLSSFGMode=0)
with open(lab + ".new", "w", newline="") as f:
    json.dump(new, f, indent="\t")
old = json.load(open(lab)) if os.path.exists(lab) else {}
os.replace(lab + ".new", lab)
print("changed in the lab:", {k: (old.get(k), v) for k, v in new.items() if old.get(k) != v} or "nothing")
print("unlike the person's:", {k: (theirs.get(k), v) for k, v in new.items() if theirs.get(k) != v})
print("the picture:", {k: new.get(k) for k in ("m_bDepthOfField", "m_eMotionBlur", "m_bFilmGrain", "m_bLensDistortion", "m_bVignette", "m_eHighQualityPost")})
