# Drum Lab — parameter list (FROZEN at Milestone 2, 2026-11-14)

Ids and order below are **permanent**. Later milestones only **append** (Dust, Lo-Fi, Stereo,
Auto Gain, analyzer/curve display columns, live dB digit strips). The M1 probe parameters were
removed at M2; no project anyone keeps used them.

Sources: the master spec (pasted by the user 2026-11-14; §4 Saturation, §5 Compression, §6 EQ,
§12 Master) and `drum-lab-feasibility.md`. Where they left a detail open, the choice is marked
*(chosen)*.

Reconciled decisions:
- Saturation types: the spec's **Tape, Console, Sampler** plus the user's picks **Tube,
  Transistor, Clip** (6 types; a choice list cannot grow later without breaking saved projects).
- EQ bands have fixed types, except Low (Shelf/Bell) and High (Shelf/Bell) as the spec requires.
- Each module has a macro for the overview page's large knob: Saturation **Amount**, Comp
  **Amount**, EQ **Depth**. (Dust Amount and the Lo-Fi macro come with M3.)

Display parameters (written by the plugin, shown live) are automatable on purpose (the MPC only
redraws automatable parameters) and are never stored in presets.

## Master (0–4)

| # | id | Name | Range | Default |
|---|---|---|---|---|
| 0 | `out` | Output | -24 … +12 dB | 0 |
| 1 | `in` | Input | -24 … +24 dB | 0 |
| 2 | `mix` | Mix | 0 … 100 % | 100 |
| 3 | `bypass` | Bypass | Off / On | Off |
| 4 | `order` | Chain Order | 0 … 119, one of the 120 orders of DUST, LO-FI, SAT, COMP, EQ | 0 (spec default order) |

## Saturation (5–22)

| # | id | Name | Range | Default |
|---|---|---|---|---|
| 5 | `sat_on` | Sat On | Off / On | Off |
| 6 | `sat_amount` | Sat Amount | 0 … 100 % (50 % = drives as set; 0 = no drive; 100 = +12 dB) *(chosen)* | 50 |
| 7 | `sat_route` | Routing | Serial / Parallel | Serial |
| 8 | `sat_os` | Oversample | Off / 2× | 2× |
| 9 | `sat_a_on` | A On | Off / On | On |
| 10 | `sat_a_type` | A Type | Tape / Console / Sampler / Tube / Transistor / Clip | Tape |
| 11 | `sat_a_drive` | A Drive | 0 … 24 dB | 6 |
| 12 | `sat_a_tone` | A Tone | -100 … +100 % (dark … bright) | 0 |
| 13 | `sat_a_trim` | A Trim | -12 … +12 dB | 0 |
| 14 | `sat_a_mix` | A Mix | 0 … 100 % | 100 |
| 15 | `sat_b_on` | B On | Off / On | Off |
| 16 | `sat_b_type` | B Type | as A | Console |
| 17 | `sat_b_drive` | B Drive | 0 … 24 dB | 6 |
| 18 | `sat_b_tone` | B Tone | -100 … +100 % | 0 |
| 19 | `sat_b_trim` | B Trim | -12 … +12 dB | 0 |
| 20 | `sat_b_mix` | B Mix | 0 … 100 % | 100 |
| 21 | `sat_balance` | A/B Balance | 0 … 100 % (Parallel only: 0 = A, 100 = B, equal-power) | 50 |
| 22 | `sat_mix` | Sat Mix | 0 … 100 % | 100 |

## Compressor (23–37)

