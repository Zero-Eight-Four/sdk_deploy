#define S10_MATH_IMPLEMENTATION
#include "s10_math.hpp"

namespace s10_math {
S10_MATH_INSTANTIATIONS(template)

#if defined(S10_MATH_INSTANTIATE_DOUBLE)
template struct Vec4<double>;
template struct VecSegment<double>;
template struct ConstVecSegment<double>;
template struct VecX<double>;
template struct Mat3<double>;
template struct MatColProxy<double>;
template struct MatRowProxy<double>;
template struct MatX<double>;
#endif
}  // namespace s10_math
#undef S10_MATH_IMPLEMENTATION
