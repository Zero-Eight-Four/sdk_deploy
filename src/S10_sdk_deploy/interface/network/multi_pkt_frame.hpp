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

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "common_types.h"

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

    MultiPktFrame() {
        mClearBufferThread_ = std::make_unique<std::thread>(&MultiPktFrame::clearBuffer, this);
    }

    ~MultiPktFrame() {
        // 标记退出（简单处理，线程会在超时逻辑中自然退出）
        mRecvBufferMap_.clear();
    }

    /**
     * @brief 处理一个分包，返回 true 表示该帧已完整
     */
    bool dealMultiPacket(frameInfo_t& frameInfo, std::shared_ptr<char> data) {
        int recvFrameId = frameInfo.frameId;
        int recvPacketId = frameInfo.packetId;
        size_t packet_data_len = frameInfo.packetLen - kHeaderSize;

        auto now = std::chrono::system_clock::now();
        auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

        std::lock_guard<std::mutex> lock(mBufferMutex_);
        FrameBuffer* fb = findBuffer(recvFrameId);
        if (!fb) {
            mRecvBufferMap_.emplace_back();
            fb = &mRecvBufferMap_.back();
            fb->frame_Id = recvFrameId;
        }
        auto& frame_buffer = *fb;
        frame_buffer.total_length = frameInfo.frameLen + kHeaderSize;
        frame_buffer.lastTime = timestamp;

        // 包编号有效性检查
        if (recvPacketId < 0 || recvPacketId > kMaxPacketCount) {
            std::printf("[MultiPkt] Invalid packet ID: %d\n", recvPacketId);
            std::fflush(stdout);
            return false;
        }

        // 去重
        for (const auto& kv : frame_buffer.packets) {
            if (kv.first == recvPacketId) {
                std::printf("[MultiPkt] Duplicate packet ID: %d\n", recvPacketId);
                std::fflush(stdout);
                return false;
            }
        }

        // 存储数据包：packetId==0 包含完整协议头，后续包只含 body（按 packetId 升序插入）
        std::vector<char> packet_data = (recvPacketId == 0)
            ? std::vector<char>(data.get(), data.get() + frameInfo.packetLen)
            : std::vector<char>(data.get() + kHeaderSize, data.get() + frameInfo.packetLen);
        if (recvPacketId == 0) {
            frame_buffer.has_header = true;
        }
        frame_buffer.received_length += packet_data.size();
        auto insert_pos = frame_buffer.packets.begin();
        while (insert_pos != frame_buffer.packets.end() && insert_pos->first < recvPacketId) {
            ++insert_pos;
        }
        frame_buffer.packets.emplace(insert_pos, recvPacketId, std::move(packet_data));

        return checkFrameComplete(recvFrameId);
    }

    /**
     * @brief 将已完整的帧拼接为连续 buffer
     */
    std::shared_ptr<char> assembleAndProcessFrame(int frame_id) {
        std::lock_guard<std::mutex> lock(mBufferMutex_);
        FrameBuffer* fb = findBuffer(frame_id);
        if (!fb) {
            return nullptr;
        }
        auto& frame_buffer = *fb;
        std::shared_ptr<char> complete_buffer =
            std::shared_ptr<char>(new char[frame_buffer.total_length], [](char* p) { delete[] p; });

        size_t current_pos = 0;
        for (const auto& packet_pair : frame_buffer.packets) {
            const auto& packet_data = packet_pair.second;
            size_t packet_size = packet_data.size();

            if (current_pos + packet_size > frame_buffer.total_length) {
                std::printf("[MultiPkt] Assembly overflow!\n");
                std::fflush(stdout);
                return nullptr;
            }

            std::memcpy(complete_buffer.get() + current_pos, packet_data.data(), packet_size);
            current_pos += packet_size;
        }

        if (current_pos != frame_buffer.total_length) {
            std::printf("[MultiPkt] Length mismatch: expected=%zu actual=%zu\n",
                        frame_buffer.total_length, current_pos);
            std::fflush(stdout);
            return nullptr;
        }

        return complete_buffer;
    }

    void clearFrameBuffer(int frame_id) {
        std::lock_guard<std::mutex> lock(mBufferMutex_);
        for (auto it = mRecvBufferMap_.begin(); it != mRecvBufferMap_.end(); ++it) {
            if (it->frame_Id == frame_id) {
                mRecvBufferMap_.erase(it);
                break;
            }
        }
    }

private:
    FrameBuffer* findBuffer(int frame_id) {
        for (auto& fb : mRecvBufferMap_) {
            if (fb.frame_Id == frame_id) return &fb;
        }
        return nullptr;
    }

    bool checkFrameComplete(int frame_id) {
        FrameBuffer* fb = findBuffer(frame_id);
        if (!fb) return false;
        auto& frame_buffer = *fb;

        if (frame_buffer.received_length < frame_buffer.total_length) return false;

        // 检查包编号连续性
        int expected_packet = 0;
        for (const auto& packet_pair : frame_buffer.packets) {
            if (packet_pair.first != expected_packet) {
                std::printf("[MultiPkt] Packet ID not contiguous, expected=%d actual=%d\n",
                            expected_packet, packet_pair.first);
                std::fflush(stdout);
                return false;
            }
            expected_packet++;
        }

        if (!frame_buffer.has_header) {
            std::printf("[MultiPkt] Missing header packet (ID=0)\n");
            std::fflush(stdout);
            return false;
        }

        return true;
    }

    /**
     * @brief 后台线程：清理超时帧缓冲区（>3秒未更新）
     */
    void clearBuffer() {
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            auto now = std::chrono::system_clock::now();
            auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();

            std::lock_guard<std::mutex> lock(mBufferMutex_);
            for (auto it = mRecvBufferMap_.begin(); it != mRecvBufferMap_.end();) {
                if (timestamp - it->lastTime > 3) {
                    std::printf("[MultiPkt] Frame %d timeout, auto-cleared\n", it->frame_Id);
                    std::fflush(stdout);
                    it = mRecvBufferMap_.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }

    std::unique_ptr<std::thread> mClearBufferThread_;
    std::vector<FrameBuffer> mRecvBufferMap_;
    std::mutex mBufferMutex_;
};
