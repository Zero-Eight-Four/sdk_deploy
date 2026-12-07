#pragma once

#include "s10_math.hpp"

struct S10PolicyGains {
    s10_math::VecXf kp;
    s10_math::VecXf kd;
};

S10PolicyGains GetS10PolicyGains();
