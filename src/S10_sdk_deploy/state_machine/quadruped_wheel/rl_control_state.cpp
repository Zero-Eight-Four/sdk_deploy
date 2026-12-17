#include "quadruped_wheel/rl_control_state.hpp"
#include "policy_runner_base.hpp"

#include <chrono>
#include <climits>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace s10_internal {

void CreateS10Policy(const std::string& policy_name,
                     const std::string& policy_path,
                     std::shared_ptr<S10PolicyRunner>& out_s10,
                     std::shared_ptr<PolicyRunnerBase>& out_base);

}  // namespace s10_internal

namespace qw {

void RLControlState::UpdateRobotObservation() {
    int write_idx = rbs_write_index_.load(std::memory_order_relaxed);
    RobotBasicState& buffer = rbs_[write_idx];

    buffer.base_rpy = ri_ptr_->GetImuRpy();
    buffer.base_rot_mat = RpyToRm(buffer.base_rpy);
    buffer.base_omega = ri_ptr_->GetImuOmega();
    buffer.base_acc = ri_ptr_->GetImuAcc();
    buffer.joint_pos = ri_ptr_->GetJointPosition();
    buffer.joint_vel = ri_ptr_->GetJointVelocity();
    buffer.joint_tau = ri_ptr_->GetJointTorque();

    buffer.flt_base_acc_mat.row(acc_rot_count) = buffer.base_acc.transpose();
    acc_rot_count += 1;
    acc_rot_count = acc_rot_count % 20;

    rbs_write_index_.store(1 - write_idx, std::memory_order_release);
}

void RLControlState::PolicyRunner() {
    int run_cnt_record = -1;
    while (start_flag_) {
        if (state_run_cnt_ % policy_ptr_->decimation_ == 0 && state_run_cnt_ != run_cnt_record) {
            timespec start_timestamp, end_timestamp;
            clock_gettime(CLOCK_MONOTONIC, &start_timestamp);
            auto ra = policy_ptr_->getRobotAction(rbs_[getrbsReadIndex()], *(uc_ptr_->GetUserCommand()));

            MatXf res = ra.ConvertToMat();

            ri_ptr_->SetJointCommand(res);
            run_cnt_record = state_run_cnt_;
            clock_gettime(CLOCK_MONOTONIC, &end_timestamp);
            policy_cost_time_ = (end_timestamp.tv_sec - start_timestamp.tv_sec) * 1e3
                                + (end_timestamp.tv_nsec - start_timestamp.tv_nsec) / 1e6;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

RLControlState::RLControlState(const RobotName &robot_name, const std::string &state_name,
                               std::shared_ptr<ControllerData> data_ptr)
    : StateBase(robot_name, state_name, data_ptr) {
    if (robot_name_ == RobotName::S10) {
        const std::string file_path(__FILE__);
        const std::size_t slash = file_path.rfind('/');
        const std::string base = (slash == std::string::npos) ? std::string(".") : file_path.substr(0, slash);
        const std::string raw_model_path = base + "/../../policy/policy.onnx";
        char resolved[PATH_MAX];
        if (!::realpath(raw_model_path.c_str(), resolved)) {
            throw std::runtime_error("Model file not found: " + raw_model_path);
        }
        s10_internal::CreateS10Policy("s10_policy", std::string(resolved), s10_policy_, policy_ptr_);
    }
    if (!policy_ptr_) {
        std::cerr << "error policy" << std::endl;
        exit(0);
    }
    policy_ptr_->DisplayPolicyInfo();
}

RLControlState::~RLControlState() = default;

void RLControlState::OnEnter() {
    state_run_cnt_ = -1;
    start_flag_ = true;
    run_policy_thread_ = std::thread(std::bind(&RLControlState::PolicyRunner, this));
    policy_ptr_->OnEnter();
    StateBase::msfb_.UpdateCurrentState(RobotMotionState::RLControlMode);
}

void RLControlState::OnExit() {
    start_flag_ = false;
    run_policy_thread_.join();
    state_run_cnt_ = -1;
}

void RLControlState::Run() {
    UpdateRobotObservation();
    state_run_cnt_++;
}

bool RLControlState::LoseControlJudge() {
    if (uc_ptr_->GetUserCommand()->target_mode == uint8_t(RobotMotionState::JointDamping)) return true;
    return PostureUnsafeCheck();
}

bool RLControlState::PostureUnsafeCheck() {
    return false;
}

StateName RLControlState::GetNextStateName() {
    if (uc_ptr_->GetUserCommand()->safe_control_mode != 0)
        return StateName::kJointDamping;
    if (uc_ptr_->GetUserCommand()->target_mode == uint8_t(RobotMotionState::LieDown))
        return StateName::kLieDown;

    return StateName::kRLControl;
}

}  // namespace qw
