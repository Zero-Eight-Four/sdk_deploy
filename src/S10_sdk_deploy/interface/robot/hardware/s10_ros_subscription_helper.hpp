#pragma once

#include <functional>
#include <memory>

#include <rclcpp/node_interfaces/node_topics_interface.hpp>
#include <rclcpp/subscription_factory.hpp>

namespace s10_internal {

template <typename MsgT>
typename rclcpp::Subscription<MsgT>::SharedPtr CreateTopicSubscription(
    const std::shared_ptr<rclcpp::node_interfaces::NodeTopicsInterface>& topics,
    const char* topic_name,
    std::function<void(const typename MsgT::SharedPtr)> cb) {
    rclcpp::SubscriptionOptions sub_opts;
    auto msg_mem = rclcpp::message_memory_strategy::MessageMemoryStrategy<MsgT>::create_default();
    auto sub_factory = rclcpp::create_subscription_factory<MsgT>(std::move(cb), sub_opts, msg_mem);
    auto sub_base = topics->create_subscription(topic_name, sub_factory, rclcpp::QoS(10));
    topics->add_subscription(sub_base, sub_opts.callback_group);
    return std::dynamic_pointer_cast<rclcpp::Subscription<MsgT>>(sub_base);
}

}  // namespace s10_internal
