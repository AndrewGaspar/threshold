# Shared by step3 and session: sourced, not run.
I=${INSTANCE:-aberrant} H=rayblaster
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd) W=$(cd "$here/../../.." && pwd)
export MAGICK_OCL_DEVICE=OFF  # pictures are worked on without any graphics card
export QUIVER_SOURCE=agent:aberrant QUIVER_LAB_OWNER=claude:aberrant
OUT=${OUT:-$W/build/lab/step3}; mkdir -p "$OUT"
MOD=${MOD:-$W/build/resonant/mod}  # the package to run: a frozen copy, or the last build
PROTON=${PROTON:-GE-Proton11-19-hypxr-r2}  # the person's for this game (Steam's setting, read 2026-12-29)
G=${GUARD_DIR:-.cache/aberrant-guard} R="Games/quiver-lab/instances/$I" INI='install:aberrant.ini:[stereo]'
run() { echo "+ $*" >&2; [[ -n ${DRY:-} ]] || "$@"; }
# The laptop's connection to rayblaster drops now and then, for minutes. A dropped connection is never an answer: wait for
# it to come back (PATIENCE seconds), then ask again. What must not happen twice (a key, a launch) isn't sent again: exit
# code 75, look first. The guard and the game are on rayblaster and don't need the laptop.
PATIENCE=${PATIENCE:-420}
SSH=(ssh -o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=5 -o ServerAliveCountMax=4 $H)
reach() {
  local t0=$SECONDS
  until "${SSH[@]}" true </dev/null 2>/dev/null; do
    ((SECONDS - t0 < PATIENCE)) || { echo "$(date +%T) no connection to $H for $PATIENCE s; its guard goes on without us" >&2; return 1; }
    sleep 3
  done
  ((SECONDS - t0 < 3)) || echo "$(date +%T) connected again after $((SECONDS - t0)) s" >&2
}
L() {
  echo "+ quiver --machine $H lab $*" >&2; [[ -z ${DRY:-} ]] || return 0
  local e out rc n once='' lost; e=$(mktemp)
  case "$1 ${3:-}" in key\ * | type\ * | mouse\ * | click\ * | launch\ * | bench\ * | create\ * | call\ stall | call\ travel) once=1 ;; esac
  for n in 1 2 3 4; do
    out=$(quiver --machine $H lab "$@" </dev/null 2>"$e"); rc=$?
    lost=; if ((rc)); then "${SSH[@]}" true </dev/null 2>/dev/null || lost=1; grep -qiE 'connection|not reachable|timed out' "$e" && lost=1; fi
    [[ -n $lost && $n != 4 ]] || break
    echo "$(date +%T) connection lost during lab $1" >&2
    reach || { rc=75; break; }
    [[ -z $once ]] || { rc=75; echo "lab $1 may or may not have happened, not sent again: look first" >&2; break; }
  done
  cat "$e" >&2; rm -f "$e"; [[ -z $out ]] || printf '%s\n' "$out"
  return $rc
}
S() {  # text only; a file on stdin is sent again too
  echo "+ ssh $H $*" >&2; [[ -z ${DRY:-} ]] || return 0
  local in=/dev/null out rc n; [[ -f /dev/stdin ]] && in=$(readlink /proc/self/fd/0)
  for n in 1 2 3 4; do
    out=$("${SSH[@]}" "$@" <"$in"); rc=$?
    ((rc == 255)) || break
    reach || break
  done
  [[ -z $out ]] || printf '%s\n' "$out"
  return $rc
}
person_plays() {  # also when nobody can say
  local j rc; j=$(DRY= L host --json 2>/dev/null) && python3 -I -c '
import json,sys
u=[g["program"] for g in json.load(sys.stdin)["host"].get("gpu_users",[]) if g["owner"]=="host" and g["program"].lower().endswith(".exe")]
print(" ".join(u)); sys.exit(0 if u else 3)' <<<"$j"; rc=$?
  ((rc != 3)) || return 1
  ((rc == 0)) || echo "can't tell whether the person plays: not going on"
}
# Main memory on rayblaster. A run of 31 minutes with path tracing took 7.7 GB at most (systemd's peak of the container, 2026-12-30), plus 1.5 GB.
# quiverd grows with time: its part is shown. It is never restarted from here.
memory_free_ok() {
  [[ -z ${DRY:-} ]] || return 0
  local a q; read -r a q < <(S "echo \$(free -m | awk '/^Mem/{print \$7}') \$(awk '/RssAnon/{print int(\$2 / 1024)}' /proc/\$(pgrep -x quiverd | head -1)/status)" 2>/dev/null)
  echo "memory on $H: ${a:-?} MiB available, wanted ${RAM:-9400}; quiverd ${q:-?} MiB"
  [[ ${a:-} =~ ^[0-9]+$ ]] && ((a >= ${RAM:-9400})) || { echo "too little memory, no launch: tell the coordinator"; return 1; }
}
# launch OUR game; if the connection drops meanwhile, rayblaster says whether it runs.
launch() {
  local rc; L launch $I "$@"; rc=$?; ((rc == 75)) || return $rc
  sleep 20; rc=$(L status $I --json 2>/dev/null | python3 -I -c 'import json,sys;print((json.load(sys.stdin)["state"].get("run") or {}).get("phase") or "exited")')
  [[ -n $rc && $rc != exited ]] && log | grep -q 'swapchain' && echo "the launch went through"
}
log() { S "cat \$(ls -td $R/lab/runs/r*/ | head -1)aberrant.log"; }
kernel() { S "journalctl -k --since @$1 --no-pager | grep -E 'NVRM|Xid' | head -5"; }
# All kernel lines there are, into a file of ours: the journal on rayblaster goes back a few hours only.
keep_kernel() {  # NAME
  local f k; f=$OUT/kernel-$(date +%m%d-%H%M%S)-$1.log
  S "journalctl -k --no-pager -o short-iso" >"$f" || { echo "the kernel's lines couldn't be read"; return 1; }
  [[ -z ${DRY:-} ]] || { rm -f "$f"; return 0; }
  k=$(grep -E 'NVRM|Xid' "$f" | tail -5)
  echo "${k:-no Xid or NVRM line since $(grep -m1 -oE '^[0-9]{4}-[^ ]+' "$f" || echo '?')}; kept: $f"
}
# The person's video wallpaper on rayblaster, paused while a game of ours runs (their wish). lab/wallpaper.py does it there, and gives it back there
# too when nobody comes: the guard after every take-down, a keeper of its own 4 minutes after END. After `rays3d clear`, before `up` or a launch:
#   trap 'wallpaper restore' EXIT; wallpaper pause '55 minutes' || exit 1; ...; trap - EXIT     END as for `date -d`
wallpaper() {  # pause [END]: exit code 0 only if it is paused for certain, or none runs; restore: any number of times, only what we paused
  local rc
  case ${1:-} in
  pause)
    S "mkdir -p $G && cat >$G/wallpaper.py" <"$here/wallpaper.py" && S "cd $G && e=\$(date -d '${2:-${END:-${MINUTES:-60} minutes}}' +%s) && python3 -I wallpaper.py hold @\$((e + 240))" ||
      { echo "the wallpaper isn't paused for certain: no launch"; return 1; } ;;
  restore)
    S "cd $G 2>/dev/null && [ -e wallpaper.py ] || exit 0; python3 -I wallpaper.py restore"; rc=$?
    S "cat $G/wallpaper.log 2>/dev/null; exit 0" >"$OUT/wallpaper.log"
    ((rc == 0)) || echo "LOOK: the wallpaper wasn't given back ($OUT/wallpaper.log); its keeper on $H tries again at its end time"
    return $rc ;;
  *) return 2 ;;
  esac
}
abort() { echo "ABORT $(date +%T): $*" | tee -a "$OUT/ABORT"; log >"$OUT/abort.log" 2>/dev/null; L down $I; exit 1; }
MINE='grep -qa guard /proc/$(cat pid 2>/dev/null || echo none)/cmdline 2>/dev/null'  # there, in $G: the guard runs
# The guard on rayblaster may have ended the run; without a guard nothing goes on.
ready() {
  [[ ! -f $OUT/ABORT ]] || { cat "$OUT/ABORT"; exit 1; }
  [[ -z ${DRY:-} ]] || return 0
  local x
  x=$(S "cd $G 2>/dev/null; cat ABORT 2>/dev/null || { $MINE && echo watched || echo 'no guard: watch first'; }" 2>/dev/null)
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
fresh() { DIR=$OUT/$1; rm -rf "${OUT:?}/$1"; mkdir -p "$DIR"; }
shots() {  # NAME COUNT SETTLE: NAME-00.png … as fast as the lab takes them, with their times, over one connection
  local n=$1 c=$2 settle=$3 t
  [[ -z ${DRY:-} ]] || { echo "+ $c shots $n" >&2; return 0; }
  local try rc
  for try in 1 2 3; do
  "${SSH[@]}" "set -e; d=\$(mktemp -d); trap 'rm -rf \"\$d\"' EXIT
    export PATH=\$HOME/.local/bin:\$HOME/.cargo/bin:\$PATH QUIVER_SOURCE=$QUIVER_SOURCE QUIVER_LAB_OWNER=$QUIVER_LAB_OWNER
    for i in \$(seq -w 0 $((c - 1))); do a=\$(date +%s.%N)
      quiver lab shot $I \"\$d/$n-\$i.png\" --settle $settle >/dev/null
      b=\$(date +%s.%N); echo \"$n-\$i.png \$(echo \"\$a \$b\" | awk '{printf \"%.3f\", (\$1+\$2)/2 % 100000}')\" >>\"\$d/$n.times\"; done
    [ \"${SMALL:-}\" ] && for f in \"\$d\"/*.png; do magick \"\$f\" -quality 95 \"jpg:\$f\"; done  # 5 MB each otherwise
    tar -C \"\$d\" -c ." </dev/null | tar -x -C "$DIR" 2>/dev/null; rc=("${PIPESTATUS[@]}")
  ((rc[0] == 255)) || break; reach || return 1  # dropped: the whole series again
  done
  ((rc[0] == 0 && rc[1] == 0)) || return 1
  cat "$DIR/$n.times" >>"$DIR/times.txt"
}
