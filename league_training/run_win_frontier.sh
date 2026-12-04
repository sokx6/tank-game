#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1
export PYTHONPATH="$PWD/league_training/vendor/seedcup-0.4.5-py3-none-any.whl${PYTHONPATH:+:$PYTHONPATH}"

python=.venv/bin/python
run=league_training/runs/league_021
previous=league_training/runs/league_020
stage=league_training/.cache/league_017
teacher=league_training/.cache/league_016/zcy-v136-wall-exit.zip
opponents=(smith_seedcup_aim.zip smith_seedcup_precision_v18.zip
    league_training/.cache/league_010_opponents/zcy-v96-move-and-aim.zip
    league_training/.cache/league_012/zcy-v112-recover-firing-angle.zip
    "$teacher" "$stage/zcy-v139-zone-firing-lanes.zip"
    "$stage/zcy-v163-return-shot-aim.zip" "$stage/zcy-v164-dodge-and-reply.zip"
    "$stage/zcy-v165-ladder-motion-forecast.zip"
    ladder_bot/packages/zcy-v166-motion-forecast.zip ladder_bot/packages/zcy-v174-contested-forecast.zip)

"$python" -c 'from seedcup.game.rules import RULES_VERSION; assert RULES_VERSION == "2.7-prelim", RULES_VERSION'
initial=(--initial-weights "$previous/selected.npz")
schedule=(--episodes 2000000 --workers 8 --batch-games 32 --eval-every 4096 --screen-games 24 --report-every 256)
final=(--workers 8 --maps 32 --verification-maps 64)
hours=8
if [[ ${1:-} == smoke ]]; then
    run=$(mktemp -d "$stage/win-smoke.XXXXXX")
    schedule=(--episodes 4 --workers 2 --batch-games 4 --eval-every 4 --screen-games 1 --report-every 4)
    final=(--workers 2 --maps 1 --verification-maps 1)
elif [[ -f "$run/release_selection.json" ]]; then
    echo "Completed run in $run"
    exit 0
elif [[ -f "$run/latest.pt" ]]; then
    initial=(--resume)
    hours=$("$python" -c 'from pathlib import Path; import sys,time; print(max(0, 8 - (time.time() - Path(sys.argv[1]).stat().st_mtime) / 3600))' "$run/release_baseline.npz")
fi

if [[ $hours != 0 ]]; then
    "$python" -u -m league_training.train --device cpu "${schedule[@]}" --training-hours "$hours" \
        --hybrid --win-rate-objective --score-tempo --win-bonus-points 100 \
        --opponent-prior "$previous/final_evaluation.json" --paired-fresh-screens --rollback-patience 3 \
        --imitation-games 0 --learning-rate 0.000025 --reference-kl-coef 0.1 \
        --rollout-temperature 0.65 --gae-lambda 0.985 --score-teacher "$teacher" \
        --practice-data "$stage/exchange-practice.npz" --practice-focus both \
        --score-opening-opponents sdk-rookie smith_seedcup_aim --final-eval-games 0 \
        --seed 20270241 --rollout-seed 20270242 \
        "${initial[@]}" --run-dir "$run" --opponents "${opponents[@]}"
fi

"$python" -u -m league_training.finalize_run --run-dir "$run" "${final[@]}" \
    --seed 20275241 --opponents "${opponents[@]}"
