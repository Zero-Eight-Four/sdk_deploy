#include "s10_policy_gains.hpp"

S10PolicyGains GetS10PolicyGains() {
    using s10_math::Vec4f;
    S10PolicyGains gains;
    gains.kp = Vec4f(80, 80, 80, 0.).replicate(4, 1);
    gains.kd = Vec4f(2, 2, 2, 0.8).replicate(4, 1);
    return gains;
}
