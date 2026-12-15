#include "multi_pkt_frame.hpp"

#include <cstdio>
#include <cstring>

MultiPktFrame::MultiPktFrame() {
    mRunning_.store(true, std::memory_order_release);
    mClearBufferThread_ = s10_posix::Thread([this]() { clearBuffer(); });
}

MultiPktFrame::~MultiPktFrame() {
    mRunning_.store(false, std::memory_order_release);
    mClearBufferThread_.join();
    s10_posix::LockGuard lock(mBufferMutex_);
    mRecvBufferMap_.clear();
}

bool MultiPktFrame::dealMultiPacket(types::frameInfo_t& frameInfo, std::shared_ptr<char> data) {
    int recvFrameId = frameInfo.frameId;
    int recvPacketId = frameInfo.packetId;
    size_t packet_data_len = frameInfo.packetLen - types::kHeaderSize;
    (void)packet_data_len;

    const int64_t timestamp = s10_posix::monotonic_sec();

    s10_posix::LockGuard lock(mBufferMutex_);
    FrameBuffer* fb = findBuffer(recvFrameId);
    if (!fb) {
        mRecvBufferMap_.emplace_back();
        fb = &mRecvBufferMap_.back();
        fb->frame_Id = recvFrameId;
    }
    auto& frame_buffer = *fb;
    frame_buffer.total_length = frameInfo.frameLen + types::kHeaderSize;
    frame_buffer.lastTime = timestamp;

    if (recvPacketId < 0 || recvPacketId > types::kMaxPacketCount) {
        std::printf("[MultiPkt] Invalid packet ID: %d\n", recvPacketId);
        std::fflush(stdout);
        return false;
    }

    for (const auto& kv : frame_buffer.packets) {
        if (kv.first == recvPacketId) {
            std::printf("[MultiPkt] Duplicate packet ID: %d\n", recvPacketId);
            std::fflush(stdout);
            return false;
        }
    }

    std::vector<char> packet_data = (recvPacketId == 0)
        ? std::vector<char>(data.get(), data.get() + frameInfo.packetLen)
        : std::vector<char>(data.get() + types::kHeaderSize, data.get() + frameInfo.packetLen);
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

std::shared_ptr<char> MultiPktFrame::assembleAndProcessFrame(int frame_id) {
    s10_posix::LockGuard lock(mBufferMutex_);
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

void MultiPktFrame::clearFrameBuffer(int frame_id) {
    s10_posix::LockGuard lock(mBufferMutex_);
    for (auto it = mRecvBufferMap_.begin(); it != mRecvBufferMap_.end(); ++it) {
        if (it->frame_Id == frame_id) {
            mRecvBufferMap_.erase(it);
            break;
        }
    }
}

MultiPktFrame::FrameBuffer* MultiPktFrame::findBuffer(int frame_id) {
    for (auto& fb : mRecvBufferMap_) {
        if (fb.frame_Id == frame_id) return &fb;
    }
    return nullptr;
}

bool MultiPktFrame::checkFrameComplete(int frame_id) {
    FrameBuffer* fb = findBuffer(frame_id);
    if (!fb) return false;
    auto& frame_buffer = *fb;

    if (frame_buffer.received_length < frame_buffer.total_length) return false;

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

void MultiPktFrame::clearBuffer() {
    while (mRunning_.load(std::memory_order_acquire)) {
        for (int step = 0; step < 10 && mRunning_.load(std::memory_order_acquire); ++step) {
            s10_posix::sleep_ms(100);
        }
        if (!mRunning_.load(std::memory_order_acquire)) break;
        const int64_t timestamp = s10_posix::monotonic_sec();

        s10_posix::LockGuard lock(mBufferMutex_);
        for (auto it = mRecvBufferMap_.begin(); it != mRecvBufferMap_.end();) {
            if (timestamp > static_cast<int64_t>(it->lastTime) && (timestamp - static_cast<int64_t>(it->lastTime)) > 3) {
                std::printf("[MultiPkt] Frame %d timeout, auto-cleared\n", it->frame_Id);
                std::fflush(stdout);
                it = mRecvBufferMap_.erase(it);
            } else {
                ++it;
            }
        }
    }
}
