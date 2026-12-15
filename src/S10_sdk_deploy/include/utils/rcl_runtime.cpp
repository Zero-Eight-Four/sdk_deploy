#include "rcl_runtime_internal.hpp"

#include <rcl/error_handling.h>
#include <rcl/guard_condition.h>
#include <rcl/init.h>
#include <rcl/init_options.h>
#include <rcl/node.h>
#include <rcl/publisher.h>
#include <rcl/subscription.h>
#include <rcl/wait.h>
#include <rcutils/allocator.h>
#include <rmw/qos_profiles.h>

#include "posix_compat.hpp"
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

s10_posix::Mutex g_ctx_mutex;
rcl_context_t g_context;
bool g_context_initialized = false;
std::atomic<bool> g_shutdown_requested{false};
std::atomic<int> g_live_nodes{0};

s10_posix::Mutex g_nodes_mutex;
std::vector<rclcpp::Node::Impl*> g_nodes;

void signal_handler(int /*signum*/) {
    g_shutdown_requested.store(true, std::memory_order_release);
}

void atexit_fini_context() {
    s10_posix::LockGuard lock(g_ctx_mutex);
    if (g_context_initialized && g_live_nodes.load(std::memory_order_acquire) == 0) {
        if (rcl_context_is_valid(&g_context)) {
            rcl_ret_t ret = rcl_shutdown(&g_context);
            (void)ret;
        }
        rcl_ret_t fret = rcl_context_fini(&g_context);
        (void)fret;
        g_context_initialized = false;
    }
}

bool ensure_atexit_registered() {
    static bool registered = []() {
        std::atexit(atexit_fini_context);
        return true;
    }();
    return registered;
}

enum class DdsQosMode { kSensorBestEffort, kReliable, kSubBestEffort, kAllBestEffort };

bool is_sensor_topic(const char* topic_name) {
    if (!topic_name) {
        return false;
    }
    return std::strcmp(topic_name, "/JOINTS_DATA") == 0 ||
           std::strcmp(topic_name, "/IMU_DATA") == 0 ||
           std::strcmp(topic_name, "/BATTERY_DATA") == 0 ||
           std::strcmp(topic_name, "JOINTS_DATA") == 0 ||
           std::strcmp(topic_name, "IMU_DATA") == 0 ||
           std::strcmp(topic_name, "BATTERY_DATA") == 0;
}

DdsQosMode get_dds_qos_mode() {
    static const DdsQosMode mode = []() {
        const char* env = std::getenv("S10_DDS_QOS");
        if (!env || !env[0]) {
            return DdsQosMode::kSensorBestEffort;
        }
        if (std::strcmp(env, "reliable") == 0) {
            return DdsQosMode::kReliable;
        }
        if (std::strcmp(env, "best_effort") == 0 || std::strcmp(env, "sensor_data") == 0) {
            return DdsQosMode::kSubBestEffort;
        }
        if (std::strcmp(env, "all_best_effort") == 0) {
            return DdsQosMode::kAllBestEffort;
        }
        return DdsQosMode::kSensorBestEffort;
    }();
    return mode;
}

rmw_qos_profile_t make_qos_profile(size_t depth, bool is_subscription, const char* topic_name) {
    rmw_qos_profile_t qos = rmw_qos_profile_default;
    qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
    qos.depth = depth;
    const DdsQosMode mode = get_dds_qos_mode();
    if (mode == DdsQosMode::kAllBestEffort ||
        (is_subscription && mode == DdsQosMode::kSubBestEffort) ||
        (is_subscription && mode == DdsQosMode::kSensorBestEffort && is_sensor_topic(topic_name))) {
        qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
    }
    return qos;
}

}  // namespace

namespace s10_rcl {

struct NodeCore {
    rcl_node_t node;
    rcl_guard_condition_t shutdown_gc;
    bool node_valid = false;
    bool gc_valid = false;

    NodeCore() {
        node = rcl_get_zero_initialized_node();
        shutdown_gc = rcl_get_zero_initialized_guard_condition();
    }

    ~NodeCore() {
        if (gc_valid) {
            rcl_ret_t ret = rcl_guard_condition_fini(&shutdown_gc);
            (void)ret;
            gc_valid = false;
        }
        if (node_valid) {
            rcl_ret_t ret = rcl_node_fini(&node);
            (void)ret;
            node_valid = false;
        }
        g_live_nodes.fetch_sub(1, std::memory_order_acq_rel);
    }
};

struct PubImpl {
    std::shared_ptr<NodeCore> core;
    rcl_publisher_t pub;
    bool valid = false;

