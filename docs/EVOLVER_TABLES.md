# Evolver tables used by the core

Transcribed from the DSI Evolver manual 3.2a (MIDI implementation), via a summarising fetch: check against the manual before relying on a detail.

**(A) Modulation Destinations (0–75)**

| # | Destination | # | Destination | # | Destination |
|---|---|---|---|---|---|
| 0 | No destination | 26 | Feedback frequency | 52 | Envelope 1 Attack |
| 1 | Oscillator 1 Frequency | 27 | Feedback Amount | 53 | Envelope 2 Attack |
| 2 | Oscillator 2 Frequency | 28 | Delay Time 1 | 54 | Envelope 3 Attack |
| 3 | Oscillator 3 Frequency | 29 | Delay Time 2 | 55 | Envelope All Attack |
| 4 | Oscillator 4 Frequency | 30 | Delay Time 3 | 56 | Envelope 1 Decay |
| 5 | Oscillator All Frequency | 31 | Delay Time All | 57 | Envelope 2 Decay |
| 6 | Oscillator 1 Level | 32 | Delay Amount 1 | 58 | Envelope 3 Decay |
| 7 | Oscillator 2 Level | 33 | Delay Amount 2 | 59 | Envelope All Decay |
| 8 | Oscillator 3 Level | 34 | Delay Amount 3 | 60 | Envelope 1 Release |
| 9 | Oscillator 4 Level | 35 | Delay Amount All | 61 | Envelope 2 Release |
| 10 | Oscillator All Level | 36 | Delay Feedback 1 | 62 | Envelope 3 Release |
| 11 | Noise Level | 37 | Delay Feedback 2 | 63 | Envelope All Release |
| 12 | External In Level | 38 | LFO 1 Frequency | 64 | Filter 1 (Left) Cutoff |
| 13 | Oscillator 1 Pulse width | 39 | LFO 2 Frequency | 65 | Filter 2 (Right) Cutoff |
| 14 | Oscillator 2 Pulse width | 40 | LFO 3 Frequency | 66 | Filter 1 (Left) Resonance |
| 15 | Oscillator All Pulse width | 41 | LFO 4 Frequency | 67 | Filter 2 (Right) Resonance |
| 16 | FM Amount, Osc 4→3 | 42 | LFO All Frequency | 68 | Distortion |
| 17 | FM Amount, Osc 3→4 | 43 | LFO 1 Amount | 69 | Tempo Clock multiplier (sequencer only) |
| 18 | Ring Mod Amount, Osc 4→3 | 44 | LFO 2 Amount | 70 | MIDI Note Out (sequencer only) |
| 19 | Ring Mod Amount, Osc 3→4 | 45 | LFO 3 Amount | 71 | MIDI Velocity Out (sequencer only) |
| 20 | Filter frequency | 46 | LFO 4 Amount | 72 | MIDI Mod Wheel Out (sequencer only) |
| 21 | Filter Split | 47 | LFO All Amount | 73 | MIDI Pressure Out (sequencer only) |
| 22 | Resonance | 48 | Envelope 1 Amount | 74 | MIDI Breath Controller Out (sequencer only) |
| 23 | Highpass Frequency | 49 | Envelope 2 Amount | 75 | MIDI Foot Controller Out (sequencer only) |
| 24 | VCA amount | 50 | Envelope 3 Amount | | |
| 25 | Pan | 51 | Envelope All Amount | | |

**(B) Modulation Sources (0–24)**

| # | Source | # | Source |
|---|---|---|---|
| 0 | No source | 13 | External Audio Envelope Follower |
| 1 | Sequence 1 | 14 | MIDI Pitch Bend |
| 2 | Sequence 2 | 15 | MIDI Mod Wheel |
| 3 | Sequence 3 | 16 | MIDI Pressure |
| 4 | Sequence 4 | 17 | MIDI Breath Controller |
| 5 | LFO 1 | 18 | MIDI Foot Controller |
| 6 | LFO 2 | 19 | MIDI Note Velocity |
| 7 | LFO 3 | 20 | MIDI Note Number |
| 8 | LFO 4 | 21 | MIDI Expression |
| 9 | Filter Envelope | 22 | Noise |
| 10 | Amp (VCA) Envelope | 23 | Oscillator 3 |
| 11 | Envelope 3 | 24 | Oscillator 4 |
| 12 | External Audio Input Peak | | |

**(C) Clock Divide (Prog Clk Div, parameter 67, values 0–12)**

| Value | Setting | Tempo multiplier |
|---|---|---|
| 0 | Half note | BPM/2 |
| 1 | Quarter note | BPM ×1 |
| 2 | Eighth note | ×2 |
| 3 | Eighth note, half swing | ×2 |
| 4 | Eighth note, full swing | ×2 |
| 5 | Eighth note triplets | ×3 |
| 6 | Sixteenth note | ×4 |
| 7 | Sixteenth note, half swing | ×4 |
| 8 | Sixteenth note, full swing | ×4 |
| 9 | Sixteenth note triplets | ×6 |
| 10 | Thirty-second note | ×8 |
| 11 | Thirty-second note triplets | ×12 |
| 12 | Sixty-fourth note triplets | ×24 |

The manual labels value 11 as "32n" in the tempo table, but describes it as triplets.

**(D) Key Mode (parameter 71, values 0–5)**

| Value | Meaning |
|---|---|
| 0 | Low note priority |
| 1 | Low note priority, re-trigger envelopes |
| 2 | High note priority |
| 3 | High note priority, re-trigger envelopes |
| 4 | Last note priority |
| 5 | Last note priority, re-trigger envelopes |

**(E) Trigger Select (parameter 54, values 0–13, short meanings)**

| Value | Meaning |
|---|---|
| 0 | All: envelopes triggered by sequencer or MIDI |
| 1 | Seq: sequencer only |
| 2 | MIDI only |
| 3 | MIDI, with sequencer reset on each note |
| 4 | Combo: MIDI note gates the running sequencer |
| 5 | Combo, with sequencer reset on note |
| 6 | External input gates envelopes |
| 7 | External input gates envelopes and resets sequencer |
| 8 | External input gates sequencer |
| 9 | External input gates sequencer and resets it |
| 10 | MIDI note plays sequence once |
| 11 | MIDI note plays sequence once, resetting on multiple notes |
| 12 | External trigger plays sequence once |
| 13 | Key hit plays sequence once |

The MIDI section's list of values 12 and 13 differs from the front-panel descriptions (EiC and minC, which play one step per trigger).

**(F) Sequencer step data (SysEx)**

The manual has no sequencer parameters after index 127. Sequencer data is sent in a separate "Sequencer Parameters" SysEx message:
- Message type: Sequence Parameter (0000 1000)
- Step byte: 0–63 (0–15 = Sequence 1, 16–31 = Sequence 2, 32–47 = Sequence 3, 48–63 = Sequence 4)
- Value: two nibbles, LS then MS
- Front-panel step values range from 0 to 100, plus the special "rst" value placed after 100 to set sequence length.

The manual does not give a numeric encoding for "rst" or "oFF" in this SysEx message.

**Pan (parameter 30, values 0–6)**

| Value | Setting |
|---|---|
| 0 | St1: Left fully left, Right fully right |
| 1 | St2: Left mostly left, Right mostly right |
| 2 | St3: Left somewhat left, Right somewhat right |
| 3 | miON: Mono, both channels centered |
| 4 | rs1: Reverse Stereo 1, Right somewhat left |
| 5 | rs2: Reverse Stereo 2, Right mostly left |
| 6 | rs3: Reverse Stereo 3, Right fully left |
