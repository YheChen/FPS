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
