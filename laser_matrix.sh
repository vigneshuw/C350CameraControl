#!/usr/bin/env bash
export GENICAM_GENTL64_PATH=/opt/baumer/lib
P=~/SmartMelting/Firmware/C350CameraControl/cmake-build-debug/c350_io_probe

tests=(
  "Line2 Off 0 3"
  "Line2 Off 1 3"
  "Line3 ExposureActive 0 3"
  "Line2 ExposureActive 0 3"
  "Line2 ExposureActive 1 3"
  "Line2 Timer1Active 0 3 4"
  "Line2 Timer1Active 0 10 4"
  "Line2 Timer1Active 0 10 20"
  "Line2 Timer1Active 1 2 4"
  "Line2 Timer1Active 1 3 4"
  "Line2 Timer1Active 1 5 4"
  "Line2 Timer1Active 1 10 4"
)

results=()
for i in "${!tests[@]}"; do
  t="${tests[$i]}"
  echo ">>> [$((i+1))/${#tests[@]}] $t   (watch the target)"
  m=$($P --test $t 2>&1 | grep -oP 'Mono8\): \K\S+')
  results+=("$(printf '%-3s %-32s %s' "$((i+1))" "$t" "${m:-ERROR}")")
done

echo; echo "=== SUMMARY (mean DN, Mono8) ==="
printf '%s\n' "${results[@]}"