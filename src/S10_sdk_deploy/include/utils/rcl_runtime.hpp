#pragma once

#include <memory>
#include <string>

namespace rclcpp {

void init(int argc, char const* const* argv);
bool ok();
void shutdown();

class Node {
public:
    using SharedPtr = std::shared_ptr<Node>;

    explicit Node(const std::string& node_name, const std::string& ns = "");
    ~Node();

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    struct Impl;
    Impl* impl() { return impl_.get(); }
    const Impl* impl() const { return impl_.get(); }

private:
    std::unique_ptr<Impl> impl_;
};

void spin(const std::shared_ptr<Node>& node);
void spin_some(const std::shared_ptr<Node>& node);

}  // namespace rclcpp

namespace s10_rcl {

struct PubImpl;
struct SubImpl;

struct PubHandle {
    std::shared_ptr<PubImpl> impl;
    void publish(const void* msg);
    void reset() { impl.reset(); }
    explicit operator bool() const { return static_cast<bool>(impl); }
};

struct SubHandle {
    std::shared_ptr<SubImpl> impl;
    void reset() { impl.reset(); }
    explicit operator bool() const { return static_cast<bool>(impl); }
};

}  // namespace s10_rcl
