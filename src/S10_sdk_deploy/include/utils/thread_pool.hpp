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
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>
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
                        std::unique_lock<std::mutex> lock(this->queueMutex);
                        this->condition.wait(lock, [this] {
                            return this->stop || this->head_ < this->tasks.size();
                        });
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
            std::unique_lock<std::mutex> lock(queueMutex);
            stop = true;
        }
        condition.notify_all();
        for (std::thread& worker : workers) worker.join();
    }

    template <typename F>
    void enqueue(F&& fn) {
        auto task = std::make_unique<TaskImpl<typename std::decay<F>::type>>(std::forward<F>(fn));
        {
            std::unique_lock<std::mutex> lock(queueMutex);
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

    std::vector<std::thread> workers;
    std::vector<std::unique_ptr<TaskBase>> tasks;
    size_t head_ = 0;

    std::mutex queueMutex;
    std::condition_variable condition;
    std::atomic<bool> stop;
};
