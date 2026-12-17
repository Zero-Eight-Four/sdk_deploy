#include "dds_command_interface.hpp"
#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/node_interfaces/node_topics_interface.hpp>
#include <rclcpp/subscription_factory.hpp>

#include <iostream>

std::unordered_map<std::string, KeyCode> DdsCommandInterface::keyMap = {
    {"G20_KEY_L1", KeyCode::L1},
    {"G20_KEY_L2", KeyCode::L2},
    {"G20_KEY_R1", KeyCode::R1},
    {"G20_KEY_R2", KeyCode::R2},
    {"G12_KEY_C", KeyCode::L1},
    {"G12_KEY_A", KeyCode::L2},
    {"G12_KEY_B", KeyCode::R1},
    {"G12_KEY_D", KeyCode::R2}};

void DdsCommandInterface::InitKeySubscription() {
    auto topics = s10_internal::GetTopicsInterface(node_);
    rclcpp::SubscriptionOptions sub_opts;
    auto msg_mem = rclcpp::message_memory_strategy::MessageMemoryStrategy<std_msgs::msg::String>::create_default();
    auto sub_factory = rclcpp::create_subscription_factory<std_msgs::msg::String>(
        [this](const std_msgs::msg::String::SharedPtr msg) { this->KeyCallback(msg); },
        sub_opts, msg_mem);
    auto sub_base = topics->create_subscription("/GAMEPAD_KEY", sub_factory, rclcpp::QoS(10));
    topics->add_subscription(sub_base, sub_opts.callback_group);
    key_sub_ = std::dynamic_pointer_cast<rclcpp::Subscription<std_msgs::msg::String>>(sub_base);
}

void DdsCommandInterface::KeyCallback(const std_msgs::msg::String::SharedPtr msg) {
    std::lock_guard<std::mutex> lock(cmd_mutex_);
    const std::string& keyStr = msg->data;
    std::cout << "[DDS] Key: " << keyStr << std::endl;

    if (keyMap.count(keyStr)) {
        KeyCode code = keyMap[keyStr];
        switch (code) {
            case KeyCode::L1:
                if (msfb_->GetCurrentState() == RobotMotionState::WaitingForStand
                    || msfb_->GetCurrentState() == RobotMotionState::LieDown) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::StandingUp);
                    std::cout << "[DDS][MODE] Standing Up" << std::endl;
                }
                break;
            case KeyCode::L2:
                if (msfb_->GetCurrentState() == RobotMotionState::StandingUp) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::RLControlMode);
                    std::cout << "[DDS][MODE] RL Control" << std::endl;
                }
                break;
            case KeyCode::R1:
                if (msfb_->GetCurrentState() == RobotMotionState::StandingUp
                    || msfb_->GetCurrentState() == RobotMotionState::RLControlMode) {
                    usr_cmd_->target_mode = uint8_t(RobotMotionState::LieDown);
                    std::cout << "[DDS][MODE] Lie Down" << std::endl;
                }
                break;
            case KeyCode::R2:
                usr_cmd_->target_mode = uint8_t(RobotMotionState::JointDamping);
                std::cout << "[DDS][MODE] Joint Damping" << std::endl;
                break;
            default:
                break;
        }
    }
}

DdsCommandInterface::DdsCommandInterface(RobotName robot_name) : UserCommandInterface(robot_name) {
    std::memset(usr_cmd_, 0, sizeof(UserCommand));
}

DdsCommandInterface::~DdsCommandInterface() {
    Stop();
}

void DdsCommandInterface::SetNode(std::shared_ptr<rclcpp::Node> node) {
    node_ = node;
}

void DdsCommandInterface::Start() {
    if (!node_) {
        std::cerr << "[DDS] Error: node not set! Call SetNode() first." << std::endl;
        return;
    }

    InitSteerSubscription();
    InitKeySubscription();

    std::cout << "\n╔════════════════════════════════════════════════╗\n"
              << "║              DDS COMMAND INTERFACE              ║\n"
              << "╚════════════════════════════════════════════════╝\n"
              << "  Topics:\n"
              << "    /STEER      → x=Forward, y=Side, yaw=Yaw\n"
              << "    /GAMEPAD_KEY → key name string\n"
              << "  Keys: L1=Stand  L2=RL Ctrl  R1=Lie Down  R2=Damping\n"
              << "\n";
}

void DdsCommandInterface::Stop() {
    if (steer_sub_) steer_sub_.reset();
    if (key_sub_) key_sub_.reset();
    usr_cmd_->forward_vel_scale = 0.0f;
    usr_cmd_->side_vel_scale = 0.0f;
    usr_cmd_->turnning_vel_scale = 0.0f;
}

UserCommand* DdsCommandInterface::GetUserCommand() {
    return usr_cmd_;
}

namespace s10_internal {

std::shared_ptr<interface::UserCommandInterface> MakeDdsCommandInterface(types::RobotName robot_name) {
    return std::make_shared<DdsCommandInterface>(robot_name);
}

void SetDdsCommandNode(
    const std::shared_ptr<interface::UserCommandInterface>& uc,
    const std::shared_ptr<rclcpp::Node>& node) {
    auto dds_ptr = std::dynamic_pointer_cast<DdsCommandInterface>(uc);
    if (dds_ptr) {
        dds_ptr->SetNode(node);
    }
}

}  // namespace s10_internal
