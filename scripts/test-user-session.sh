#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to an executable path." >&2
    exit 127
fi

suffix="$(python3 -c 'import uuid; print(uuid.uuid4().hex)')"
cleanup_ephemeral_fixtures() {
    local result=$?
    if [[ "$result" -eq 0 ]]; then
        rm -f "$ROOT"/build/*-"$suffix".*
    fi
}
trap cleanup_ephemeral_fixtures EXIT
image="$ROOT/build/user-session-$suffix.raw"
child="$ROOT/build/aex-session-child-$suffix.aex"
slow_child="$ROOT/build/aex-session-slow-child-$suffix.aex"
args_child="$ROOT/build/aex-session-args-$suffix.aex"
python3 "$ROOT/tools/afs.py" format "$image" --size-mib 1
as --64 -o "$ROOT/build/aex-init.o" "$ROOT/examples/init.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-init.o" "$ROOT/build/aex-init.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-init.o" "$ROOT/build/aex-init.data"
python3 "$ROOT/tools/aex.py" pack "$ROOT/build/init-$suffix.aex" \
    --code "$ROOT/build/aex-init.bin" --data "$ROOT/build/aex-init.data" \
    --bss-size 0 --stack-pages 2
as --64 -o "$ROOT/build/aex-session-child.o" "$ROOT/tests/aex-session-child.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-session-child.o" \
    "$ROOT/build/aex-session-child.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-session-child.o" \
    "$ROOT/build/aex-session-child.data"
python3 "$ROOT/tools/aex.py" pack "$child" --code "$ROOT/build/aex-session-child.bin" \
    --data "$ROOT/build/aex-session-child.data" --bss-size 0 --stack-pages 2
as --64 -o "$ROOT/build/aex-session-slow-child.o" "$ROOT/tests/aex-session-slow-child.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-session-slow-child.o" \
    "$ROOT/build/aex-session-slow-child.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-session-slow-child.o" \
    "$ROOT/build/aex-session-slow-child.data"
python3 "$ROOT/tools/aex.py" pack "$slow_child" \
    --code "$ROOT/build/aex-session-slow-child.bin" \
    --data "$ROOT/build/aex-session-slow-child.data" --bss-size 0 --stack-pages 2
"$ROOT/scripts/build-aex-c.sh" "$ROOT/tests/shell_args_probe.c" "$args_child" shell-args
python3 "$ROOT/tools/afs.py" put "$image" init.aex "$ROOT/build/init-$suffix.aex"
python3 "$ROOT/tools/afs.py" put "$image" demo "$child"
python3 "$ROOT/tools/afs.py" put "$image" slow "$slow_child"
python3 "$ROOT/tools/afs.py" put "$image" shell-args "$args_child"
python3 - "$ROOT/build/cat-fixture-$suffix.txt" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(
    b"AETHER CAT HEADER\n" + b"X" * 700 + b"\nAETHER CAT CONTENT FROM AFS\n")
PY
python3 "$ROOT/tools/afs.py" put "$image" note "$ROOT/build/cat-fixture-$suffix.txt"
python3 "$ROOT/tools/afs.py" mkdir "$image" "folder with spaces"
python3 "$ROOT/tools/afs.py" put "$image" "folder with spaces/note with space" \
    "$ROOT/build/cat-fixture-$suffix.txt"
long_dir="$(python3 -c 'print("d" * 56 + "/" + "e" * 34)')"
too_long_dir="$(python3 -c 'print("d" * 56 + "/" + "e" * 35)')"
python3 "$ROOT/tools/afs.py" mkdir "$image" "${long_dir%%/*}"
python3 "$ROOT/tools/afs.py" mkdir "$image" "$long_dir"
python3 "$ROOT/tools/afs.py" mkdir "$image" "$too_long_dir"
python3 "$ROOT/tools/afs.py" put "$image" "$long_dir/leaf" \
    "$ROOT/build/cat-fixture-$suffix.txt"
python3 "$ROOT/tools/afs.py" put "$image" "$too_long_dir/leaf" \
    "$ROOT/build/cat-fixture-$suffix.txt"
long_path="$long_dir/leaf"
too_long_path="$too_long_dir/leaf"

"$ROOT/scripts/build.sh"
log="$ROOT/build/user-session-qemu.log"
set +e
printf '\nhelp\nls\nstatus\nexit\n' | timeout 15s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    echo "QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
for marker in \
    "AETHER AFS user session started" \
    "AETHER INIT AEX USER MODE OK" \
    "help version ls [PATH] cat PATH mkdir PATH rename OLD NEW rm PATH run FILE [ARGS...] start FILE start-read FILE start-net FILE edit FILE settings browse terminal games stage-update status reap wait N stop N exit" \
    "no children" \
    "init.aex" \
    "AETHER AFS user session ended"; do
    if ! rg -Fq "$marker" "$log"; then
        cat "$log" >&2
        echo "Expected user-session marker was not observed: $marker" >&2
        exit 1
    fi
done
if ! rg -q '^AETHER UART IRQ4 bytes=[1-9][0-9]*\r?$' "$log"; then
    cat "$log" >&2
    echo "the shell accepted input without observed UART IRQ4 byte delivery" >&2
    exit 1
fi
printf 'Normal BIOS AFS user-session startup passed; serial log: %s\n' "$log"

args_log="$ROOT/build/user-session-args-qemu.log"
long_arg="$(printf 'x%.0s' {1..64})"
max_arg="$(printf 'x%.0s' {1..63})"
wait_for_shell_prompt() {
    local log_path="$1"
    for _ in {1..200}; do
        if rg -q '^aether> ' "$log_path" 2>/dev/null; then return 0; fi
        sleep 0.05
    done
    return 1
}
set +e
{
    wait_for_shell_prompt "$args_log" || exit 1
    printf '%s\n' 'run shell-args "two words" escaped\ value "" "say \"hi\""'; sleep 0.15
    printf '%s\n' 'run shell-args a b c d e f g h'; sleep 0.15
    printf '%s\n' "run shell-args $max_arg"; sleep 0.15
    printf '%s\n' 'run shell-args "unterminated'; sleep 0.15
    printf '%s\n' 'run shell-args a b c d e f g h i'; sleep 0.15
    printf '%s\n' "run shell-args $long_arg"; sleep 0.15
    printf '%s\n' 'run shell-args trailing\'; sleep 0.15
    printf '%s\n' 'run ""'; sleep 0.15
    printf '%s\n' 'start shell-args "two words" escaped\ value "" "say \"hi\""'; sleep 0.15
    printf '%s\n' wait; sleep 0.15
    printf '%s\n' 'start-read shell-args "two words" escaped\ value "" "say \"hi\""'; sleep 0.15
    printf '%s\n' wait; sleep 0.15
    printf '%s\n' 'start-net shell-args "two words" escaped\ value "" "say \"hi\""'; sleep 0.15
    printf '%s\n' wait; sleep 0.15
    printf '%s\n' 'start shell-args a b c d e f g h i'; sleep 0.15
    printf '%s\n' exit
} | timeout 25s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$args_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   [[ "$(rg -c 'AETHER SHELL ARGS OK' "$args_log" || true)" -ne 6 ]] ||
   rg -q '^AETHER SHELL ARGS FAILED\r?$' "$args_log" ||
   [[ "$(rg -c '^program failed\r?$' "$args_log" || true)" -ne 5 ]] ||
   [[ "$(rg -c '^program exited successfully\r?$' "$args_log" || true)" -ne 3 ]] ||
   [[ "$(rg -c '^child started\r?$' "$args_log" || true)" -ne 3 ]] ||
   [[ "$(rg -c '^all children exited successfully\r?$' "$args_log" || true)" -ne 3 ]] ||
   [[ "$(rg -c '^start failed\r?$' "$args_log" || true)" -ne 1 ]] ||
   ! rg -q '^AETHER AFS user session ended\r?$' "$args_log"; then
    cat "$args_log" >&2
    echo "initial shell argument parsing or rejection checks failed" >&2
    exit 1
fi
printf 'Initial shell quoted AEX arguments and rejected malformed input; serial log: %s\n' "$args_log"

empty_image="$ROOT/build/user-session-no-init-$suffix.raw"
python3 "$ROOT/tools/afs.py" format "$empty_image" --size-mib 1
empty_log="$ROOT/build/user-session-no-init-qemu.log"
set +e
timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$empty_image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$empty_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   ! rg -q '^AETHER AFS user session skipped: init.aex unavailable\r?$' "$empty_log" ||
   ! rg -q '^Virtual memory: kernel-owned 0\.\.4 GiB identity map\r?$' "$empty_log"; then
    cat "$empty_log" >&2
    echo "boot did not fall back cleanly when AFS had no init.aex" >&2
    exit 1
fi
printf 'AFS volume without init.aex fell back to the kernel console path\n'

cat_log="$ROOT/build/user-session-cat-qemu.log"
set +e
printf '\ncat note\n' | timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$cat_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   ! rg -q '^AETHER CAT HEADER\r?$' "$cat_log" ||
   ! rg -q '^AETHER CAT CONTENT FROM AFS\r?$' "$cat_log"; then
    cat "$cat_log" >&2
    echo "the user shell did not print the AFS fixture through cat" >&2
    exit 1
fi
printf 'Ring-3 shell cat read and printed an AFS file; serial log: %s\n' "$cat_log"

paths_log="$ROOT/build/user-session-paths-qemu.log"
: > "$paths_log"
set +e
{
    wait_for_shell_prompt "$paths_log" || exit 1
    printf '%s\n' 'ls "folder with spaces"'; sleep 0.15
    printf '%s\n' 'cat "folder with spaces/note with space"'; sleep 0.15
    printf '%s\n' "cat \"$long_path\""; sleep 0.15
    printf '%s\n' "cat \"$too_long_path\""; sleep 0.15
    printf '%s\n' 'mkdir "created folder"'; sleep 0.15
    printf '%s\n' 'rename "folder with spaces/note with space" "folder with spaces/renamed note"'; sleep 0.15
    printf '%s\n' 'cat "folder with spaces/renamed note"'; sleep 0.15
    printf '%s\n' 'cat "folder with spaces/renamed note" extra'; sleep 0.15
    printf '%s\n' 'mkdir "unterminated'; sleep 0.15
    printf '%s\n' 'rename "folder with spaces/renamed note"'; sleep 0.15
    printf '%s\n' 'rm "folder with spaces/renamed note" extra'; sleep 0.15
    printf '%s\n' 'rm "folder with spaces/renamed note"'; sleep 0.15
    printf '%s\n' 'exit'
} | timeout 15s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$paths_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   ! rg -q '^note with space\r?$' "$paths_log" ||
   [[ "$(rg -c '^AETHER CAT HEADER\r?$' "$paths_log" || true)" -ne 3 ]] ||
   [[ "$(rg -c '^AETHER CAT CONTENT FROM AFS\r?$' "$paths_log" || true)" -ne 3 ]] ||
   [[ "$(rg -c '^cat failed\r?$' "$paths_log" || true)" -ne 2 ]] ||
   ! rg -q '^directory created\r?$' "$paths_log" ||
   [[ "$(rg -c '^mkdir failed\r?$' "$paths_log" || true)" -ne 1 ]] ||
   ! rg -q '^file renamed\r?$' "$paths_log" ||
   [[ "$(rg -c '^rename failed\r?$' "$paths_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^delete failed\r?$' "$paths_log" || true)" -ne 1 ]] ||
   ! rg -q '^file deleted\r?$' "$paths_log"; then
    cat "$paths_log" >&2
    echo "quoted AFS path command parsing failed" >&2
    exit 1
fi
printf 'Initial shell parsed quoted AFS paths for ls, cat, mkdir, rename, and rm; serial log: %s\n' "$paths_log"

run_log="$ROOT/build/user-session-run-qemu.log"
: > "$run_log"
set +e
{
    printf '\nrun demo\nstart demo\nstart demo\nstart demo\nstart demo\nstart demo\nstatus\nwait 5\nwait 5 extra\nstop ""\n'
    # Wait for the four short children to run before testing nonblocking reap.
    for _ in {1..100}; do
        [[ "$(rg -c 'AETHER RUN PROGRAM OK' "$run_log" 2>/dev/null || true)" -ge 5 ]] && break
        sleep 0.05
    done
    sleep 0.3
    printf 'reap\nwait\nstatus\nwait\nstart slow\nstart demo\nwait "2"\nstatus\nreap\nstatus\nwait\nstart slow\nstop \\1\nstart demo\nwait\n'
} | timeout 30s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$run_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   [[ "$(rg -o 'AETHER RUN PROGRAM OK' "$run_log" | wc -l)" -ne 7 ]] ||
   ! rg -q '^program exited successfully\r?$' "$run_log" ||
   [[ "$(rg -c '^child started\r?$' "$run_log" || true)" -ne 8 ]] ||
   [[ "$(rg -c '^start failed\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^wait failed\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^unknown command\r?$' "$run_log" || true)" -ne 2 ]] ||
   [[ "$(rg -c '^child stopped\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^child [1-4]: (READY  |RUNNING|BLOCKED|EXITED )\r?$' "$run_log" || true)" -ne 6 ]] ||
   [[ "$(rg -c '^selected child exited successfully\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^reaped exited children\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^no exited children\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^all children exited successfully\r?$' "$run_log" || true)" -lt 2 ]] ||
   [[ "$(rg -c '^all children exited successfully\r?$' "$run_log" || true)" -gt 3 ]] ||
   [[ "$(rg -c '^AETHER SLOW CHILD DONE\r?$' "$run_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^no children\r?$' "$run_log" || true)" -lt 2 ]] ||
   [[ "$(rg -c '^no children\r?$' "$run_log" || true)" -gt 3 ]]; then
    cat "$run_log" >&2
    echo "the shell did not launch and reap the AEX children" >&2
    exit 1
fi
printf 'Ring-3 shell child limit, status, reap, selected wait, stop, and wait-all passed; serial log: %s\n' "$run_log"

services_file="$ROOT/build/services-fixture-$suffix.cfg"
python3 - "$services_file" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(b"demo\ndemo\n")
PY
python3 "$ROOT/tools/afs.py" put "$image" services.cfg "$services_file"
services_log="$ROOT/build/user-session-services-qemu.log"
set +e
printf '\nstatus\nwait\nexit\n' | timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$services_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   [[ "$(rg -c '^service started\r?$' "$services_log" || true)" -ne 2 ]] ||
   [[ "$(rg -c '^AETHER RUN PROGRAM OK\r?$' "$services_log" || true)" -ne 2 ]] ||
   [[ "$(rg -c '^child [1-4]: (READY  |RUNNING|BLOCKED|EXITED )\r?$' "$services_log" || true)" -ne 2 ]] ||
   ! rg -q '^all children exited successfully\r?$' "$services_log" ||
   ! rg -q '^AETHER AFS user session ended\r?$' "$services_log"; then
    cat "$services_log" >&2
    echo "init.aex did not launch and reap the configured services" >&2
    exit 1
fi
printf 'Ring-3 init loaded two services.cfg entries, launched both, and reaped them; serial log: %s\n' "$services_log"

services_error_image="$ROOT/build/user-session-services-error-$suffix.raw"
python3 "$ROOT/tools/afs.py" format "$services_error_image" --size-mib 1
python3 "$ROOT/tools/afs.py" put "$services_error_image" init.aex "$ROOT/build/init-$suffix.aex"
python3 "$ROOT/tools/afs.py" put "$services_error_image" demo "$child"
python3 - "$services_file" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(b"missing.aex\ndemo\n")
PY
python3 "$ROOT/tools/afs.py" put "$services_error_image" services.cfg "$services_file"
services_error_log="$ROOT/build/user-session-services-error-qemu.log"
set +e
printf '\nwait\nexit\n' | timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$services_error_image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$services_error_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   [[ "$(rg -c '^service entry skipped\r?$' "$services_error_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^service started\r?$' "$services_error_log" || true)" -ne 1 ]] ||
   [[ "$(rg -c '^AETHER RUN PROGRAM OK\r?$' "$services_error_log" || true)" -ne 1 ]] ||
   ! rg -q '^all children exited successfully\r?$' "$services_error_log"; then
    cat "$services_error_log" >&2
    echo "init.aex did not skip a missing service and continue startup" >&2
    exit 1
fi
printf 'Ring-3 init skipped one missing service and continued with the next entry\n'

services_large_image="$ROOT/build/user-session-services-large-$suffix.raw"
python3 "$ROOT/tools/afs.py" format "$services_large_image" --size-mib 1
python3 "$ROOT/tools/afs.py" put "$services_large_image" init.aex "$ROOT/build/init-$suffix.aex"
python3 - "$services_file" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(b"x" * 257)
PY
python3 "$ROOT/tools/afs.py" put "$services_large_image" services.cfg "$services_file"
services_large_log="$ROOT/build/user-session-services-large-qemu.log"
set +e
printf '\nexit\n' | timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$services_large_image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$services_large_log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   ! rg -q '^service config exceeds 256 bytes\r?$' "$services_large_log" ||
   rg -q '^service started\r?$' "$services_large_log" ||
   ! rg -q '^AETHER AFS user session ended\r?$' "$services_large_log"; then
    cat "$services_large_log" >&2
    echo "init.aex did not reject an oversized services.cfg cleanly" >&2
    exit 1
fi
printf 'Ring-3 init rejected an oversized services.cfg and continued to the shell\n'

keyboard_log="$ROOT/build/user-session-keyboard-qemu.log"
python3 "$ROOT/scripts/test-keyboard-qemu.py" "$QEMU" \
    "$ROOT/build/AETHER.img" "$image" "$keyboard_log"
