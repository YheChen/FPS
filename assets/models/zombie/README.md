# Cold Store horde

The [Zombie Apocalypse Kit](https://quaternius.com/packs/zombieapocalypsekit.html)
and [Zombie model](https://poly.pizza/m/VlXjG0N8Eg) by Quaternius are
[CC0 1.0](License.txt). The [kit input and source hashes](../../../tools/kits/quaternius-zombie)
are kept outside the web package. Run `python3 tools/gen_zombie.py` from
the repository root to regenerate `zombie.glb` offline.

The converter merges the two primitives, embeds the original colour atlas
and maps the kit's Z-up rig to metres with Y up and −Z forward. The skin
has 27 joints, 1,305 vertices and 1,720 triangles. The client varies the
tint and proportions per instance.

Walk, Run_Arms, Punch, HitReact and Death supply five game clips. The
punch reaches forward halfway through its cycle. The sixth clip uses
Jump, Jump_Idle and Jump_Land with reaching arms from Walk. The torso
folds to fit through the opening. The server already carries the zombie
over the sill, so the clip removes the kit's jump height.
