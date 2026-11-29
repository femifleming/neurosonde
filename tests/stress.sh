#!/bin/bash
# Tafel stress test on the tablet. Each phase takes the shared device lock and releases it afterwards, so the
# other builders can get the tablet in between.
#   tests/stress.sh [apk] [minutes for phase c, default 10] [phases, default abcdef]   (SWITCH_PAUSE=1.5 s between launches in b)
# phases: a touch storm on every screen · b rapid screen switching · c everything on + a Tap source for N minutes
#         (cpu, underruns, overload guard, native heap growth, UI response) · d every factory preset of every app
#         while sounding · e record 30 s of the master and check the wav · f kill/restart 5x, session restores
# Output: tests/out/stress-<time>/ (results.txt table, logcat per phase, meminfo, screenshots). Exit 1 if any FAIL.
set -u
cd "$(dirname "$0")/.."
APK="${1:-build/tafel.apk}"
MIN="${2:-10}"
PHASES="${3:-abcdef}"
PKG=com.femi.tafel
STAMP=$(date +%Y%m%d-%H%M%S)
OUT="tests/out/stress-$STAMP"
mkdir -p "$OUT"
RES="$OUT/results.txt"
: > "$RES"
LOCK=/tmp/tafel-device${ANDROID_SERIAL:+-$ANDROID_SERIAL}.lock
RADIO="http://ice1.somafm.com/groovesalad-128-mp3"

SCREENS_CORE="HomeActivity TapActivity SystemActivity MasterActivity SetupActivity RecordingsActivity BrowserActivity"
SCREENS_APPS="apps.PartialsActivity apps.GrainfieldActivity apps.TantriActivity apps.OneiroActivity apps.SonduActivity apps.ConvoActivity apps.OpenprocActivity apps.CassetterActivity apps.NeuroActivity apps.ObliqActivity apps.SeaflakeActivity apps.BalloonActivity apps.KitActivity"

log() { echo "[$(date +%H:%M:%S)] $*" | tee -a "$OUT/run.log"; }
result() { printf "%-34s %-5s %s\n" "$1" "$2" "$3" >> "$RES"; log "RESULT $1 $2 $3"; }

# take the device lock (main's rule: wait as long as it takes, take over only a lock older than 20 min, never
# remove someone else's), then (re)install this build: other builders install theirs while we wait.
# EVERY adb action in this script happens between lock and unlock.
lock() {
    until mkdir "$LOCK" 2>/dev/null; do
        if [ -n "$(find "$LOCK" -maxdepth 0 -mmin +20 2>/dev/null)" ]; then rmdir "$LOCK" 2>/dev/null; fi
        sleep 1
    done
    trap 'rmdir "$LOCK" 2>/dev/null' EXIT
    local r; r=$(adb install -r "$APK" 2>&1 | tail -1 | tr -d '\r')
    [ "$r" = "Success" ] || log "install: $r"
}
keepalive() { touch "$LOCK" 2>/dev/null; }   # long phases: keep our lock from looking stale
unlock() { rmdir "$LOCK" 2>/dev/null; trap - EXIT; }

sh() { adb shell "$@" < /dev/null; }
alive() { [ -n "$(sh ps | tr -d '\r' | awk -v p=$PKG '$NF == p' | head -1)" ]; }   # KitKat has no pidof
crashlog() { adb logcat -d | grep -E "FATAL EXCEPTION|Fatal signal|ANR in $PKG|Process: $PKG|$PKG.*has died|libc.*Abort|SIGSEGV" | grep -v "tafelstat"; }
start() { sh am start -n "$PKG/$PKG.$1" "${@:2}" 2>&1 | tr -d '\r'; }
focus() { sh dumpsys window windows | grep -E "mCurrentFocus" | head -1 | tr -d '\r'; }
wake() { sh input keyevent 224 >/dev/null 2>&1; sh settings put global stay_on_while_plugged_in 7 >/dev/null 2>&1; }

# screens that exist in this build (am start says "does not exist" otherwise)
exists_screen() { ! start "$1" | grep -q "does not exist"; }

# a touch storm with the platform's monkey ("input" starts a JVM per tap on KitKat, ~1 s each): taps, drags and
# pinches anywhere on the screen, kept inside our package; monkey itself reports crashes and ANRs
storm() {
    sh monkey -p $PKG -s "$1" --throttle 12 --pct-touch 55 --pct-motion 35 --pct-pinchzoom 10 --pct-trackball 0 \
        --pct-nav 0 --pct-majornav 0 --pct-syskeys 0 --pct-appswitch 0 --pct-anyevent 0 --pct-flip 0 -v 400 2>&1 | tr -d '\r'
}

