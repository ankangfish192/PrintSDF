#include "printsdf/json.h"

#include <sstream>
#include <string>

namespace printsdf {

std::string to_json(const SdfNode& node) {
  std::ostringstream os;
  os << "{\"version\":1,\"root\":";
  node.write_json(os);
  os << "}";
  return os.str();
}

}  // namespace printsdf
