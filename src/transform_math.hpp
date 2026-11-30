// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
namespace remote_transform {
inline double extent(double source,double first,double last){return std::max(0.0,source-first-last);}
inline double cropValue(double old,double delta,double other,double source){return std::clamp(std::round(old+delta),0.0,std::max(0.0,source-other-1));}
inline double resized(double old,double delta,bool start,bool end){return std::max(1.0,old+(end?delta:start?-delta:0));}
}
