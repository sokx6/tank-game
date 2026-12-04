#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1

python=.venv/bin/python
stage=league_training/.cache/league_016
run=league_training/runs/league_016
teacher="$stage/zcy-v136-wall-exit.zip"
initial=league_training/runs/league_015_experiments/opening/latest.npz
opponents=(smith_seedcup_aim.zip smith_seedcup_precision_v18.zip
    league_training/.cache/league_010_opponents/zcy-v96-move-and-aim.zip
    league_training/.cache/league_012/zcy-v112-recover-firing-angle.zip "$teacher")
schedule=(--workers 8 --training-hours 8 --episodes 2000000 --batch-games 32
    --report-every 256 --eval-every 8192 --screen-games 16)
final=(--workers 8 --maps 30 --verification-maps 48)

if [[ ${1:-} == smoke ]]; then
    run=$(mktemp -d "$stage/smoke.XXXXXX")
    schedule=(--workers 2 --episodes 8 --batch-games 4 --report-every 4 --eval-every 8 --screen-games 1)
    final=(--workers 2 --maps 1 --verification-maps 1)
fi

if [[ ! -f "$stage/practice.npz" ]]; then
    "$python" -u -m league_training.practice_teacher --workers 8 --team-id 80 --teacher "$teacher" \
        --replays league_training/.cache/league_014/practice --replays league_training/.cache/league_015/basic_replays \
        --replays "$stage/practice" --duel-control --replay-aim --replay-movement --opening-maps 192 \
        --output "$stage/practice.npz"
fi

"$python" -u -m league_training.train --device cpu "${schedule[@]}" --final-eval-games 0 \
    --hybrid --official-score --score-tempo --imitation-games 0 --learning-rate 0.000075 \
    --reference-kl-coef 0.035 --gae-lambda 0.985 --score-teacher "$teacher" --practice-data "$stage/practice.npz" \
    --practice-focus opening --score-opening-opponents sdk-rookie smith_seedcup_aim \
    --seed 20263116 --rollout-seed 20263117 --initial-weights "$initial" --run-dir "$run" \
    --opponents "${opponents[@]}"
exec "$python" -u -m league_training.finalize_run --run-dir "$run" "${final[@]}" \
    --seed 20264516 --opponents "${opponents[@]}"
