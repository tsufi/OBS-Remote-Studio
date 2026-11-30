#include "../src/preview_refresh.hpp"
#include <cassert>
#include <iostream>
int main() {
    using namespace remote_preview;
    int checks=0;
    auto check=[&](bool ok){assert(ok);++checks;};
    check(intervalMs(1)==1000);
    check(intervalMs(2)==500);
    check(intervalMs(5)==200);
    check(intervalMs(10)==100);
    check(normalizeFps(0)==2 && normalizeFps(-1)==2 && normalizeFps(60)==2);
    check(!shouldRequest(false,true,false,false,0,10));
    check(!shouldRequest(true,false,false,false,0,10));
    check(!shouldRequest(true,true,true,false,0,10));
    check(!shouldRequest(true,true,true,true,10000,1));
    check(shouldRequest(true,true,false,false,0,1));
    check(!shouldRequest(true,true,false,true,999,1));
    check(shouldRequest(true,true,false,true,1000,1));
    check(!shouldRequest(true,true,false,true,499,2));
    check(shouldRequest(true,true,false,true,500,2));
    check(!shouldRequest(true,true,false,true,199,5));
    check(shouldRequest(true,true,false,true,200,5));
    check(!shouldRequest(true,true,false,true,99,10));
    check(shouldRequest(true,true,false,true,100,10));
    check(shouldRequest(true,true,false,true,500,0));
    std::cout << checks << " preview-refresh assertions passed\n";
}