install() {
    lock
    wake
    log "install $APK: $(adb install -r "$APK" 2>&1 | tail -1)"
    unlock
}

# ------------------------------------------------------------------------------------------------ a
phase_a() {
    lock; wake
    local A_START; A_START=$(sh date +%Y%m%d-%H%M%S | tr -d '\r')
    adb logcat -c
    local fails=0 tested=0 skipped=""
    local chunk=0
    for s in $SCREENS_CORE $SCREENS_APPS; do
        # hand the tablet to the others every 5 screens (keeps each hold to a few minutes)
        chunk=$((chunk + 1))
        if [ $((chunk % 5)) -eq 0 ]; then unlock; sleep 3; lock; wake; fi
        if ! exists_screen "$s"; then skipped="$skipped ${s#apps.}"; continue; fi
        sleep 2
        adb logcat -c
        local mout; mout=$(storm $((RANDOM + 1)))
        echo "== $s" >> "$OUT/a-monkey.txt"; echo "$mout" | tail -4 >> "$OUT/a-monkey.txt"
        sleep 2
        sh input keyevent 4; sh input keyevent 4
        sleep 1
        local c; c=$(crashlog; echo "$mout" | grep -E "// CRASH|NOT RESPONDING|Monkey aborted")
        tested=$((tested + 1))
        if [ -n "$c" ] || ! alive; then
            fails=$((fails + 1))
            echo "== $s" >> "$OUT/a-crashes.txt"; echo "$c" >> "$OUT/a-crashes.txt"
            adb logcat -d > "$OUT/a-logcat-${s#apps.}.txt"
            result "a storm ${s#apps.}" FAIL "$(echo "$c" | head -1 | cut -c1-90)"
            start HomeActivity >/dev/null; sleep 3
        else
            result "a storm ${s#apps.}" PASS "$(echo "$mout" | grep -o 'Events injected: [0-9]*' | head -1) (taps, drags, pinches)"
        fi
    done
    log "phase a: $tested screens, skipped (not in build):$skipped"
    # the storm can hit "● rec": stop it and remove what it recorded during this phase
    start HomeActivity --es rec stop >/dev/null; sleep 1
    for f in $(sh ls /sdcard/Tafel/Recordings/ | tr -d '\r' | grep "^tafel-.*\.wav$"); do
        [[ "$f" > "tafel-$A_START" ]] && sh rm "/sdcard/Tafel/Recordings/$f"
    done
    start HomeActivity --ez alloff true >/dev/null; sleep 1
    # the storm also moves master controls (volume, glue, the overload guard on the system page): reset them
    start HomeActivity --ez resetmaster true >/dev/null; sleep 1
    unlock
}

