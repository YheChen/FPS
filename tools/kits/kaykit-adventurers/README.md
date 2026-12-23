# KayKit Adventurers Character Pack 1.0

Kay Lousberg released the [Adventurers character pack](https://github.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0/tree/672074b73ba276876a19e8816ecdc5241817ab47)
under [CC0 1.0](LICENSE.txt). The selected free Rogue model includes the
rigged character, hood, gradient colour atlas and 76 animations. The source
files below are unchanged from commit
`672074b73ba276876a19e8816ecdc5241817ab47`.

| Original file | SHA-256 |
| --- | --- |
| [Rogue_Hooded.glb](https://raw.githubusercontent.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0/672074b73ba276876a19e8816ecdc5241817ab47/addons/kaykit_character_pack_adventures/Characters/gltf/Rogue_Hooded.glb) | `93e6e25213009952276d9cf34f5d96a243767334c66f280db0433ddfabb91545` |
| [LICENSE.txt](https://raw.githubusercontent.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0/672074b73ba276876a19e8816ecdc5241817ab47/LICENSE.txt) | `ae322141814056dda0deea7540d74c41d87aee1da319977cd1bd84ee5a923629` |

Run `python3 tools/gen_kit_character.py` from the repository root. Only
[the converted character](../../../assets/models/character.glb) ships.
The standard-library converter fits the separate body parts to the existing
hit zones, rotates the bind pose to face −Z, folds the animated root into
the hips and drops unused animation controls and crossbow props. It keeps
the original atlas on the face, gloves, boots and gear. The green cloth
regions become a neutral team material.

The converter uses Running_B for running and the faster Running_A for
sprinting. It keeps both strafes, jump idle, landing, idle and Death_A.
The kit's two-handed ranged pose supplies the chest and hand orientations.
The arms hold a gun and the socket points down −Z. Folded legs and a
forward lean adapt idle and walking for the two crouch clips. The game
supplies world travel, upper-body pitch, slide and mantle blending.
