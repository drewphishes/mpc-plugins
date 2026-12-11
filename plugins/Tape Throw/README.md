# dBerg Tape Throw

A boom bap tape echo for the MPC. Each repeat comes back darker, thinner and a little warped, the way an old tape delay sounds on a horn stab or a vocal throw.

## MPC Sample (Knob FX)

| Knob | Normal | With SHIFT |
|---|---|---|
| 1 | **Time**: Slap (90 ms), 1/16, 1/8T, 1/8, 1/8D, 1/4T, 1/4, 1/4D, 1/2 (synced to the MPC tempo) | **Age**: darker and thinner repeats, more drive; above 60 % adds 12-bit crunch to the echoes |
| 2 | **Feedback**: 0–110 %. Past 100 % it spins out for a long time instead of blowing up | **Wobble**: wow and flutter, so the repeats drift in pitch |
| 3 | **Mix**: dry stays full up to 50 %, the echo is full from 50 % | **Duck**: pulls the echoes down while the dry sound plays |

The MPC Sample loads the first program ("Tape Throw": 1/4, 50 % feedback, 45 % mix, Age 30, Wobble 45, Duck 0).

v1.1: louder echoes, much deeper wobble, stereo swirl (two tape heads wobbling in opposite directions), gentler darkening per repeat, Duck off by default.

## Other MPCs

Same plugin as an insert effect, with an edit page and these programs: Tape Throw, Premo Throw, Horn Echo, Drunk 16ths, Slapback, Spin-out, Dusty Dub.

## Notes

- One tape loop read by two heads: the echoes swirl left and right; the dry signal keeps its stereo.
- Turning Time while echoes are playing bends their pitch, like changing tape speed.
- At high Age, the loop loses so much that even 110 % feedback dies away; use lower Age for endless spin-outs.
- CPU: one delay line, two one-pole filters, a saturator and two LFOs. Very light.
- Licence: MIT. Built with the MPC Plugin SDK (MIT); no borrowed DSP.
