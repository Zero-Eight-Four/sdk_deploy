#include "hardware/s10_ros_subscription_helper.hpp"

#include "drdds/msg/steer.hpp"

namespace s10_internal {

rclcpp::Subscription<drdds::msg::Steer>::SharedPtr CreateSteerSubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    std::function<void(const drdds::msg::Steer::SharedPtr)> cb) {
    return CreateTopicSubscription<drdds::msg::Steer>(topics, "/STEER", std::move(cb));
}

}  // namespace s10_internal
