#include "dds_command_interface.hpp"
#include "rcl_runtime_internal.hpp"

#include <drdds/msg/steer.h>
#include <std_msgs/msg/string.h>

#include <chrono>
#include <cstdio>
#include <cstring>

namespace {

// 静态映射（G20 + G12 兼容映射）
struct KeyEntry {
    const char* name;
    KeyCode code;
};

constexpr KeyEntry kKeyMap[] = {
    {"G20_KEY_L1", KeyCode::L1},
    {"G20_KEY_L2", KeyCode::L2},
    {"G20_KEY_R1", KeyCode::R1},
    {"G20_KEY_R2", KeyCode::R2},
    {"G12_KEY_C", KeyCode::L1},
    {"G12_KEY_A", KeyCode::L2},
    {"G12_KEY_B", KeyCode::R1},
    {"G12_KEY_D", KeyCode::R2},
};

bool lookup_key(const std::string& key_str, KeyCode& out) {
    for (const auto& entry : kKeyMap) {
        if (key_str == entry.name) {
            out = entry.code;
            return true;
        }
    }
    return false;
}

}  // namespace

DdsCommandInterface::DdsCommandInterface(RobotName robot_name) : UserCommandInterface(robot_name) {
    std::memset(usr_cmd_, 0, sizeof(UserCommand));
}

DdsCommandInterface::~DdsCommandInterface() {
    Stop();
}

void DdsCommandInterface::SteerCallbackRaw(const void* raw_msg) {
    const auto* msg = static_cast<const drdds__msg__Steer*>(raw_msg);
    std::lock_guard<std::mutex> lock(cmd_mutex_);
    // 轴指令映射：参考 basic_server cmdHandle_Steer
    //   x → 前后(forward), y → 左右(side), yaw → 偏航(turnning)
    usr_cmd_->forward_vel_scale = msg->data.x;
    usr_cmd_->side_vel_scale = msg->data.y;
    usr_cmd_->turnning_vel_scale = msg->data.yaw;

    // 周期性打印轴指令（降频）
    static auto last_print = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - last_print).count() >= 0.5) {
        last_print = now;
        std::printf("[DDS] Steer X=%g Y=%g Yaw=%g\n",
                    static_cast<double>(usr_cmd_->forward_vel_scale),
                    static_cast<double>(usr_cmd_->side_vel_scale),
                    static_cast<double>(usr_cmd_->turnning_vel_scale));
        std::fflush(stdout);
    }
}

void DdsCommandInterface::KeyCallbackRaw(const void* raw_msg) {
    const auto* msg = static_cast<const std_msgs__msg__String*>(raw_msg);
    std::lock_guard<std::mutex> lock(cmd_mutex_);
    const std::string keyStr(msg->data.data ? msg->data.data : "", msg->data.size);
    std::printf("[DDS] Key: %s\n", keyStr.c_str());

    KeyCode code{};
    if (lookup_key(keyStr, code)) {
        switch (code) {
            case KeyCode::L1:
                if (msfb_->GetCurrentState() == RobotMotionState::WaitingForStand
                    || msfb_->GetCurrentState() == RobotMotionState::LieDown) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::StandingUp);
                    std::puts("[DDS][MODE] Standing Up");
                }
                break;
            case KeyCode::L2:
                if (msfb_->GetCurrentState() == RobotMotionState::StandingUp) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::RLControlMode);
                    std::puts("[DDS][MODE] RL Control");
                }
                break;
            case KeyCode::R1:
                if (msfb_->GetCurrentState() == RobotMotionState::StandingUp
                    || msfb_->GetCurrentState() == RobotMotionState::RLControlMode) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::LieDown);
                    std::puts("[DDS][MODE] Lie Down");
                }
                break;
            case KeyCode::R2:
                usr_cmd_->target_mode = uint8_t(RobotMotionState::JointDamping);
                std::puts("[DDS][MODE] Joint Damping");
                break;
            default:
                break;
        }
    }
    std::fflush(stdout);
}

void DdsCommandInterface::Start() {
    if (!node_) {
        std::fprintf(stderr, "[DDS] Error: node not set! Call SetNode() first.\n");
        return;
    }

    steer_sub_ = s10_rcl::create_subscription(
        node_, "/STEER",
        ROSIDL_GET_MSG_TYPE_SUPPORT(drdds, msg, Steer),
        sizeof(drdds__msg__Steer),
        [](void* p) -> bool { return drdds__msg__Steer__init(static_cast<drdds__msg__Steer*>(p)); },
        [](void* p) -> void { drdds__msg__Steer__fini(static_cast<drdds__msg__Steer*>(p)); },
        +[](void* ctx, const void* m) { static_cast<DdsCommandInterface*>(ctx)->SteerCallbackRaw(m); },
        this,
        10);

    key_sub_ = s10_rcl::create_subscription(
        node_, "/GAMEPAD_KEY",
        ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, String),
        sizeof(std_msgs__msg__String),
        [](void* p) -> bool { return std_msgs__msg__String__init(static_cast<std_msgs__msg__String*>(p)); },
        [](void* p) -> void { std_msgs__msg__String__fini(static_cast<std_msgs__msg__String*>(p)); },
        +[](void* ctx, const void* m) { static_cast<DdsCommandInterface*>(ctx)->KeyCallbackRaw(m); },
        this,
        10);

    std::puts(
        "\n╔════════════════════════════════════════════════╗\n"
        "║              DDS COMMAND INTERFACE              ║\n"
        "╚════════════════════════════════════════════════╝\n"
        "  Topics:\n"
        "    /STEER      → x=Forward, y=Side, yaw=Yaw\n"
        "    /GAMEPAD_KEY → key name string\n"
        "  Keys: L1=Stand  L2=RL Ctrl  R1=Lie Down  R2=Damping\n");
    std::fflush(stdout);
}

void DdsCommandInterface::Stop() {
    if (steer_sub_) steer_sub_.reset();
    if (key_sub_) key_sub_.reset();
    usr_cmd_->forward_vel_scale = 0.0f;
    usr_cmd_->side_vel_scale = 0.0f;
    usr_cmd_->turnning_vel_scale = 0.0f;
}
