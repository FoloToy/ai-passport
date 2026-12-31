#!/usr/bin/env bash
set -euo pipefail

mode="${1:---all}"
repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
    cat >&2 <<USAGE
Usage: $0 [--all|--static|--firmware]

Environment:
  ACTIONLINT=fetch    (default) use ACTIONLINT_BIN, actionlint on PATH, or the
                      cached binary; otherwise download the checksum-pinned release.
  ACTIONLINT=offline  never download; use a local binary if one exists, otherwise
                      report "actionlint: SKIPPED" and continue.
  ACTIONLINT=<path>   use this actionlint executable.
  ACTIONLINT_BIN      preinstalled actionlint, honoured by fetch and offline.
USAGE
}

# Print the actionlint executable to use, or nothing when offline mode finds none.
resolve_actionlint() {
    local mode="${ACTIONLINT:-fetch}"
    local candidate

    case "${mode}" in
        fetch|offline) ;;
        *)
            if [[ -f "${mode}" && -x "${mode}" ]]; then
                printf '%s\n' "${mode}"
                return 0
            fi
            echo "ERROR: ACTIONLINT must be fetch, offline, or an executable path (got '${mode}')" >&2
            return 2
            ;;
    esac

    candidate="${ACTIONLINT_BIN:-}"
    if [[ -z "${candidate}" ]]; then
        candidate="$(command -v actionlint || true)"
    fi
    if [[ -n "${candidate}" && -x "${candidate}" ]]; then
        printf '%s\n' "${candidate}"
        return 0
    fi
    if [[ "${mode}" == "offline" ]]; then
        ./tools/install-actionlint.sh --cached-only || true
        return 0
    fi
    ./tools/install-actionlint.sh
}

