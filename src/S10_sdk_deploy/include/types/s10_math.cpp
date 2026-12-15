#define S10_MATH_IMPLEMENTATION
#include "s10_math.hpp"

#if defined(S10_MATH_INSTANTIATE_DOUBLE)
namespace s10_math {
template struct Vec4<double>;
template struct VecSegment<double>;
template struct ConstVecSegment<double>;
template struct VecX<double>;
template struct Mat3<double>;
template struct MatColProxy<double>;
template struct MatRowProxy<double>;
template struct MatX<double>;
}  // namespace s10_math
#endif
