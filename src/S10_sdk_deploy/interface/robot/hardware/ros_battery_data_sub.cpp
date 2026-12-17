#include "hardware/s10_ros_subscription_helper.hpp"

#include "drdds/msg/battery_data.hpp"

namespace s10_internal {

rclcpp::Subscription<drdds::msg::BatteryData>::SharedPtr CreateBatteryDataSubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    std::function<void(const drdds::msg::BatteryData::SharedPtr)> cb) {
    return CreateTopicSubscription<drdds::msg::BatteryData>(topics, "/BATTERY_DATA", std::move(cb));
}

}  // namespace s10_internal
