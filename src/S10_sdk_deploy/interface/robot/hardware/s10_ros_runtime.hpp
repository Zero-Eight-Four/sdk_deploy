#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "custom_types.h"

namespace rclcpp {
class Node;
class PublisherBase;
class SubscriptionBase;
namespace node_interfaces {
class NodeTopicsInterface;
}  // namespace node_interfaces
}  // namespace rclcpp

namespace interface {
class RobotInterface;
class UserCommandInterface;
}  // namespace interface

class UdpServer;
class MotionStateFeedback;

namespace s10_internal {

uint8_t GetMotionCurrentState(MotionStateFeedback* msfb);

std::shared_ptr<rclcpp::Node> CreateNode(const std::string& name);
std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface> GetTopicsInterface(
    const std::shared_ptr<rclcpp::Node>& node);
void Spin(const std::shared_ptr<rclcpp::Node>& node);
void SpinSome(const std::shared_ptr<rclcpp::Node>& node);
double StampToSeconds(int32_t sec, uint32_t nanosec);
bool IsRosOk();

std::shared_ptr<interface::RobotInterface> MakeS10Interface(const std::string& robot_name);
std::shared_ptr<interface::UserCommandInterface> MakeKeyboardInterface(types::RobotName robot_name);
std::shared_ptr<interface::UserCommandInterface> MakeGamepadWithUdp(
    types::RobotName robot_name, std::shared_ptr<UdpServer>& udp_server_out);
std::shared_ptr<interface::UserCommandInterface> MakeDdsCommandInterface(types::RobotName robot_name);
void SetDdsCommandNode(
    const std::shared_ptr<interface::UserCommandInterface>& uc,
    const std::shared_ptr<rclcpp::Node>& node);

}  // namespace s10_internal
