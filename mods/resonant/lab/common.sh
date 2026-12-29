# Shared by step3 and session: sourced, not run.
I=${INSTANCE:-aberrant} H=rayblaster
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd) W=$(cd "$here/../../.." && pwd)
export QUIVER_SOURCE=agent:aberrant QUIVER_LAB_OWNER=claude:aberrant
OUT=${OUT:-$W/build/lab/step3}; mkdir -p "$OUT"
MOD=${MOD:-$W/build/resonant/mod}  # the package to run: a frozen copy, or the last build
R="Games/quiver-lab/instances/$I" INI='install:aberrant.ini:[stereo]'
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
ready() { [[ ! -f $OUT/ABORT ]] || { cat "$OUT/ABORT"; exit 1; }; }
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
