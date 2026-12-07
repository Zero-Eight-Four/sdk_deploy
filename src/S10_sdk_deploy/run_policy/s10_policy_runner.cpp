#include "s10_policy_runner.hpp"
#include "s10_policy_gains.hpp"

#include <onnxruntime_c_api.h>
#include <stdexcept>

struct S10PolicyRunner::OrtState {
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtSessionOptions* session_options = nullptr;
    OrtSession* session = nullptr;
    OrtMemoryInfo* memory_info = nullptr;

    ~OrtState() {
        if (!api) return;
        if (memory_info) api->ReleaseMemoryInfo(memory_info);
        if (session) api->ReleaseSession(session);
        if (session_options) api->ReleaseSessionOptions(session_options);
        if (env) api->ReleaseEnv(env);
    }
};

namespace {

inline void check_ort(const OrtApi* api, OrtStatus* st) {
    if (st) {
        std::string msg = api->GetErrorMessage(st);
        api->ReleaseStatus(st);
        throw std::runtime_error(msg);
    }
}

}  // namespace

S10PolicyRunner::S10PolicyRunner(const std::string& policy_name, const std::string& policy_path)
    : PolicyRunnerBase(policy_name), policy_path_(policy_path), ort_(std::make_unique<OrtState>()) {
    ort_->api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (!ort_->api) {
        throw std::runtime_error("Failed to acquire ORT C API");
    }

    check_ort(ort_->api, ort_->api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "S10PolicyRunner", &ort_->env));
    check_ort(ort_->api, ort_->api->CreateSessionOptions(&ort_->session_options));
    check_ort(ort_->api, ort_->api->SetIntraOpNumThreads(ort_->session_options, 4));
    check_ort(ort_->api, ort_->api->SetSessionGraphOptimizationLevel(ort_->session_options, ORT_ENABLE_EXTENDED));
    check_ort(ort_->api, ort_->api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &ort_->memory_info));

    dof_default_eigen_policy.setZero(action_dim);
    dof_default_eigen_robot.setZero(action_dim);
    dof_default_eigen_policy << 0.05, -0.35,  0.65,
                                -0.05, -0.35,  0.65,
                                 0.05,  0.35, -0.65,
                                -0.05,  0.35, -0.65,
                                 0.0, 0.0, 0.0, 0.0;
    dof_default_eigen_robot << 0.05, -0.35,  0.65, 0.0,
                               -0.05, -0.35,  0.65, 0.0,
                                0.05,  0.35, -0.65, 0.0,
                               -0.05,  0.35, -0.65, 0.0;
    SetDecimation(4);

    if (access(policy_path_.c_str(), F_OK) != 0) {
        std::fprintf(stderr, "Model file not found: %s\n", policy_path_.c_str());
        throw std::runtime_error("Model file missing");
    }

    // 加载模型
    check_ort(ort_->api, ort_->api->CreateSession(ort_->env, policy_path_.c_str(), ort_->session_options, &ort_->session));

    const S10PolicyGains gains = GetS10PolicyGains();
    kp_ = gains.kp;
    kd_ = gains.kd;

    robot2policy_idx = generate_permutation(robot_order, policy_order);
    policy2robot_idx = generate_permutation(policy_order, robot_order);

    robot_action.kp = kp_;
    robot_action.kd = kd_;
    robot_action.tau_ff = VecXf::Zero(motor_num);
    robot_action.goal_joint_pos = VecXf::Zero(motor_num);
    robot_action.goal_joint_vel = VecXf::Zero(motor_num);

    current_observation_.setZero(observation_dim);
    last_action_eigen.setZero(action_dim);
    tmp_action_eigen.setZero(action_dim);
    current_action_eigen.setZero(action_dim);
}

S10PolicyRunner::~S10PolicyRunner() = default;

std::vector<int> S10PolicyRunner::generate_permutation(
    const std::vector<std::string>& from,
    const std::vector<std::string>& to,
    int default_index) {
    std::vector<int> perm;
    perm.reserve(to.size());
    for (const auto& name : to) {
        int found = default_index;
        for (size_t i = 0; i < from.size(); ++i) {
            if (from[i] == name) {
                found = static_cast<int>(i);
            }
        }
        perm.push_back(found);
    }
    return perm;
}

