#define S10_MATH_IMPLEMENTATION
#include "s10_math.hpp"

namespace s10_math {
template struct Vec4<float>;
template struct VecSegment<float>;
template struct ConstVecSegment<float>;
template struct VecX<float>;
template struct Mat3<float>;
template struct MatColProxy<float>;
template struct MatRowProxy<float>;
template struct MatX<float>;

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
