# dBerg Dust Shot

Drive, room reverb, 12-bit crush and a DJ filter in one insert. Put it on a horn stab (or any one-shot), echo it out by hand with 16 Levels / velocity, and every hit sounds like it came off a dusty record.

Order: Drive -> Reverb -> Crush -> Tone. The reverb comes before the crush, so the room tail gets crunchy too, like a sample of a record that already had the room on it.

## MPC Sample (Knob FX)

| Knob | Normal | With SHIFT |
|---|---|---|
| 1 | **Crush**: 0 clean, 50 about 12-bit / 26 kHz (SP-1200 / MPC60), 100 8-bit / 10 kHz | **Drive**: saturation before everything, level-compensated |
| 2 | **Tone**: middle = flat, left = darker (low-pass), right = thinner (high-pass) | **Size**: small room to big hall; bigger is longer and darker |
| 3 | **Verb**: how much room | **Mix**: dry/processed |

The MPC Sample loads the first program, "Dust Shot": Crush 50, Tone -25, Verb 30, Drive 30, Size 40, Mix 100.

## Other MPCs

Programs: Dust Shot, SP Grit, Basement Room, Thin & Wet, Big Hall Horn, 8-Bit Smash, Clean Room.

Licence: MIT. The reverb is a Freeverb-style design written from scratch for this plugin.

## v1.2

- Basement Crunch (the MPC Sample default) now has Swirl at 65.
- New **Bits** (16 -> 4) and **Rate** (44.1 -> 4 kHz) controls on the Live II page. Crush is a macro for both; when Crush and Bits/Rate disagree, the crunchier setting wins. Leave Bits at 16 and Rate at 44.1 to let Crush do it all.
- New Live II preset: Lo-Fi 22k (12-bit / 22 kHz, the classic early-sampler pair).

Live II page (Q-Link rows): Crush, Bits, Rate, Drive / Tone, Swirl, Verb, Size / Mix, Volume.
