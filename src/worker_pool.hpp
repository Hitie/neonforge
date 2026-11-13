#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <neonforge/jobs.h>
#include <thread>
#include <vector>
struct nf_job_cancel
{
    std::atomic<bool> requested{false};
};
namespace nf
{
struct WorkerJob
{
    enum class State
    {
        queued,
        running,
        ready
    } state = State::queued;
    nf_context owner;
    nf_token id;
    nf_job_work_fn work;
    nf_job_complete_fn complete;
    void *user;
    nf_job_cancel cancellation;
    std::vector<unsigned char> input, output;
    nf_status status = NF_E_STATE;
    uint64_t used = 0;
};
class WorkerPool
{
    std::mutex mutex_;
    std::condition_variable wake_, finished_;
    std::map<nf_token, std::shared_ptr<WorkerJob>> jobs_;
    std::deque<nf_token> queue_;
    std::vector<std::thread> threads_;
    uint64_t bytes_ = 0;
    bool stopping_ = false;
    void run();
    void stop();
    void erase(std::map<nf_token, std::shared_ptr<WorkerJob>>::iterator);

  public:
    WorkerPool();
    ~WorkerPool();
    WorkerPool(const WorkerPool &) = delete;
    WorkerPool &operator=(const WorkerPool &) = delete;
    nf_status submit(nf_token, nf_context, nf_job_work_fn, nf_job_complete_fn, void *, nf_bytes,
                     uint64_t);
    nf_status cancel(nf_context, nf_token);
    void request_close(nf_context);
    void close(nf_context);
    std::vector<nf_token> ready(uint32_t);
    std::shared_ptr<WorkerJob> take(nf_token);
    nf_job_stats stats(nf_context);
};
} // namespace nf
