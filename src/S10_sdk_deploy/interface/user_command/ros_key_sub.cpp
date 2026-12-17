#include "hardware/s10_ros_subscription_helper.hpp"

#include "std_msgs/msg/string.hpp"

namespace s10_internal {

rclcpp::Subscription<std_msgs::msg::String>::SharedPtr CreateKeySubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    std::function<void(const std_msgs::msg::String::SharedPtr)> cb) {
    return CreateTopicSubscription<std_msgs::msg::String>(topics, "/GAMEPAD_KEY", std::move(cb));
}

}  // namespace s10_internal
