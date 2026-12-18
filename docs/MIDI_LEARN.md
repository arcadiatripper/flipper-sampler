# MIDI learn: every control (0.7.1 learn sweep)

레네 asked that every control a player performs with be learnable. Pure navigation, file dialogs and setup are the
exceptions, and they are listed below with the reason for each.

The list is checked by `flipper_selftest learnsweep`, which walks every visible control on four screens: the sampler,
the fx deck with each of the ten rack slots picked, the rack, and the drum screen with each of its seven fx rows shown.
A control that is not learnable and not on the exception list fails the test. Set `FLIPPER_LEARN_DUMP=1` to print the
whole inventory.

## How a learned control behaves

**Right-click menu.** Every learnable control's right-click menu has the same items:
- `MIDI · <the name on the screen>` (header)
- `MIDI learn`, or `learn one more` for the platter and its hold once one source is bound
- `forget` (shows the source when bound, e.g. `forget CC 20`)

When the control is bound, some menus get more items:
- **A held control** (판 잡기, the strips, the fx pads with the cut, preview, cell preview):
  - `while held`: the default
  - `toggle: press on, press again off`
- **A knob on a CC:** a `the knob sends` submenu with absolute or one of the three relative encodings, so a wrong
  detection can be fixed after learning.

**One-shot actions.** Truncate, normalize, re-chop, dice, undo and similar actions fire once per press:
- a note-on
- a CC rising to 64 or higher

**Held controls.**
- *While held:* a CC of 64 or higher presses, below 64 lets go. Note-on presses, note-off lets go. Only the edges
  count, so a button that resends 127 while held does nothing more.
- *Toggle:* every press flips it, and let-gos are ignored. A button that only ever sends 127 therefore turns it on, off,
  on.
- *The fx screen's latch:* when it is on, a learned fx pad follows it (the press decides), the same as a pad clicked on
  the screen.
- *Releasing:* "all notes off" (CC 123) and "all sound off" (CC 120) let go of anything a toggle holds. So does
  unlearning that binding. Learning another control leaves it alone.

