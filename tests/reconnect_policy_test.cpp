// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/reconnect_policy.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace remote_connection;
    Backoff backoff;
    int count=0;
    auto check=[&](bool ok){assert(ok);++count;};
    for(int ms:{2000,5000,10000,20000,30000,60000,60000,60000})check(backoff.nextDelayMs()==ms);
    backoff.reset();check(backoff.nextDelayMs()==2000);check(backoff.nextDelayMs()==5000);
    check(shouldRetry(true,true,false));check(!shouldRetry(false,true,false));
    check(!shouldRetry(true,false,false));check(!shouldRetry(true,true,true));
    check(secondsRemaining(5000,0)==5);check(secondsRemaining(5000,1)==5);
    check(secondsRemaining(5000,1000)==4);check(secondsRemaining(5000,4999)==1);
    check(secondsRemaining(5000,5000)==0);check(secondsRemaining(5000,6000)==0);
    check(secondsRemaining(5000,-1)==5);
    for(unsigned code:{4009u,4010u,4011u,4002u,1002u,1008u})check(permanentCloseCode(code));
    for(unsigned code:{1000u,1001u,1006u,1011u,1012u,4000u})check(!permanentCloseCode(code));
    std::cout<<count<<" reconnect-policy assertions passed\n";
}