run_static_checks() {
    local actionlint_bin
    local actionlint_skipped=0
    local test_dir
    local dead_strip_flag

    # Apple ld does not accept --gc-sections; -dead_strip is the equivalent.
    dead_strip_flag="-Wl,--gc-sections"
    if [[ "$(uname -s)" == "Darwin" ]]; then
        dead_strip_flag="-Wl,-dead_strip"
    fi

    python3 tools/check_repo.py
    python3 tools/check_glyphs.py

    actionlint_bin="$(resolve_actionlint)"
    if [[ -n "${actionlint_bin}" ]]; then
        "${actionlint_bin}" -color .github/workflows/*.yml
        echo "actionlint: PASS"
    else
        actionlint_skipped=1
        echo "actionlint: SKIPPED (offline mode: ACTIONLINT=offline and no local binary)"
    fi

    test_dir="$(mktemp -d /tmp/ai-passport-host-tests.XXXXXX)"
    # The baseline hardware-test demo (marked by main/demo.h) carries its own
    # host tests. Derivative application branches replace the demo and may
    # remove it entirely, so its tests run only while the demo is present; a
    # partly removed demo still fails because each test compiles its sources.
    local demo_present=0
    if [[ -f main/demo.h ]]; then
        demo_present=1
    fi
    if [[ "${demo_present}" == 1 ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_ui_pixel_math.c main/ui_pixel_math.c \
            -o "${test_dir}/test_ui_pixel_math"
        "${test_dir}/test_ui_pixel_math"
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_demo_navigation.c main/demo_navigation.c \
            -o "${test_dir}/test_demo_navigation"
        "${test_dir}/test_demo_navigation"
    fi
    # key_guard.h is reusable; test its behaviour whenever a branch keeps it.
    if [[ -f main/key_guard.h ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_key_guard.c -o "${test_dir}/test_key_guard"
        "${test_dir}/test_key_guard"
    fi
    # CARDHOME-V1.2 pure-logic state machine (SPEC v1.2 §7.1-§7.3):
    # HOME_GRID selection / open / blocked / back, NVS last_card write rule,
    # dim/off wake without replay, HAPPY, idle power timing. No ESP-IDF.
    if [[ -f tests/test_cardhome_sm.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_cardhome_sm.c main/cardhome_sm.c main/wifi_sm.c \
            -o "${test_dir}/test_cardhome_sm"
        "${test_dir}/test_cardhome_sm"
    fi
    # CARDHOME-V1.1 + WIFISET-V1 renderer (SPEC v1.1 / WIFISET-V1 v0.5.3):
    # 3-card layout numbers (21/21), the render_port contract (exclusive
    # ends, contiguous w*rows, wire order, DMA reuse, counted errors), the
    # 29 host-golden scenes (11 static + 18 animation), the WiFi Setting
    # scene geometry / QR box and the RAK-4 page byte regression.
    if [[ -f tests/test_cardhome_v1.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            -Itests/render_stubs \
            tests/test_cardhome_v1.c main/app_render.c main/font_ui.c \
            main/font_clock_56.c \
            main/wifi_sm.c main/wifi_qr.c main/qrcodegen.c \
            -o "${test_dir}/test_cardhome_v1"
        "${test_dir}/test_cardhome_v1"
    fi
    # CARDHOME-V0.6 HOME_GRID renderer (SPEC v0.6 §7.1/§7.4): 4-card geometry,
    # 6 states + palette whitelist, outside ring, partial == full + AC-13
    # host draw account, 22 capture scenes, RAK-4 page regression.
    if [[ -f tests/test_cardhome_v06.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            -Itests/render_stubs \
            tests/test_cardhome_v06.c main/app_render.c main/font_ui.c \
            main/font_clock_56.c \
            main/wifi_sm.c main/wifi_qr.c main/qrcodegen.c \
            -o "${test_dir}/test_cardhome_v06"
        "${test_dir}/test_cardhome_v06"
    fi
    # CARDHOME-V0.6 CARD_CLOCK renderer (AC-16): font_clock_56 (12 glyphs /
    # 1,567 B), clock band y 110..166 + 5 cells, all 1,440 HH:MM strings,
    # the 7-draw band redraw (16,800 B), the battery crop and its mask.
    if [[ -f tests/test_clock_card.c && -f main/font_clock_56.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            -Itests/render_stubs \
            tests/test_clock_card.c main/app_render.c main/font_ui.c \
            main/font_clock_56.c main/wifi_sm.c main/wifi_qr.c \
            main/qrcodegen.c -o "${test_dir}/test_clock_card"
        "${test_dir}/test_clock_card"
    fi
    # CARDHOME-V0.6 pure clock logic (clk_sm, carried from face-clock-v1):
    # timezone math, enter/fresh rules, sync ok/fail/retry/giveup, the seam
    # clk# epoch x state matrix, shift, battery latch/auto, flipcap, and the
    # v0.6 AC-17 leave reason=off paths.
    if [[ -f tests/test_clk_sm.c && -f main/clk_sm.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_clk_sm.c main/clk_sm.c main/wifi_sm.c \
            -o "${test_dir}/test_clk_sm"
        "${test_dir}/test_clk_sm"
    fi
    # CARDHOME-V0.6 debug seam parser (clk# commands, ack format, gate,
    # notclock / dim / off, matrix integration) - seam compiled on host only.
    if [[ -f tests/test_clk_seam.c && -f main/clk_seam.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            -Itests/clk_seam_stubs -Itests/render_stubs \
            tests/test_clk_seam.c main/clk_seam.c main/clk_sm.c \
            main/wifi_sm.c -o "${test_dir}/test_clk_seam"
        "${test_dir}/test_clk_seam"
    fi
    # WIFISET-V1 pure logic (SPEC v0.5.3): WF_* state machine, keys, timers,
    # password generator, pw_h, QR payload/encoder, reason table, the wf:
    # log contract and the S1..S4 canonical sequences.
    if [[ -f tests/test_wifi_sm.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_wifi_sm.c main/wifi_sm.c main/wifi_qr.c \
            main/qrcodegen.c -o "${test_dir}/test_wifi_sm"
        "${test_dir}/test_wifi_sm"
    fi
    # MODP v1 framing golden vectors (visual loop L1): the device packer,
    # the host decoder and this test must agree byte-for-byte.
    if [[ -f main/modp_framing.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_modp_framing.c main/modp_framing.c \
            -o "${test_dir}/test_modp_framing"
        "${test_dir}/test_modp_framing"
        python3 tools/dump_decode.py --selftest
    fi
    # BLE advertising name (DEF-20261223-BLE-02, TC-S1BLE-010): the
    # device name is a pure function of the NimBLE identity address,
    # so the display-order MAC tail is pinned on the host.
    if [[ -f main/ble_adv_name.c ]]; then
        "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Imain \
            tests/test_ble_adv_name.c main/ble_adv_name.c \
            -o "${test_dir}/test_ble_adv_name"
        "${test_dir}/test_ble_adv_name"
    fi
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Icomponents/bsp/src \
        tests/test_bsp_display_rounding.c components/bsp/src/bsp_display_rounding.c \
        -o "${test_dir}/test_bsp_display_rounding"
    "${test_dir}/test_bsp_display_rounding"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Icomponents/bsp/include \
        tests/test_bsp_display_capture.c components/bsp/src/bsp_display_capture.c \
        -o "${test_dir}/test_bsp_display_capture"
    "${test_dir}/test_bsp_display_capture"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Icomponents/bsp/src \
        tests/test_bsp_es8311_sleep_check.c components/bsp/src/bsp_es8311_sleep_check.c \
        -o "${test_dir}/test_bsp_es8311_sleep_check"
    "${test_dir}/test_bsp_es8311_sleep_check"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/battery_stubs -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_battery.c -o "${test_dir}/test_bsp_battery"
    "${test_dir}/test_bsp_battery"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/battery_stubs -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_motion.c components/bsp/src/bsp_motion.c \
        -o "${test_dir}/test_bsp_motion"
    "${test_dir}/test_bsp_motion"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_button.c -o "${test_dir}/test_bsp_button"
    "${test_dir}/test_bsp_button"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/bsp_stubs -Icomponents/bsp/include \
        tests/test_bsp_lvgl_init.c components/bsp/src/bsp_display_rounding.c \
        components/bsp/src/bsp_display_capture.c \
        -o "${test_dir}/test_bsp_lvgl_init"
    "${test_dir}/test_bsp_lvgl_init"
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Itests/audio_stubs -Icomponents/bsp/include -Icomponents/bsp/src \
        tests/test_bsp_audio_recovery.c components/bsp/src/bsp_es8311_sleep_check.c \
        -o "${test_dir}/test_bsp_audio_recovery"
    "${test_dir}/test_bsp_audio_recovery"
    if [[ "${demo_present}" == 1 ]]; then
        for demo in audio low_power ble wifi; do
            "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
                -ffunction-sections -fdata-sections -Itests/demo_stubs -Imain \
                "tests/test_demo_${demo}_runtime.c" "${dead_strip_flag}" \
                -o "${test_dir}/test_demo_${demo}_runtime"
            "${test_dir}/test_demo_${demo}_runtime"
        done
    fi
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_battery_profile.py
    if [[ "${demo_present}" == 1 ]]; then
        PYTHONDONTWRITEBYTECODE=1 python3 tests/test_deep_sleep_contract.py
        PYTHONDONTWRITEBYTECODE=1 python3 tests/test_key_wake_contract.py
    fi
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_check_repo.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_check_glyphs.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_verify_firmware.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_archive_firmware.py
    PYTHONDONTWRITEBYTECODE=1 python3 tests/test_install_passport_skills.py
    rm -rf "${test_dir}"
    echo "Host tests: PASS"
    if [[ "${demo_present}" != 1 ]]; then
        echo "Baseline demo tests: SKIPPED (main/demo.h is absent; report them as not run)"
    fi
    if [[ "${actionlint_skipped}" == 1 ]]; then
        echo "Static checks: PASS with actionlint SKIPPED (report it as not run)"
    fi
}

run_firmware_checks() (
    local validation_build_dir

    if ! command -v idf.py >/dev/null 2>&1; then
        echo "ERROR: idf.py is not available; activate ESP-IDF 5.5.3 first." >&2
        return 1
    fi

    validation_build_dir="$(mktemp -d /tmp/ai-passport-firmware.XXXXXX)"
    trap 'case "${validation_build_dir}" in /tmp/ai-passport-firmware.*) rm -rf -- "${validation_build_dir}" ;; esac' EXIT

    SDKCONFIG_DEFAULTS="${repo_root}/sdkconfig.defaults" \
        idf.py -B "${validation_build_dir}" \
        -D "SDKCONFIG=${validation_build_dir}/sdkconfig" build
    idf.py -B "${validation_build_dir}" merge-bin \
        -o "${validation_build_dir}/FoloToy-AI-Passport-full.bin"
    python3 tools/verify_firmware.py "${validation_build_dir}"
    PYTHONDONTWRITEBYTECODE=1 python3 tools/archive_firmware.py create \
        "${validation_build_dir}" --archive-root "${repo_root}/build/firmware"
    mkdir -p "${repo_root}/build"
    install -m 0644 \
        "${validation_build_dir}/FoloToy-AI-Passport-full.bin" \
        "${repo_root}/build/FoloToy-AI-Passport-full.bin"
    echo "Firmware build: PASS"
)

cd "${repo_root}"
case "${mode}" in
    --all)
        run_static_checks
        run_firmware_checks
        ;;
    --static)
        run_static_checks
        ;;
    --firmware)
        run_firmware_checks
        ;;
    -h|--help)
        usage
        ;;
    *)
        usage
        exit 2
        ;;
esac
