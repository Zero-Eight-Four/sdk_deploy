#include "dds_interface.hpp"
#include "basic_function.hpp"
#include "rcl_runtime_internal.hpp"

using interface::BATTERY_DATA_SIZE;
using interface::RobotInterface;

#include <drdds/msg/battery_data.h>
#include <drdds/msg/imu_data.h>
#include <drdds/msg/joints_data.h>
#include <drdds/msg/joints_data_cmd.h>

namespace {

inline double stamp_to_seconds(int32_t sec, uint32_t nanosec) {
    return static_cast<double>(sec) + static_cast<double>(nanosec) * 1e-9;
}

template <typename MsgT, bool (*InitFn)(MsgT*), void (*FiniFn)(MsgT*)>
s10_rcl::SubHandle make_c_sub(
    const rclcpp::Node::SharedPtr& node,
    const char* topic,
    const rosidl_message_type_support_t* ts,
    s10_rcl::MsgCallback cb,
    void* user_data) {
    return s10_rcl::create_subscription(
        node, topic, ts, sizeof(MsgT),
        [](void* p) -> bool { return InitFn(static_cast<MsgT*>(p)); },
        [](void* p) -> void { FiniFn(static_cast<MsgT*>(p)); },
        cb, user_data, 10);
}

}  // namespace

DdsInterface::DdsInterface(const std::string& robot_name, const int& dof_num)
    : RobotInterface(robot_name, dof_num) {
    std::printf("%s is using Ecan Hardware Interface\n", robot_name.c_str());
    std::fflush(stdout);
    joint_pos_ = VecXf::Zero(dof_num_);
    joint_vel_ = VecXf::Zero(dof_num_);
    joint_tau_ = VecXf::Zero(dof_num_);
    motor_temperture_ = VecXf::Zero(dof_num_);
    driver_temperture_ = VecXf::Zero(dof_num_);

    pos_offset_ = new float[dof_num_];
    joint_dir_ = new float[dof_num_];
    data_updated_ = new bool[dof_num_];
    joint_config_ = new JointConfig[dof_num_];
    control_word = new uint16_t[4];

    driver_status_.resize(dof_num_);
    joint_data_id_.resize(dof_num_);
    battery_data_.resize(BATTERY_DATA_SIZE);

    joint_cmd_pub_ = s10_rcl::create_publisher(
        node_, "/JOINTS_CMD",
        ROSIDL_GET_MSG_TYPE_SUPPORT(drdds, msg, JointsDataCmd), 10);

    joint_data_sub_ = make_c_sub<drdds__msg__JointsData,
                                 drdds__msg__JointsData__init,
                                 drdds__msg__JointsData__fini>(
        node_, "/JOINTS_DATA",
        ROSIDL_GET_MSG_TYPE_SUPPORT(drdds, msg, JointsData),
        +[](void* ctx, const void* m) { static_cast<DdsInterface*>(ctx)->HandlerRaw(m); },
        this);

    imu_data_sub_ = make_c_sub<drdds__msg__ImuData,
                               drdds__msg__ImuData__init,
                               drdds__msg__ImuData__fini>(
        node_, "/IMU_DATA",
        ROSIDL_GET_MSG_TYPE_SUPPORT(drdds, msg, ImuData),
        +[](void* ctx, const void* m) { static_cast<DdsInterface*>(ctx)->HandlerIMURaw(m); },
        this);

    health_data_sub_ = make_c_sub<drdds__msg__BatteryData,
                                  drdds__msg__BatteryData__init,
                                  drdds__msg__BatteryData__fini>(
        node_, "/BATTERY_DATA",
        ROSIDL_GET_MSG_TYPE_SUPPORT(drdds, msg, BatteryData),
        +[](void* ctx, const void* m) { static_cast<DdsInterface*>(ctx)->HandlerHealthRaw(m); },
        this);

    sleep(1);

    control_word[0] = kIndexDisable;
    control_word[1] = kIndexErrorReset;
    control_word[2] = kIndexEnable;
    control_word[3] = kIndexGetStatusWord;
    ResetJointError();
}

DdsInterface::~DdsInterface() {
    health_data_sub_.reset();
    imu_data_sub_.reset();
    joint_data_sub_.reset();
    joint_cmd_pub_.reset();
    delete[] pos_offset_;
    delete[] joint_dir_;
    delete[] data_updated_;
    delete[] joint_config_;
    delete[] control_word;
}

