#pragma once

#include <array>

namespace s10_policy {

struct PolicyGains {
    std::array<float, 4> kp;
    std::array<float, 4> kd;
};

const PolicyGains& GetS10PolicyGains();

}  // namespace s10_policy
