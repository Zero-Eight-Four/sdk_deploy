#pragma once

#include <cerrno>
#include <cstdint>
#include <pthread.h>
#include <stdexcept>
#include <time.h>
#include <type_traits>
#include <unistd.h>
#include <utility>

namespace s10_posix {

class Mutex {
public:
    Mutex() = default;
    ~Mutex() { pthread_mutex_destroy(&m_); }

    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;

    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }
    pthread_mutex_t* native_handle() { return &m_; }

private:
    pthread_mutex_t m_ = PTHREAD_MUTEX_INITIALIZER;
};

class LockGuard {
public:
    explicit LockGuard(Mutex& m) : m_(m) { m_.lock(); }
    ~LockGuard() { m_.unlock(); }

    LockGuard(const LockGuard&) = delete;
    LockGuard& operator=(const LockGuard&) = delete;

private:
    Mutex& m_;
};

class CondVar {
public:
    CondVar() = default;
    ~CondVar() { pthread_cond_destroy(&c_); }

    CondVar(const CondVar&) = delete;
    CondVar& operator=(const CondVar&) = delete;

    void wait(Mutex& m) { pthread_cond_wait(&c_, m.native_handle()); }
    void notify_one() { pthread_cond_signal(&c_); }
    void notify_all() { pthread_cond_broadcast(&c_); }

private:
    pthread_cond_t c_ = PTHREAD_COND_INITIALIZER;
};

class Thread {
public:
    Thread() = default;

    template <typename Fn, typename = std::enable_if_t<!std::is_same_v<std::decay_t<Fn>, Thread>>>
    explicit Thread(Fn&& fn) {
        using FnT = std::decay_t<Fn>;
        struct Box {
            FnT fn;
            explicit Box(Fn&& f) : fn(std::forward<Fn>(f)) {}
        };
        auto* box = new Box(std::forward<Fn>(fn));
        auto entry = +[](void* arg) -> void* {
            auto* b = static_cast<Box*>(arg);
            try {
                b->fn();
            } catch (...) {
                delete b;
                throw;
            }
            delete b;
            return nullptr;
        };
        if (pthread_create(&tid_, nullptr, entry, box) == 0) {
            joinable_ = true;
        } else {
            delete box;
            throw std::runtime_error("s10_posix::Thread: pthread_create failed");
        }
    }

    ~Thread() {
        if (joinable_) {
            pthread_detach(tid_);
            joinable_ = false;
        }
    }

    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    Thread(Thread&& o) noexcept : tid_(o.tid_), joinable_(o.joinable_) {
        o.joinable_ = false;
    }

    Thread& operator=(Thread&& o) noexcept {
        if (this != &o) {
            if (joinable_) {
                pthread_detach(tid_);
            }
            tid_ = o.tid_;
            joinable_ = o.joinable_;
            o.joinable_ = false;
        }
        return *this;
    }

    bool joinable() const { return joinable_; }

    void join() {
        if (joinable_) {
            pthread_join(tid_, nullptr);
            joinable_ = false;
        }
    }

private:
    pthread_t tid_{};
    bool joinable_ = false;
};

inline int64_t monotonic_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

inline double monotonic_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
}

inline int64_t monotonic_sec() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec);
}

inline void realtime_sec_ms(time_t& sec_out, int& ms_out) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    sec_out = ts.tv_sec;
    ms_out = static_cast<int>(ts.tv_nsec / 1000000L);
}

inline void sleep_ns(int64_t ns) {
    if (ns <= 0) return;
    timespec req{};
    req.tv_sec = static_cast<time_t>(ns / 1000000000LL);
    req.tv_nsec = static_cast<long>(ns % 1000000000LL);
    timespec rem{};
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

inline void sleep_us(int64_t us) {
    sleep_ns(us * 1000LL);
}

inline void sleep_ms(int64_t ms) {
    sleep_ns(ms * 1000000LL);
}

}  // namespace s10_posix
