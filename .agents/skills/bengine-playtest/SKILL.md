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

1. For a regression call `wall_test` with case `impact`, `supports`, `knockdown` or `determinism`. Check `passed`, `reason` and the actual sequence of events. In knockdown, check when the actor fell, was blocked, retried and stood. The fixture moves the beam and clears a brick.
2. For custom inputs call `wall_list`. Preserve the wall ID as a string. Use the listed size and a local point in metres from the centre of the bottom edge. Example for the lab wall only, `wall_run {"wall":"1/0/0","steps":120,"hits":[{"step":1,"point":[0.25,1.25,0],"impulse":[0,0,160]}]}`. Sort hits by step. Check missed hit indices and event errors.
3. Use `wall_observe` before and after a fracture. Check broken bonds, support counts, group membership, grounded and sleeping states. Request preview true for a PNG. Block indices run from zero at the bottom left along X, then up. Steps begin at one.
4. Call `wall_replay` with workers 2 and check matched. To diagnose a change, repeat with override containing a broken bond ID from the trace and a different strength in Ns. Report the first divergent step, cell, field, expected and actual values. Replaying preserves the reference. Include the original input so a new server can reproduce it.
