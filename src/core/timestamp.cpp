#include "hy/core/timestamp.hpp"

#include <chrono>

namespace hy {

Timestamp Timestamp::now()
{
    using namespace std::chrono;
    return Timestamp{duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count()};
}

} // namespace hy
