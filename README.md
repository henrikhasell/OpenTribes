# Evidence: audio, effect, trigger and light datablocks

Firestorm CTF, each server joined by a vanilla retail client. Captures decoded
with `tools/wireshark/t2.lua` (a copy that prints integer values exactly);
bodies aligned by class sequence with ids masked.

- `datablocks-before.txt`: retail server vs `fix/particle-emitters` (a10fc9ec).
- `datablocks-after.txt`: retail server vs `fix/retail-datablock-parity`.

| Class | Before (differing / total) | After |
|---|---|---|
| AudioDescription | 12 / 13 | 0 / 13 |
| EffectProfile | 65 / 162 | 0 / 162 |
| AudioEnvironment | 3 / 3 | 0 / 3 |
| StaticShapeData | 5 / 53 | 0 / 53 |
| TriggerData | 11 / 11 | 0 / 11 |
| RunningLightData | 11 / 11 | 0 / 11 |
| AudioProfile | 11 / 485 | 11 / 485 |

The 11 AudioProfiles that still differ are a retail quirk that can't be reproduced.
Retail's `AudioProfile::packData` (`0x0040c731`) passes the effect pointer to
`writeFlag` as its bool argument, so only the pointer's low byte counts. A
profile whose EffectProfile happens to sit at an address ending in `00` goes
out with no effect, for example ChaingunDryFireSound. That depends on retail's
heap layout.

Entries listed as extra or missing come from the `SinglePlayerGame.cs` datablocks
arriving at a different place in the list, which is a separate change.