**Sample accuracy.** The fx pads (the fader's cut is fx pad 1), the hold and the strips act at the message's sample. The
test sends the cut at sample 137 of a block, and the sound changes at that sample.

**Drum screen.** The panel's learnable controls act on every picked cell, the same way the panel's own knobs do:
- the shown cell goes to the value
- the other picked cells move by the same amount

The drum screen tells the processor which cells are picked on every tick. Before it has ever been opened, the picked
cell is cell 1.

## Inventory

*Before → after:* "yes" was already learnable before this sweep, and **new** is learnable now. The test drives every
target with CC 20 using two identical flippers, of which only one receives the 127. It counts any difference in the
state, a parameter, a lit fx pad, the preview, the screen or the sound.

### Sampler (the chop bar, the slice drawer, the header)

| control | target | before → after |
|---|---|---|
| volume (header meter) | volume | yes |
| one-shot \| loop | loop | yes |
| mode | mode | yes |
| key | key | yes |
| engine | engine | **new** (it is a parameter: moved at the message's sample) |
| sample gain | sample.gain | **new** |
| play as | playAs, scratchMode | yes |
| voices, pad plays | voices, padPlays | yes |
| chop by, sensitivity, division | chopBy, slices, division | yes |
| re-chop, lazy start, magnet, dice (and its chaos) | reChop, lazy, magnet, dice, chaos | yes |
| truncate (the scissors) | truncate | **new** (once at a press; needs a range set first, as the key does) |
| normalize | normalize | **new** |
| preview ▶ | preview | **new** (while held, or toggle) |
| channels | channels | **new** (a CC spreads over stereo, left, right, mid, side; a note goes to the next one) |
| stereo view | stereoView | **new** |
| edit (this slice \| all) | applyTo | yes |
| slice start, end, pitch, volume, fade in, fade out, reverse, skip | slice.* | yes |
| pages | pages | yes |
| undo, redo, help, stop all | undo, redo, help, panic | yes |
| FX tab (the screen switch) | view | yes |

### FX deck and rack

| control | target | before → after |
|---|---|---|
| fx pads (each pad on its own; the right-click learns the pad under the mouse) | fx.pad1 … fx.pad16 | **new** (while held, or toggle) |
| cut (the fader panel's key) | fx.pad1 | **new** (while held, or toggle; sample-accurate) |
| repeat strip (held, step), its triplet key | strip.repeat, strip.repeat.rate, strip.repeat.triplet | yes |
| filter strip (held, place) | strip.filter, strip.filter.pos | yes |
| record play, stop, hold (판 잡기) | rec.play, rec.stopKey, rec.holdAll | yes; hold gets **toggle** for 127-only buttons |
| platter (turn, hand, push) | rec.platter, rec.hold, rec.push | yes; hand gets **toggle** |
| set cue, back to cue, follow the song, when the DAW stops | rec.cueSet, rec.cueBack, rec.cue, rec.spin | yes |
| when the DAW plays (DAW가 재생하면: 천천히 / 바로; after 0.7.2) | rec.spinUp | **new** (a parameter: rec_spinup, off by default) |
| hear ▶ at the scratch pattern's end (after 0.7.2) | scratch.hear | **new** (while held, or toggle; at the audio's sample) |
| the scratch drawer's keyboard: on / off (after 0.7.2) | scratch.zone | **new** (toggle) |
| fader, fader curve | rec.fader, rec.curve | yes |
| scratch gesture (pattern, length), the drawer's shapes and length | rec.pattern, rec.length | yes |
| each rack tile's knob and lamp (all, filter, punch, distort, crush, tape, noise, echo, space, chorus) | fx.\*, fx.\*.on | yes |
| each slot's detail row (every knob and choice: 40 controls) | fx.\<slot\>.\<control\> | yes |

### Drum screen (the picked cells)

| control | target | before → after |
|---|---|---|
| cell volume, pan, pitch | cell.volume, cell.pan, cell.pitch | **new** |
| cell fade in, fade out | cell.attack, cell.release | **new** |
| cell engine | cell.engine | **new** |
| the five insert knobs (filter, punch, distort, crush, tape) | cell.filter … cell.tape | **new** |
| echo send, space send | cell.echo, cell.space | **new** |
| cell preview ▶ | cell.preview | **new** (while held, or toggle) |
| cell normalize, cell truncate | cell.normalize, cell.truncate | **new** (once at a press) |
| the cells themselves | (their notes) | already played by MIDI notes: C1 and up on the drum channel, C3 and up on the drum screen |

## Not learnable, and why

| control | why |
|---|---|
| sound tab, drum tab | navigation (the FX tab is learnable as the screen parameter) |
| settings, night | the window and its look |
| gesture more | opens the scratch drawer (navigation) |
| gesture MIDI learn | opens MIDI learn for the scratch pattern |
| slice gesture | the slice's own pattern, a slice's setting (as a pad's right-click) |
| zone start (the scratch drawer's "from") | MIDI setup: where the scratch zone's 16 keys sit (the settings' zones too) |
| flip (the name and its menu), open, record a take, cell load | file dialogs |
| chop to MIDI | drags the chop out as a MIDI file |
| cell clear | removes the cell's sample, which is not a performance move |
| original tempo, match a tempo, DAW tempo, key chip | the sample's setup, typed or found once |
| fx press, fx kicks in | how the fx pads behave, a per-flip setting (each learned pad has its own while held \| toggle) |
| fx limiter | the safety limiter's mode, a setting the host automates |
| cell choke, cell output | routing setup (not automatable) |
| cell select all | selection (cmd + A) |
| cell fx knob 1–3, cell fx type | the shown insert's details: their meaning changes with the tile shown. The insert's big knob is learnable |

## Driven alone, nothing to see

These targets are learnable and their menus are checked. In a fresh flipper they have nothing to act on, so the drive
check skips them, and other test groups cover them:
- **undo, redo:** nothing to undo yet
- **stop all:** nothing sounding
- **help:** it opens the help
- **follow the song:** the lamp follows the DAW's transport (the record tests)
