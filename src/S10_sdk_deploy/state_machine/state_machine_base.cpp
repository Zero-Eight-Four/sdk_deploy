#include "state_machine_base.h"
#include "safe_controller.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

void TimeTool::time_init(int ms) {
    tfd = timerfd_create(CLOCK_MONOTONIC, 0);   //创建定时器
    if (tfd == -1) {
        std::printf("create timer fd fail \r\n");
    }
    time_intv.it_value.tv_sec = 0; //设定2s超时
    time_intv.it_value.tv_nsec = 1000 * 1000 * ms;
    time_intv.it_interval.tv_sec = time_intv.it_value.tv_sec;   //每隔2s超时
    time_intv.it_interval.tv_nsec = time_intv.it_value.tv_nsec;

    std::printf("timer start ...\n");
    timerfd_settime(tfd, 0, &time_intv, NULL);  //启动定时器

    efd = epoll_create1(0); //创建epoll实例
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
    ev.events = EPOLLIN;    //监听定时器读事件，当定时器超时时，定时器描述符可读。
    epoll_ctl(efd, EPOLL_CTL_ADD, tfd, &ev); //添加到epoll监听队列中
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
    rclcpp::spin(ri_ptr_->get_node());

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
                std::printf("%s ------------> ", current_controller_->state_name_.c_str());
                current_controller_ = GetStateControllerPtr(next_state_name_);
                std::printf("%s\n", current_controller_->state_name_.c_str());
                std::fflush(stdout);
                current_controller_->OnEnter();
                current_state_name_ = next_state_name_;
            }
            ++run_cnt_;
        }
    }
}
