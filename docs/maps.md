# Authoring arenas

A map is a self-contained GLB in metres, with +Y up. Use
`python3 tools/gen_arena.py` to regenerate arena01–04. The server, replay,
practice mode and client use flattened world transforms. Keep the play
area enclosed, including the paths a player can reach by jumping.

| Mesh node name | Drawn | Stops a player | Stops a ray | Can support a nav floor |
| --- | --- | --- | --- | --- |
| `vis_` prefix | yes | no | no | no |
| `col_` prefix | no | yes | yes | yes |
| `clip_` prefix | no | yes | no | no |
| anything else | yes | yes | yes | yes |

Pair a detailed `vis_` model with a simpler `col_` hull. Put the surface on
the **hull material**. Use `clip_` to close a boundary or smooth a snag,
keeping the barrier thin enough that its walls cover the blocked nav cells.
An empty `kill_height` node sets the height in world metres below which
players die and dropped flags return. Omit it for −20 m.

On a material, set `"extras": {"surface": "wood"}`. Unknown names and
duplicate or non-string values fail loading. Materials without the property
use `default`. Multiply distance inside the solid by the cost before
subtracting it from the weapon's penetration budget.

| Surface | Cost per metre |
| --- | ---: |
| glass | 0.2 |
| wood | 0.6 |
| default or metal | 1 |
| dirt | 2 |
| brick | 8 |
| concrete | 12 |

Metal leaves a metal impact mark. Other materials currently share the
concrete mark. Weapon-specific damage retention and exit limits still apply.

## Materials and lighting

Try `--map maps/showcase.glb --run-seconds 30 --fixed-yaw 0` on the client.
The enclosed rooftop is a practice scene outside the server rotation.

Share one glTF mesh across repeated nodes. On load the client places
opaque and masked pieces into 20 m cells by their world-space centre and
merges each material separately. Culling tests their actual bounds against
each view so a large wall extending beyond its cell remains visible.
`MASK` tests texture alpha times the base factor against `alphaCutoff`
(default 0.5) in both passes. Give `BLEND` panes separate nodes for sorting.
They draw after the sky, back to front, with depth writes disabled, and cast
no shadows. `emissiveFactor` adds light to the material before bloom.

The active scene can supply any subset of these defaults in `extras`.
Colours are linear RGB in [0, 1]. Sun rays travel along `sun_direction`.
The direction must be nonzero. The sun intensity scales the direct light.

```json
{
  "lighting": {
    "sun_direction": [-0.4, -1.0, -0.3],
    "sun_color": [1.0, 0.97, 0.9],
    "sun_intensity": 1.0,
    "ambient": [0.20, 0.22, 0.26],
    "horizon_color": [0.38, 0.44, 0.54],
    "zenith_color": [0.09, 0.18, 0.40],
    "ground_color": [0.13, 0.13, 0.14],
    "sky_sun_color": [1.0, 0.94, 0.82]
  }
}
```

Use `KHR_lights_punctual` point and spot lights for fixtures. Spots point
along local −Z. Each frame uses the eight nearest lamps, breaking ties in
node order. Lamp light falls off with squared distance, fades to zero at
the optional range and passes through walls. Only the sun casts shadows.
