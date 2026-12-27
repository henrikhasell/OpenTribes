# Evidence: ShapeBase first bodies and join scoping

Firestorm CTF, each server joined by a vanilla retail client, slot 1 of
`scripts/harness.py`. Captures decoded with `tools/wireshark/t2.lua`
(a copy that prints integer values exactly) and paired by class and
datablock.

- `ghosts-before.txt`: retail server vs `fix/particle-emitters` (a10fc9ec).
- `ghosts-after.txt`: retail server vs `fix/retail-ghost-parity`.

Before: OpenTribes scoped 8 of retail's 16 base objects (one base), and every
Item, StaticShape, WayPoint, MissionMarker and the Camera differed.

After: all 20 ghosts retail scopes at join are scoped. Item 704, the
ForceFieldBare and FireballAtmosphere bodies, the Camera, the waypoints and the
mission markers are identical. The remaining differences are the last bit of a
float in a yaw or rotation word (Item 975 node 10, StaticShape node 6,
ParticleEmissionDummy 53 nodes 7 and 12), which comes from retail's x87 matrix
and quaternion conversions and is a separate follow-up.
