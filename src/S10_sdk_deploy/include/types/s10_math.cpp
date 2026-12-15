#define S10_MATH_IMPLEMENTATION
#include "s10_math.hpp"

namespace s10_math {
template struct Vec4<float>;
template struct Vec4<double>;
template struct VecSegment<float>;
template struct VecSegment<double>;
template struct ConstVecSegment<float>;
template struct ConstVecSegment<double>;
template struct VecX<float>;
template struct VecX<double>;
template struct Mat3<float>;
template struct Mat3<double>;
template struct MatColProxy<float>;
template struct MatColProxy<double>;
template struct MatRowProxy<float>;
template struct MatRowProxy<double>;
template struct MatX<float>;
template struct MatX<double>;
}  // namespace s10_math
