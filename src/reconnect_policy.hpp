// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace remote_connection {
// Saturating backoff. A successful identification or explicit new connection
// resets it; duplicate socket-close notifications must not schedule twice.
struct Backoff {
    unsigned step=0;
    int nextDelayMs() {
        constexpr int delays[]{2000,5000,10000,20000,30000,60000};
        const auto delay=delays[step];
        if(step<5)++step;
        return delay;
    }
    void reset(){step=0;}
};
constexpr bool shouldRetry(bool wanted,bool enabled,bool permanentFailure){
    return wanted&&enabled&&!permanentFailure;
}
constexpr int secondsRemaining(int delayMs,std::int64_t elapsedMs){
    if(elapsedMs<0)return (delayMs+999)/1000;
    if(elapsedMs>=delayMs)return 0;
    return int((delayMs-elapsedMs+999)/1000);
}
// OBS v5 protocol errors, rejected credentials and explicit session invalidation
// require user intervention rather than retrying the same request indefinitely.
constexpr bool permanentCloseCode(unsigned code){
    return (code>=4002&&code<=4011)||code==1002||code==1003||code==1007||code==1008;
}
}
