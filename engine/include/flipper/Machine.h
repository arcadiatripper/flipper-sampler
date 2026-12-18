// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The repitch engines that play the sample the way an old machine did (plan 03, 레네 2026-10-15: the real
// machines' principles; public literature, service schematics and black-box measurement only). Each one follows the
// machine's own order:
//   record   what the machine keeps, made once when a sample loads (on the baker thread). black and grey: their
//            analog front end and converter from the circuit models (record below): the 26 kHz machine's input stage
//            and 7th-order elliptic anti-alias filter, point-sampled at 26041.67 Hz by a 12-bit SAR converter that
//            rounds down; the 40 kHz machine's pre-emphasis and LC lowpass, a 16-bit converter and its 12-bit
//            segment storage. The level into the converter is automatic (its peak at -0.5 dBFS, given back at the
//            output); the drive adds to it and clips hard, applied as each sample is read, so it can move while notes
//            play. purple: its 4-bit BRR (brr below), encoded with the copy and decoded as the console's sound chip
//            decodes it.
//   read     the machine's way to change pitch. black: an address counter that steps N/128 samples a tick, no
//            interpolation (samples dropped or repeated, the aliasing stays). grey: a 16-bit fractional phase and a
//            linear interpolation that rounds down. purple: the sound chip's voice (purple below): a 4.12 position,
//            the gaussian table with its 16-bit wrap, the voice's levels in the chip's integer arithmetic.
//   out      the DAC and the analog stage after it, heard at the host's rate. black: 12-bit codes x the level DAC
//            (255/256), held for a tick, through one output filter (Output): none (the machine's outputs 7-8),
//            bright and dark (the fixed five-pole lowpasses of outputs 6 and 3), moving (the dynamic filter of
//            outputs 1-2, open on the hit and closing: Moving). grey: 16-bit pulses through the LC lowpass and the
//            de-emphasis (Output). purple: the chip's 16-bit output held for a tick (the DAC has no filter of its own)
//            through the board's third-order lowpass (Output), then its 15.9 Hz coupling highpass (Board).
//   analog   black and grey: their hiss while a sample sounds (Hiss). purple: none (the board's own noise is not modelled).
// black is the 26 kHz, 12-bit drum sampler of the late 80s, grey the 40 kHz one with 12-bit non-linear storage,
// purple the early-90s console (its sound chip at 32 040 Hz, 4-bit BRR, gaussian read, the board's analog filter).
// What is circuit and what is estimated is in docs/DESIGN.md (grey's 12-bit format, its pitch method and its LC filter
// are estimates, and so is purple's BRR encoder).
#pragma once

