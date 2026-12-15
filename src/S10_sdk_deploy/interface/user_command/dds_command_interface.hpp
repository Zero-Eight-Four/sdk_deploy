/**
 * @file dds_command_interface.hpp
 * @brief DDS-based user command interface via ROS 2 topic subscription
 *        参考 basic_server 发出端，订阅 /STEER 和 /GAMEPAD_KEY 话题
 * @author DeepRobotics
 * @version 2.0
 * @date 2026-08-27
 *
 * @copyright Copyright (c) 2026  DeepRobotics
 *
 */
#pragma once

#include "user_command_interface.h"
#include "rcl_runtime.hpp"
#include "posix_compat.hpp"

#include <string>

using namespace interface;
using namespace types;

class DdsCommandInterface : public UserCommandInterface {
private:
    rclcpp::Node::SharedPtr node_;
    s10_rcl::SubHandle steer_sub_;
    s10_rcl::SubHandle key_sub_;

    s10_posix::Mutex cmd_mutex_;

    void SteerCallbackRaw(const void* raw_msg);
    void KeyCallbackRaw(const void* raw_msg);

public:
    explicit DdsCommandInterface(RobotName robot_name);
    ~DdsCommandInterface() override;

    /**
     * @brief 设置 ROS 2 节点（需在 Start 前调用）
     * @param node  共享的 rclcpp 节点指针
     */
    void SetNode(rclcpp::Node::SharedPtr node) {
        node_ = std::move(node);
    }

    void Start() override;
    void Stop() override;

    UserCommand* GetUserCommand() override {
        return usr_cmd_;
    }
};
