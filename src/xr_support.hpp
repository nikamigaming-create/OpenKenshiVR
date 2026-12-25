// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/math.hpp"
#include <openxr/openxr.h>
#include <stdexcept>
#include <string>

namespace okvr {
inline void check(XrResult result, const char* operation) {
    if (XR_FAILED(result))
        throw std::runtime_error(std::string(operation) + " failed: " + std::to_string(result));
}

inline Pose toPose(const XrPosef& p) {
    return {{p.position.x, p.position.y, p.position.z},
        {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w}};
}

inline XrPosef identityPose() {
    XrPosef p{};
    p.orientation.w = 1;
    return p;
}

inline bool isLocated(const XrSpaceLocation& location) {
    constexpr auto needed =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    return (location.locationFlags & needed) == needed;
}

template <class Handle>
void destroy(Handle& handle, XrResult(XRAPI_PTR* destroyHandle)(Handle)) {
    if (handle)
        destroyHandle(handle);
    handle = XR_NULL_HANDLE;
}
} // namespace okvr
