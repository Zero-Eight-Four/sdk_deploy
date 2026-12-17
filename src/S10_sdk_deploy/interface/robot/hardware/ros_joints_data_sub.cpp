#include "hardware/s10_ros_subscription_helper.hpp"

#include "drdds/msg/joints_data.hpp"

namespace s10_internal {

rclcpp::Subscription<drdds::msg::JointsData>::SharedPtr CreateJointsDataSubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    std::function<void(const drdds::msg::JointsData::SharedPtr)> cb) {
    return CreateTopicSubscription<drdds::msg::JointsData>(topics, "/JOINTS_DATA", std::move(cb));
}

}  // namespace s10_internal
