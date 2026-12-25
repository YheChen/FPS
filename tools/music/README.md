# Relay

An original instrumental game soundtrack created for FPS with OpenAI
Sound. The 54-second source contains a restrained electronic menu bed,
muted percussion, strings, brass and short transitions. The game uses
excerpts with a crossfaded loop seam and level-matched endings.
The unedited WAV and private generation state stay outside the repository.

`relay.pcm` is the downmix of that WAV to mono signed 16-bit little-endian
samples at 24 kHz. It was prepared with FFmpeg 7.1 using
`-ac 1 -ar 24000 -f s16le`. No model or encoder is required to reproduce
the shipped audio. Run `python3 tools/gen_music.py` and verify the output
with `python3 tools/gen_music.py --check`.
