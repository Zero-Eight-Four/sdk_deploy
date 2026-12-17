#include "hardware/s10_ros_subscription_helper.hpp"

#include "drdds/msg/imu_data.hpp"

namespace s10_internal {

rclcpp::Subscription<drdds::msg::ImuData>::SharedPtr CreateImuDataSubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    std::function<void(const drdds::msg::ImuData::SharedPtr)> cb) {
    return CreateTopicSubscription<drdds::msg::ImuData>(topics, "/IMU_DATA", std::move(cb));
}

}  // namespace s10_internal
