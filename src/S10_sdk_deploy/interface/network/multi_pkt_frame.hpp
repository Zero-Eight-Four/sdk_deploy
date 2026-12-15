/**
 * @file multi_pkt_frame.hpp
 * @brief 多包帧合并处理（与 basic_server MultiPktFrame 对齐）
 * @author DeepRobotics
 * @version 1.0
 * @date 2026-01-07
 *
 * @copyright Copyright (c) 2025  DeepRobotics
 *
 */
#pragma once

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

#include "common_types.h"
#include "posix_compat.hpp"

class MultiPktFrame {
public:
    struct FrameBuffer {
        int frame_Id{0};
        size_t total_length{0};
        size_t received_length{0};
        std::vector<std::pair<int, std::vector<char>>> packets;
        bool has_header{false};
        uint64_t lastTime{0};
    };

    MultiPktFrame();
    ~MultiPktFrame();

    bool dealMultiPacket(types::frameInfo_t& frameInfo, std::shared_ptr<char> data);
    std::shared_ptr<char> assembleAndProcessFrame(int frame_id);
    void clearFrameBuffer(int frame_id);

private:
    FrameBuffer* findBuffer(int frame_id);
    bool checkFrameComplete(int frame_id);
    void clearBuffer();

    s10_posix::Thread mClearBufferThread_;
    std::atomic<bool> mRunning_{false};
    std::vector<FrameBuffer> mRecvBufferMap_;
    s10_posix::Mutex mBufferMutex_;
};
