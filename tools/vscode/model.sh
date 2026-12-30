#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Run in SW/models inside the VS Code task terminal. Keep Python output live
# during long downloads and conversions, and propagate failures to the task.
set -eu
export PYTHONUNBUFFERED=1

finish() {
    local result=$?
    if (( result == 0 )); then
        printf '\nZTACHIP MODEL GENERATION COMPLETED SUCCESSFULLY\n'
    else
        printf '\nZTACHIP MODEL GENERATION FAILED (exit %d)\n' "$result" >&2
    fi
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

model=${1:?Select a model or all}
printf 'ZTACHIP model generation · %s\n' "$model"
if [[ ${2:-} == --tftp ]]; then
    printf 'TFTP folder: %s\n' "${TFTP_DIR:?Choose a TFTP folder}"
fi
printf '\nGenerating models for PC Sim and FPGA…\n'
make --no-print-directory build "MODEL=$model" TARGET=both

# Never publish old ZUF files if any of the requested builds failed.
if [[ ${2:-} == --tftp ]]; then
    printf '\nCopying FPGA files to the TFTP folder…\n'
    make --no-print-directory tftp "MODEL=$model" TARGET=both
fi
