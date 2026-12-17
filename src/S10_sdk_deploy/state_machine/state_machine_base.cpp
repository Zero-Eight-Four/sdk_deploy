#include "state_machine_base.h"
#include "hardware/s10_ros_runtime.hpp"

#include <rclcpp/utilities.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <iostream>

void TimeTool::time_init(int ms) {
    tfd = timerfd_create(CLOCK_MONOTONIC, 0);
    if (tfd == -1) {
        std::printf("create timer fd fail \r\n");
    }
    time_intv.it_value.tv_sec = 0;
    time_intv.it_value.tv_nsec = 1000 * 1000 * ms;
    time_intv.it_interval.tv_sec = time_intv.it_value.tv_sec;
    time_intv.it_interval.tv_nsec = time_intv.it_value.tv_nsec;

    std::printf("timer start ...\n");
    timerfd_settime(tfd, 0, &time_intv, NULL);

    efd = epoll_create1(0);
    if (efd == -1) {
        std::printf("create epoll fail \r\n");
        close(tfd);
    }

    evptr = (struct epoll_event *) std::calloc(1, sizeof(struct epoll_event));
    if (evptr == NULL) {
        std::printf("epoll event calloc fail \r\n");
        close(tfd);
        close(efd);
    }

    ev.data.fd = tfd;
    ev.events = EPOLLIN;
    epoll_ctl(efd, EPOLL_CTL_ADD, tfd, &ev);
}

int TimeTool::time_interrupt() {
    fds = epoll_wait(efd, evptr, 1, 10);
    if (evptr[0].events & EPOLLIN) {
        ret = read(evptr->data.fd, &value, sizeof(uint64_t));
        if (ret == -1) {
            std::printf("read return 1 -1, errno :%d \r\n", errno);
        }
        return 1;
    }
    return 0;
}

double TimeTool::getCurrentTime(double start_time) {
    clock_gettime(1, &system_time);
    return system_time.tv_sec + system_time.tv_nsec / 1e9 - start_time;
}

double TimeTool::get_start_time() {
    clock_gettime(1, &system_time);
    return system_time.tv_sec + system_time.tv_nsec / 1e9;
}

StateMachineBase::StateMachineBase(const RobotType &robot_type) : robot_type_(robot_type) {}

StateMachineBase::~StateMachineBase() = default;

void StateMachineBase::Run() {
    run_thread_ = std::thread(&StateMachineBase::RunThread, this);
    s10_internal::Spin(ri_ptr_->get_node());

    if (run_thread_.joinable()) {
        run_thread_.join();
    }
}

void StateMachineBase::RunThread() {
    set_timer.time_init(5);
    startTime = set_timer.get_start_time();

    while (rclcpp::ok()) {
        if (set_timer.time_interrupt()) {
            ri_ptr_->RefreshRobotData();

            current_controller_->Run();

            if (current_controller_->LoseControlJudge()) {
                next_state_name_ = StateName::kJointDamping;
            } else {
                next_state_name_ = current_controller_->GetNextStateName();
            }

            if (next_state_name_ != current_state_name_) {
                current_controller_->OnExit();
                std::cout << current_controller_->state_name_ << " ------------> ";
                current_controller_ = GetStateControllerPtr(next_state_name_);
                std::cout << current_controller_->state_name_ << std::endl;
                current_controller_->OnEnter();
                current_state_name_ = next_state_name_;
            }
            ++run_cnt_;
        }
    }
}

namespace s10_internal {

uint8_t GetMotionCurrentState(MotionStateFeedback* msfb) {
    return msfb->GetCurrentState();
}

}  // namespace s10_internal
