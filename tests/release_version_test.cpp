#include "../src/release_version.hpp"
#include <cassert>
int main(){using namespace remote_release;auto a=parse("v0.5.0-alpha.1"), b=parse("v0.5.0-alpha.2"), c=parse("v0.5.0-alpha.10"), d=parse("v0.5.0-beta.1"), e=parse("v0.5.0-rc.1"), f=parse("v0.5.0"), g=parse("v0.6.0-alpha.1");assert(a&&b&&c&&d&&e&&f&&g);assert(*a<*b&&*b<*c&&*c<*d&&*d<*e&&*e<*f&&*f<*g);assert(!parse("latest")&&!parse("v0.5.0-alpha.bad"));assert(!accepts(*b,0,true)&&!accepts(*b,1,true)&&accepts(*b,2,true));assert(accepts(*d,1,true)&&accepts(*f,0,false)&&!accepts(*f,0,true));assert(parse("0.5.0+build.1")==f);}
