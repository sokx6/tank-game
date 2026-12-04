#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1
python=.venv/bin/python
stage=league_training/.cache/league_015
prior=league_training/.cache/league_014
experiments=league_training/runs/league_015_experiments
release=league_training/runs/league_015
initial=league_training/runs/league_013/selected.npz
teacher=league_training/.cache/league_012/zcy-v112-recover-firing-angle.zip
opponents=(smith_seedcup_aim.zip smith_seedcup_precision_v18.zip league_training/.cache/league_010_opponents/zcy-v96-move-and-aim.zip "$teacher")
opening_opponents=(sdk-rookie smith_seedcup_aim)
workers=8
trial_games=30000
screen_every=8192
screen_maps=16
test_maps=48
if [[ ${1:-} == smoke ]]; then
    experiments=$(mktemp -d "$stage/smoke.XXXXXX")
    workers=2
    trial_games=4
    screen_every=4
    screen_maps=1
    test_maps=1
fi

prepare() {
    local focus=$1
    local dataset="$stage/$focus.npz"
    local replay_flags=()
    if [[ $focus != duel && -d "$stage/basic_replays" ]]; then
        replay_flags+=(--replays "$stage/basic_replays")
    fi
    if [[ $focus != opening ]]; then
        replay_flags+=(--replay-duel)
    fi
    if [[ ! -f $dataset ]]; then
        "$python" -u -m league_training.practice_teacher --workers "$workers" --team-id 80 --teacher "$teacher" \
            --replays "$prior/practice" "${replay_flags[@]}" --duel-control --replay-aim --replay-movement \
            --opening-maps 128 --output "$dataset"
    fi
}

train() {
    local run=$1 dataset=$2
    shift 2
    local start=(--initial-weights "$initial")
    if [[ -f "$run/latest.pt" ]]; then
        start=(--resume)
    fi
    "$python" -u -m league_training.train --device cpu --workers "$workers" --batch-games 32 \
        --report-every 256 --eval-every "$screen_every" --screen-games "$screen_maps" --final-eval-games 0 \
        --hybrid --official-score --imitation-games 0 --learning-rate 0.000075 --reference-kl-coef 0.035 --gae-lambda 0.985 \
        --score-teacher "$teacher" --practice-data "$dataset" --seed 20263115 --rollout-seed 20263116 \
        "${start[@]}" --run-dir "$run" --opponents "${opponents[@]}" \
        --score-opening-opponents "${opening_opponents[@]}" "$@"
}

evaluate() {
    local run=$1 weights=$2 games=$3
    "$python" -u -m league_training.train --evaluate-only --device cpu --workers "$workers" \
        --hybrid --sdk-rookie --opponents "${opponents[@]}" --evaluation-weights "$weights" \
        --episodes "$games" --seed 20263515 --final-eval-games "$test_maps" --run-dir "$run"
}

for focus in control opening duel; do
    run="$experiments/$focus"
    if [[ -f "$run/final_evaluation.json" && -f "$run/league_015_$focus.zip" ]]; then
        continue
    fi
    printf '\nStarting %s trial, %s games.\n' "$focus" "$trial_games"
    if [[ $focus == control ]]; then
        train "$run" "$prior/practice.npz" --episodes "$trial_games"
    else
        prepare "$focus"
        train "$run" "$stage/$focus.npz" --episodes "$trial_games" --practice-focus "$focus"
    fi
    evaluate "$run" "$run/latest.npz" "$trial_games"
    "$python" -m league_training.package --checkpoint "$run/latest.npz" --hybrid --output "$run/league_015_$focus.zip"
done
if [[ ! -f "$experiments/start/final_evaluation.json" ]]; then
    evaluate "$experiments/start" "$initial" 0
fi
focus=$("$python" -m league_training.compare_focus "$experiments" --opening-opponents "${opening_opponents[@]}")
cat "$experiments/comparison.json"
printf '\nLocal comparison result: %s.\n' "$focus"
if [[ $focus == none || ${1:-} == smoke ]]; then
    exit 0
fi

prepare "$focus"
printf '\nStarting eight-hour training with %s supervision.\n' "$focus"
train "$release" "$stage/$focus.npz" --practice-focus "$focus" --training-hours 8 --episodes 2000000
"$python" -u -m league_training.finalize_run --run-dir "$release" --workers "$workers" \
    --maps 30 --verification-maps 48 --seed 20264515 --opponents "${opponents[@]}"
