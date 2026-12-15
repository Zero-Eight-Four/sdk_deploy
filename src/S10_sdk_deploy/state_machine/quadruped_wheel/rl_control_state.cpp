#include "quadruped_wheel/rl_control_state.hpp"
#include "s10_policy_runner.hpp"

namespace qw {

RLControlState::RLControlState(const RobotName &robot_name, const std::string &state_name,
                               std::shared_ptr<ControllerData> data_ptr)
    : StateBase(robot_name, state_name, data_ptr) {
    if (robot_name_ == RobotName::S10) {
        s10_policy_ = std::make_shared<S10PolicyRunner>("s10_policy", GetDefaultS10PolicyPath());
    }

    policy_ptr_ = s10_policy_;
    if (!policy_ptr_) {
        std::fprintf(stderr, "error policy\n");
        exit(0);
    }
    policy_ptr_->DisplayPolicyInfo();
}

RLControlState::~RLControlState() {
    start_flag_.store(false, std::memory_order_release);
    if (run_policy_thread_.joinable()) {
        run_policy_thread_.join();
    }
}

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

    // 储存
    buffer.flt_base_acc_mat.row(acc_rot_count) = buffer.base_acc.transpose();
    acc_rot_count += 1;
    acc_rot_count = acc_rot_count % 20;

    rbs_write_index_.store(1 - write_idx, std::memory_order_release);
}

void RLControlState::PolicyRunner() {
    int run_cnt_record = -1;
    while (start_flag_.load(std::memory_order_acquire)) {
        const int run_cnt = state_run_cnt_.load(std::memory_order_acquire);
        if (run_cnt >= 0 && run_cnt % policy_ptr_->decimation_ == 0 && run_cnt != run_cnt_record) {
            timespec start_timestamp, end_timestamp;
            clock_gettime(CLOCK_MONOTONIC, &start_timestamp);
            auto ra = policy_ptr_->getRobotAction(rbs_[getrbsReadIndex()], *(uc_ptr_->GetUserCommand()));

            MatXf res = ra.ConvertToMat();

            ri_ptr_->SetJointCommand(res);
            run_cnt_record = run_cnt;
            clock_gettime(CLOCK_MONOTONIC, &end_timestamp);
            policy_cost_time_ = (end_timestamp.tv_sec - start_timestamp.tv_sec) * 1e3
                                + (end_timestamp.tv_nsec - start_timestamp.tv_nsec) / 1e6;
        }
        s10_posix::sleep_us(100);
    }
}

void RLControlState::OnEnter() {
    state_run_cnt_.store(-1, std::memory_order_release);
    start_flag_.store(true, std::memory_order_release);
    policy_ptr_->OnEnter();
    run_policy_thread_ = s10_posix::Thread([this]() { PolicyRunner(); });
    StateBase::msfb_.UpdateCurrentState(RobotMotionState::RLControlMode);
}

void RLControlState::OnExit() {
    start_flag_.store(false, std::memory_order_release);
    if (run_policy_thread_.joinable()) {
        run_policy_thread_.join();
    }
    state_run_cnt_.store(-1, std::memory_order_release);
}

void RLControlState::Run() {
    UpdateRobotObservation();
    state_run_cnt_.fetch_add(1, std::memory_order_release);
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
