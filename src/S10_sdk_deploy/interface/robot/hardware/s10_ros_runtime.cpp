#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/executors.hpp>
#include <rclcpp/node.hpp>
#include <rclcpp/time.hpp>
#include <rclcpp/utilities.hpp>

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

double StampToSeconds(int32_t sec, uint32_t nanosec) {
    return rclcpp::Time(sec, nanosec).seconds();
}

bool IsRosOk() {
    return rclcpp::ok();
}

}  // namespace s10_internal
