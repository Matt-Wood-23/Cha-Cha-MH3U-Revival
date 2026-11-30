// The European release (MH3G_Cafe_EU.rpx, update v32) on the US port. Its game files are the US ones byte for byte
// and its executable is the US one apart from a dozen region functions and moved addresses, so the recompiled US code
// can run it as long as the data it reads is the US data. eu_data_to_us turns the linked EU .rodata and .data into
// the US sections by rule (no game bytes shipped) and checks the result against the US SHA-1s.
#pragma once

#include <string>

namespace mh3u::recomp {
struct Image;
}

namespace mh3u::boot {

// false (with a message) if the result is not exactly the US v32 data.
bool eu_data_to_us(recomp::Image& img, std::string* error);

}  // namespace mh3u::boot
