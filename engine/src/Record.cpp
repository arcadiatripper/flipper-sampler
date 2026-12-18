// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Record.h"

#include <numbers>

namespace flipper::record
{
namespace
{
double finiteOr (double v, double fallback) { return std::isfinite (v) ? v : fallback; }
} // namespace

double faderGain (double position, double curve, double cutIn, bool reverse)
{
    double u = std::clamp (finiteOr (position, 1.0), 0.0, 1.0);
    if (reverse)
        u = 1.0 - u;
    const double in = std::clamp (finiteOr (cutIn, defaultCutIn), 0.0, 0.5);
    if (u <= in)
        return 0.0;
    const double x = (u - in) / (1.0 - in);
    const double width = std::pow (sharpWidth, std::clamp (finiteOr (curve, 1.0), 0.0, 1.0));
    return std::sin (0.5 * std::numbers::pi * std::min (1.0, x / width));
}

// --- Ramp --------------------------------------------------------------------------------------------------------

void Ramp::prepare (double sampleRate, double seconds)
{
    frames = std::max (1, (int) std::lround (seconds * sampleRate));
    left = 0;
    value = target;
}

void Ramp::reset (double v)
{
    value = target = finiteOr (v, 0.0);
    left = 0;
}

void Ramp::set (double t)
{
    t = finiteOr (t, 0.0);
    if (t == target)
        return;
    target = t;
    step = (target - value) / (double) frames;
    left = frames;
}

// --- Platter -----------------------------------------------------------------------------------------------------

void Platter::prepare (double sampleRate)
{
    sr = sampleRate > 0.0 && std::isfinite (sampleRate) ? sampleRate : 48000.0;
    omega = 2.0 * std::numbers::pi * handHz;
    slip = slipPerSecond / sr;
    pauseFrames = std::max (1, (int) std::lround (pauseSeconds * sr));
    reset();
}

void Platter::reset()
{
    p = v = 0.0;
    motorWanted = false;
    motor = 0.0;
    push = pushParam = 0.0;
    held = grabbed = false;
    goal = aim = aimStep = 0.0;
    aimLeft = 0;
    sinceInput = 1 << 30;
    handAt = 0.0;
    jogLeft = 0;
    touchLeft.fill (0);
    touchAt.fill (0.0);
    holding = 0;
    driving = false;
}

bool Platter::handOn() const
{
    if (grabbed || holding != 0 || jogLeft > 0)
        return true;
    for (int t : touchLeft)
        if (t > 0)
            return true;
    return false;
}

int Platter::framesToSettle() const
{
    int n = 1 << 30;
    if (motorWanted && motor < 1.0 && startStep > 0.0)
        n = std::max (1, (int) std::ceil ((1.0 - motor) / startStep));
    if (jogLeft > 0)
        n = std::min (n, jogLeft);
    for (int t : touchLeft)
        if (t > 0)
            n = std::min (n, t);
    return n;
}

bool Platter::resting() const { return v == 0.0 && motor == 0.0 && ! motorWanted && ! handOn() && ! pushed() && ! driving; }

double Platter::pushNow() const
{
    const double x = std::clamp (push + pushParam, -1.0, 1.0);
    return x >= 0.0 ? x : 2.0 * x;
}

void Platter::setMotor (bool on, double startSeconds, double stopSeconds)
{
    startSeconds = std::max (0.0, finiteOr (startSeconds, 0.0));
    stopSeconds = std::max (0.0, finiteOr (stopSeconds, 0.0));
    startStep = startSeconds > 0.0 ? 1.0 / (startSeconds * sr) : 2.0;
    stopStep = stopSeconds > 0.0 ? 1.0 / (stopSeconds * sr) : 2.0;
    if (on && ! motorWanted && startSeconds <= 0.0)
    {
        // at once: full speed on the first frame (a record started with the DAW stays on its grid)
        motor = 1.0;
        if (! handOn())
            v = motor * (1.0 + pushNow());
    }
    motorWanted = on;
}

void Platter::take()
{
    // the hand stops the record where it is: the spring's rest is where a critically damped stop from this speed
    // ends, so it never comes back
    held = true;
    goal = aim = p + v / omega;
    aimLeft = 0;
}

void Platter::moveBy (double seconds)
{
    if (! held || ! std::isfinite (seconds))
        return;
    goal += seconds;
    // spread over the time since the hand's last input (1 .. 40 ms; after a pause, 8 ms)
    const auto ms = [this] (double m) { return std::max<int64_t> (1, (int64_t) std::llround (m * 0.001 * sr)); };
    const int64_t lo = ms (1.0), hi = ms (40.0);
    const int64_t frames = sinceInput > hi ? ms (8.0) : std::clamp (sinceInput, lo, hi);
    aimStep = (goal - aim) / (double) frames;
    aimLeft = (int) frames;
    sinceInput = 0;
}

void Platter::setGrab (bool on, double handTurns)
{
    if (on && ! grabbed)
    {
        handAt = finiteOr (handTurns, 0.0);
        if (! held)
            take();
    }
    grabbed = on;
}

void Platter::setHand (double handTurns)
{
    if (! std::isfinite (handTurns))
        return;
    if (grabbed)
        moveBy ((handTurns - handAt) * secondsPerTurn);
    handAt = handTurns;
}

void Platter::jog (double turns)
{
    if (! std::isfinite (turns))
        return;
    if (! held)
        take();
    jogLeft = pauseFrames;
    moveBy (turns * secondsPerTurn);
}

void Platter::touch (int source, double turns)
{
    if (source < 0 || source >= maxSources || ! std::isfinite (turns))
        return;
    auto& left = touchLeft[(size_t) source];
    auto& at = touchAt[(size_t) source];
    if (left <= 0)
    {
        // a new touch: the hand takes the record here (no jump)
        at = turns;
        left = pauseFrames;
        if (! held)
            take();
        return;
    }
    left = pauseFrames;
    moveBy ((turns - at) * secondsPerTurn);
    at = turns;
}

void Platter::wheel (double amount) { push = std::clamp (finiteOr (amount, 0.0), -1.0, 1.0); }

void Platter::setPush (double amount)
{
    // (a parameter's centre can come as a hair off 0: within 0.0005 of it is none)
    const double x = std::clamp (finiteOr (amount, 0.0), -1.0, 1.0);
    pushParam = std::abs (x) < 0.0005 ? 0.0 : x;
}

void Platter::settle()
{
    held = false;
    driving = false;
    v = motor * (1.0 + pushNow());
}

void Platter::hold (int source, bool on)
{
    if (source < 0 || source >= maxSources)
        return;
    const uint32_t bit = 1u << source;
    if (on)
    {
        holding |= bit;
        if (! held)
            take();
    }
    else
        holding &= ~bit;
}

void Platter::releaseAll()
{
    grabbed = false;
    holding = 0;
    jogLeft = 0;
    touchLeft.fill (0);
    push = 0.0;
}

double Platter::step()
{
    if (held && ! handOn())
        held = false;  // let go: the record carries on at the hand's speed and catches up with the platter
    else if (! held && handOn())
        take();
    motor = motorWanted ? std::min (1.0, motor + startStep) : std::max (0.0, motor - stopStep);
    if (held)
    {
        if (aimLeft > 0)
        {
            aim += aimStep;
            if (--aimLeft == 0)
                aim = goal;
        }
        v += (omega * omega * (aim - p) - 2.0 * omega * v) / sr;
        v = std::clamp (v, -handMaxSpeed, handMaxSpeed);  // a heavy record: no faster than this however fast the hand
    }
    else
    {
        // (0.7.0, 레네's Q18) the push bends a turning record as its "x" says (motor x (1 + push)); a stopped one stays
        // stopped (it turned it: an automation lane off centre played the deck with its motor off)
        const double target = motor * (1.0 + pushNow());
        v += std::clamp (target - v, -slip, slip);
    }
    if (! std::isfinite (v))
        v = 0.0;
    v = std::clamp (v, -maxSpeed, maxSpeed);
    if (std::abs (v) < 1e-12 && ! held)
        v = 0.0;
    p += v / sr;
    if (jogLeft > 0)
        --jogLeft;
    for (int& t : touchLeft)
        if (t > 0)
            --t;
    if (sinceInput < (1 << 30))
        ++sinceInput;
    return v;
}

double Platter::drive (double speed)
{
    driving = true;
    motor = motorWanted ? std::min (1.0, motor + startStep) : std::max (0.0, motor - stopStep);
    v = std::clamp (finiteOr (speed, 0.0), -maxSpeed, maxSpeed);
    p += v / sr;
    // the other hands' pauses run on underneath (a knob let go meanwhile is let go)
    if (jogLeft > 0)
        --jogLeft;
    for (int& t : touchLeft)
        if (t > 0)
            --t;
    if (sinceInput < (1 << 30))
        ++sinceInput;
    if (held)
    {
        // a person's hand under the pattern's: it takes the record where the pattern leaves it
        goal = aim = p;
        aimLeft = 0;
    }
    return v;
}

void Platter::letGo()
{
    if (! driving)
        return;
    driving = false;
    v = 0.0;  // stopped dead where it is
    if (held)
    {
        goal = aim = p;
        aimLeft = 0;
    }
}
// --- Brake (0.6.1) ---------------------------------------------------------------------------------------------

void Brake::prepare (double sampleRate)
{
    sr = sampleRate > 0.0 && std::isfinite (sampleRate) ? sampleRate : 48000.0;
    size = std::max (64, (int) std::ceil (ringSeconds * sr));
    ringL.assign ((size_t) size, 0.0f);
    ringR.assign ((size_t) size, 0.0f);
    joinLen = std::max (1, (int) std::lround (0.005 * sr));
    reset();
}

void Brake::reset()
{
    std::fill (ringL.begin(), ringL.end(), 0.0f);
    std::fill (ringR.begin(), ringR.end(), 0.0f);
    w = 0;
    wi = 0;
    r = 0.0;
    spd = 1.0;
    joinLeft = 0;
    state = State::live;
    on = false;
}

void Brake::set (bool engage, double startSeconds, double stopSeconds)
{
    startSeconds = std::max (0.0, finiteOr (startSeconds, 0.0));
    stopSeconds = std::max (0.0, finiteOr (stopSeconds, 0.0));
    // at once: 5 ms (a stop that clicks is no stop); a start at once joins the live sound at once (5 ms crossfade)
    downStep = 1.0 / (std::max (0.005, stopSeconds) * sr);
    upStep = startSeconds > 0.0 ? 1.0 / (startSeconds * sr) : 2.0;
    if (engage == on)
        return;
    on = engage;
    if (on)
    {
        if (state == State::live)
        {
            r = (double) w;  // the next frame's read starts on the live sound (the frame it writes)
            spd = 1.0;
        }
        state = State::braking;  // (rising or joining: it slows again from where it is)
    }
    else if (state == State::braking)
        state = State::rising;
}

double Brake::read (const std::vector<float>& buf, double at) const
{
    const auto i = (int64_t) std::floor (at);
    const double f = at - (double) i;
    auto s = [&] (int64_t k) { return (double) buf[(size_t) (((k % size) + size) % size)]; };
    if (f <= 0.0)
        return s (i);
    if (i - 1 >= 0 && i + 2 <= w - 1)
    {
        // 4-point Hermite where the frames around are written
        const double y0 = s (i - 1), y1 = s (i), y2 = s (i + 1), y3 = s (i + 2);
        const double c1 = 0.5 * (y2 - y0), c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3, c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    return s (i) + (s (i + 1) - s (i)) * f;
}

void Brake::process (float* left, float* right, int n)
{
    for (int k = 0; k < n; ++k)
    {
        const float inL = std::isfinite (left[k]) ? left[k] : 0.0f, inR = std::isfinite (right[k]) ? right[k] : 0.0f;
        ringL[(size_t) wi] = inL;  // (0.7.4: wi is w % size, kept as it goes: a 64-bit % a frame was most of a live brake's time)
        ringR[(size_t) wi] = inR;
        ++w;
        wi = wi + 1 == size ? 0 : wi + 1;
        if (state == State::live)
            continue;
        if (state == State::braking)
            spd = std::max (0.0, spd - downStep);
        else if (state == State::rising)
        {
            spd = std::min (1.0, spd + upStep);
            if (spd >= 1.0)
            {
                state = State::joining;
                joinLeft = joinLen;
            }
        }
        // never further back than the ring holds (a long hold spins up from there), never ahead of the live frame
        r = std::clamp (r, (double) (w - 1) - (double) (size - 8), (double) (w - 1));
        const double g = speedGain (spd);
        double l = g > 0.0 ? read (ringL, r) * g : 0.0, rr = g > 0.0 ? read (ringR, r) * g : 0.0;
        r += spd;
        if (state == State::joining)
        {
            // back on the song: the held sound fades out as the live one fades in
            const double x = (double) joinLeft / (double) joinLen;
            const double old = 0.5 - 0.5 * std::cos (std::numbers::pi * x);
            l = l * old + (double) inL * (1.0 - old);
            rr = rr * old + (double) inR * (1.0 - old);
            if (--joinLeft <= 0)
                state = State::live;
        }
        left[k] = (float) l;
        right[k] = (float) rr;
    }
}

} // namespace flipper::record
