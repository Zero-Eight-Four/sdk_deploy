#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/executors.hpp>
#include <rclcpp/node.hpp>

namespace s10_internal {

std::shared_ptr<rclcpp::Node> CreateNode(const std::string& name) {
    return std::make_shared<rclcpp::Node>(name);
}

std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface> GetTopicsInterface(
    const std::shared_ptr<rclcpp::Node>& node) {
    return node->get_node_topics_interface();
}

void Spin(const std::shared_ptr<rclcpp::Node>& node) {
    rclcpp::spin(node);
}

void SpinSome(const std::shared_ptr<rclcpp::Node>& node) {
    rclcpp::spin_some(node);
}

}  // namespace s10_internal
