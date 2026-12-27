# Evidence: lightning, station effect, turret and vehicle datablocks

Firestorm CTF joins with a vanilla retail client; decoded with
`tools/wireshark/t2.lua` (integer values printed exactly), aligned by class.

- `datablocks-before.txt`: retail vs `fix/retail-datablock-parity` (#406).
- `datablocks-after.txt`: retail vs `fix/retail-datablock-parity-2`.

| Class | Before (differing / total) | After |
|---|---|---|
| LightningData | 1 / 1 (sent empty) | 0 / 1 |
| StationFXVehicleData | 1 / 1 (sent as zeros) | 0 / 1 |
| StationFXPersonalData | 1 / 1 | 0 / 1 |
| TurretData | 1 / 10 | 0 / 10 |
| WheeledVehicleData | 1 / 1 | 0 / 1 |
| FlyingVehicleData | 3 / 3 | 1 / 3 |
| HoverVehicleData | 2 / 2 | 2 / 2 |

The three vehicle bodies that still differ do so only at nodes 76 to 78, the
second `damageEmitterOffset`. Retail's VehicleData constructor never sets that
array, so an entry the script leaves out goes out as whatever was in memory:
78 55 58 for the Shrike, 930 1631 1 for the Wildcat, and 0x80808080 words for
the tank. OpenTribes sends zeros there. Retail's values depend on its heap, so
they can't be reproduced.
