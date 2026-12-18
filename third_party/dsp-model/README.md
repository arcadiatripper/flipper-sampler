# The sound chip model (ISC)

purple plays a pad the way the early-90s console's sound chip plays a voice. The integer arithmetic for it in
`engine/src/Machine.cpp` (namespaces `brr`, `gauss` and `purple`) is ported from a reference model of that chip that
was written for flipper and is tested bit for bit against an open-source emulator's code. Both are under the ISC
licence, and the reference model keeps the emulator's copyright notice, so this port keeps it too (`LICENSE`).

What was taken (as arithmetic, rewritten in flipper's own code; no file is copied here):

| part | where |
|---|---|
| the 4-bit sample decoder (shift, the four prediction filters, the 15-bit clamp and wrap) | `brr::decodeOne`, `brr::decode` |
| the sample encoder (every filter and shift tried per block, the nibble picked from the three around the ideal one; an estimate of how sample tools stored sounds) | `brr::encode` |
| the 4-point gaussian read (its 512-entry table, the 16-bit wrap after the first three products) | `gauss::table`, `gauss::read` |
| the 14-bit 4.12 pitch step | `gauss::step` |
| the voice's levels (envelope, volume, the mix's clamp, the master volume) and its key-on and end timing | `purple::level`, `purple::endPosition`, the voice in `engine/src/Engine.cpp` (`purpleFrames`) |

The board after the chip (its 3rd-order lowpass and the highpass at the output jack) comes from the console's circuit,
not from this code. The chip's echo and its FIR filter are not part of flipper.

The gaussian table's values are the chip's own (the published hardware table).