#include "Audio.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace flipper::machine
{
enum class Kind : uint8_t { clean, grey, black, purple, cyan };
enum class Filter : uint8_t { none, bright, dark, moving, lessBright, lessDark };   // black (0.7.0: bright's and dark's second steps, outputs 5 and 4)
enum class Clarity : uint8_t { clear, normal, muffled, lofi }; // purple: 32/16/8 kHz; cyan (e16): 44.6/29.8/22.3/11.2 kHz
enum class CyanFilter : uint8_t { open, warm, punch, dark };   // cyan (e16): ES5505/ES5506 per-voice 4-pole K1/K2 digital filter
// the record speed (담는 속도): the trick of sampling a 33 rpm record at 45 or 78 rpm and pitching it back down
enum class RecordSpeed : uint8_t { normal, at45, at78 };       // black, grey, purple, cyan
// black's melody notes (멜로디 음정, 0.5.0): exact = at their exact pitch (a 20-bit step, no N / 128 grid); machine = on
// the grid as the machine plays them (the measured table for whole semitones -8 .. +7, the even-N rule elsewhere: up
// to 27 cents flat an octave down, about 50 two octaves down); range = the grid where the machine's tune knob reached
// (whole semitones -8 .. +7 from the sample's own pitch), exact everywhere else (further notes, any cents). Pads mode
// and the key knob always keep the grid
enum class Melody : uint8_t { exact, machine, range };

struct Settings
{
    Kind kind = Kind::clean;
    Filter filter = Filter::none;
    double drive = 0.0;  // dB into the machine's converter
    Clarity clarity = Clarity::normal;
    CyanFilter cyanFilter = CyanFilter::open;  // cyan (e16): 4-pole digital voice filter (instant, no re-bake)
    RecordSpeed speed = RecordSpeed::normal;
    Melody melody = Melody::exact;  // black: how melody notes are pitched (no new copy: only the read changes)
    bool operator== (const Settings&) const = default;
};

constexpr double maxDrive = 24.0;
constexpr double blackRate = 20.0e6 / 768.0;  // 26041.67 Hz: the 20 MHz master clock / 768 (26.04 kHz in the manual)
constexpr double greyRate = 40000.0;          // 40 kHz in the published specs
constexpr double purpleRate = 32040.0;        // the console's sound chip on the board: its 24.6 MHz resonator / 768
                                              // (nominally 32 kHz; the real machine runs at 32 040 Hz)
constexpr double cyanRate = 10.0e6 / 224.0;   // 44642.857 Hz: Ensoniq ES5506 OTTO master DAC rate (10 MHz / 224)

double rateOf (Kind);                    // the machine's own rate (its DAC's ticks), 0 = clean (no machine)
double storeRate (Kind, Clarity = Clarity::normal);  // the rate its copy keeps the sample at (purple: by clarity)
bool isBuilt (Kind);                     // the machines made so far (grey, black, purple)
// what a copy (or a machine's bake) is made for: the machine, for purple its clarity, and the record speed (another
// clarity or speed is another copy; the old one plays until the new one is ready). The kind in the low four bits, the
// clarity in bits 4-5, the speed in bits 6-7
uint8_t copyCode (Kind, Clarity, RecordSpeed = RecordSpeed::normal);
inline uint8_t copyCode (const Settings& s) { return copyCode (s.kind, s.clarity, s.speed); }
inline Kind kindOf (uint8_t code) { return (Kind) (code & 0x0f); }
inline Clarity clarityOf (uint8_t code) { return (Clarity) ((code >> 4) & 3); }
inline RecordSpeed speedOf (uint8_t code) { return (RecordSpeed) ((code >> 6) & 3); }

// The record speed, done when the copy is made (no cost while playing): the source sped up before the machine's record
// path (recorded as if its rate were speedUp times its own), then played back lower by as much, so key and tempo stay.
// What changes is what the machine keeps: its band limit falls by the factor (black's top end from about 13 to 10 kHz
// at 45, grey's from 18 to 13), and the read steps through fewer samples (black's aliasing, grey's interpolation).
// speedUp: 45 rpm over 33 1/3 is 1.35; black and purple take 4/3, which black's -5 st (N = 96) and purple's 4.12 step
// give back exactly (grey 1.35: its step leaves 0.4 cents). 78 rpm is about 2.34: the copy is recorded at the factor the
// machine's own step for it gives back exactly, so tune 0 plays at the pitch and tempo of normal (black: N 54, 128 / 54
// = 2.370; grey: phase step 28036, 2.3376; purple: its 4.12 step at the clarity's rate, 2.3406 clear and normal, 2.3379
// muffled). 1 at normal and for clean.
double speedUp (Kind, RecordSpeed, Clarity = Clarity::normal);
// black, grey: the semitones added to the pitch the machine plays to give it back. black: -5 (N 96) and
// -12 log2 (128 / 54) = -14.94 (N 54); grey: -5.2 and -14.7, its tenths of a semitone. purple: 0 (its 4.12 step takes
// the factor)
double speedBack (Kind, RecordSpeed);
// samples of a copy (or bake) a machine reads per tick to play a rate p of the source, when the copy was recorded at
// `up` times the source's rate (speedUp, or a bake's own factor; keptRate: the rate the copy keeps the sample at).
// black: the address counter's N / 128 at the pitch plus speedBack, or for an exact note (melody mode, Engine::
// setMelodyExact) p / up with a 20-bit phase fraction, still no interpolation (samples dropped or repeated); grey: its
// 16-bit phase step; purple: its 4.12 step; clean: p / up
double readStep (Kind, RecordSpeed, double keptRate, double up, double p, bool exact = false);
// the cents a machine's read leaves off a pitch (semitones from the source) on the copy, or on a stretched bake (bake:
// recorded at the factor that gives back exactly what normal gives at that pitch, so only normal's steps are left).
// black's N / 128 grid (an exact note: none), grey's and purple's steps; 0 for clean. The key chip's cents add it
double pitchCents (Kind, Clarity, RecordSpeed, double semitones, bool exact, bool bake);
// the same for a melody note (or the key chip in melody mode) under a Melody choice (gridded: machine::Melody::machine)
double pitchCents (Kind, Clarity, RecordSpeed, double semitones, Melody, bool bake);

// black and grey: the level the output gives back after a drive (dB): all of it below 0 dB (quieter in = coarser
// steps, the same loudness), none of it above (pushed into the converter's clip). (0.7.0: measured) above 0 dB the
// peaks rise with it, the machine's own sound: at +24 dB a drum loop's peak about +7 dB on grey (its clip before the
// de-emphasis), +5.6 on purple, +2.6 on black
double driveGain (double driveDb);
double driveBack (double driveDb);

// --- black: the 26 kHz machine ---------------------------------------------------------------------------

namespace black
{
// N for each whole semitone -8 .. +7, measured (a sweep recorded at every tune setting; +6 is not in the recording:
// the nearest even value, as every measured N is even)
constexpr std::array<int, 16> tuneTable { 82, 86, 92, 96, 102, 108, 114, 122, 128, 136, 144, 152, 162, 172, 182, 192 };
// the address counter's step, N/128 samples a tick: from the table for a whole semitone in -8 .. +7, otherwise the
// even value nearest 128 * 2^(st/12) (-12 is exactly 64, +12 256), 2 .. 512
int step (double semitones);
// an exact note's step (melody mode): samples per tick to the nearest 2^-20, in N / 128's range (1 / 64 .. 4)
double exactStep (double samplesPerTick);
// whether a melody note semitones from the sample's own pitch plays on the N / 128 grid under a Melody choice:
// machine always, exact never, range for a whole semitone -8 .. +7 (the table's reach) only
bool onGrid (Melody, double semitones);
constexpr int frac = 16;                 // fraction bits of the converter's input as kept (Recording::adc)
constexpr double level = 255.0 / 256.0;  // the level DAC at full level
// the 12-bit code for a kept input at a drive gain: the largest code at or below it (the SAR compares against its
// own DAC), -2048 .. 2047 (past them it sticks: a hard clip)
inline int code (int32_t adc, double gain)
{
    if (gain == 1.0)
        return std::clamp (adc >> frac, -2048, 2047);
    const double v = std::floor ((double) adc * gain * (1.0 / 65536.0));
    return v <= -2048.0 ? -2048 : (v >= 2047.0 ? 2047 : (int) v);
}
// the ticks a note of count samples plays at step N: tick k reads sample floor (k N / 128), the last one whose step
// stays inside
inline int64_t ticks (int64_t count, int n) { return count * 128 / n; }
} // namespace black

// --- grey: the 40 kHz machine ----------------------------------------------------------------------------

namespace grey
{
// The 12-bit storage (an estimate: the published specs say 16-bit converters and 12 bits kept non-linearly). Sign,
// a 3-bit segment and an 8-bit mantissa over the 16-bit range: segments 0 and 1 in steps of 1, segment k >= 2 in
// steps of 2^(k-1), up to 32767. Encoding drops toward zero, decoding gives the middle of the step.
int encode (int x16);   // 16-bit value -> the code: sign << 11 | segment << 8 | mantissa
int decode (int code);  // -> the 16-bit value it plays
// the phase step of the pitch, a 16-bit fraction: round (65536 * 2^(cents / 1200)) (an estimate, as is the linear
// interpolation the read does)
int64_t step (double semitones);
constexpr int frac = 15;  // fraction bits of the converter's input as kept
// the 16-bit converter's value for a kept input at a drive gain: rounded, clipped
inline int sample16 (int32_t adc, double gain)
{
    double v = (double) adc * (1.0 / 32768.0);
    if (gain != 1.0)
        v *= gain;
    v = std::floor (v + 0.5);
    return v <= -32768.0 ? -32768 : (v >= 32767.0 ? 32767 : (int) v);
}
// decode (encode (x)) for every 16-bit x, at x + 32768 (built once; what the storage gives back)
const int16_t* stored();
// the 16-bit value the storage gives back for it
inline int value (int32_t adc, double gain) { return stored()[sample16 (adc, gain) + 32768]; }
// the ticks a note of count samples plays at a phase step (the last one whose step stays inside), and the read
// between two samples: the difference times the 16-bit fraction, rounded down
inline int64_t ticks (int64_t count, int64_t inc) { return (count << 16) / inc; }
inline int between (int a, int b, int64_t frac) { return a + (int) (((int64_t) (b - a) * frac) >> 16); }
} // namespace grey

// --- cyan (e16): ES5505 / ES5506 OTIS / OTTO 16-bit workstation engine ------------------------------------
namespace cyan
{
constexpr int fracBits = 11;
constexpr int fracMask = (1 << fracBits) - 1;
constexpr int64_t maxStep = 16384;  // up to 8x playback speed in 11-bit fixed-point accumulator

inline int64_t step (double samplesPerTick)
{
    if (! std::isfinite (samplesPerTick) || samplesPerTick <= 0.0)
        return 1;
    return std::clamp<int64_t> (std::llround (samplesPerTick * (double) (1 << fracBits)), 1, maxStep);
}

// 16-bit signed linear sample with authentic punchy preamp soft-knee headroom above -0.7 dBFS
inline int sample16 (float x, double gain)
{
    double v = (double) x * gain;
    if (std::abs (v) > 0.92)
    {
        const double s = v >= 0.0 ? 1.0 : -1.0;
        const double ex = std::abs (v) - 0.92;
        v = s * (0.92 + 0.08 * std::tanh (ex / 0.08));
    }
    return std::clamp ((int) std::llround (v * 32767.0), -32768, 32767);
}

// Exact ES5505/ES5506 2-point fixed-point linear interpolation (11-bit fraction)
inline int between (int a, int b, int64_t fr)
{
    return a + (int) (((int64_t) (b - a) * fr) >> fracBits);
}

// Per-voice 4-pole cascaded K1/K2 digital filter running at the chip's native 44.64 kHz tick rate
struct VoiceFilter
{
    double s[2][4] {};
    void reset()
    {
        for (auto& ch : s)
            for (double& v : ch)
                v = 0.0;
    }
    inline void process (CyanFilter mode, double& l, double& r)
    {
        if (mode == CyanFilter::open)
            return;
        double* io[2] { &l, &r };
        if (mode == CyanFilter::warm || mode == CyanFilter::dark)
        {
            // 4-pole cascaded LP (K1 = K2): warm ~10.5 kHz, dark ~4.5 kHz (-3 dB, 24 dB/oct smooth rolloff)
            const double k = mode == CyanFilter::warm ? 0.86 : 0.56;
            for (int c = 0; c < 2; ++c)
            {
                double x = *io[c];
                double* st = s[c];
                st[0] += k * (x - st[0]);
                st[1] += k * (st[0] - st[1]);
                st[2] += k * (st[1] - st[2]);
                st[3] += k * (st[2] - st[3]);
                *io[c] = st[3];
            }
            return;
        }
        // punch: classic ASR-10 2-pole LP (~12.5 kHz) + 2-pole HP (~42 Hz) tight low-end + subtle mid-punch
        constexpr double kLp = 0.84;
        constexpr double kHp = 0.0040;
        for (int c = 0; c < 2; ++c)
        {
            double x = *io[c];
            double* st = s[c];
            st[0] += kLp * (x - st[0]);
            st[1] += kLp * (st[0] - st[1]);
            const double lp = st[1];
            st[2] += kHp * (lp - st[2]);
            const double hp1 = lp - st[2];
            st[3] += kHp * (hp1 - st[3]);
            *io[c] = (hp1 - st[3]) * 1.08;
        }
    }
};
} // namespace cyan

// --- the record path (black, grey) -------------------------------------------------------------------------

// What a machine's converter saw, tick by tick: its input in converter steps (black: 12-bit, grey: 16-bit) with
// black::frac or grey::frac bits below the point, before the drive. The codes come from it as the sample is read.
struct Recording
{
    std::array<std::vector<int32_t>, 2> adc;
    double gain = 1.0;  // the record level: the converter's full scale per unit of the source (the output divides it back)
    double rate = 0.0;  // the machine's rate
    double from = 0.0;  // the source's rate it was recorded from (the one asked for, or the nearest one the record
                        // path lays out in blocks of a few seconds: a few millionths off)
    int64_t frames() const { return (int64_t) adc[0].size(); }
};

// The record path, spectral as in the circuit reference: the source (stereo, at inRate) zero-padded to whole blocks of
// both rates with half a second of silence after it, transformed once, multiplied by the analog response (black: the
// input stage at 0 dB and the anti-alias filter; grey: the pre-emphasis and the LC filter), folded onto the machine's
// rate (what point sampling does, aliasing included) and transformed back. A loop is recorded as it repeats (its end
// before its start, its start after its end). gainDb NaN = automatic: the converter's peak at -0.5 dBFS (both
// channels). A sample longer than about 80 s at 48 kHz goes in overlapping pieces. cancel: give up (then empty).
Recording record (const Audio& source, double inRate, Kind, bool loop, double gainDb = std::numeric_limits<double>::quiet_NaN(),
                  const std::atomic<bool>* cancel = nullptr);

// --- what a copy keeps ---------------------------------------------------------------------------------------

// The source as the machine keeps it (made off the audio thread): purple's samples (audio, BRR'd at its store rate and
// decoded back: each value a 16-bit sample / 32768, as the chip's decoder gives it), black's and grey's recording (rec).
struct Kept
{
    Audio audio;
    Recording rec;
    double rate() const { return rec.rate > 0.0 ? rec.rate : audio.sampleRate; }
    int64_t frames() const { return rec.rate > 0.0 ? rec.frames() : audio.frames(); }
};

struct Copy
{
    Kept kept;
    double scale = 0.0;      // copy frames per source frame
    uint64_t sourceId = 0;
    uint64_t serial = 0;     // unique per copy (a voice notices a new one)
    Kind kind = Kind::clean;
    uint8_t code = 0;        // copyCode
    double recordDb = std::numeric_limits<double>::quiet_NaN();  // the record level it was made at (NaN = automatic)
};

// (0.7.0 sweep) at any ratio (interp::readAny: past 8x it was read at 8x, so 192 kHz into purple's 8 kHz came out
// three times too low); cancel: give up early (polled every few thousand frames)
Audio resampleTo (const Audio& source, double sourceRate, double machineRate, const std::atomic<bool>* cancel = nullptr);
// the same for a loop: the end reads on into the start (and the start back into the end), so the seam stays whole;
// ceil (frames * machineRate / sourceRate) frames, the last one past the loop's (fractional) length
Audio resampleLoop (const Audio& source, double sourceRate, double machineRate, const std::atomic<bool>* cancel = nullptr);
// black, grey: the record path. purple: resampled to storeRate (resampleLoop for a loop), then the BRR round trip.
// cancel: give up early (the result is then unused). recordDb: black's and grey's record level (NaN = automatic)
Kept keep (const Audio& source, double sourceRate, Kind, Clarity, bool loop, const std::atomic<bool>* cancel = nullptr,
           double recordDb = std::numeric_limits<double>::quiet_NaN());

// purple's storage: the console's BRR, nine bytes for 16 samples: a header (shift << 4 | filter << 2 | loop << 1 | end)
// and the 4-bit signed nibbles, two a byte, high first. Each sample is a nibble under the block's shift (0..12) plus one
// of four prediction filters on the last two (0: none; 1: 15/16 s1; 2: 61/32 s1 - 15/16 s2; 3: 115/64 s1 - 13/16 s2).
// Decoding is the chip's integer arithmetic (exact): 15-bit samples kept doubled as 16-bit values (s1, s2 below), the
// sum clamped to 16 bits and then wrapped to 15. The encoder is an estimate of how games' tools stored samples (the
// console maker's own tool is not public): every filter and shift is tried per block with the decoder in its loop,
// each nibble picked from the three around the ideal one, the least squared error kept (ties: the first, filter 0 and
// then the smallest shift); the first block takes filter 0 (the chip's history is empty at key-on), and a loop is
// encoded twice more from the history its end leaves, so its seam decodes as the chip plays it round. Samples here are
// 16-bit values; a float sample x is round (x * 32768).
namespace brr
{
constexpr int blockSamples = 16, blockBytes = 9;
struct Block
{
    uint8_t header = 0;  // shift << 4 | filter << 2 | loop << 1 | end
    int8_t nibble[blockSamples] {};
    int shift() const { return header >> 4; }
    int filter() const { return (header >> 2) & 3; }
};
// one sample: the nibble (-8..7) under a block's shift and filter after s1 and s2 (the last two decoded, 16-bit) ->
// the new 16-bit value (the 15-bit sample doubled)
int decodeOne (int nibble, int shift, int filter, int s1, int s2);
// n samples (the last block padded with silence) -> its blocks. loopBlock >= 0: the end block loops to it (flags 3),
// -1: it ends there (flag 1). cancel: give up (the blocks so far)
std::vector<Block> encode (const int16_t* x, int64_t n, int loopBlock = -1, const std::atomic<bool>* cancel = nullptr);
std::vector<Block> encode (const float* x, int64_t n, int loopBlock = -1, const std::atomic<bool>* cancel = nullptr);
// the blocks as the chip keeps them: nine bytes each
std::vector<uint8_t> bytes (const std::vector<Block>&);
// back into n 16-bit samples (silence past the blocks); s1, s2 carry the history in and out
void decode (const std::vector<Block>&, int16_t* out, int64_t n, int& s1, int& s2);
void decode (const std::vector<Block>&, float* out, int64_t n, int& s1, int& s2);  // the 16-bit values / 32768
// encoded and decoded in place (/ 32768). A loop is decoded from the history its end leaves, as the chip reads it again
// and again (its first time round, from silence, is not kept)
void roundTrip (float* x, int64_t n, bool loop, const std::atomic<bool>* cancel = nullptr);
} // namespace brr

// purple's read: the console's 4-point gaussian interpolation (its 512-entry table, the published values) and its
// pitch step, 14 bits in 4.12 fixed point
namespace gauss
{
const int16_t* table();  // 512 entries, 0 .. 1305; the four weights at each of the 256 phases sum to 2047..2049
// the four 16-bit values (oldest first) read at phase 0..255 between the second and the third -> the 16-bit output,
// as the chip does it: the first three products summed and wrapped to 16 bits, the fourth added, clamped, its lowest
// bit cleared (three loud samples of one sign in a row wrap: the chip's pop)
int read (int phase, int a, int b, int c, int d);
constexpr int maxStep = 0x3FFF;  // just under 4x
// samples of the copy per output tick -> the step the chip keeps (1 .. maxStep, 4096 = one sample a tick)
int step (double samplesPerTick);
} // namespace gauss

// purple's voice: one voice of the console's sound chip as a pad plays it, in the chip's own integer arithmetic (the
// reference model's voice path, exact; third_party/dsp-model). The voice keys on (five silent ticks while the chip
// decodes the first twelve samples), then each tick reads four decoded samples at its 4.12 position through the
// gaussian table (sample k = position >> 12 and the three after it, phase (position >> 4) & 255; the position starts at
// 0 on the first tick that sounds and moves by the pitch step each tick) and scales the result by its envelope (GAIN
// direct 0x7f: 2032 of 2048, the usual "no envelope" setting), its volume (127 of 128) into the mix's 16-bit clamp and
// the master volume (127). A one-shot falls silent as the chip's does: from two ticks after the one whose step takes
// the decoder into the end block, the slice's last block (it carries the end flag, as a sample stored on its own
// does), so that block and the twelve samples before it are not heard; a slice of one block is not heard at all.
// The chip decodes four samples ahead of the read as it plays; reading samples decoded in advance (the copy) gives the
// same numbers.
namespace purple
{
constexpr int keyOnTicks = 5;
constexpr int envelope = 2032, volume = 127, masterVolume = 127;
// the level stages after the gaussian read: g (its 16-bit output) -> the chip's 16-bit output. gain: the drive's on the
// voice volume (1: the chip's own arithmetic; below it the product keeps fewer bits, above it the mix clips hard)
int level (int g, double gain = 1.0);
// a one-shot's end: the 4.12 position at which the decoder reaches its end block, `block` blocks after the one it keyed
// on: the tick read there and the next one still sound, the ones after it are silent. -1: the end flag on the first
// block, the voice never sounds
constexpr int64_t endPosition (int64_t block) { return block >= 1 ? (4 * block - 3) * (int64_t) 0x4000 : -1; }
} // namespace purple

// --- the circuits ----------------------------------------------------------------------------------------

// An analog filter as zeros, poles (rad/s) and gain, its DC gain 1 in magnitude
struct Zpk
{
    std::vector<std::complex<double>> zeros, poles;
    double gain = 1.0;
    std::complex<double> response (double hz) const;
};
namespace circuit
{
// the 26 kHz machine (its service schematics): the input stage at 0 dB (inverting), the anti-alias filter (7th-order
// elliptic), the filters of outputs 3 to 6 (five poles each). The 40 kHz machine: the pre-emphasis (inverting), the
// LC lowpass (an estimate: 7th-order elliptic, 0.5 dB ripple, 60 dB stop, passband edge 18 kHz), the stereo
// de-emphasis
const Zpk& blackInput();
const Zpk& blackAntiAlias();
const Zpk& blackOutput (int outputNumber);  // 3 .. 6
const Zpk& greyPreEmphasis();
const Zpk& greyLc();
const Zpk& greyDeEmphasis();
// the console (its board's schematic, the NTSC motherboard's audio): the pre-amplifier after the DAC, a unity-gain
// third-order lowpass (22 k, 1000 pF; 22 k, 1800 pF to the output; 22 k, 100 pF): a real pole at 8.04 kHz and a pair at
// 16.18 kHz, Q 1.118, -3 dB at 11.6 kHz; the post-amplifier's coupling highpass after it (10 k, 1 uF: 15.9 Hz). The
// post-amplifier inverts (an inverting summer, gain -2.4, which sets the line level and not the tone): given back
// here, so both are in phase and at unity
const Zpk& purpleBoard();  // the lowpass
const Zpk& cyanBoard();    // e16: 3rd-order Butterworth DAC reconstruction lowpass (19.5 kHz)
constexpr double purpleHighpassHz = 15.915494309189533;
// the moving filter: its closed cutoff (measured), how far the envelope opens it (octaves), the envelope's attack and
// decay (s, circuit and measured), the hit's pulse (s, an estimate), the fourth pole's ratio (circuit)
constexpr double movingClosedHz = 780.0, movingDepth = 6.1119441621826445, movingAttack = 0.001, movingDecay = 0.104,
                 movingPulse = 0.004, movingPole4 = 12.2;
constexpr double greyPulse = 1.0 / (16.0 * 40000.0);  // the DAC's return-to-zero pulse, 1.56 us (an estimate)
constexpr double greyLevel = 63.0 / 63.0;             // the stereo level network at full level
} // namespace circuit

// --- the DAC and the analog stage after it (black, grey, purple) --------------------------------------------

// A machine's DAC output through its analog stage, at a rate (the host's) for one voice. black and purple: each tick's
// value is held (a step), filtered by one output filter (black: or none; purple: the board's lowpass) and band-limited
// to the host's band (a Kaiser-windowed sinc, 0.25 ms each side: the images above the machine's half rate stay up to
// the host's band, nothing folds back from past it). grey: each tick is a short pulse through the LC lowpass and the
// de-emphasis (the LC is its band limit).
// The response to one step or pulse is exact: a table near it (black) and after that a sum of decaying exponentials,
// one complex state per pole (pair), so a voice keeps a few states and the ticks of the last half millisecond. In the
// engine the states are not the voice's: each fixed output keeps one set for all the voices that play through it
// (ModeBus), and a voice keeps only the window (black) and its held level.
class Output
{
public:
    enum class Shape : uint8_t { none, out3, out4, out5, out6, grey, purple, cyan };
    static constexpr int maxModes = 8;
    static constexpr int ringSize = 64;  // ticks kept (the window's)

    // rate: the output's; machineRate: the ticks'; bandHz: the band limit (black; 0 = rate / 2)
    void prepare (double rate, double machineRate, Shape, double bandHz = 0.0);  // (0.7.5: kept per process)
    Shape shape() const { return kind; }
    double framesPerTick() const { return fpt; }
    int window() const { return half; }  // frames each side of a step (black)
    int ringOut() const { return tail; } // frames after the last tick until the output has died away (below -120 dB)

    // One voice's state. Tick j sits j * framesPerTick frames after the voice's frame 0 (j < 0: before it).
    struct State
    {
        // black: the ticks in the window, each as its step (its value minus the one before) and where it is in the
        // step's table (moved on by a frame each frame)
        double step[ringSize][2] {};
        int32_t at[ringSize] {};
        double frac[ringSize] {};
        double last[2] {};   // the last tick read
        double level[2] {};  // black: the value of the last settled tick
        double re[maxModes][2] {}, im[maxModes][2] {};
        int64_t made = 0, settled = 0, frame = 0;
        // the first tick it reads and the frame it starts on (before them: silence)
        void reset (int64_t firstTick = 0, int64_t firstFrame = 0)
        {
            *this = {};
            made = settled = firstTick;
            frame = firstFrame;
        }
    };

    // n frames for one voice from s.frame on: read (j, a, b) gives tick j's two values (asked in order, once each)
    template <typename Read, typename T>
    void run (State& s, Read&& read, T* outL, T* outR, int n) const
    {
        run (s, read, outL, outR, n, nullptr);
    }
    // the same with the modes left to a ModeBus: each step as it leaves the window (black) or pulse (grey) goes to
    // sink (i, a, b, d), frame i of the n and d frames past its start, and the voice keeps only the window and level
    template <typename Read, typename T, typename Sink>
    void run (State& s, Read&& read, T* outL, T* outR, int n, Sink&& sink) const;

    static constexpr int tableSteps = 512;  // a mode's table: d = i / tableSteps frames
    int modeCount() const { return modes; }
    const double* modeTableOf (int k) const { return modeTable[(size_t) k].data(); }
    double modeWeightOf (int k) const { return weight[(size_t) k]; }
    double decayReOf (int k) const { return decayRe[(size_t) k]; }
    double decayImOf (int k) const { return decayIm[(size_t) k]; }
    // a step's or pulse's amount in mode k d frames after it settled (d past 1: an older one, decayed exactly)
    void weightAt (int k, double d, double& wr, double& wi) const
    {
        if (d <= 1.0)
        {
            modeWeight (k, d, wr, wi);
            return;
        }
        const std::complex<double> w = std::complex<double> (startRe[(size_t) k], startIm[(size_t) k])
                                       * std::exp (std::complex<double> (poleRe[(size_t) k], poleIm[(size_t) k]) * d);
        wr = w.real();
        wi = w.imag();
    }

private:
    void make (double rate, double machineRate, Shape, double bandHz);  // what prepare keeps
    void modeWeight (int k, double d, double& wr, double& wi) const  // a tick's weight in mode k, d (0 .. 1) frames on
    {
        double p = d * modeResolution;
        p = p > 0.0 ? (p < (double) modeResolution ? p : (double) modeResolution) : 0.0;
        int i = (int) p;
        if (i >= modeResolution)
            i = modeResolution - 1;
        const double f = p - (double) i;
        const double* t = modeTable[(size_t) k].data() + 2 * i;
        wr = t[0] + (t[2] - t[0]) * f;
        wi = t[1] + (t[3] - t[1]) * f;
    }

    static constexpr int resolution = 256, modeResolution = tableSteps;
    Shape kind = Shape::none;
    double fpt = 1.0;  // frames per tick
    int half = 12, span = 0, tail = 0, modes = 0;
    bool pulses = false;
    std::vector<float> table, slope;  // black: the step's response at i / resolution - half frames (0 .. span), its rise to the next
    std::array<double, maxModes> decayRe {}, decayIm {};  // e^(p) per frame
    std::array<double, maxModes> weight {};               // 2 for a pole pair (one state for both), 1 for a real pole
    std::array<std::vector<double>, maxModes> modeTable;  // re, im at d = i / modeResolution frames
    std::array<double, maxModes> startRe {}, startIm {}, poleRe {}, poleIm {};  // the table's start, the pole per frame
};

// A fixed output's modes shared by the voices that play through it (bright, dark, grey, purple's board): the filter
// after the voices' levels, as on the machines (one filter per output, not per voice). Each voice gives its steps
// (black, purple) or pulses (grey), times its level at that frame, to add (); run () rings them. Frames are counted
// from the current window's start (at most `window` frames a run); the same at any block size.
class ModeBus
{
public:
    static constexpr int window = 256;
    void prepare (const Output& shape);  // (allocates)
    void reset();
    bool idle() const { return ! live; }
    // a step or pulse of a, b in frame i of the window, d frames past the frame's start
    void add (int i, double a, double b, double d)
    {
        if (i < 0 || i >= window || modes == 0 || ! (std::abs (a) + std::abs (b) < 1e300))
            return;  // (and NaN)
        if (d > 1.0)
        {
            addOld (i, a, b, d);
            return;
        }
        // Output::modeWeight for every mode at once: the same table, one row per d
        double p = d * (double) Output::tableSteps;
        p = p > 0.0 ? p : 0.0;
        int j = (int) p;
        j = j < Output::tableSteps ? j : Output::tableSteps - 1;
        const double f = p - (double) j;
        const double* __restrict r0 = rows.data() + (size_t) j * 2 * (size_t) modes;
        const double* __restrict r1 = r0 + 2 * modes;
        double* __restrict x = acc.data() + (size_t) i * stride;
        for (int k = 0; k < modes; ++k)
        {
            const double wr = r0[2 * k] + (r1[2 * k] - r0[2 * k]) * f, wi = r0[2 * k + 1] + (r1[2 * k + 1] - r0[2 * k + 1]) * f;
            x[4 * k] += a * wr;
            x[4 * k + 1] += a * wi;
            x[4 * k + 2] += b * wr;
            x[4 * k + 3] += b * wi;
        }
        top = i + 1 > top ? i + 1 : top;
        live = true;
    }
    // adds the window's first n frames into l, r and starts the next window there
    void run (float* l, float* r, int n);

private:
    void addOld (int i, double a, double b, double d);
    const Output* out = nullptr;
    int modes = 0;
    size_t stride = 0;
    std::vector<double> acc;   // [frame][mode][a re, a im, b re, b im]
    std::vector<double> rows;  // [d step][mode][re, im]: Output's mode tables side by side
    std::array<double, Output::maxModes> dr {}, di {}, w {};
    double re[Output::maxModes][2] {}, im[Output::maxModes][2] {};
    int top = 0;  // frames added to
    bool live = false;
};

// black's moving filter (outputs 1-2): four one-poles (three at fc, one at 12.2 fc, no resonance) whose cutoff follows
// an envelope e: fc = 780 Hz * 2^(6.11 e). A hit pulls e towards 1 (1 ms) for 4 ms, then it falls towards 0
// (104 ms); a new hit on the slice starts from where e is. The held steps band-limited to the host's band at four
// times a 48 kHz host's rate (twice 96 kHz), then the one-poles there, trapezoidal with the cutoff prewarped every
// sample as in the circuit reference (it runs at 32 times the machine's clock), then every fourth sample.
class Moving
{
public:
    void prepare (double hostRate, double machineRate);
    int factor() const { return over; }
    const Output& steps() const { return out; }
    // the envelope `frames` host frames after a hit that found it at e0
    double envelopeAt (double e0, double frames) const;

    struct State
    {
        Output::State steps;
        double s[2][4] {};
        double e = 0.0;
        int64_t pulseLeft = 0;  // oversampled frames the hit's pulse still holds
        int64_t hitAt = -1;     // an oversampled frame (of steps) where a new hit pulls e open again (-1 = none)
        // the envelope framesSinceHit host frames after a hit that found it at e0, and the steps from firstTick on
        void reset (double e0, double framesSinceHit, int64_t firstTick, int64_t firstFrame, const Moving&);
    };
    int64_t pulseFrames() const { return pulse; }
    template <typename Read, typename T>
    void run (State&, Read&& read, T* outL, T* outR, int n) const;

private:
    double gainAt (const std::vector<float>& t, double e) const
    {
        const double p = std::clamp (e, 0.0, 1.0) * (double) (gainPoints - 1);
        const auto i = std::min ((size_t) p, (size_t) gainPoints - 2);
        const double f = p - (double) i;
        return (double) t[i] + (double) (t[i + 1] - t[i]) * f;
    }
    static constexpr int gainPoints = 4096;
    Output out;  // at the oversampled rate
    double fast = 192000.0, ka = 0.0, kd = 0.0;
    int64_t pulse = 0;  // oversampled frames
    int over = 4;
    std::vector<float> g1, g4;  // G = g / (1 + g) over e in [0, 1] (fc and 12.2 fc)
};

// black's and grey's hiss, while a sample sounds (the output above -140 dBFS; it fades 50 ms after the sound stops, over
// 20 ms). black: -80 dBFS rms (20 Hz - 20 kHz), tilted -1.5 dB an octave (measured on the 26 kHz machine's sibling);
// grey: -86 dBFS rms (an estimate) shaped by the de-emphasis (circuit). Noise from the frame count, a stream per channel.
class Hiss
{
public:
    void prepare (double sampleRate);
    void reset();
    bool idle() const { return amount <= 0.0; }
    // n frames in place; on: black or grey plays (off: it fades out)
    void process (float* l, float* r, int n, int64_t frame0, Kind kind, bool on);

private:
    void make (double sampleRate);  // what prepare keeps
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    };
    static constexpr int maxSections = 10;
    double sr = 48000.0, amount = 0.0, fade = 0.0;
    int64_t quiet = 0, quietMax = 0;
    Kind shapeNow = Kind::clean;
    std::array<std::array<Biquad, maxSections>, 2> shape {};  // [0] black, [1] grey: the tilt or de-emphasis, 20 kHz lowpass
    std::array<int, 2> sections {};
    std::array<double, 2> level {};  // white noise in -> the target rms
    double z[2][maxSections][2] {};  // per channel
};

