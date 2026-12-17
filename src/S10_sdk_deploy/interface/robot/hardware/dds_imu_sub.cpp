#include "hardware/dds_interface.hpp"
#include "hardware/s10_ros_runtime.hpp"
#include "basic_function.hpp"

#include <rclcpp/node_interfaces/node_topics_interface.hpp>
#include <rclcpp/subscription_factory.hpp>
#include <rclcpp/time.hpp>

void DdsInterface::InitImuSubscription() {
    auto topics = s10_internal::GetTopicsInterface(node_);
    rclcpp::SubscriptionOptions sub_opts;
    auto msg_mem = rclcpp::message_memory_strategy::MessageMemoryStrategy<drdds::msg::ImuData>::create_default();
    auto sub_factory = rclcpp::create_subscription_factory<drdds::msg::ImuData>(
        [this](const drdds::msg::ImuData::SharedPtr msg) { this->HandlerIMU(msg); },
        sub_opts, msg_mem);
    auto sub_base = topics->create_subscription("/IMU_DATA", sub_factory, rclcpp::QoS(10));
    topics->add_subscription(sub_base, sub_opts.callback_group);
    imu_data_sub_ = std::dynamic_pointer_cast<rclcpp::Subscription<drdds::msg::ImuData>>(sub_base);
}

void DdsInterface::HandlerIMU(const drdds::msg::ImuData::SharedPtr msg) {
    rpy_ = Vec3f(Deg2Rad(msg->data.roll), Deg2Rad(msg->data.pitch), Deg2Rad(msg->data.yaw));
    acc_ << msg->data.acc_x, msg->data.acc_y, msg->data.acc_z;
    omega_body_ << msg->data.omega_x, msg->data.omega_y, msg->data.omega_z;
    imu_ts_ = rclcpp::Time(msg->header.stamp).seconds();
}
