// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace remote_preview {
constexpr int normalizeFps(int fps) {
    return fps==1||fps==2||fps==5||fps==10 ? fps : 2;
}
constexpr int intervalMs(int fps) { return 1000 / normalizeFps(fps); }
// A different selection can request a fresh image immediately, but never
// while a previous main-preview request is outstanding.
constexpr bool shouldRequest(bool ready, bool visible, bool pending,
                             bool sameSelectionRequested, std::int64_t elapsedMs,
                             int fps) {
    return ready && visible && !pending &&
           (!sameSelectionRequested || elapsedMs>=intervalMs(fps));
}
}
