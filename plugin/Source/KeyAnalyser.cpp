// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "KeyAnalyser.h"

namespace flipperplug
{
KeyAnalyser::KeyAnalyser() { worker = std::thread ([this] { run(); }); }

KeyAnalyser::~KeyAnalyser()
{
    {
        std::lock_guard lk (mutex);
        quitting = true;
    }
    wake.notify_all();
    worker.join();
}

void KeyAnalyser::changed()
{
    st.serial = ++serialNow;
    idle.notify_all();
}

void KeyAnalyser::request (std::shared_ptr<const SampleData> sample, int64_t start, int64_t end, int delayMs)
{
    {
        std::lock_guard lk (mutex);
        wanted = ++latest;  // one running stops at its next frame
        if (sample == nullptr)
        {
            pending.reset();
            st.status = Status::none;
            st.result = {};
            st.sample.reset();
            st.start = st.end = 0;
        }
        else
        {
            pending = Job { std::move (sample), start, end, std::chrono::steady_clock::now() + std::chrono::milliseconds (std::max (0, delayMs)), latest };
            st.status = Status::waiting;
            st.due = pending->due;
        }
        changed();
    }
    wake.notify_all();
}

KeyAnalyser::State KeyAnalyser::state() const
{
    std::lock_guard lk (mutex);
    return st;
}

bool KeyAnalyser::waitUntilIdle (int ms) const
{
    std::unique_lock lk (mutex);
    return idle.wait_for (lk, std::chrono::milliseconds (ms), [this] { return ! pending.has_value() && ! running; });
}

void KeyAnalyser::run()
{
    std::unique_lock lk (mutex);
    for (;;)
    {
        wake.wait (lk, [this] { return quitting.load() || pending.has_value(); });
        if (quitting)
            return;
        if (const auto due = pending->due; std::chrono::steady_clock::now() < due)
        {
            wake.wait_until (lk, due);  // a newer request may come first: look again
            continue;
        }
        const Job job = *pending;
        pending.reset();
        running = true;
        st.status = Status::analysing;
        changed();
        lk.unlock();

        ++started;
        bool cut = false;
        const auto result = flipper::keydetect::detect (job.sample->audio, job.start, job.end, [this, &cut, id = job.id] {
            cut = quitting.load() || wanted.load() != id;
            return cut;
        });
        if (cut)
            ++stopped;
        ++finished;

        lk.lock();
        running = false;
        if (job.id == latest && ! quitting)
        {
            st.status = Status::done;
            st.result = result;
            st.sample = job.sample;
            st.start = job.start;
            st.end = job.end;
        }
        changed();
    }
}
} // namespace flipperplug
