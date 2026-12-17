#include "s10_policy_gains.hpp"

namespace s10_policy {

const PolicyGains& GetS10PolicyGains() {
    static const PolicyGains kGains{
        {80.0f, 80.0f, 80.0f, 0.0f},
        {2.0f, 2.0f, 2.0f, 0.8f},
    };
    return kGains;
}

}  // namespace s10_policy