void DdsInterface::ResetPositionOffset() {
    memset(data_updated_, 0, dof_num_ * sizeof(bool));
    this->SetJointCommand(MatXf::Zero(dof_num_, 5));
    usleep(100 * 1000);
    VecXf last_joint_pos = this->GetJointPosition();
    VecXf current_joint_pos = this->GetJointPosition();
    int cnt = 0;
    while (!IsDataUpdatedFinished()) {
        ++cnt;
        this->RefreshRobotData();
        rclcpp::spin_some(this->get_node());
        current_joint_pos = this->GetJointPosition();

        for (int i = 0; i < dof_num_; ++i) {
            if (!data_updated_[i] && current_joint_pos(i) != last_joint_pos(i)) {
                data_updated_[i] = true;
            }
        }
        last_joint_pos = current_joint_pos;
        usleep(1000);
        if (cnt == 10000) {
            std::printf("%p\njoint data update is not finished\n", static_cast<const void*>(data_updated_));
            std::fflush(stdout);
        }
    }
    for (int i = 1; i < dof_num_; i += 4) {
        if (current_joint_pos(i) < -210. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] + 360.;
            std::printf("joint %d offset is changed to %g\n", i, static_cast<double>(pos_offset_[i]));
        } else if (current_joint_pos(i) > 90. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] - 360.;
            std::printf("joint %d offset is changed to %g\n", i, static_cast<double>(pos_offset_[i]));
        }
    }
    for (int i = 0; i < dof_num_; ++i) {
        joint_config_[i].dir = joint_dir_[i];
        joint_config_[i].offset = Deg2Rad(pos_offset_[i]);
    }
}

void DdsInterface::ResetJointError() {
    drdds__msg__JointsDataCmd msg;
    drdds__msg__JointsDataCmd__init(&msg);

    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < dof_num_; ++i) {
            msg.data.joints_data[i].position = 0;
            msg.data.joints_data[i].velocity = 0;
            msg.data.joints_data[i].torque = 0;
            msg.data.joints_data[i].kp = 0;
            msg.data.joints_data[i].kd = 0;
            msg.data.joints_data[i].control_word = control_word[j];
        }
        std::puts("ResetJointError publish!! \n");
        std::fflush(stdout);
        joint_cmd_pub_.publish(&msg);
        usleep(10 * 1000);
    }
    drdds__msg__JointsDataCmd__fini(&msg);
}

void DdsInterface::SetJointCommand(MatXf input) {
    joint_cmd_ = input;
    drdds__msg__JointsDataCmd msg;
    drdds__msg__JointsDataCmd__init(&msg);

    for (int i = 0; i < dof_num_; ++i) {
        msg.data.joints_data[i].position =
            (input(i, 1) - joint_config_[i].offset) * joint_config_[i].dir;
        msg.data.joints_data[i].velocity = input(i, 3) * joint_dir_[i];
        msg.data.joints_data[i].torque = input(i, 4) * joint_dir_[i];
        msg.data.joints_data[i].kp = input(i, 0);
        msg.data.joints_data[i].kd = input(i, 2);
        msg.data.joints_data[i].control_word = kIndexMotorControl;
    }
    std::puts("SetJointCommand publish!! \n");
    std::fflush(stdout);
    joint_cmd_pub_.publish(&msg);
    drdds__msg__JointsDataCmd__fini(&msg);
}

void DdsInterface::HandlerRaw(const void* raw_msg) {
    const auto* msg = static_cast<const drdds__msg__JointsData*>(raw_msg);
    ++run_cnt_;
    for (int i = 0; i < dof_num_; ++i) {
        joint_pos_(i) = msg->data.joints_data[i].position * joint_dir_[i] + pos_offset_[i] / 180. * M_PI;
        joint_vel_(i) = msg->data.joints_data[i].velocity * joint_dir_[i];
        joint_tau_(i) = msg->data.joints_data[i].torque * joint_dir_[i];
        motor_temperture_(i) = float(msg->data.joints_data[i].motion_temp);
        driver_temperture_(i) = float(msg->data.joints_data[i].driver_temp);
        driver_status_[i] = msg->data.joints_data[i].status_word;
        joint_data_id_[i] = uint16_t(run_cnt_);
    }
    ri_ts_ = stamp_to_seconds(msg->header.stamp.sec, msg->header.stamp.nanosec);
}

void DdsInterface::HandlerIMURaw(const void* raw_msg) {
    const auto* msg = static_cast<const drdds__msg__ImuData*>(raw_msg);
    rpy_ = Vec3f(Deg2Rad(msg->data.roll), Deg2Rad(msg->data.pitch), Deg2Rad(msg->data.yaw));
    acc_ << msg->data.acc_x, msg->data.acc_y, msg->data.acc_z;
    omega_body_ << msg->data.omega_x, msg->data.omega_y, msg->data.omega_z;
    imu_ts_ = stamp_to_seconds(msg->header.stamp.sec, msg->header.stamp.nanosec);
}

void DdsInterface::HandlerHealthRaw(const void* raw_msg) {
    const auto* msg = static_cast<const drdds__msg__BatteryData*>(raw_msg);
    if (msg->data.size > 0) {
        battery_data_[0] = uint8_t(msg->data.data[0].battery_level);
        remain_bat = battery_data_[0] / 100;
        battery_info_[0].battery_level = msg->data.data[0].battery_level;
    }
}
