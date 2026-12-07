/**
 * @file gamepad_interface.hpp
 * @brief gamepad
 * @author DeepRobotics
 * @version 1.0
 * @date 2026-01-07
 *
 * @copyright Copyright (c) 2025  DeepRobotics
 *
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "common_types.h"
#include "custom_types.h"
#include "user_command_interface.h"

class GamepadInterface : public interface::UserCommandInterface {
public:
    explicit GamepadInterface(RobotName robot_name);
    ~GamepadInterface() override;

    void Start() override;
    void Stop() override;
    UserCommand* GetUserCommand() override { return usr_cmd_; }

    int ParseHeader(const char* buffer, int len);
    frameInfo_t ParseHeaderInfo(const char* buffer, int len);
    bool ParseHeader(const char* buffer, int len, int& data_id, char* body, FromType& fromType);
    bool ParseData(const DataInfo& dataInfo, std::string& response);
    void PackingHeaderWithData(const std::string& in, std::string& out, int data_id = 0,
                               NetInfo perNetInfo = NetInfo{}, size_t totalSize = 0, uint8_t packetId = 0);
    void SplitRes(const std::string& in, std::vector<std::string>& out, size_t max_packet_size = 32 * 1024);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
