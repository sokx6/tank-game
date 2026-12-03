#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1
export PYTHONPATH="$PWD/league_training/vendor/seedcup-0.4.5-py3-none-any.whl${PYTHONPATH:+:$PYTHONPATH}"

python=.venv/bin/python
stage=league_training/.cache/league_017
run=league_training/runs/league_020
initial=league_training/runs/league_016/self_play/000139264.npz
teacher=league_training/.cache/league_016/zcy-v136-wall-exit.zip
practice="$stage/exchange-practice.npz"
frontier=("$stage/zcy-v163-return-shot-aim.zip"
    "$stage/zcy-v164-dodge-and-reply.zip"
    "$stage/zcy-v165-ladder-motion-forecast.zip")
opponents=(smith_seedcup_aim.zip smith_seedcup_precision_v18.zip
    league_training/.cache/league_010_opponents/zcy-v96-move-and-aim.zip
    league_training/.cache/league_012/zcy-v112-recover-firing-angle.zip
    "$teacher" "$stage/zcy-v139-zone-firing-lanes.zip" "${frontier[@]}")

"$python" -c 'from seedcup.game.rules import RULES_VERSION; assert RULES_VERSION == "2.7-prelim", RULES_VERSION'
for input in "$practice" "$initial" "${frontier[@]}"; do
    if [[ ! -f "$input" ]]; then
        echo "Missing training input: $input" >&2
        exit 1
    fi
done

schedule=(--workers 8 --training-hours 8 --episodes 2000000 --batch-games 32
    --report-every 256 --eval-every 8192 --screen-games 24 --final-eval-games 0)
rollback=(--max-screen-regressions 3 --screen-lr-decay 0.5 --min-learning-rate 0.000005
    --paired-fresh-screens)
final=(--workers 8 --maps 30 --verification-maps 48)

if [[ ${1:-} == smoke ]]; then
    run=$(mktemp -d "$stage/smoke.XXXXXX")
    schedule=(--workers 2 --episodes 4 --batch-games 4 --report-every 4
        --eval-every 4 --screen-games 1 --final-eval-games 0)
    rollback=(--max-screen-regressions 1 --screen-lr-decay 0.5 --min-learning-rate 0.000005
        --paired-fresh-screens)
    final=(--workers 2 --maps 1 --verification-maps 1)
fi

"$python" -u -m league_training.train --device cpu "${schedule[@]}" "${rollback[@]}" \
    --hybrid --official-score --score-tempo --imitation-games 0 --learning-rate 0.000025 \
    --reference-kl-coef 0.1 --gae-lambda 0.985 --score-teacher "$teacher" \
    --practice-data "$practice" --practice-focus both \
    --score-opening-opponents sdk-rookie smith_seedcup_aim \
    --seed 20263122 --rollout-seed 20263123 \
    --initial-weights "$initial" --run-dir "$run" --opponents "${opponents[@]}"

"$python" -u -m league_training.finalize_run --run-dir "$run" "${final[@]}" \
    --seed 20264522 --opponents "${opponents[@]}"