void S10PolicyRunner::OnEnter() {
    run_cnt_ = 0;
    cmd_vel_input_.setZero();
    last_action_eigen.setZero(action_dim);
    tmp_action_eigen.setZero(action_dim);
    motor_p_eigen.setZero(12);
    motor_v_eigen.setZero(motor_num);
}

VecXf S10PolicyRunner::Onnx_infer(VecXf current_observation) {
    const OrtApi* api = ort_->api;
    OrtValue* input_tensor = nullptr;
    check_ort(api, api->CreateTensorWithDataAsOrtValue(
        ort_->memory_info,
        current_observation.data(),
        static_cast<size_t>(current_observation.size()) * sizeof(float),
        input_observationShape.data(),
        input_observationShape.size(),
        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
        &input_tensor));

    OrtValue* output_tensor = nullptr;
    OrtStatus* run_st = api->Run(
        ort_->session,
        nullptr,
        input_names_,
        &input_tensor,
        1,
        output_names_,
        1,
        &output_tensor);
    api->ReleaseValue(input_tensor);
    check_ort(api, run_st);

    float* action_data = nullptr;
    OrtStatus* ptr_st = api->GetTensorMutableData(output_tensor, reinterpret_cast<void**>(&action_data));
    if (ptr_st) {
        api->ReleaseValue(output_tensor);
        check_ort(api, ptr_st);
    }

    VecXf action_copy(action_dim);
    for (int i = 0; i < action_dim; ++i) {
        action_copy(i) = action_data[i];
    }
    api->ReleaseValue(output_tensor);
    return action_copy;
}

RobotAction S10PolicyRunner::getRobotAction(const RobotBasicState& ro, const UserCommand& uc) {
    Vec3f base_omgea = ro.base_omega * omega_scale_;
    Vec3f projected_gravity = ro.base_rot_mat.inverse() * gravity_direction;
    Vec3f cmd = Vec3f(uc.forward_vel_scale * 1.5f, uc.side_vel_scale * 0.5f, uc.turnning_vel_scale * 0.6f);

    for (int i = 0; i < action_dim; ++i) {
        joint_pos_rl(i) = ro.joint_pos(robot2policy_idx[i]);
        joint_vel_rl(i) = ro.joint_vel(robot2policy_idx[i]) * dof_vel_scale_;
    }
    joint_pos_rl.segment(12, 4).setZero();

    joint_pos_rl -= dof_default_eigen_policy;
    current_observation_ << base_omgea,
                            projected_gravity,
                            cmd,
                            joint_pos_rl,
                            joint_vel_rl,
                            last_action_eigen;

    current_action_eigen = Onnx_infer(current_observation_);
    last_action_eigen = current_action_eigen;

    if (run_cnt_ < 150) {
        float ratio = run_cnt_ / 150.0f;
        current_action_eigen *= ratio;
        robot_action.kp = kp_ * (0.2f + 0.8f * ratio);
        robot_action.kd = kd_ * 1.5f;
    } else {
        robot_action.kp = kp_;
        robot_action.kd = kd_;
    }

    for (int i = 0; i < action_dim; ++i) {
        tmp_action_eigen(i) = current_action_eigen(policy2robot_idx[i]);
        tmp_action_eigen(i) *= action_scale_robot[i];
    }
    tmp_action_eigen += dof_default_eigen_robot;

    for (int i = 0; i < 4; ++i) {
        robot_action.goal_joint_pos.segment(i * 4, 3) = tmp_action_eigen.segment(i * 4, 3);
        robot_action.goal_joint_vel(i * 4 + 3) = tmp_action_eigen(i * 4 + 3);
    }

    ++run_cnt_;
    ++time_step;
    return robot_action;
}

void S10PolicyRunner::setDefaultJointPos(const VecXf& pos) {
    dof_pos_default_.setZero(motor_num);
    for (int i = 0; i < motor_num; ++i) {
        dof_pos_default_(i) = pos(i);
    }
}

double S10PolicyRunner::getCurrentTime() {
    clock_gettime(1, &system_time);
    return system_time.tv_sec + system_time.tv_nsec / 1e9;
}
