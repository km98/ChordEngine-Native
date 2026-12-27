#include "Platform.h"

#include <chrono>

namespace chordengine::platform
{
namespace
{
thread_local CancelSignal* jobSignal = nullptr;
}

CancelSignal* currentCancelSignal() noexcept
{
    return jobSignal;
}

bool pauseJob(int ms)
{
    if (jobSignal != nullptr)
        return jobSignal->pause(ms);
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return true;
}

void CancelSignal::cancel()
{
    {
        // Under the lock, so a scope that ends now waits until this is done.
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        if (stop_)
            stop_();
        stop_ = nullptr;
    }
    changed_.notify_all();
}

bool CancelSignal::cancelled() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cancelled_;
}

bool CancelSignal::pause(int ms)
{
    std::unique_lock<std::mutex> lock(mutex_);
    return !changed_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return cancelled_; });
}

CancelSignal::Scope::Scope(CancelSignal* signal, std::function<void()> stop) : signal_(signal)
{
    if (signal_ == nullptr)
        return;
    std::lock_guard<std::mutex> lock(signal_->mutex_);
    if (signal_->cancelled_)
        stop();
    else
        signal_->stop_ = std::move(stop);
}

CancelSignal::Scope::~Scope()
{
    if (signal_ == nullptr)
        return;
    std::lock_guard<std::mutex> lock(signal_->mutex_);
    signal_->stop_ = nullptr;
}

struct WorkerQueue::Shared
{
    CancelSignal signal;
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<std::function<void()>> jobs;
    bool stopping = false;
    bool running = false;
};

WorkerQueue::WorkerQueue(int shutdownWaitMs)
    : shared_(std::make_shared<Shared>()), shutdownWaitMs_(shutdownWaitMs)
{
    thread_ = std::thread([shared = shared_]
    {
        jobSignal = &shared->signal;
        for (;;)
        {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(shared->mutex);
                shared->wake.wait(lock, [&] { return shared->stopping || !shared->jobs.empty(); });
                if (shared->stopping)
                    return;
                job = std::move(shared->jobs.front());
                shared->jobs.pop_front();
                shared->running = true;
            }
            job();
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                shared->running = false;
            }
            shared->idle.notify_all();
        }
    });
}

WorkerQueue::~WorkerQueue()
{
    bool finished = true;
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->jobs.clear();
        shared_->stopping = true;
    }
    shared_->wake.notify_all();
    shared_->signal.cancel();
    {
        std::unique_lock<std::mutex> lock(shared_->mutex);
        finished = shared_->idle.wait_for(lock, std::chrono::milliseconds(shutdownWaitMs_),
                                          [&] { return !shared_->running; });
    }
    if (finished)
    {
        thread_.join();
        return;
    }
    // The job holds only its own captures and `shared`, but it runs our code.
    keepModuleLoaded();
    thread_.detach();
}

void WorkerQueue::post(std::function<void()> job)
{
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        if (shared_->stopping)
            return;
        shared_->jobs.push_back(std::move(job));
    }
    shared_->wake.notify_one();
}

void WorkerQueue::clearPending()
{
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->jobs.clear();
}
} // namespace chordengine::platform
