Apollo commit `706a47a9`; each stack is module default (layer 1) + per-vehicle calibration file (layer 2).

| Config family | Stacks | Resolved | Parse errors | Overridden writes | Dead layers | Shadowed overrides | Redundant overrides |
|---|---:|---:|---:|---:|---:|---:|---:|
| vehicle_param | 5 | 5 | 0 | 98 | 4 | 0 | 32 |
| sensor_meta | 5 | 5 | 0 | 0 | 0 | 0 | 0 |
| static_transform | 3 | 3 | 0 | 0 | 0 | 0 | 0 |
| camera | 13 | 13 | 0 | 364 | 11 | 0 | 360 |
| video | 5 | 5 | 0 | 130 | 5 | 0 | 115 |
| velodyne | 9 | 8 | 1 | 99 | 8 | 0 | 94 |
| radar | 1 | 1 | 0 | 27 | 1 | 0 | 27 |
| **total** | 41 | 40 | 1 | 718 | 29 | 0 | 628 |

Stacks that did not resolve:

- `velodyne/velodyne64_conf.pb.txt`: `modules/calibration/data/mkz_example/velodyne_conf/velodyne64_conf.pb.txt:16:25: error: Message type "apollo.drivers.velodyne.Config" has no field named "compensator_channel_name".`
