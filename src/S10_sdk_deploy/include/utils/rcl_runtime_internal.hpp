#pragma once

#include "rcl_runtime.hpp"

#include <cstddef>
#include <rosidl_runtime_c/message_type_support_struct.h>

namespace s10_rcl {

PubHandle create_publisher(
    const rclcpp::Node::SharedPtr& node,
    const char* topic_name,
    const rosidl_message_type_support_t* type_support,
    size_t qos_depth = 10);

using MsgCallback = void (*)(void* user_data, const void* msg);
using MsgInitFn = bool (*)(void*);
using MsgFiniFn = void (*)(void*);

SubHandle create_subscription(
    const rclcpp::Node::SharedPtr& node,
    const char* topic_name,
    const rosidl_message_type_support_t* type_support,
    size_t msg_size,
    MsgInitFn init_fn,
    MsgFiniFn fini_fn,
    MsgCallback cb,
    void* user_data,
    size_t qos_depth = 10);

}  // namespace s10_rcl
