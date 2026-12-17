#include "dds_command_interface.hpp"
#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/node_interfaces/node_topics_interface.hpp>
#include <rclcpp/subscription_factory.hpp>

#include <chrono>
#include <iostream>

void DdsCommandInterface::InitSteerSubscription() {
    auto topics = s10_internal::GetTopicsInterface(node_);
    rclcpp::SubscriptionOptions sub_opts;
    auto msg_mem = rclcpp::message_memory_strategy::MessageMemoryStrategy<drdds::msg::Steer>::create_default();
    auto sub_factory = rclcpp::create_subscription_factory<drdds::msg::Steer>(
        [this](const drdds::msg::Steer::SharedPtr msg) { this->SteerCallback(msg); },
        sub_opts, msg_mem);
    auto sub_base = topics->create_subscription("/STEER", sub_factory, rclcpp::QoS(10));
    topics->add_subscription(sub_base, sub_opts.callback_group);
    steer_sub_ = std::dynamic_pointer_cast<rclcpp::Subscription<drdds::msg::Steer>>(sub_base);
}

void DdsCommandInterface::SteerCallback(const drdds::msg::Steer::SharedPtr msg) {
    std::lock_guard<std::mutex> lock(cmd_mutex_);
    usr_cmd_->forward_vel_scale = msg->data.x;
    usr_cmd_->side_vel_scale = msg->data.y;
    usr_cmd_->turnning_vel_scale = msg->data.yaw;

    static auto last_print = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - last_print).count() >= 0.5) {
        last_print = now;
        std::cout << "[DDS] Steer X=" << usr_cmd_->forward_vel_scale
                  << " Y=" << usr_cmd_->side_vel_scale
                  << " Yaw=" << usr_cmd_->turnning_vel_scale << std::endl;
    }
}
