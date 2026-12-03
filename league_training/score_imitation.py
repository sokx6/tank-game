"""Teacher supervision for score-oriented PPO, used only during training."""

import hashlib

import numpy as np
import torch
from torch.nn import functional as F

from rl_policy import ACTIONS, FORWARD_VALUES, OBS_SIZE
from league_training.policy import CLOSE_EXCHANGE, DUEL_OBS_SIZE, SHELL_RISK, ZONE_MARGIN


def action_loss(joint_log, observations, labels, safe_drives=None, *, fire_supervision=None):
    # The learner's fire bit during reload controls aim assist. Only supervise
    # that head when a physical shot is possible. Movement is labelled every tick.
    by_move_and_fire = joint_log.reshape(len(labels), -1, 2)
    move_log = by_move_and_fire.logsumexp(dim=2)
    if safe_drives is None:
        movement = F.nll_loss(move_log, labels // 2)
    else:
        by_drive_turn = move_log.reshape(len(labels), len(FORWARD_VALUES), -1)
        num_turns = by_drive_turn.shape[2]
        exact_drive = F.one_hot(labels // (2 * num_turns), len(FORWARD_VALUES)).bool()
        allowed = torch.where(safe_drives.any(1, keepdim=True), safe_drives, exact_drive)
        # Drive and turn are independent policy heads. On discriminating
        # frames all drives that clear the shot at the reference turn earn credit.
        drive_log = by_drive_turn.logsumexp(2)
        drive_loss = -drive_log.masked_fill(~allowed, -torch.inf).logsumexp(1).mean()
        movement = drive_loss + F.nll_loss(by_drive_turn.logsumexp(1), (labels // 2) % num_turns)
    fire = F.nll_loss(by_move_and_fire.logsumexp(dim=1), labels % 2, reduction="none")
    ready = observations[:, 5] <= (0.10001 / 1.5)
    teach_fire = ready if fire_supervision is None else ready & fire_supervision
    loss = movement + (fire * teach_fire).sum() / teach_fire.sum().clamp_min(1)
    if observations.shape[1] == DUEL_OBS_SIZE:
        # Turning 1 bin off the teacher's angle costs 1.8 degrees. A full
        # opposite turn costs 36. Exact-class cross entropy treats both alike.
        turns = by_move_and_fire.reshape(len(labels), len(FORWARD_VALUES), -1, 2).logsumexp(dim=(1, 3))
        bins = torch.arange(turns.shape[1], device=labels.device)
        distance = (bins[None, :] - ((labels // 2) % len(bins))[:, None]).abs() / (len(bins) - 1)
        closing = observations[:, CLOSE_EXCHANGE] * ready
        loss = loss + ((turns.exp() * distance).sum(1) * closing).sum() / closing.sum().clamp_min(1)
    return loss


class PracticeExamples:
    def __init__(self, dataset, teacher, device, focus=None):
        teacher_hash = hashlib.sha256(teacher.read_bytes()).hexdigest()
        with np.load(dataset, allow_pickle=False) as data:
            if data["teacher_sha256"].item() != teacher_hash:
                raise ValueError("practice labels were produced by a different teacher archive")
            obs, actions, tiers, validation = (data[k] for k in ("observations", "actions", "tiers", "validation"))
            drives = data.get("safe_drives")
            openings = data.get("fast_openings")
            duel_moves = data.get("duel_moves")
            map_ids = data.get("map_ids")
        if (obs.ndim != 2 or obs.shape[0] != len(actions) or obs.shape[1] not in (OBS_SIZE, DUEL_OBS_SIZE)
                or actions.shape != tiers.shape or tiers.shape != validation.shape
                or validation.dtype != np.bool_ or np.any((actions < 0) | (actions >= len(ACTIONS)))):
            raise ValueError("invalid practice observation or action arrays")
        self.duel = obs.shape[1] == DUEL_OBS_SIZE
        focus_openings = focus in ("opening", "both")
        focus_duels = focus in ("duel", "both")
        if focus_openings and (openings is None or map_ids is None or map_ids.shape != actions.shape):
            raise ValueError("opening supervision requires a replay dataset with map IDs and fast openings")
        if focus_duels and (duel_moves is None or duel_moves.dtype != np.bool_
                            or duel_moves.shape != (len(actions), len(ACTIONS) // 2)):
            raise ValueError("duel supervision requires a replay dataset with joint move labels")
        self.safe_drives = None
        if drives is not None or openings is not None:
            if (drives is None or openings is None or drives.dtype != np.bool_ or openings.dtype != np.bool_
                    or drives.shape != (len(actions), len(FORWARD_VALUES)) or openings.shape != actions.shape):
                raise ValueError("invalid replay movement labels")
            self.safe_drives = torch.as_tensor(drives, device=device)
            dodge = drives.any(axis=1)
        self.observations = torch.as_tensor(obs, dtype=torch.float32, device=device)
        self.actions = torch.as_tensor(actions, dtype=torch.long, device=device)
        self.train_groups = []
        self.valid_groups = []
        self.opening_groups = []
        self.duel_groups = []
        self.joint_moves = torch.as_tensor(duel_moves, device=device) if focus_duels else None
        joint_labelled = duel_moves.any(axis=1) if focus_duels else np.zeros(len(actions), dtype=bool)
        if focus_duels and not (joint_labelled & ~validation).any():
            raise ValueError("no joint combat labels in training maps")
        for tier in range(4):
            train = np.flatnonzero((tiers == tier) & ~validation)
            valid = np.flatnonzero((tiers == tier) & validation)
            if not len(train) or not len(valid):
                raise ValueError(f"missing training or held-out examples for tier {tier}")
            if focus_openings and tier < 2:
                opening = train[openings[train]]
                if not len(opening):
                    raise ValueError(f"no fast opening labels on training maps for tier {tier}")
                _, map_indices, counts = np.unique(map_ids[opening], return_inverse=True, return_counts=True)
                self.opening_groups.append((torch.as_tensor(opening, device=device),
                                            torch.as_tensor(1.0 / counts[map_indices], dtype=torch.float32, device=device)))
                train = train[~openings[train]]
            if focus_duels:
                combat = train[joint_labelled[train]]
                if len(combat):
                    self.duel_groups.append(torch.as_tensor(combat, device=device))
                    train = train[~joint_labelled[train]]
            if not len(train):
                raise ValueError(f"no general practice examples left for tier {tier}")
            groups = [train]
            if self.duel:
                ready_close = (obs[train, CLOSE_EXCHANGE] > 0) & (obs[train, 5] <= 0.10001 / 1.5)
                threatened = (obs[train, SHELL_RISK] > 0) | (obs[train, ZONE_MARGIN] < 0.25)
                groups = [train, train, train[ready_close], train[threatened]]
                if self.safe_drives is not None:
                    groups[1] = train[openings[train] if tier < 2 else dodge[train]]
            self.train_groups.append([torch.as_tensor(g if len(g) else train, device=device) for g in groups])
            self.valid_groups.append(torch.as_tensor(valid, device=device))
        self.signature = {"teacher": teacher.name, "teacher_sha256": teacher_hash,
                          "dataset_sha256": hashlib.sha256(dataset.read_bytes()).hexdigest()}
        if focus:
            self.signature["focus"] = focus
        print(f"Practice supervision: {len(actions):,} frames, {int(validation.sum()):,} on held-out maps, "
              f"teacher={teacher.name}.", flush=True)
        if self.safe_drives is not None:
            self.dodge_validation = torch.as_tensor(np.flatnonzero(validation & dodge), device=device)
            print(f"Training split: {(~validation & dodge).sum():,} reload dodge frames and "
                  f"{(~validation & openings).sum():,} fast opening actions.", flush=True)
        if focus:
            print(f"Focused supervision: {sum(len(indices) for indices, _ in self.opening_groups):,} fast opening frames, "
                  f"{sum(len(indices) for indices in self.duel_groups):,} joint combat frames.", flush=True)

    def sample(self, per_tier, *, include_drive_masks=False):
        sampled = []
        for groups in self.train_groups:
            for i, group in enumerate(groups):
                size = per_tier // len(groups) + int(i < per_tier % len(groups))
                sampled.append(group[torch.randint(len(group), (size,), device=group.device)])
        indices = torch.cat(sampled)
        batch = self.observations[indices], self.actions[indices]
        if include_drive_masks:
            masks = self.safe_drives[indices] if self.safe_drives is not None else None
            return *batch, masks
        return batch

    def focused_loss(self, model):
        loss = 0.0
        if self.opening_groups:
            indices = torch.cat([
                group[torch.multinomial(weights, 32, replacement=True)]
                for group, weights in self.opening_groups
            ])
            obs, labels = self.observations[indices], self.actions[indices]
            logs, _ = model(obs)
            # A recorded shot confirms intent. Silence can also be a veto by gunnery.
            loss += action_loss(logs, obs, labels, fire_supervision=labels % 2 == 1)
        if self.duel_groups:
            indices = torch.cat([
                group[torch.randint(len(group), (32,), device=group.device)] for group in self.duel_groups
            ])
            logs, _ = model(self.observations[indices])
            move_log = logs.reshape(len(indices), -1, 2).logsumexp(2)
            loss -= move_log.masked_fill(~self.joint_moves[indices], -torch.inf).logsumexp(1).mean()
        return loss

    def warm_start(self, model, steps):
        optimizer = torch.optim.Adam(model.parameters(), lr=0.0003)
        before = self.validation_loss(model)
        best = before
        best_state = {k: p.detach().clone() for k, p in model.state_dict().items()}
        for step in range(1, steps + 1):
            obs, labels, masks = self.sample(128, include_drive_masks=True)
            joint, _ = model(obs)
            loss = action_loss(joint, obs, labels, masks)
            optimizer.zero_grad(set_to_none=True)
            loss.backward()
            optimizer.step()
            if step % 100 == 0 or step == steps:
                valid = self.validation_loss(model)
                if valid < best:
                    best = valid
                    best_state = {k: p.detach().clone() for k, p in model.state_dict().items()}
        model.load_state_dict(best_state)
        print(f"Practice warm start: {steps} updates, held-out teacher loss {before:.3f} -> {best:.3f}.", flush=True)

    @torch.no_grad()
    def validation_loss(self, model):
        tier_losses = []
        for group in self.valid_groups:
            # Fixed evenly spaced frames from each tier keep screens comparable.
            indices = group[::max(1, (len(group) + 1023) // 1024)]
            obs = self.observations[indices]
            joint_log, _ = model(obs[:, :model.w1.shape[0]])
            masks = self.safe_drives[indices] if self.safe_drives is not None else None
            tier_losses.append(action_loss(joint_log, obs, self.actions[indices], masks))
        return torch.stack(tier_losses).mean().item()

    @torch.no_grad()
    def held_out_drive_rate(self, model):
        if self.safe_drives is None or not len(self.dodge_validation):
            return None
        correct = 0
        for indices in self.dodge_validation.split(1024):
            joint, _ = model(self.observations[indices, :model.w1.shape[0]])
            drive = joint.reshape(len(indices), len(FORWARD_VALUES), -1).logsumexp(2).argmax(1)
            correct += self.safe_drives[indices, drive].sum().item()
        return correct / len(self.dodge_validation)
