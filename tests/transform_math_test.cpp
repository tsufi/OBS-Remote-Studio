#include "../src/transform_math.hpp"
#include <cassert>
using namespace remote_transform;
int main(){
 assert(extent(1920,100,200)==1620);assert(extent(10,20,0)==0);
 assert(cropValue(10,20,5,100)==30);assert(cropValue(10,-99,0,100)==0);
 assert(cropValue(10,1000,20,100)==79);assert(cropValue(0,2.6,0,100)==3);
 assert(resized(100,20,false,true)==120);assert(resized(100,20,true,false)==80);
 assert(resized(100,200,true,false)==1);assert(resized(100,20,false,false)==100);
}
