/**
 * @file heartbeat.hpp
 * @brief heartbeat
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
#include <cstdio>
#include <vector>

class Heartbeat {
public:
    Heartbeat() {
        mIsRunning_.store(true, std::memory_order_release);
        heartbeatCheckThread_ = s10_posix::Thread([this]() { heartbeatCheckThread(); });
    }
    ~Heartbeat() {
        mIsRunning_.store(false, std::memory_order_release);
        heartbeatCheckThread_.join();
    }

    void wakeUp(const NetInfo& netInfo) {
        s10_posix::LockGuard lock(mutex_);
        for (auto& clientInfo : clientInfoList_) {
            if (clientInfo.ip == netInfo.ip && clientInfo.port == netInfo.port) {
                clientInfo.isLive = true;
                return;
            }
        }

        ClientInfo clientInfo;
        clientInfo.ip = netInfo.ip;
        clientInfo.port = netInfo.port;
        clientInfo.fromType = netInfo.fromType;
        clientInfo.isLive = true;
        clientInfoList_.push_back(clientInfo);
    }

    template <typename Container>
    void GetLiveList(Container& netInfos) {
        netInfos.clear();
        s10_posix::LockGuard lock(mutex_);
        for (const auto& clientInfo : clientInfoList_) {
            NetInfo netInfo;
            netInfo.ip = clientInfo.ip;
            netInfo.port = clientInfo.port;
            netInfo.fromType = clientInfo.fromType;
            netInfos.push_back(netInfo);
        }
    }

    void DeleteClient(const NetInfo& netInfo) {
        s10_posix::LockGuard lock(mutex_);
        for (auto it = clientInfoList_.begin(); it != clientInfoList_.end();) {
            if (it->ip == netInfo.ip && it->port == netInfo.port) {
                it = clientInfoList_.erase(it);
            } else {
                ++it;
            }
        }
    }

private:
    void heartbeatCheckThread() {
        bool flag = false;
        while (mIsRunning_.load(std::memory_order_acquire)) {
            for (int step = 0; step < 20 && mIsRunning_.load(std::memory_order_acquire); ++step) {
                s10_posix::sleep_ms(100);
            }
            if (!mIsRunning_.load(std::memory_order_acquire)) break;

            const int64_t now_ns = s10_posix::monotonic_ns();
            const int64_t last_ns = lastHeartbeatTimeNs_.load(std::memory_order_acquire);
            const int64_t elapsed_ns = now_ns - last_ns;
            if (elapsed_ns >= 2000000000LL) {
                if (!flag) {
                    std::puts("Heartbeat timeout!");
                    std::fflush(stdout);
                }
                isConntected_.store(false, std::memory_order_relaxed);
                flag = true;

                s10_posix::LockGuard lock(mutex_);
                clientInfoList_.clear();
            } else {
                isConntected_.store(true, std::memory_order_relaxed);
                flag = false;
            }

            s10_posix::LockGuard lock(mutex_);
            if (!clientInfoList_.empty()) {
                for (auto it = clientInfoList_.begin(); it != clientInfoList_.end();) {
                    if (!it->isLive) {
                        it = clientInfoList_.erase(it);
                    } else {
                        it->isLive = false;
                        ++it;
                    }
                }
            }
        }
    }

public:
    std::atomic<bool> mIsRunning_{false};
    std::atomic<int64_t> lastHeartbeatTimeNs_{0};
    s10_posix::Thread heartbeatCheckThread_;
    std::atomic<bool> isConntected_{false};

    struct ClientInfo : public NetInfo {
        bool isLive;
    };

    s10_posix::Mutex mutex_;
    std::vector<ClientInfo> clientInfoList_;
};
