// Meta's two desk models through ONNX Runtime (hands/track/ortrun.h): skb_v32 (typing) and stp_v32 (touchpad), which the
// wearer's own Quest 3 firmware gives. Neither is in Frametop or in anything it downloads.
#pragma once

#include "reader.h"
#include "touchreader.h"

#include <string>

namespace desk {

// The ONNX Runtime there is: HANDS_QUEST_ORT's, the image's, or a source install's (Frametop Voice's); "" with none.
std::string find_runtime();
// The model in DIR, or an empty function with the reason in ERR. open_runtime (OrtModel) comes first.
KeyReader::Model load_typing(const std::string &dir, std::string &err);
TouchReader::Model load_touchpad(const std::string &dir, std::string &err);

}  // namespace desk
