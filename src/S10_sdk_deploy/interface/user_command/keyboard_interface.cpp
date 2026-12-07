#include "keyboard_interface.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

using namespace interface;
using namespace types;

struct KeyboardInterface::Impl {
    bool held_keys[128]{};
    double last_seen_time[128]{};
    const double key_timeout_ms = 500.0;
};

namespace {

inline bool is_vel_key(char c) {
    return c == 'w' || c == 's' || c == 'a' || c == 'd' || c == 'q' || c == 'e';
}

inline void ClipNumber(float& num, float low, float high) {
    if (num < low) num = low;
    if (num > high) num = high;
}

inline double GetCurrentTimeStamp() {
    static auto start = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(now - start).count();
}

void setup_raw_mode() {
    termios t{};
    tcgetattr(STDIN_FILENO, &t);
    termios raw = t;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
}

void restore_terminal() {
    termios t{};
    tcgetattr(STDIN_FILENO, &t);
    t.c_lflag |= (ECHO | ICANON);
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
}

}  // namespace

KeyboardInterface::KeyboardInterface(RobotName robot_name)
    : UserCommandInterface(robot_name), impl_(std::make_unique<Impl>()) {
    std::printf("[KeyboardInterface] Initialized with multi-key support\n");
    std::memset(usr_cmd_, 0, sizeof(UserCommand));
}

KeyboardInterface::~KeyboardInterface() {
    Stop();
}

void KeyboardInterface::Start() {
    if (running_) return;
    running_ = true;
    kb_thread_ = std::thread(&KeyboardInterface::keyboard_loop, this);
}

void KeyboardInterface::Stop() {
    running_ = false;
    if (kb_thread_.joinable()) {
        kb_thread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(keys_mutex_);
        std::memset(impl_->held_keys, 0, sizeof(impl_->held_keys));
        std::memset(impl_->last_seen_time, 0, sizeof(impl_->last_seen_time));
    }

    usr_cmd_->forward_vel_scale = 0.0f;
    usr_cmd_->side_vel_scale = 0.0f;
    usr_cmd_->turnning_vel_scale = 0.0f;
}

void KeyboardInterface::set_max_velocities(float fwd, float side, float yaw) {
#if defined(__GNUC__) || defined(__clang__)
    max_forward_ = __builtin_fabsf(fwd);
    max_side_    = __builtin_fabsf(side);
    max_yaw_     = __builtin_fabsf(yaw);
#else
    max_forward_ = std::abs(fwd);
    max_side_    = std::abs(side);
    max_yaw_     = std::abs(yaw);
#endif
    std::printf("[CONFIG] Max velocities: fwd=%g side=%g yaw=%g\n",
                static_cast<double>(max_forward_),
                static_cast<double>(max_side_),
                static_cast<double>(max_yaw_));
}

void KeyboardInterface::keyboard_loop() {
    setup_raw_mode();

    std::puts(
        "\n╔════════════════════════════════════════════════╗\n"
        "║      KEYBOARD TELEOP - MULTI-KEY READY         ║\n"
        "╚════════════════════════════════════════════════╝\n"
        "  Movement:  W/S (forward/back)  A/D (left/right)\n"
        "  Rotation:  Q (CCW)  E (CW)\n"
        "  Mode:      R (damping)  Z (stand)  C (control)  X (liedown)\n");
    std::fflush(stdout);

    auto process_mode_command = [this](char k) {
        if (k == 'r') {
            usr_cmd_->target_mode = uint8_t(RobotMotionState::JointDamping);
            std::printf("[MODE] Joint Damping\n");
        } else if (k == 'z' && (msfb_->GetCurrentState() == RobotMotionState::WaitingForStand
            || msfb_->GetCurrentState() == RobotMotionState::LieDown)) {
            usr_cmd_->target_mode = uint8_t(RobotMotionState::StandingUp);
            std::printf("[MODE] Standing Up\n");
        } else if (k == 'c' && msfb_->GetCurrentState() == RobotMotionState::StandingUp) {
            usr_cmd_->target_mode = uint8_t(RobotMotionState::RLControlMode);
            std::printf("[MODE] RL Control\n");
        } else if (k == 'x' && (msfb_->GetCurrentState() == RobotMotionState::StandingUp
            || msfb_->GetCurrentState() == RobotMotionState::RLControlMode)) {
            usr_cmd_->target_mode = uint8_t(RobotMotionState::LieDown);
            std::printf("[MODE] Lie Down\n");
        }
        std::fflush(stdout);
    };

    auto compute_velocity_from_held_keys = [this](float& fwd, float& side, float& yaw) {
        fwd = 0.0f;
        side = 0.0f;
        yaw = 0.0f;

        std::lock_guard<std::mutex> lock(keys_mutex_);

        if (impl_->held_keys[static_cast<unsigned char>('w')]) fwd += max_forward_;
        if (impl_->held_keys[static_cast<unsigned char>('s')]) fwd -= max_forward_;
        if (impl_->held_keys[static_cast<unsigned char>('a')]) side += max_side_;
        if (impl_->held_keys[static_cast<unsigned char>('d')]) side -= max_side_;
        if (impl_->held_keys[static_cast<unsigned char>('q')]) yaw += max_yaw_;
        if (impl_->held_keys[static_cast<unsigned char>('e')]) yaw -= max_yaw_;

        ClipNumber(fwd, -max_forward_, max_forward_);
        ClipNumber(side, -max_side_, max_side_);
        ClipNumber(yaw, -max_yaw_, max_yaw_);
    };

    char ch;
    while (running_) {
        double now = GetCurrentTimeStamp();
        usr_cmd_->time_stamp = now;

        while (read(STDIN_FILENO, &ch, 1) == 1) {
            unsigned char uch = static_cast<unsigned char>(ch);
            char k = static_cast<char>(std::tolower(uch));
            if (k == 'r' || k == 'z' || k == 'c' || k == 'x') {
                process_mode_command(k);
                continue;
            }
            unsigned char uk = static_cast<unsigned char>(k);
            if (is_vel_key(k) && uk < 128) {
                std::lock_guard<std::mutex> lock(keys_mutex_);
                impl_->held_keys[uk] = true;
                impl_->last_seen_time[uk] = now;
            }
        }

        {
            std::lock_guard<std::mutex> lock(keys_mutex_);
            for (size_t idx = 0; idx < 128; ++idx) {
                if (impl_->held_keys[idx] && now - impl_->last_seen_time[idx] > impl_->key_timeout_ms) {
                    impl_->held_keys[idx] = false;
                    impl_->last_seen_time[idx] = 0.0;
                }
            }
        }

        float fwd = 0.0f, side = 0.0f, yaw = 0.0f;
        if (msfb_->GetCurrentState() == RobotMotionState::RLControlMode) {
            compute_velocity_from_held_keys(fwd, side, yaw);
        }

        usr_cmd_->forward_vel_scale  = fwd;
        usr_cmd_->side_vel_scale     = side;
        usr_cmd_->turnning_vel_scale = yaw;

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    restore_terminal();
    std::printf("\n[KEYBOARD] Stopped.\n");
}
