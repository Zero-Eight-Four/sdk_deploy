#include "robot_interface.h"
#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/executors.hpp>
#include <rclcpp/node.hpp>

namespace interface {

RobotInterface::RobotInterface(const std::string& robot_name, int dof_num)
    : robot_name_(robot_name), dof_num_(dof_num) {
    start_flag_ = true;
    joint_cmd_ = Eigen::Matrix<float, Eigen::Dynamic, 5>::Zero(dof_num_, 5);
    node_ = std::make_shared<rclcpp::Node>("rl_deploy");
}

RobotInterface::~RobotInterface() = default;

}  // namespace interface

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