// purple's board after the voices: the post-amplifier's coupling highpass (first order, 15.9 Hz), by the bilinear
// transform prewarped at its corner (at 15.9 Hz the warp is a few parts in a million elsewhere in the band), its
// polarity given back. The lowpass before it is each voice's (Output, Shape::purple). Frame by frame, so the same at any
// block size; switched in and out over 5 ms.
class Board
{
public:
    void prepare (double sampleRate);
    void reset();
    bool idle() const { return wet <= 0.0; }
    // When the first note starts from silence there is no dry voice to fade.
    void startWet() { reset(); wet = 1.0; }
    // n frames in place; on = purple plays (off: fades out of it)
    void process (float* l, float* r, int n, bool on);

private:
    double b0 = 1.0, a1 = 0.0, wet = 0.0, wetStep = 0.0;
    double x1[2] {}, y1[2] {};
};

// --- Output::run, Moving::run --------------------------------------------------------------------------------

template <typename Read, typename T, typename Sink>
void Output::run (State& s, Read&& read, T* outL, T* outR, int n, Sink&& sink) const
{
    constexpr bool toBus = ! std::is_same_v<std::decay_t<Sink>, std::nullptr_t>;
    constexpr int64_t mask = ringSize - 1;
    const int nm = toBus ? 0 : modes;
    for (int i = 0; i < n; ++i, ++s.frame)
    {
        const double f = (double) s.frame;
        for (int k = 0; k < nm; ++k)
            for (int c = 0; c < 2; ++c)
            {
                const double a = s.re[k][c], b = s.im[k][c];
                double x = a * decayRe[(size_t) k] - b * decayIm[(size_t) k], y = a * decayIm[(size_t) k] + b * decayRe[(size_t) k];
                if (std::abs (x) + std::abs (y) < 1e-30)
                    x = y = 0.0;  // died away (no denormals, whatever the thread's floating-point mode)
                s.re[k][c] = x;
                s.im[k][c] = y;
            }
        double y0 = 0.0, y1 = 0.0;
        if (pulses)
        {
            // grey: every pulse up to this frame, into the states
            while ((double) s.made * fpt <= f)
            {
                double a = 0.0, b = 0.0;
                read (s.made, a, b);
                const double d = f - (double) s.made * fpt;
                if constexpr (toBus)
                    sink (i, a, b, d);
                for (int k = 0; k < nm; ++k)
                {
                    double wr, wi;
                    modeWeight (k, d, wr, wi);
                    s.re[k][0] += a * wr;
                    s.im[k][0] += a * wi;
                    s.re[k][1] += b * wr;
                    s.im[k][1] += b * wi;
                }
                ++s.made;
            }
        }
        else
        {
            // black: read ahead to the window's end, settle the ticks that left its start, then the window
            while ((double) s.made * fpt <= f + half)
            {
                double a = 0.0, b = 0.0;
                read (s.made, a, b);
                const auto slot = (size_t) (s.made & mask);
                s.step[slot][0] = a - s.last[0];
                s.step[slot][1] = b - s.last[1];
                s.last[0] = a;
                s.last[1] = b;
                // (0.5.1: f - made * fpt + half can round to a hair under 0 where the loop's test let the tick in; its
                // table place was -1 then, a read before the table: garbage in purple's and black's record, different
                // at each block size. Found by AddressSanitizer on the record's bounce test)
                const double p = std::max (0.0, (f - (double) s.made * fpt + half) * resolution), fl = std::floor (p);
                s.at[slot] = (int32_t) fl;
                s.frac[slot] = p - fl;
                ++s.made;
            }
            while (s.settled < s.made && s.at[s.settled & mask] >= span)
            {
                const auto slot = (size_t) (s.settled & mask);
                const double da = s.step[slot][0], db = s.step[slot][1];
                const double d = ((double) (s.at[slot] - span) + s.frac[slot]) * (1.0 / resolution);
                if constexpr (toBus)
                    sink (i, da, db, d);
                for (int k = 0; k < nm; ++k)
                {
                    double wr, wi;
                    modeWeight (k, d, wr, wi);
                    s.re[k][0] += da * wr;
                    s.im[k][0] += da * wi;
                    s.re[k][1] += db * wr;
                    s.im[k][1] += db * wi;
                }
                s.level[0] += da;
                s.level[1] += db;
                ++s.settled;
            }
            y0 = s.level[0];
            y1 = s.level[1];
            const float* t = table.data();
            const float* r = slope.data();
            for (int64_t j = s.settled; j < s.made; ++j)
            {
                const auto slot = (size_t) (j & mask);
                const int32_t at = s.at[slot];
                const double st = (double) t[at] + (double) r[at] * s.frac[slot];
                y0 += s.step[slot][0] * st;
                y1 += s.step[slot][1] * st;
                s.at[slot] = at + resolution;
            }
        }
        for (int k = 0; k < nm; ++k)
        {
            y0 += weight[(size_t) k] * s.re[k][0];
            y1 += weight[(size_t) k] * s.re[k][1];
        }
        outL[i] = (T) y0;
        outR[i] = (T) y1;
    }
}

