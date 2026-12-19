#!/bin/bash

# LDD Final Project - SBPipe
# Automatic Test Script

set -uo pipefail

cd "$(dirname "$0")" || exit 1

if [ "$(id -u)" -ne 0 ]; then
    echo "Please run with sudo"
    exit 1
fi

mkdir -p results || exit 1
OUT=$(mktemp -d results/run-XXXXXX) || exit 1

echo "Results directory: $OUT"

(
    set -e

    loaded=0

    cleanup()
    {
        if [ "$loaded" -eq 1 ]; then
            rmmod sbpipe || echo "Cleanup failed"
        fi

        dmesg > "$OUT/dmesg.log" || true
    }

    trap cleanup EXIT

    echo "========================================"
    echo "       LDD FINAL PROJECT - SBPIPE"
    echo "       AUTOMATIC TEST SUITE"
    echo "========================================"

    echo
    echo "STEP 1 - SYSTEM INFORMATION"

    date
    uname -a
    echo "CPU cores: $(nproc)"
    echo "Architecture: $(uname -m)"
    echo "Kernel: $(uname -r)"

    echo
    echo "STEP 2 - CHECK FILES"

    test -f ./sbpipe.ko
    test -f ./sbpipe_bad.ko
    test -x ./test_sbpipe
    test -x ./test_wait
    test -x ./stress_test

    if [ -d /sys/module/sbpipe ]; then
        echo "FAIL: sbpipe already loaded"
        exit 1
    fi

    dmesg > "$OUT/dmesg_before.log"

    echo
    echo "STEP 3 - LOAD MODULE"

    insmod ./sbpipe.ko capacity=4096
    loaded=1

    sleep 1

    lsmod | grep sbpipe
    ls -l /dev/sbpipe*

    test -c /dev/sbpipe0
    test -c /dev/sbpipe1

    capacity=$(cat /sys/module/sbpipe/parameters/capacity)

    echo "Capacity: $capacity"

    test "$capacity" = "4096"

    echo "[PASS] Module loaded"

    echo
    echo "STEP 4 - FUNCTIONAL TESTS"

    if timeout 30 ./test_sbpipe; then
        echo "[PASS] Functional tests"
    else
        echo "[FAIL] Functional tests"
        exit 1
    fi

    echo
    echo "STEP 4B - BLOCKING AND SIGNAL TESTS"

    if timeout -k 5 30 ./test_wait; then
        echo "[PASS] Blocking and signal tests"
    else
        echo "[FAIL] Blocking and signal tests"
        exit 1
    fi

    echo
    echo "STEP 5 - STRESS TEST"

    if timeout -k 5 110 ./stress_test; then
        echo "[PASS] Stress test"
    else
        echo "[FAIL] Stress test"
        exit 1
    fi

    echo
    echo
    echo "STEP 5B - MODULE IN USE TEST"

    (
        set -e

        exec 3</dev/sbpipe0

        if msg=$(LC_ALL=C rmmod sbpipe 3<&- 2>&1); then
            echo "[FAIL] T18 Module removed while in use"
            exit 1
        fi

        echo "$msg"

        if ! grep -qi "in use" <<< "$msg" ||
           [ ! -d /sys/module/sbpipe ]; then
            echo "[FAIL] T18 Unexpected unload error"
            exit 1
        fi

        exec 3<&-

        echo "[PASS] T18 Module removal protection"
    )

    echo
    echo "STEP 6 - UNLOAD MODULE"

    rmmod sbpipe
    loaded=0

    sleep 1

    if [ -e /dev/sbpipe0 ] ||
       [ -e /dev/sbpipe1 ] ||
       [ -d /sys/class/sbpipe ] ||
       [ -d /sys/module/sbpipe ] ||
       grep -qw sbpipe /proc/devices; then

        echo "[FAIL] Resource cleanup"
        exit 1
    fi

    echo "[PASS] Resource cleanup"

        echo
    echo "STEP 6B - NEGATIVE TEST"

    (
        set -e

        insmod ./sbpipe_bad.ko capacity=4096
        trap 'rmmod sbpipe_bad' EXIT

        sleep 1

        test -c /dev/sbpipe0
        test -d /sys/module/sbpipe_bad

        echo "Faulty driver loaded"
        echo "Testing mutex held while waiting"

        rc=0
        timeout -k 5 15 ./test_wait --read-only || rc=$?

        echo "Negative test exit code: $rc"

        if [ "$rc" -eq 42 ]; then
            echo "[PASS] Synchronization bug detected"
        else
            echo "[FAIL] Expected reader timeout"
            exit 1
        fi

        rmmod sbpipe_bad
        trap - EXIT

        test ! -d /sys/module/sbpipe_bad

        echo "[PASS] Faulty driver unloaded"
    )
    echo
    echo "STEP 7 - CHECK KERNEL LOG"

    dmesg > "$OUT/dmesg.log"

    if grep -Ei \
        'BUG:|WARNING:|Oops:|kernel panic|possible circular locking|sleeping function called from invalid context' \
        "$OUT/dmesg.log"; then

        echo "[FAIL] Kernel warning detected"
        exit 1
    fi

    echo "[PASS] Kernel log check"

    echo
    echo "========================================"
    echo "       ALL CURRENT TESTS PASSED"
    echo "========================================"

) 2>&1 | tee "$OUT/test_results.log"

status=$?

echo "Exit code: $status"
echo "Logs saved in: $OUT"

exit "$status"

