#include "quadruped_wheel/idle_state.hpp"

namespace qw {

IdleState::IdleState(const RobotName &robot_name, const std::string &state_name,
                     std::shared_ptr<ControllerData> data_ptr)
    : StateBase(robot_name, state_name, data_ptr) {}

IdleState::~IdleState() {}

void IdleState::GetProprioceptiveData() {
    joint_pos_ = ri_ptr_->GetJointPosition();
    joint_vel_ = ri_ptr_->GetJointVelocity();
    joint_tau_ = ri_ptr_->GetJointTorque();
    rpy_ = ri_ptr_->GetImuRpy();
    acc_ = ri_ptr_->GetImuAcc();
    omg_ = ri_ptr_->GetImuOmega();
}

int IdleState::JointDataNormalCheck() {
    VecXf joint_pos_lower(16), joint_pos_upper(16);
    Vec4f fl_lower, fl_upper;
    fl_lower << cp_ptr_->fl_joint_lower_, -INFINITY;
    fl_upper << cp_ptr_->fl_joint_upper_, INFINITY;
    Vec4f fr_lower(-fl_upper(0), fl_lower(1), fl_lower(2), -INFINITY);
    Vec4f fr_upper(-fl_lower(0), fl_upper(1), fl_upper(2), INFINITY);
    joint_pos_lower << fl_lower, fr_lower, fl_lower, fr_lower;
    joint_pos_upper << fl_upper, fr_upper, fl_upper, fr_upper;
    for (int i = 0; i < 16; ++i) {
#if defined(__GNUC__) || defined(__clang__)
        if (__builtin_isnan(joint_pos_(i))) {
#else
        if (std::isnan(joint_pos_(i))) {
#endif
            return 1;
        }
        if (joint_pos_(i) > joint_pos_upper(i) + 0.2) {
            return 2;
        }
        if (joint_pos_(i) < joint_pos_lower(i) - 0.2) {
            return 3;
        }
#if defined(__GNUC__) || defined(__clang__)
        if (__builtin_isnan(joint_vel_(i))) {
#else
        if (std::isnan(joint_vel_(i))) {
#endif
            return 4;
        } else {
            if (i % 4 == 3) {
                if (joint_vel_(i) > cp_ptr_->wheel_vel_limit_ + 0.1) return 5;
            } else {
                if (joint_vel_(i) > cp_ptr_->joint_vel_limit_(i % 4) + 0.1) return 6;
            }
        }
    }
    return 0;
}

int IdleState::ImuDataNormalCheck() {
    for (int i = 0; i < 3; ++i) {
#if defined(__GNUC__) || defined(__clang__)
        if (__builtin_isnan(rpy_(i)) || __builtin_fabsf(rpy_(i)) > M_PI) {
            return 1;
        }
        if (__builtin_isnan(omg_(i)) || __builtin_fabsf(omg_(i)) > M_PI) {
            return 2;
        }
#else
        if (std::isnan(rpy_(i)) || fabs(rpy_(i)) > M_PI) {
            return 1;
        }
        if (std::isnan(omg_(i)) || fabs(omg_(i)) > M_PI) {
            return 2;
        }
#endif
    }
    if (acc_.norm() < 0.1 * gravity || acc_.norm() > 3.0 * gravity) {
        return 3;
    }
    return 0;
}

void IdleState::DisplayProprioceptiveInfo() {
    std::printf("Joint Data: \n");
    std::printf("FL pos: ");
    PrintEigenVectorf(joint_pos_.segment(0, 4));
    std::printf("FR pos: ");
    PrintEigenVectorf(joint_pos_.segment(4, 4));
    std::printf("HL pos: ");
    PrintEigenVectorf(joint_pos_.segment(8, 4));
    std::printf("HR pos: ");
    PrintEigenVectorf(joint_pos_.segment(12, 4));
    std::printf("vel: ");
    PrintEigenVectorf(joint_vel_);
    std::printf("tau: ");
    PrintEigenVectorf(joint_tau_);
    std::printf("Imu Data: \n");
    std::printf("rpy: %g %g %g\n", static_cast<double>(rpy_(0)), static_cast<double>(rpy_(1)), static_cast<double>(rpy_(2)));
    std::printf("acc: %g %g %g\n", static_cast<double>(acc_(0)), static_cast<double>(acc_(1)), static_cast<double>(acc_(2)));
    std::printf("omg: %g %g %g\n", static_cast<double>(omg_(0)), static_cast<double>(omg_(1)), static_cast<double>(omg_(2)));
    std::fflush(stdout);
}

void IdleState::DisplayAxisValue() {
    auto cmd = uc_ptr_->GetUserCommand();
    std::printf("User Command Input: \n");
    std::printf("axis value:  %g %g %g\n",
                static_cast<double>(cmd->forward_vel_scale),
                static_cast<double>(cmd->side_vel_scale),
                static_cast<double>(cmd->turnning_vel_scale));
    std::printf("target mode: %d\n", int(cmd->target_mode));
    std::fflush(stdout);
}

void IdleState::PrintEigenVectorf(const VecXf &vec, int width) {
    for (int i = 0; i < vec.size(); ++i) {
        std::printf("%*.3g ", width, static_cast<double>(vec(i)));
    }
    std::printf("\n");
}

void IdleState::OnEnter() {
    StateBase::msfb_.UpdateCurrentState(RobotMotionState::WaitingForStand);
    enter_state_time_ = ri_ptr_->GetInterfaceTimeStamp();
}

void IdleState::OnExit() {
    first_enter_flag_ = false;
}

void IdleState::Run() {
    GetProprioceptiveData();
    joint_normal_flag_ = JointDataNormalCheck();
    if (((ri_ptr_->GetInterfaceTimeStamp() - last_print_time) > 1)) {
        DisplayProprioceptiveInfo();
        DisplayAxisValue();
        last_print_time = ri_ptr_->GetInterfaceTimeStamp();
    }
    MatXf cmd = MatXf::Zero(16, 5);
    ri_ptr_->SetJointCommand(cmd);
}

bool IdleState::LoseControlJudge() {
    return false;
}

StateName IdleState::GetNextStateName() {
    if ((joint_normal_flag_ != 0)) {
        std::printf("========== warning ========>> joint status: %d\n", joint_normal_flag_);
        std::fflush(stdout);
        return StateName::kIdle;
    }
    if (uc_ptr_->GetUserCommand()->safe_control_mode != 0) {
        return StateName::kIdle;
    }

    if (uc_ptr_->GetUserCommand()->target_mode == uint8_t(RobotMotionState::StandingUp))
        return StateName::kStandUp;
    return StateName::kIdle;
}

}  // namespace qw
