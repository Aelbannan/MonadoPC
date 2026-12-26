#include "monolib/math.hpp"
#include <cmath>
#include "monolib/math/FloatUtils.hpp"

namespace ml{
    namespace math{
        bool isErrFloat(float f) {
            bool result = false;
            u32 val = FLOAT_TO_HEX(f);

            if (std::fpclassify(f) == FP_NAN || std::fpclassify(f) == FP_INFINITE || val == FLOAT_ALLOCATED_HEX ||
            val == FLOAT_FREED_HEX || val == FLOAT_NAN || f > huge || f < hugeminus) {
                result = true;
            }

            return result;
        }
    } //namespace math
} //namespace ml