# ------------------------------------------------------------------------------------------------ b
phase_b() {
    lock; wake
    adb logcat -c
    local list="" n=0
    for s in $SCREENS_CORE $SCREENS_APPS; do exists_screen "$s" && list="$list $s"; done
    sleep 2
    local arr=($list) t0; t0=$(date +%s)
    for i in $(seq 1 150); do
        s=${arr[$((RANDOM % ${#arr[@]}))]}
        sh am start -n "$PKG/$PKG.$s" >/dev/null 2>&1
        n=$((n + 1))
        # the Fire's WindowManager watchdog fired on back-to-back launches: give each one time to settle
        sleep "${SWITCH_PAUSE:-1.5}"
        [ $((i % 20)) -eq 0 ] && keepalive
        if [ $((i % 30)) -eq 0 ] && ! alive; then break; fi
    done
    sleep 3
    local secs=$(( $(date +%s) - t0 ))
    local c; c=$(crashlog)
    adb logcat -d > "$OUT/b-logcat.txt"
    local f; f=$(focus)
    if [ -z "$c" ] && alive && echo "$f" | grep -q "$PKG"; then result "b rapid switching" PASS "$n launches in ${secs}s, focus ok"
    else result "b rapid switching" FAIL "$(echo "$c" | head -1 | cut -c1-80) focus=$(echo "$f" | cut -c1-60)"; fi
    unlock
}

# ------------------------------------------------------------------------------------------------ c
heap_kb() { sh dumpsys meminfo $PKG | tr -d '\r' | awk '/Native Heap/ && NF >= 7 { print $(NF-2); exit }'; }   # native heap alloc (kB)
pss_kb() { sh dumpsys meminfo $PKG | tr -d '\r' | awk '/TOTAL/ { print $2; exit }'; }

phase_c() {
    lock; wake
    adb logcat -c
    start HomeActivity --ez resetmaster true >/dev/null; sleep 1
    start HomeActivity --ez allon true --ez chord true >/dev/null
    sleep 2
    start TapActivity --es play "$RADIO" >/dev/null
    sleep 8
    start HomeActivity >/dev/null
    sleep 5
    local heap0 pss0; heap0=$(heap_kb); pss0=$(pss_kb)
    log "phase c start: native heap ${heap0} kB, pss ${pss0} kB, $MIN min"
    echo "min heap_kb pss_kb" > "$OUT/c-mem.txt"
    local uiFail=0 uiChecks=0 apps="" end=$(( $(date +%s) + MIN * 60 )) m=0
    for s in $SCREENS_APPS; do exists_screen "$s" >/dev/null 2>&1 && apps="$apps $s"; done
    start HomeActivity >/dev/null
    local arr=($apps)
    while [ "$(date +%s)" -lt "$end" ]; do
        sleep 30; keepalive
        m=$((m + 1))
        echo "$m $(heap_kb) $(pss_kb)" >> "$OUT/c-mem.txt"
        # every minute: does the UI answer? open an app screen, check the focus moved, come back
        if [ $((m % 2)) -eq 0 ]; then
            local s=${arr[$(( (m / 2) % ${#arr[@]} ))]}
            uiChecks=$((uiChecks + 1))
            start "$s" >/dev/null
            sleep 3
            local f; f=$(focus)
            sh screencap -p /sdcard/st.png; adb pull /sdcard/st.png "$OUT/c-shot-$m.png" >/dev/null 2>&1
            sh input tap 640 400
            sleep 1
            if ! echo "$f" | grep -q "${s#apps.}"; then uiFail=$((uiFail + 1)); log "ui check: wanted ${s#apps.}, focus $f"; fi
            # re-hold the chord (a screen change does not stop notes, but plucked ones die away)
            start HomeActivity --ez chord true >/dev/null
            sleep 2
        fi
        if ! alive; then break; fi
    done
    adb logcat -d > "$OUT/c-logcat.txt"
    grep "tafelstat" "$OUT/c-logcat.txt" > "$OUT/c-stats.txt"
    local heap1; heap1=$(heap_kb)
    local c; c=$(grep -E "FATAL EXCEPTION|Fatal signal|ANR in $PKG|$PKG.*has died" "$OUT/c-logcat.txt" | head -3)
    # cpu / underruns / guard from the stat lines
    local summary
    summary=$(awk '
        /tafelstat/ {
            for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
            n++; cpu += v["cpu"]; if (v["cpu"] > cmax) cmax = v["cpu"]; if (v["cpupeak"] > pmax) pmax = v["cpupeak"]
            if (n == 1) u0 = v["underruns"]; u1 = v["underruns"]; if (v["quality"] < qmin || n == 1) qmin = v["quality"]
            g = v["guardseq"]; if (v["on"] > onmax) onmax = v["on"]; if (v["tap"] > tapmax) tapmax = v["tap"]
            if (v["guardon"] == "0") goff++
        }
        END { if (n == 0) { print "n=0"; exit } printf "n=%d cpuavg=%.2f cpumax=%.2f cpupeak=%.2f underruns=%d qualitymin=%.2f guardactions=%d guardoff=%d appson=%d tappeak=%.3f", n, cpu / n, cmax, pmax, u1 - u0, qmin, g, goff, onmax, tapmax }' "$OUT/c-stats.txt")
    log "phase c: $summary heap ${heap0}->${heap1} kB ui-fail $uiFail/$uiChecks"
    local grow=$(( ${heap1:-0} - ${heap0:-0} ))
    if [ -z "$c" ] && alive; then result "c all-on ${MIN}min: crash/anr" PASS "$summary"; else result "c all-on ${MIN}min: crash/anr" FAIL "$(echo "$c" | head -1 | cut -c1-80)"; fi
    local under; under=$(echo "$summary" | sed -n 's/.*underruns=\([0-9-]*\).*/\1/p')
    # underruns: the Tap stream's own dropouts on WiFi are counted too; allow a few per minute
    if [ "${under:-999}" -le $((MIN * 6)) ]; then result "c all-on: tap underruns" PASS "${under} in ${MIN} min"; else result "c all-on: tap underruns" FAIL "${under} in ${MIN} min"; fi
    if [ "$grow" -le 6144 ]; then result "c all-on: native heap growth" PASS "${heap0} -> ${heap1} kB (+${grow})"; else result "c all-on: native heap growth" FAIL "${heap0} -> ${heap1} kB (+${grow})"; fi
    if [ "$uiFail" -eq 0 ] && [ "$uiChecks" -gt 0 ]; then result "c all-on: ui responds" PASS "$uiChecks/$uiChecks screen changes answered"; else result "c all-on: ui responds" FAIL "$uiFail of $uiChecks missed"; fi
    local goff; goff=$(echo "$summary" | sed -n 's/.*guardoff=\([0-9]*\).*/\1/p')
    if [ "${goff:-1}" = "0" ]; then result "c all-on: overload guard on" PASS "on in every stat line"; else result "c all-on: overload guard on" FAIL "off in ${goff:-?} stat lines"; fi
    local tp; tp=$(echo "$summary" | sed -n 's/.*tappeak=\([0-9.]*\).*/\1/p')
    if awk "BEGIN { exit !(${tp:-0} > 0.001) }"; then result "c all-on: radio in the tap" PASS "tap peak $tp"; else result "c all-on: radio in the tap" FAIL "no tap signal (wifi?)"; fi
    start HomeActivity --ez alloff true >/dev/null
    sleep 2
    unlock
}

# ------------------------------------------------------------------------------------------------ d
phase_d() {
    lock; wake
    adb logcat -c
    start HomeActivity --ez alloff true >/dev/null
    sleep 2
    local mods="1 2 3 4 5 6 7 8 9 10 11 12 13 14"
    for m in $mods; do
        if [ $((m % 4)) -eq 0 ]; then unlock; sleep 3; lock; wake; fi
        adb logcat -c
        start HomeActivity --ei presetcycle "$m" >/dev/null
        local done_line="" waited=0
        while [ $waited -lt 120 ]; do
            sleep 3; waited=$((waited + 3)); keepalive
            done_line=$(adb logcat -d -s tafeltest:I | grep "presetcycle done mod=$m " | tail -1)
            [ -n "$done_line" ] && break
            alive || break
        done
        adb logcat -d -s tafeltest:I > "$OUT/d-presets-$m.txt"
        local c; c=$(crashlog)
        local loaded; loaded=$(echo "$done_line" | sed -n 's/.*loaded=\([0-9]*\/[0-9]*\).*/\1/p')
        if [ "$loaded" = "0/0" ]; then continue; fi        # module not in this build, or no factory presets
        local bad; bad=$(grep -c " FAIL " "$OUT/d-presets-$m.txt")
        if [ -n "$c" ] || [ -z "$done_line" ] || [ "$bad" -gt 0 ]; then
            adb logcat -d > "$OUT/d-logcat-$m.txt"
            result "d presets mod $m" FAIL "loaded ${loaded:-?} $(echo "$c" | head -1 | cut -c1-60)"
            start HomeActivity >/dev/null; sleep 3
        else
            result "d presets mod $m" PASS "loaded $loaded while sounding"
        fi
        sh am start -n $PKG/$PKG.HomeActivity --ez alloff true >/dev/null
    done
    unlock
}

# ------------------------------------------------------------------------------------------------ e
phase_e() {
    lock; wake
    adb logcat -c
    start HomeActivity --ez allon true --ez chord true >/dev/null
    sleep 2
    start HomeActivity --es rec start >/dev/null
    sleep 31
    start HomeActivity --es rec stop >/dev/null
    sleep 2
    local file; file=$(sh ls /sdcard/Tafel/Recordings/ | tr -d '\r' | grep "^tafel-.*\.wav$" | sort | tail -1)   # names are timestamps; toolbox ls has no -t
    if [ -z "$file" ]; then result "e recorder 30 s" FAIL "no file"; unlock; return; fi
    adb pull "/sdcard/Tafel/Recordings/$file" "$OUT/rec.wav" >/dev/null 2>&1
    local check
    check=$(python3 - "$OUT/rec.wav" <<'PY'
import struct, sys, math
d = open(sys.argv[1], 'rb').read()
ok = d[:4] == b'RIFF' and d[8:12] == b'WAVE'
ch, rate, bits = struct.unpack('<HIxxxxxxH', d[22:36])
i = 12; data = None
while i < len(d) - 8:
    cid, ln = d[i:i+4], struct.unpack('<I', d[i+4:i+8])[0]
    if cid == b'data': data = d[i+8:i+8+ln]; break
    i += 8 + ln + (ln & 1)
n = len(data) // 2 if data else 0
s = struct.unpack('<%dh' % n, data[:n*2]) if n else ()
rms = math.sqrt(sum(x * x for x in s[::7]) / max(1, len(s[::7]))) / 32768
pk = max((abs(x) for x in s), default=0) / 32768
secs = n / max(1, ch) / max(1, rate)
good = ok and ch == 2 and rate == 44100 and bits == 16 and 28 <= secs <= 34 and rms > 1e-3
print(("PASS" if good else "FAIL") + " %.1f s %d ch %d Hz %d bit rms %.4f peak %.3f" % (secs, ch, rate, bits, rms, pk))
PY
)
    result "e recorder 30 s" "${check%% *}" "${check#* }"
    sh rm "/sdcard/Tafel/Recordings/$file"
    rm -f "$OUT/rec.wav"
    start HomeActivity --ez alloff true >/dev/null
    unlock
}

# ------------------------------------------------------------------------------------------------ f
phase_f() {
    lock; wake
    adb logcat -c
    local ok=0
    for i in 1 2 3 4 5; do
        local v1 v2
        v1=$(awk "BEGIN { printf \"%.2f\", -3 - $i * 1.25 }")
        v2=$(awk "BEGIN { printf \"%.2f\", 1 + $i * 0.5 }")
        start HomeActivity --es setparam "1:vol:$v1" >/dev/null; sleep 1
        start HomeActivity --es setparam "10:volume:$v2" --ez save true >/dev/null; sleep 2
        sh am force-stop $PKG
        sleep 2
        alive && { log "still alive after force-stop"; }
        adb logcat -c
        start HomeActivity >/dev/null
        sleep 5
        start HomeActivity --es getparam "1:vol" >/dev/null; sleep 1
        start HomeActivity --es getparam "10:volume" >/dev/null; sleep 1
        local g1 g2
        g1=$(adb logcat -d -s tafeltest:I | grep "getparam 1:vol =" | tail -1 | sed -n 's/.*= \([-0-9.]*\).*/\1/p')
        g2=$(adb logcat -d -s tafeltest:I | grep "getparam 10:volume =" | tail -1 | sed -n 's/.*= \([-0-9.]*\).*/\1/p')
        local c; c=$(crashlog)
        if [ -z "$c" ] && alive && awk "BEGIN { exit !(((${g1:-99} - $v1) ^ 2 < 1e-4) && ((${g2:-99} - $v2) ^ 2 < 1e-4)) }"; then ok=$((ok + 1))
        else log "restart $i: want $v1/$v2 got ${g1:-none}/${g2:-none} $(echo "$c" | head -1)"; fi
    done
    if [ $ok -eq 5 ]; then result "f kill/restart x5: session" PASS "5/5 restored (partials vol, obliqsound volume)"; else result "f kill/restart x5: session" FAIL "$ok/5 restored"; fi
    # leave the tablet at the defaults
    start HomeActivity --es setparam "1:vol:-4" >/dev/null; sleep 1
    start HomeActivity --es setparam "10:volume:3" --ez save true >/dev/null; sleep 1
    unlock
}

install
case "$PHASES" in *a*) log "phase a: touch storm"; phase_a ;; esac
case "$PHASES" in *b*) log "phase b: rapid switching"; phase_b ;; esac
case "$PHASES" in *c*) log "phase c: everything on, $MIN min"; phase_c ;; esac
case "$PHASES" in *d*) log "phase d: presets"; phase_d ;; esac
case "$PHASES" in *e*) log "phase e: recorder"; phase_e ;; esac
case "$PHASES" in *f*) log "phase f: kill/restart"; phase_f ;; esac

echo
echo "================ Tafel stress test $STAMP ================"
printf "%-34s %-5s %s\n" "check" "" "detail"
cat "$RES"
fails=$(grep -c " FAIL " "$RES")
echo "logs: $OUT   ($fails failed)"
[ "$fails" -eq 0 ]