template <typename Read, typename T>
void Moving::run (State& s, Read&& read, T* outL, T* outR, int n) const
{
    constexpr int block = 64;
    double l[block * 4], r[block * 4];
    for (int done = 0; done < n;)
    {
        const int m = std::min (block, n - done);
        const int64_t f0 = s.steps.frame;
        out.run (s.steps, read, l, r, m * over);
        for (int i = 0; i < m * over; ++i)
        {
            if (f0 + i == s.hitAt)
            {
                s.pulseLeft = pulse;
                s.hitAt = -1;
            }
            s.e = s.pulseLeft > 0 ? 1.0 + (s.e - 1.0) * ka : s.e * kd;
            if (s.pulseLeft > 0)
                --s.pulseLeft;
            const double G1 = gainAt (g1, s.e), G4 = gainAt (g4, s.e);
            double* io[2] { l + i, r + i };
            for (int c = 0; c < 2; ++c)
            {
                double u = *io[c];
                double* st = s.s[c];
                for (int k = 0; k < 3; ++k)
                {
                    const double v = (u - st[k]) * G1, lp = v + st[k];
                    st[k] = lp + v;
                    u = lp;
                }
                const double v = (u - st[3]) * G4, lp = v + st[3];
                st[3] = lp + v;
                *io[c] = lp;
            }
        }
        for (int i = 0; i < m; ++i)
        {
            outL[done + i] = (T) l[i * over];
            outR[done + i] = (T) r[i * over];
        }
        for (auto& c : s.s)
            for (double& v : c)
                if (std::abs (v) < 1e-30)
                    v = 0.0;
        done += m;
    }
}
} // namespace flipper::machine
