# Quaternius Zombie Apocalypse Kit

[Quaternius](https://quaternius.com/packs/zombieapocalypsekit.html) published
the [animated Zombie](https://poly.pizza/m/VlXjG0N8Eg) under
[CC0 1.0](../../../assets/models/zombie/License.txt). This folder contains
only the polygon-reduced model from that release. The mesh, rig, atlas and
motion clips are embedded. The browser only downloads the converted
[game model](../../../assets/models/zombie/README.md).

Recreate the intermediate from this folder if replacing the kit input.
The game converter runs offline and does not need Node.

```sh
curl -fL https://static.poly.pizza/c4002f69-6979-42e8-ad6e-2f4e14fc3a9d.glb -o source.glb
npx --yes gltfpack@1.3.0 -i source.glb -o Zombie.glb -si 0.22 -se 0.015 -noq -af 0 -ac -kn
shasum -a 256 source.glb Zombie.glb
```

| File | SHA-256 |
| --- | --- |
| source.glb | `3afd2837b117f264afd037a350759b96d6f837fc9b381cca35cf6796b4bab09d` |
| Zombie.glb | `27dbc9e482c0d7cd6a33e108f6108ea6cde4ea91d1ff6ea6a7d61ebee25b552a` |
