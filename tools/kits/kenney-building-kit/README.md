# Kenney Building Kit 1.0

[Kenney's Building Kit](https://kenney.nl/assets/building-kit) was released
on 19 June 2024. This subset comes from [the author's OpenGameArt upload](https://opengameart.org/content/building-kit)
of `kenney_building-kit.zip`. The archive SHA-256 is
`b46e4fc873d02dad2ab2153846ede6cc242208e751b778d37f4e75bce23cb2be`.

The 13 GLBs and `Textures/colormap.png` are unmodified files from
`Models/GLB format/`. [License.txt](License.txt) is the included CC0 notice
with line endings and trailing whitespace normalized. The free download
supplies the 2 m wall, doorway, window, floor and roof modules, full stairs,
plating, posts and pipes used here. It needs no vertex colour extension.

`python3 tools/gen_kit_map.py` reads the static root meshes, omits the
optional window insert, applies tints and surface tags, and embeds the one
palette in each assembled map. The browser receives the finished GLB.