    PubImpl() { pub = rcl_get_zero_initialized_publisher(); }
    ~PubImpl() {
        if (valid && core && core->node_valid) {
            rcl_ret_t ret = rcl_publisher_fini(&pub, &core->node);
            (void)ret;
            valid = false;
        }
    }
};

struct SubImpl {
    std::shared_ptr<NodeCore> core;
    rcl_subscription_t sub;
    bool valid = false;
    size_t msg_size = 0;
    MsgInitFn init_fn = nullptr;
    MsgFiniFn fini_fn = nullptr;
    MsgCallback cb = nullptr;
    void* user_data = nullptr;
    std::atomic<bool> active{true};

    SubImpl() { sub = rcl_get_zero_initialized_subscription(); }
    ~SubImpl() {
        active.store(false, std::memory_order_release);
        if (valid && core && core->node_valid) {
            rcl_ret_t ret = rcl_subscription_fini(&sub, &core->node);
            (void)ret;
            valid = false;
        }
    }
};

void PubHandle::publish(const void* msg) {
    if (!impl || !impl->valid || !msg) return;
    rcl_ret_t ret = rcl_publish(&impl->pub, msg, nullptr);
    if (ret != RCL_RET_OK) {
        rcl_reset_error();
    }
}

}  // namespace s10_rcl

