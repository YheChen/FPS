# Voiceover Pack (Fighter)

Kenney's [CC0 voice recordings](https://kenney.nl/assets/voiceover-pack-fighter)
were obtained from the [pack mirror](https://github.com/Mcamento8/open-game-sfx-index/tree/34bbe8b525b5ceff3804915ea745532af11f6055/audio/voiceover-pack-fighter).
The mirror's SOURCES.md links to the original archive.

The seven files retain their source names. FFmpeg 7.1 decoded each Ogg
once with `-ac 1 -ar 24000 -f s16le`. The PCM files here and the runtime
WAVs contain the same samples. Run `python3 tools/gen_music.py` from
the repository root to rebuild all the WAVs without a Vorbis decoder.
