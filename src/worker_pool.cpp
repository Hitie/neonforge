#include "worker_pool.hpp"
#include <algorithm>
#include <cstring>
namespace nf
{
WorkerPool::WorkerPool()
{
    try
    {
        threads_.reserve(2);
        for (unsigned i = 0; i < 2; ++i)
            threads_.emplace_back([this] { run(); });
    }
    catch (...)
    {
        stop();
        throw;
    }
}
WorkerPool::~WorkerPool() { stop(); }
void WorkerPool::stop()
{
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        for (auto &[id, job] : jobs_)
        {
            (void)id;
            job->cancellation.requested.store(true);
        }
    }
    wake_.notify_all();
    for (auto &thread : threads_)
        if (thread.joinable())
            thread.join();
}
void WorkerPool::erase(std::map<nf_token, std::shared_ptr<WorkerJob>>::iterator entry)
{
    bytes_ -= entry->second->input.size() + entry->second->output.size();
    jobs_.erase(entry);
}
nf_status WorkerPool::submit(nf_token id, nf_context owner, nf_job_work_fn work,
                             nf_job_complete_fn complete, void *user, nf_bytes input,
                             uint64_t capacity)
{
    std::lock_guard lock(mutex_);
    auto count = std::count_if(jobs_.begin(), jobs_.end(),
                               [&](const auto &item) { return item.second->owner == owner; });
    if (jobs_.size() >= 256 || count >= 64 || input.size > 65536 || capacity > 65536 ||
        input.size + capacity > 8388608 - bytes_)
        return NF_E_LIMIT;
    auto job = std::make_shared<WorkerJob>();
    job->id = id;
    job->owner = owner;
    job->work = work;
    job->complete = complete;
    job->user = user;
    job->input.resize(static_cast<size_t>(input.size));
    if (input.size)
        std::memcpy(job->input.data(), input.data, static_cast<size_t>(input.size));
    job->output.resize(static_cast<size_t>(capacity));
    jobs_.emplace(id, job);
    try
    {
        queue_.push_back(id);
    }
    catch (...)
    {
        jobs_.erase(id);
        throw;
    }
    bytes_ += input.size + capacity;
    wake_.notify_one();
    return NF_OK;
}
void WorkerPool::run()
{
    for (;;)
    {
        std::shared_ptr<WorkerJob> job;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
            if (stopping_)
                return;
            auto id = queue_.front();
            queue_.pop_front();
            job = jobs_.at(id);
            job->state = WorkerJob::State::running;
        }
        nf_job_output output{sizeof(output), 0, job->output.data(), job->output.size(), 0};
        nf_status status = NF_E_CALLBACK;
        try
        {
            status = job->work({job->input.data(), job->input.size()}, &job->cancellation, &output,
                               job->user);
        }
        catch (...)
        {
            status = NF_E_CALLBACK;
        }
        if (output.struct_size != sizeof(output) || output.reserved ||
            output.data != job->output.data() || output.capacity != job->output.size() ||
            output.size > output.capacity)
            status = NF_E_ARGUMENT;
        if (status < 0 || status > NF_E_NOT_FOUND)
            status = NF_E_CALLBACK;
        {
            std::lock_guard lock(mutex_);
            job->status = status;
            job->used = status == NF_OK ? output.size : 0;
            job->state = WorkerJob::State::ready;
        }
        finished_.notify_all();
    }
}
nf_status WorkerPool::cancel(nf_context owner, nf_token id)
{
    std::unique_lock lock(mutex_);
    auto entry = jobs_.find(id);
    if (entry == jobs_.end())
        return NF_E_HANDLE;
    auto job = entry->second;
    if (job->owner != owner)
        return NF_E_OWNER;
    job->cancellation.requested.store(true);
    if (job->state == WorkerJob::State::queued)
        std::erase(queue_, id);
    finished_.wait(lock, [&] { return job->state != WorkerJob::State::running; });
    erase(entry);
    return NF_OK;
}
void WorkerPool::request_close(nf_context owner)
{
    std::lock_guard lock(mutex_);
    for (auto &[id, job] : jobs_)
    {
        (void)id;
        if (job->owner == owner)
            job->cancellation.requested.store(true);
    }
    std::erase_if(queue_, [&](auto id) { return jobs_.at(id)->owner == owner; });
    for (auto entry = jobs_.begin(); entry != jobs_.end();)
        if (entry->second->owner == owner && entry->second->state != WorkerJob::State::running)
        {
            auto old = entry++;
            erase(old);
        }
        else
            ++entry;
}
void WorkerPool::close(nf_context owner)
{
    std::unique_lock lock(mutex_);
    for (auto &[id, job] : jobs_)
    {
        (void)id;
        if (job->owner == owner)
            job->cancellation.requested.store(true);
    }
    std::erase_if(queue_, [&](auto id) { return jobs_.at(id)->owner == owner; });
    finished_.wait(lock,
                   [&]
                   {
                       return std::none_of(jobs_.begin(), jobs_.end(),
                                           [&](const auto &item)
                                           {
                                               return item.second->owner == owner &&
                                                      item.second->state ==
                                                          WorkerJob::State::running;
                                           });
                   });
    for (auto entry = jobs_.begin(); entry != jobs_.end();)
        if (entry->second->owner == owner)
        {
            auto old = entry++;
            erase(old);
        }
        else
            ++entry;
}
std::vector<nf_token> WorkerPool::ready(uint32_t maximum)
{
    std::lock_guard lock(mutex_);
    std::vector<nf_token> result;
    result.reserve(std::min<size_t>(maximum, jobs_.size()));
    for (const auto &[id, job] : jobs_)
        if (job->state == WorkerJob::State::ready && result.size() < maximum)
            result.push_back(id);
    return result;
}
std::shared_ptr<WorkerJob> WorkerPool::take(nf_token id)
{
    std::lock_guard lock(mutex_);
    auto entry = jobs_.find(id);
    if (entry == jobs_.end() || entry->second->state != WorkerJob::State::ready)
        return {};
    auto result = entry->second;
    erase(entry);
    return result;
}
nf_job_stats WorkerPool::stats(nf_context owner)
{
    std::lock_guard lock(mutex_);
    nf_job_stats result{};
    result.struct_size = sizeof(result);
    for (const auto &[id, job] : jobs_)
    {
        (void)id;
        if (job->owner != owner)
            continue;
        if (job->state == WorkerJob::State::queued)
            ++result.queued;
        else if (job->state == WorkerJob::State::running)
            ++result.running;
        else
            ++result.ready;
        result.retained_bytes += job->input.size() + job->output.size();
    }
    return result;
}
} // namespace nf
