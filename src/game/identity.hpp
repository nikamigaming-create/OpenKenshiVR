// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <kenshi/util/hand.h>
namespace okvr_game {
// Ownership uses the complete observed identity, without overloaded virtual
// equality dispatch across the recovered class interface.
inline bool sameHandle(const hand& a,const hand& b) {
    return a.type==b.type && a.container==b.container && a.containerSerial==b.containerSerial && a.index==b.index && a.serial==b.serial;
}
}
