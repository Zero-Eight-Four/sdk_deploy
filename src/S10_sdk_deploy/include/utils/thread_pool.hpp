/**
 * @file thread_pool.hpp
 * @brief thread pool
 * @author DeepRobotics
 * @version 1.0
 * @date 2026-01-07
 *
 * @copyright Copyright (c) 2025  DeepRobotics
 *
 */
#pragma once
#include "posix_compat.hpp"
#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

class ThreadPool {
public:
    explicit ThreadPool(size_t numThreads) : stop(false) {
        for (size_t i = 0; i < numThreads; ++i) {
            workers.emplace_back([this]() {
                while (true) {
                    std::unique_ptr<TaskBase> task;
                    {
                        s10_posix::LockGuard lock(this->queueMutex);
                        while (!(this->stop || this->head_ < this->tasks.size())) {
                            this->condition.wait(this->queueMutex);
                        }
                        if (this->stop && this->head_ >= this->tasks.size()) return;
                        task = std::move(this->tasks[this->head_++]);
                        if (this->head_ == this->tasks.size()) {
                            this->tasks.clear();
                            this->head_ = 0;
                        } else if (this->head_ >= 64 && this->head_ * 2 >= this->tasks.size()) {
                            this->tasks.erase(
                                this->tasks.begin(),
                                this->tasks.begin() + static_cast<std::ptrdiff_t>(this->head_));
                            this->head_ = 0;
                        }
                    }
                    task->run();
                }
            });
        }
    }

    ~ThreadPool() {
        {
            s10_posix::LockGuard lock(queueMutex);
            stop = true;
        }
        condition.notify_all();
        for (s10_posix::Thread& worker : workers) worker.join();
    }

    template <typename F>
    void enqueue(F&& fn) {
        auto task = std::make_unique<TaskImpl<typename std::decay<F>::type>>(std::forward<F>(fn));
        {
            s10_posix::LockGuard lock(queueMutex);
            tasks.emplace_back(std::move(task));
        }
        condition.notify_one();
    }

private:
    struct TaskBase {
        virtual ~TaskBase() = default;
        virtual void run() = 0;
    };

    template <typename F>
    struct TaskImpl : TaskBase {
        explicit TaskImpl(F&& f) : fn_(std::move(f)) {}
        explicit TaskImpl(const F& f) : fn_(f) {}
        void run() override { fn_(); }
        F fn_;
    };

    std::vector<s10_posix::Thread> workers;
    std::vector<std::unique_ptr<TaskBase>> tasks;
    size_t head_ = 0;

    s10_posix::Mutex queueMutex;
    s10_posix::CondVar condition;
    std::atomic<bool> stop;
};