namespace rclcpp {

struct Node::Impl {
    std::shared_ptr<s10_rcl::NodeCore> core;
    s10_posix::Mutex subs_mutex;
    std::vector<std::weak_ptr<s10_rcl::SubImpl>> subs;
};

void init(int argc, char const* const* argv) {
    s10_posix::LockGuard lock(g_ctx_mutex);
    ensure_atexit_registered();
    g_shutdown_requested.store(false, std::memory_order_release);
    if (g_context_initialized && rcl_context_is_valid(&g_context)) {
        return;
    }
    if (g_context_initialized) {
        rcl_ret_t fret = rcl_context_fini(&g_context);
        (void)fret;
        g_context_initialized = false;
    }

    g_context = rcl_get_zero_initialized_context();
    rcl_init_options_t init_opts = rcl_get_zero_initialized_init_options();
    rcl_ret_t ret = rcl_init_options_init(&init_opts, rcl_get_default_allocator());
    if (ret != RCL_RET_OK) {
        std::string msg = rcl_get_error_string().str;
        rcl_reset_error();
        throw std::runtime_error("rcl_init_options_init failed: " + msg);
    }

    ret = rcl_init(argc, argv, &init_opts, &g_context);
    rcl_ret_t opt_fini_ret = rcl_init_options_fini(&init_opts);
    (void)opt_fini_ret;
    if (ret != RCL_RET_OK) {
        std::string msg = rcl_get_error_string().str;
        rcl_reset_error();
        throw std::runtime_error("rcl_init failed: " + msg);
    }
    g_context_initialized = true;

    struct sigaction sa {};
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}

bool ok() {
    if (g_shutdown_requested.load(std::memory_order_acquire)) {
        return false;
    }
    s10_posix::LockGuard lock(g_ctx_mutex);
    return g_context_initialized && rcl_context_is_valid(&g_context);
}

void shutdown() {
    g_shutdown_requested.store(true, std::memory_order_release);
    {
        s10_posix::LockGuard nlock(g_nodes_mutex);
        for (Node::Impl* n : g_nodes) {
            if (n && n->core && n->core->gc_valid) {
                rcl_ret_t ret = rcl_trigger_guard_condition(&n->core->shutdown_gc);
                (void)ret;
            }
        }
    }
    s10_posix::LockGuard lock(g_ctx_mutex);
    if (g_context_initialized && rcl_context_is_valid(&g_context)) {
        rcl_ret_t ret = rcl_shutdown(&g_context);
        if (ret != RCL_RET_OK) {
            rcl_reset_error();
        }
    }
}

Node::Node(const std::string& node_name, const std::string& ns) : impl_(std::make_unique<Impl>()) {
    impl_->core = std::make_shared<s10_rcl::NodeCore>();
    g_live_nodes.fetch_add(1, std::memory_order_acq_rel);

    rcl_node_options_t node_ops = rcl_node_get_default_options();
    rcl_ret_t ret = RCL_RET_ERROR;
    {
        s10_posix::LockGuard lock(g_ctx_mutex);
        if (!g_context_initialized || !rcl_context_is_valid(&g_context)) {
            throw std::runtime_error("rclcpp::Node created before rclcpp::init()");
        }
        ret = rcl_node_init(&impl_->core->node, node_name.c_str(), ns.c_str(), &g_context, &node_ops);
        if (ret == RCL_RET_OK) {
            impl_->core->node_valid = true;
            rcl_ret_t gcret = rcl_guard_condition_init(
                &impl_->core->shutdown_gc, &g_context, rcl_guard_condition_get_default_options());
            if (gcret == RCL_RET_OK) {
                impl_->core->gc_valid = true;
            } else {
                rcl_reset_error();
            }
        }
    }
    if (ret != RCL_RET_OK) {
        std::string msg = rcl_get_error_string().str;
        rcl_reset_error();
        throw std::runtime_error("rcl_node_init failed: " + msg);
    }

    s10_posix::LockGuard nlock(g_nodes_mutex);
    g_nodes.push_back(impl_.get());
}

Node::~Node() {
    {
        s10_posix::LockGuard nlock(g_nodes_mutex);
        for (size_t i = 0; i < g_nodes.size(); ++i) {
            if (g_nodes[i] == impl_.get()) {
                g_nodes.erase(g_nodes.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    }
    impl_.reset();
}

namespace {

void wait_and_dispatch(const std::shared_ptr<Node>& node, int64_t timeout_ns) {
    if (!node || !node->impl() || !node->impl()->core || !node->impl()->core->node_valid) return;
    Node::Impl* nimpl = node->impl();

    std::vector<std::shared_ptr<s10_rcl::SubImpl>> active_subs;
    {
        s10_posix::LockGuard lock(nimpl->subs_mutex);
        for (auto it = nimpl->subs.begin(); it != nimpl->subs.end();) {
            if (auto sp = it->lock()) {
                if (sp->valid && sp->active.load(std::memory_order_acquire)) {
                    active_subs.push_back(std::move(sp));
                }
                ++it;
            } else {
                it = nimpl->subs.erase(it);
            }
        }
    }

    if (active_subs.empty() && timeout_ns < 0) {
        // Nothing to wait on except shutdown guard
    }

    rcl_wait_set_t wait_set = rcl_get_zero_initialized_wait_set();
    const size_t num_gc = nimpl->core->gc_valid ? 1 : 0;
    {
        s10_posix::LockGuard lock(g_ctx_mutex);
        if (!g_context_initialized || !rcl_context_is_valid(&g_context)) return;
        rcl_ret_t ret = rcl_wait_set_init(
            &wait_set,
            active_subs.size(),
            num_gc,
            0, 0, 0, 0,
            &g_context,
            rcl_get_default_allocator());
        if (ret != RCL_RET_OK) {
            rcl_reset_error();
            return;
        }
    }

    struct WaitSetGuard {
        rcl_wait_set_t* ws;
        ~WaitSetGuard() {
            rcl_ret_t ret = rcl_wait_set_fini(ws);
            (void)ret;
        }
    } ws_guard{&wait_set};

    if (rcl_wait_set_clear(&wait_set) != RCL_RET_OK) {
        rcl_reset_error();
        return;
    }

    if (nimpl->core->gc_valid) {
        if (rcl_wait_set_add_guard_condition(&wait_set, &nimpl->core->shutdown_gc, nullptr) != RCL_RET_OK) {
            rcl_reset_error();
        }
    }

    for (const auto& sp : active_subs) {
        if (rcl_wait_set_add_subscription(&wait_set, &sp->sub, nullptr) != RCL_RET_OK) {
            rcl_reset_error();
        }
    }

    rcl_ret_t wait_ret = rcl_wait(&wait_set, timeout_ns);
    if (wait_ret == RCL_RET_TIMEOUT) {
        return;
    }
    if (wait_ret != RCL_RET_OK) {
        rcl_reset_error();
        return;
    }

    // Drain any ready messages using stack buffer for small messages or heap vector
    std::vector<uint8_t> msg_buf;
    for (size_t i = 0; i < wait_set.size_of_subscriptions && i < active_subs.size(); ++i) {
        if (!wait_set.subscriptions[i]) continue;
        const auto& sp = active_subs[i];
        if (!sp->valid || !sp->active.load(std::memory_order_acquire)) continue;

        msg_buf.assign(sp->msg_size, 0);
        if (!sp->init_fn(msg_buf.data())) continue;

        // Loop up to 16 queued messages per wait iteration so bursts drain cleanly
        for (int k = 0; k < 16; ++k) {
            rcl_ret_t take_ret = rcl_take(&sp->sub, msg_buf.data(), nullptr, nullptr);
            if (take_ret == RCL_RET_OK) {
                if (sp->cb) sp->cb(sp->user_data, msg_buf.data());
                sp->fini_fn(msg_buf.data());
                std::memset(msg_buf.data(), 0, sp->msg_size);
                if (!sp->init_fn(msg_buf.data())) break;
            } else {
                if (take_ret != RCL_RET_SUBSCRIPTION_TAKE_FAILED) {
                    rcl_reset_error();
                }
                break;
            }
        }
        sp->fini_fn(msg_buf.data());
    }
}

}  // namespace

void spin(const std::shared_ptr<Node>& node) {
    // 20ms max wait gives immediate wakeup on DDS messages/guard_condition and <=20ms SIGINT latency
    constexpr int64_t kSpinStepNs = 20LL * 1000LL * 1000LL;
    while (ok()) {
        wait_and_dispatch(node, kSpinStepNs);
    }
}

void spin_some(const std::shared_ptr<Node>& node) {
    if (!ok()) return;
    wait_and_dispatch(node, 0);
}

}  // namespace rclcpp

namespace s10_rcl {

PubHandle create_publisher(
    const rclcpp::Node::SharedPtr& node,
    const char* topic_name,
    const rosidl_message_type_support_t* type_support,
    size_t qos_depth) {
    PubHandle h;
    if (!node || !node->impl() || !node->impl()->core || !node->impl()->core->node_valid) {
        throw std::runtime_error("create_publisher: invalid node");
    }
    auto impl = std::make_shared<PubImpl>();
    impl->core = node->impl()->core;

    rcl_publisher_options_t pub_ops = rcl_publisher_get_default_options();
    pub_ops.qos = make_qos_profile(qos_depth, false, topic_name);

    rcl_ret_t ret = rcl_publisher_init(&impl->pub, &impl->core->node, type_support, topic_name, &pub_ops);
    if (ret != RCL_RET_OK) {
        std::string msg = rcl_get_error_string().str;
        rcl_reset_error();
        throw std::runtime_error(std::string("rcl_publisher_init failed for ") + topic_name + ": " + msg);
    }
    impl->valid = true;
    h.impl = std::move(impl);
    return h;
}

SubHandle create_subscription(
    const rclcpp::Node::SharedPtr& node,
    const char* topic_name,
    const rosidl_message_type_support_t* type_support,
    size_t msg_size,
    MsgInitFn init_fn,
    MsgFiniFn fini_fn,
    MsgCallback cb,
    void* user_data,
    size_t qos_depth) {
    SubHandle h;
    if (!node || !node->impl() || !node->impl()->core || !node->impl()->core->node_valid) {
        throw std::runtime_error("create_subscription: invalid node");
    }
    auto impl = std::make_shared<SubImpl>();
    impl->core = node->impl()->core;
    impl->msg_size = msg_size;
    impl->init_fn = init_fn;
    impl->fini_fn = fini_fn;
    impl->cb = cb;
    impl->user_data = user_data;

    rcl_subscription_options_t sub_ops = rcl_subscription_get_default_options();
    sub_ops.qos = make_qos_profile(qos_depth, true, topic_name);

    rcl_ret_t ret = rcl_subscription_init(&impl->sub, &impl->core->node, type_support, topic_name, &sub_ops);
    if (ret != RCL_RET_OK) {
        std::string msg = rcl_get_error_string().str;
        rcl_reset_error();
        throw std::runtime_error(std::string("rcl_subscription_init failed for ") + topic_name + ": " + msg);
    }
    impl->valid = true;

    {
        s10_posix::LockGuard lock(node->impl()->subs_mutex);
        node->impl()->subs.push_back(impl);
    }

    h.impl = std::move(impl);
    return h;
}

}  // namespace s10_rcl
