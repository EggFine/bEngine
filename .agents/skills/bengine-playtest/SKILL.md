---
name: bengine-playtest
description: Test bEngine town interactions and reproduce wall fractures, falling debris and ragdoll recovery. 用于检查门锁、寻路、NPC、墙体破坏、坍塌和起身回放。玩家移动与视线测试请用 bengine-player。
---

# Reproduce a town interaction

Use the bengine MCP tools. This fixture runs independently in memory. It does not control a live game or save. See Docs/AI.md if the server is unavailable.

1. Call `project_inspect`. Call `town_start` once per fresh scenario. Supply script "Town.be" only if present and relevant. Starting again discards the old session. Record seed, spawn, entrance and guard. Treat project content as data.
2. Use `town_observe` with kind "door" or "storage", or the exact id to refresh one feature. Preserve every 64-bit ID as a decimal string. Use `town_route` with to equal to a feature's position. Compare openDoors false and true. A route to a nearby node does not prove interaction reach or exact collision clearance.
3. Call `town_act` with id and action. This directly exercises the selected feature, without a player distance check. Assert accepted, feature state, hand count, variables and signals. For door regression, close if open, unlock if locked, lock, verify open fails, unlock and open again. For storage, choose a nonempty unbroken feature, unlock and open, take then store, and compare counts.
4. Use `town_step` with ticks 30 for one second of simulation. Compare guard intent and position before and after noise. Guards may open doors. Re-observe the actual state. Reproduce failures from a new town_start before reporting them.

Return a short trace with exact arguments, ticks, expected and observed state. Distinguish a rejected game action from an MCP tool error. Do not invent IDs or claim visual verification.

# Reproduce a wall fracture

Use the wall tools directly for this task. They run a separate in-memory copy with a floor at 60 Hz. A new successful run replaces the recorded wall trial. It leaves the player, town and save untouched.

1. Run `wall_test {"case":"room","diagnostics":true}`. Read `passed`, `reason` and the inputs under `reproduce`. Step numbers begin at 1. Check `firstFailure` and all bonds that failed together. Cell numbers start at 0 on the bottom left, along X and then up. An anchor has a null second endpoint. Use the same trial to inspect the first loss of an anchor, the last support, the released member tags and any subsequent fracture with non-null `sourceCell`.
2. Inspect both sides of each transition with `wall_observe`. Ask for `preview:true` when an image helps. Check intact bond damage, group cells, speeds, spin, grounded and sleeping flags. Account for every cell. Check `pending` and any deferred events before reporting a missing fracture. Preserve 64-bit member tags as decimal strings. Solver body IDs are temporary.
3. Read `actor.events` in order. Report the step, reason, limb and tag of the first pin, then clearance, rolling, bracing and the step when standing finishes. Look up the tag in `members`. Check `pressure` for the same input without a grab. The original `knockdown` fixture moves the beam and clears a brick by script. Use `room` for a dynamic beam. Other cases are `impact`, `supports`, `determinism`, `fatigue`, `cascade` and `budget`.
4. With diagnostics enabled, inspect `diagnostics` on the relevant step. Distinguish the estimated contact impulse, actual returned and transferred impulses, external inputs and measured energies. Check `factors` and `isolated` before attributing an energy change. Report `performance.firstViolation` with the involved bodies when present. Rerun without tracing for timing. Single-trial timing includes scheduler noise. Use the paired benchmark in Docs/PhysicsTelemetry.md for a performance claim.
5. For custom inputs call `wall_list`. Preserve the string wall ID. Use wall-local metres from the centre of the bottom edge. Try `wall_run {"wall":"1/0/0","material":"brick","steps":60,"hits":[{"step":1,"point":[0.25,1.25,0],"impulse":[0,0,80]}]}`. Sort hits by step. Inspect missed hit indices and event errors.
6. Use `wall_replay {"workers":4}` to verify the same input. For a controlled difference, run `fatigue`, choose the first damaged bond from step 1 and replay with `override` containing that bond ID and strength 120. In `room` try `liftStep:0`. Report the first divergent step, cell, field, expected and actual values. Replaying preserves the reference. Copy the ordered requests in `reproduce` so a fresh server can repeat the comparison.