| # | id | Name | Range | Default |
|---|---|---|---|---|
| 23 | `comp_on` | Comp On | Off / On | Off |
| 24 | `comp_amount` | Comp Amount | 0 … 100 % (50 % = threshold as set; ±12 dB around it) *(chosen)* | 50 |
| 25 | `comp_mode` | Mode | Glue / Punch / Smash | Glue |
| 26 | `comp_char` | Character | Clean / Analog | Clean |
| 27 | `comp_thresh` | Threshold | -48 … 0 dB | -12 |
| 28 | `comp_ratio` | Ratio | 1.5 … 20 :1 | 4 |
| 29 | `comp_attack` | Attack | 1 … 100 ms | 10 |
| 30 | `comp_release` | Release | 20 … 500 ms | 150 |
| 31 | `comp_autorel` | Auto Release | Off / On | Off |
| 32 | `comp_knee` | Knee | 0 … 12 dB | 6 |
| 33 | `comp_makeup` | Makeup | 0 … 24 dB | 0 |
| 34 | `comp_automk` | Auto Makeup | Off / On | Off |
| 35 | `comp_schpf` | SC HPF | 20 … 300 Hz | 20 |
| 36 | `comp_link` | Stereo Link | 0 … 100 % | 100 |
| 37 | `comp_mix` | Comp Mix | 0 … 100 % | 100 |

## EQ (38–76)

| # | id | Name | Range | Default |
|---|---|---|---|---|
| 38 | `eq_on` | EQ On | Off / On | Off |
| 39 | `eq_depth` | EQ Depth | 0 … 200 % (scales every band's gain) | 100 |
| 40–44 | `hp_on` `hp_freq` `hp_q` `hp_slope` `hp_reset` | HP | Off/On · 20 Hz … 1 kHz · 0.5 … 2 · 12/24/48 dB/oct · tap | Off · 30 Hz · 0.71 · 24 |
| 45–50 | `lo_on` `lo_type` `lo_freq` `lo_gain` `lo_q` `lo_reset` | Low | Off/On · Shelf/Bell · 20 Hz … 1 kHz · ±18 dB · 0.3 … 4 · tap | On · Shelf · 80 Hz · 0 · 0.71 |
| 51–55 | `lm_on` `lm_freq` `lm_gain` `lm_q` `lm_reset` | Low Mid | Off/On · 40 Hz … 4 kHz · ±18 dB · 0.2 … 10 · tap | On · 300 Hz · 0 · 1.0 |
| 56–60 | `hm_on` `hm_freq` `hm_gain` `hm_q` `hm_reset` | High Mid | Off/On · 300 Hz … 16 kHz · ±18 dB · 0.2 … 10 · tap | On · 3 kHz · 0 · 1.0 |
| 61–66 | `hi_on` `hi_type` `hi_freq` `hi_gain` `hi_q` `hi_reset` | High | Off/On · Shelf/Bell · 1 … 20 kHz · ±18 dB · 0.3 … 4 · tap | On · Shelf · 8 kHz · 0 · 0.71 |
| 67–71 | `lp_on` `lp_freq` `lp_q` `lp_slope` `lp_reset` | LP | Off/On · 1 … 20 kHz · 0.5 … 2 · 12/24/48 dB/oct · tap | Off · 18 kHz · 0.71 · 24 |
| 72 | `an_mode` | Analyzer | Off / Pre / Post / Pre+Post | Post |
| 73 | `an_speed` | Response | Fast / Medium / Slow | Medium |
| 74 | `an_hold` | Peak Hold | Off / On | Off |
| 75 | `an_freeze` | Freeze | Off / On | Off |
| 76 | `an_range` | Range | 36 / 48 / 60 / 90 dB | 60 |

Reset buttons: every tap (button flip) restores that band's defaults; the plugin reports the
changed values so the knobs follow. The analyzer parameters exist from M2 and do something from M5.

## Display (77–91)

| # | id | Name |
|---|---|---|
| 77–80 | `m_in_l` `m_in_r` `m_out_l` `m_out_r` | In L/R, Out L/R peak meters |
| 81 | `m_gr` | Comp GR (0 … 24 dB) |
| 82–86 | `slot1` … `slot5` | module names in chain order |
| 87–90 | `swap12` … `swap45` | each tap swaps two neighbours |
| 91 | `modified` | Modified lamp |
