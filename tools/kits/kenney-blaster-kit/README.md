# Kenney Blaster Kit 2.1

The [Blaster Kit](https://kenney.nl/assets/blaster-kit) is by Kenney.
This subset comes from [Kenney’s OpenGameArt upload](https://opengameart.org/content/blaster-kit).
The [2.1 archive](https://opengameart.org/sites/default/files/kenney_blaster-kit_2.1.zip)
has SHA-256 `91e3093e95427d59625e7e2ce2d0399b861600160fd0b4ada7714796b67cea8c`.

The GLBs and `Textures/colormap.png` are unchanged from `Models/GLB format/`.
[License.txt](License.txt) is the included CC0 notice with whitespace and
line endings normalized.

The free kit gives each gun a distinct silhouette while using the same
low-poly style and small palette textures as the Kenney map kits.

| Weapon | Source | Identifying feature |
| --- | --- | --- |
| Rifle | `blaster-d.glb` | Open stock and magazine |
| SMG | `blaster-n.glb` | Compact frame |
| Shotgun | `blaster-l.glb` | Side-by-side barrels |
| Sniper | `blaster-f.glb` | Long barrel and separate scope |
| Pistol | `blaster-c.glb` | Short slide |
| LMG | `blaster-p.glb` | Stacked barrels and feed box |
| Launcher | `blaster-h.glb` | Wide tube |

Run `python3 tools/gen_weapons.py` from the repository root. It bakes the
magazine and scope transforms, aligns each grip and bore, and groups
triangles by finish so equipped skins can recolour individual parts.
The default finish samples the original palette embedded in each output.
The muzzle sits 18 mm ahead of the front face, centred between the bores
for paired barrels. Six guns get a front post and split rear sight seated
on the actual mesh. The sniper keeps its scope and zoom. The kit has no
knife, so the original generated knife stays in the arsenal.
