/**
 * @file rl_control_state.hpp
 * @brief rl policy runnning state for quadruped-wheel robot
 * @author DeepRobotics
 * @version 1.0
 * @date 2025-11-07
 *
 * @copyright Copyright (c) 2025  DeepRobotics
 *
 */
#pragma once
#include "state_base.h"
#include "policy_runner_base.hpp"
#include "robot_interface.h"
#include "user_command_interface.h"
#include "basic_function.hpp"
#include "posix_compat.hpp"

#include <atomic>
#include <climits>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>

class S10PolicyRunner;

namespace qw {

inline std::string GetDefaultS10PolicyPath() {
    const std::string hdr = __FILE__;
    const std::size_t slash = hdr.find_last_of('/');
    const std::string dir = (slash == std::string::npos) ? std::string(".") : hdr.substr(0, slash);
    const std::string raw = dir + "/../../policy/policy.onnx";
    char resolved[PATH_MAX];
    if (::realpath(raw.c_str(), resolved) != nullptr) {
        return std::string(resolved);
    }
    throw std::runtime_error("Model file not found: " + raw);
}

class RLControlState : public StateBase {
private:
    RobotBasicState rbs_[2];
    std::atomic<int> rbs_write_index_{0};
    int getrbsReadIndex() const { return 1 - rbs_write_index_.load(std::memory_order_acquire); }

    std::atomic<int> state_run_cnt_{-1};

    std::shared_ptr<PolicyRunnerBase> policy_ptr_;
    std::shared_ptr<S10PolicyRunner> s10_policy_;

    s10_posix::Thread run_policy_thread_;
    std::atomic<bool> start_flag_{true};

    float policy_cost_time_ = 1;

    MatXf acc_rot = MatXf::Zero(20, 3);
    int acc_rot_count = 0;

    void UpdateRobotObservation();
    void PolicyRunner();

public:
    RLControlState(const RobotName &robot_name, const std::string &state_name,
                   std::shared_ptr<ControllerData> data_ptr);
    ~RLControlState();

    virtual void OnEnter();
    virtual void OnExit();
    virtual void Run();
    virtual bool LoseControlJudge();
    bool PostureUnsafeCheck();
    virtual StateName GetNextStateName();
};
}  // namespace qw
