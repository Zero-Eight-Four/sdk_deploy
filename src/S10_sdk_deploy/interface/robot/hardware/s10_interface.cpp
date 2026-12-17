#include "hardware/s10_interface.hpp"
#include "hardware/s10_ros_runtime.hpp"
#include "basic_function.hpp"

#include <cstring>
#include <iostream>

namespace s10_internal {

void PublishJointsCmd(
    const std::shared_ptr<rclcpp::PublisherBase>& pub,
    const drdds::msg::JointsDataCmd& msg);

}  // namespace s10_internal

void S10Interface::ResetPositionOffset() {
    std::memset(data_updated_, 0, dof_num_ * sizeof(bool));
    this->SetJointCommand(MatXf::Zero(dof_num_, 5));

    VecXf last_joint_pos = this->GetJointPosition();
    VecXf current_joint_pos = this->GetJointPosition();
    int cnt = 0;
    while (!IsDataUpdatedFinished()) {
        ++cnt;
        usleep(1000);

        s10_internal::SpinSome(this->get_node());
        current_joint_pos = this->GetJointPosition();
        for (int i = 0; i < dof_num_; ++i) {
            if (!data_updated_[i] && current_joint_pos(i) != last_joint_pos(i) &&
                !std::isnan(current_joint_pos(i))) {
                data_updated_[i] = true;
                std::cout << "joint " << i << " data updated at " << cnt << " cnt!" << std::endl;
            }
        }
        last_joint_pos = current_joint_pos;

        if (cnt > 10000) {
            for (int i = 0; i < dof_num_; ++i) {
                std::cout << i << " :" << data_updated_[i] << std::endl;
            }
            std::cout << "joint data update is not finished\n";
        }
    }
    for (int i = 1; i < dof_num_; i += 4) {
        if (current_joint_pos(i) < -140. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] + 360.;
            std::cout << "joint " << i << " offset is changed to " << pos_offset_[i] << "\n";
        } else if (current_joint_pos(i) > 140. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] - 360.;
            std::cout << "joint " << i << " offset is changed to " << pos_offset_[i] << "\n";
        }
    }
    for (int i = 2; i < dof_num_; i += 4) {
        if (current_joint_pos(i) < -164. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] + 360.;
            std::cout << "joint " << i << " offset is changed to " << pos_offset_[i] << "\n";
        } else if (current_joint_pos(i) > 164. / 180. * M_PI) {
            pos_offset_[i] = pos_offset_[i] - 360.;
            std::cout << "joint " << i << " offset is changed to " << pos_offset_[i] << "\n";
        }
    }
    for (int i = 0; i < dof_num_; ++i) {
        joint_config_[i].dir = joint_dir_[i];
        joint_config_[i].offset = Deg2Rad(pos_offset_[i]);
    }
}

S10Interface::S10Interface(const std::string &robot_name) : DdsInterface(robot_name, 16) {
    battery_data_.resize(2 * interface::BATTERY_DATA_SIZE);

    float init_pos_offset[16] =
        {-35, -145, 156, 0.,
          35, -145, 156, 0,
         -35,  145, -156, 0,
          35,  145, -156, 0};
    float joint_dir[16] =
        { 1,  1, -1,  1,
          1, -1,  1, -1,
         -1,  1, -1,  1.,
         -1, -1,  1, -1};
    for (int i = 0; i < dof_num_; ++i) {
        pos_offset_[i] = init_pos_offset[i];
        joint_dir_[i] = joint_dir[i];
        data_updated_[i] = false;
        joint_config_[i].dir = joint_dir_[i];
        joint_config_[i].offset = Deg2Rad(pos_offset_[i]);
    }
}

S10Interface::~S10Interface() = default;

void S10Interface::Start() {
    time_stamp_ = GetTimestampMs();
    ResetPositionOffset();
}

void S10Interface::Stop() {}

void S10Interface::SetJointCommand(Eigen::Matrix<float, Eigen::Dynamic, 5> input) {
    auto msg = drdds::msg::JointsDataCmd();
    for (int i = 0; i < dof_num_; ++i) {
        msg.data.joints_data[i].position =
            (input(i, 1) - joint_config_[i].offset) * joint_config_[i].dir;
        msg.data.joints_data[i].velocity = input(i, 3) * joint_dir_[i];
        msg.data.joints_data[i].torque = input(i, 4) * joint_dir_[i];
        msg.data.joints_data[i].kp = input(i, 0);
        if (i % 4 == 3) {
            msg.data.joints_data[i].kp = 0;
        }
        msg.data.joints_data[i].kd = input(i, 2);
        msg.data.joints_data[i].control_word = kIndexMotorControl;
    }
    s10_internal::PublishJointsCmd(joint_cmd_pub_, msg);
}

namespace s10_internal {

std::shared_ptr<interface::RobotInterface> MakeS10Interface(const std::string& robot_name) {
    return std::make_shared<S10Interface>(robot_name);
}

}  // namespace s10_internal
