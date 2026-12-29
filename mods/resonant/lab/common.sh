# Shared by step3 and session: sourced, not run.
I=${INSTANCE:-aberrant} H=rayblaster
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd) W=$(cd "$here/../../.." && pwd)
export QUIVER_SOURCE=agent:aberrant QUIVER_LAB_OWNER=claude:aberrant
OUT=${OUT:-$W/build/lab/step3}; mkdir -p "$OUT"
MOD=${MOD:-$W/build/resonant/mod}  # the package to run: a frozen copy, or the last build
PROTON=${PROTON:-GE-Proton11-19-hypxr-r2}  # the person's for this game (Steam's setting, read 2026-12-29)
G=.cache/aberrant-guard R="Games/quiver-lab/instances/$I" INI='install:aberrant.ini:[stereo]'
run() { echo "+ $*" >&2; [[ -n ${DRY:-} ]] || "$@"; }
L() { run quiver --machine $H lab "$@"; }
S() { run ssh -o BatchMode=yes -o ConnectTimeout=5 $H "$@"; }
person_plays() { quiver --machine $H lab host --json | python3 -I -c '
import json,sys
u=[g["program"] for g in json.load(sys.stdin)["host"].get("gpu_users",[]) if g["owner"]=="host" and g["program"].lower().endswith(".exe")]
print(" ".join(u)); sys.exit(0 if u else 1)'; }
log() { S "cat \$(ls -td $R/lab/runs/r*/ | head -1)aberrant.log"; }
kernel() { ssh -o BatchMode=yes -o ConnectTimeout=5 $H "journalctl -k --since @$1 --no-pager | grep -E 'NVRM|Xid' | head -5"; }
abort() { echo "ABORT $(date +%T): $*" | tee -a "$OUT/ABORT"; log >"$OUT/abort.log" 2>/dev/null; L down $I; exit 1; }
MINE='grep -qa guard /proc/$(cat pid 2>/dev/null || echo none)/cmdline 2>/dev/null'  # there, in $G: the guard runs
# The guard on rayblaster may have ended the run; without a guard nothing goes on.
ready() {
  [[ ! -f $OUT/ABORT ]] || { cat "$OUT/ABORT"; exit 1; }
  [[ -z ${DRY:-} ]] || return 0
  local i x
  for i in 1 2 3 4 5; do  # the Wi-Fi drops now and then
    x=$(ssh -o BatchMode=yes -o ConnectTimeout=5 $H "cd $G 2>/dev/null; cat ABORT 2>/dev/null || { $MINE && echo watched || echo 'no guard: watch first'; }") && break
    sleep 5
  done
  [[ $x == watched ]] || { echo "${x:-no connection}"; exit 1; }
}
# How the running game's threads wait, from its open files. A normal session has ntsync; fsync froze Alan Wake 2 on
# GE-Proton11-12, so anything else ends the launch.
sync_ok() {
  local got
  [[ -z ${DRY:-} ]] || return 0
  got=$(S 'for p in $(pgrep -f "[C]ONTROLResonant.exe"); do ls -l /proc/$p/fd 2>/dev/null; done' 2>/dev/null | grep -oE '/dev/ntsync|fsync' | sort -u | tr '\n' ' ')
  echo "waits: ${got:-unknown}"
  [[ $got == '/dev/ntsync ' ]]
}
stalls() { log 2>/dev/null | grep -c 'stall: no present'; }
expected_stalls() { cat "$OUT/stalls" 2>/dev/null || echo 0; }

# Difference of two pictures or crops, 0 to 1.
diff_of() { magick "$1" "$2" -metric RMSE -compare -format '%[distortion]' info: 2>/dev/null; }

# Set config values and wait for the mod to read them. The lab waits for a reload, which doesn't come when
# nothing changed: then the value asked for is there already.
conf() {
  local a=() kv
  for kv in "$@"; do a+=("install:aberrant.ini:$kv"); done
  L set $I "${a[@]}" --wait >/dev/null 2>&1 && return
  [[ -z ${DRY:-} ]] || return 0
  for kv in "$@"; do
    S "tr -d ' ' < $R/install/aberrant.ini | grep -qx '${kv#*]}'" 2>/dev/null ||
      { echo "config $kv not read" >&2; return 1; }
  done
}
