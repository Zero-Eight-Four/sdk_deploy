#include <memory>

#include <rclcpp/node_interfaces/node_topics_interface.hpp>
#include <rclcpp/publisher_factory.hpp>

#include "drdds/msg/joints_data_cmd.hpp"

namespace s10_internal {

std::shared_ptr<rclcpp::PublisherBase> CreateJointsCmdPublisher(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics) {
    rclcpp::PublisherOptions pub_opts;
    auto pub_factory = rclcpp::create_publisher_factory<
        drdds::msg::JointsDataCmd, std::allocator<void>,
        rclcpp::Publisher<drdds::msg::JointsDataCmd>>(pub_opts);
    auto pub_base = topics->create_publisher("/JOINTS_CMD", pub_factory, rclcpp::QoS(10));
    topics->add_publisher(pub_base, pub_opts.callback_group);
    return pub_base;
}

void PublishJointsCmd(
    const std::shared_ptr<rclcpp::PublisherBase>& pub,
    const drdds::msg::JointsDataCmd& msg) {
    if (auto typed = std::dynamic_pointer_cast<rclcpp::Publisher<drdds::msg::JointsDataCmd>>(pub)) {
        typed->publish(msg);
    }
}

}  // namespace s10_internal
