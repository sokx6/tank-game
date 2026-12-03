#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1
# Use the public 2.7 simulator for this run. The competition ZIP uses the SDK
# installed by the evaluator and includes only the bot and its weights.
export PYTHONPATH="$PWD/league_training/vendor/seedcup-0.4.5-py3-none-any.whl${PYTHONPATH:+:$PYTHONPATH}"

python=.venv/bin/python
stage=league_training/.cache/league_017
run=league_training/runs/league_017
teacher=league_training/.cache/league_016/zcy-v136-wall-exit.zip
initial=${1:-league_training/runs/league_016/self_play/000139264.npz}
opponents=(smith_seedcup_aim.zip smith_seedcup_precision_v18.zip
    league_training/.cache/league_010_opponents/zcy-v96-move-and-aim.zip
    league_training/.cache/league_012/zcy-v112-recover-firing-angle.zip
    "$teacher" "$stage/zcy-v139-zone-firing-lanes.zip")

"$python" -c 'from seedcup.game.rules import RULES_VERSION; assert RULES_VERSION == "2.7-prelim", RULES_VERSION'
if [[ ! -f "$stage/exchange-practice.npz" ]]; then
    "$python" -u -m league_training.practice_teacher --workers 8 --team-id 80 --teacher "$teacher" \
        --replays league_training/.cache/league_014/practice --replays league_training/.cache/league_015/basic_replays \
        --replays league_training/.cache/league_016/practice --replays "$stage/practice" \
        --duel-control --replay-aim --replay-movement --replay-duel --opening-maps 192 \
        --output "$stage/exchange-practice.npz"
fi

"$python" -u -m league_training.train --device cpu --workers 8 --training-hours 8 --episodes 2000000 \
    --batch-games 32 --report-every 256 --eval-every 8192 --screen-games 16 --final-eval-games 0 \
    --hybrid --official-score --score-tempo --imitation-games 0 --learning-rate 0.000075 \
    --reference-kl-coef 0.035 --gae-lambda 0.985 --score-teacher "$teacher" \
    --practice-data "$stage/exchange-practice.npz" --practice-focus both \
    --score-opening-opponents sdk-rookie smith_seedcup_aim --seed 20263117 --rollout-seed 20263118 \
    --initial-weights "$initial" --run-dir "$run" --opponents "${opponents[@]}"
exec "$python" -u -m league_training.finalize_run --run-dir "$run" --workers 8 \
    --maps 30 --verification-maps 48 --seed 20264517 --opponents "${opponents[@]}"
