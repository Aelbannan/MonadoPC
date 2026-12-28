// See encoder.hpp. For systems without an encoder yet.

#include "encoder.hpp"

namespace monado {
namespace recording {

EncoderLimits getEncoderLimits() { return {}; }

std::unique_ptr<Encoder> createEncoder() { return nullptr; }

} // namespace recording
} // namespace monado
