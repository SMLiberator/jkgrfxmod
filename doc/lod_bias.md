# LOD bias

The optional JKL Thing/template parameter `lodbias=1.0` controls automatic
GPU 3DO simplification and octahedral impostor selection. Child templates
and spawned Things inherit it; placed Things can override it.

```text
city_tree    _decor  model3d=tree.3do lodbias=2.0
parked_car   _decor  model3d=car.3do lodbias=1.5
statue       _decor  model3d=statue.3do lodbias=0.5
```

The effective multiplier is the Thing's value multiplied by the global value
(initially `lod_bias` in jkgm.json, default 1.0). It scales the existing screen
size thresholds, including hysteresis and early impostor eligibility.
Values above 1 switch to lower detail sooner; values below 1 retain detail
longer. Zero is a hard opt-out even in forced debug modes. Positive values
do not affect debug forcing. Setting zero during a fade restores geometry
immediately. Negative or nonfinite values are rejected.

COG verbs:

- `SetThingLODBias(thing, bias)`
- `GetThingLODBias(thing)` returns the local multiplier, or 1 for invalid Things.
- `SetGlobalLODBias(bias)` replaces the current global multiplier.
- `GetGlobalLODBias()` returns the current global multiplier.

Global COG changes last for the game process (including level changes).
Per-Thing values use the existing native template/clone bridge, with Thing
signature checks. The native save format is unchanged: runtime overrides
are not serialized. Template values are reapplied when the native restore
path clones their templates; runtime overrides should be reapplied by COG
after restoration. Native authored GeoSet selection, collision, culling,
atlas resolution and shared mesh/atlas identities are unchanged by the bias.
