#pragma once

#include <string>

namespace radicc {

std::string json_escape(const std::string& input);
std::string decode_xml_entities(const std::string& input);

}  // namespace radicc
