// keyboard_interface.hpp
#pragma once

#include "user_command_interface.h"
#include "custom_types.h"
#include <atomic>
#include <mutex>
#include <thread>

class KeyboardInterface : public interface::UserCommandInterface {
private:
    std::atomic<bool> running_{false};
    std::thread kb_thread_;
    mutable std::mutex keys_mutex_;

    float max_forward_ = 1.0f;
    float max_side_    = 0.6f;
    float max_yaw_     = 1.0f;

    struct Impl;
    std::unique_ptr<Impl> impl_;

    void keyboard_loop();

public:
    explicit KeyboardInterface(types::RobotName robot_name);
    ~KeyboardInterface() override;

    void Start() override;
    void Stop() override;
    types::UserCommand* GetUserCommand() override { return usr_cmd_; }
    void set_max_velocities(float fwd, float side, float yaw);
};
