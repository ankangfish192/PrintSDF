#include "printsdf/json_value.h"

#include <cctype>
#include <cstdlib>
#include <string>
#include <cstddef>

namespace printsdf {

const JValue* JValue::find(const std::string& key) const {
  if (type != Type::kObject) return nullptr;
  for (const auto& kv : object) {
    if (kv.first == key) return &kv.second;
  }
  return nullptr;
}

namespace {

struct Parser {
  const std::string& s;
  std::size_t i = 0;
  bool ok = true;

  explicit Parser(const std::string& text) : s(text) {}

  void skip() {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
  }

  bool eat(char c) {
    skip();
    if (i < s.size() && s[i] == c) { ++i; return true; }
    return false;
  }

  JValue value() {
    skip();
    if (i >= s.size()) { ok = false; return {}; }
    const char c = s[i];
    if (c == '{') return object();
    if (c == '[') return array();
    if (c == '"') { JValue v; v.type = JValue::Type::kString; v.string = quoted(); return v; }
    if (c == 't' || c == 'f') return literal();
    if (c == 'n') { if (s.compare(i, 4, "null") == 0) { i += 4; return {}; } ok = false; return {}; }
    return number();
  }

  JValue literal() {
    JValue v;
    v.type = JValue::Type::kBool;
    if (s.compare(i, 4, "true") == 0) { v.boolean = true; i += 4; }
    else if (s.compare(i, 5, "false") == 0) { v.boolean = false; i += 5; }
    else { ok = false; }
    return v;
  }

  std::string quoted() {
    std::string out;
    if (!eat('"')) { ok = false; return out; }
    while (i < s.size() && s[i] != '"') {
      if (s[i] == '\\' && i + 1 < s.size()) { out.push_back(s[i + 1]); i += 2; continue; }
      out.push_back(s[i++]);
    }
    if (!eat('"')) ok = false;
    return out;
  }

  JValue number() {
    JValue v;
    v.type = JValue::Type::kNumber;
    const std::size_t start = i;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' ||
                            s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E'))
      ++i;
    if (i == start) { ok = false; return v; }
    v.number = std::atof(s.substr(start, i - start).c_str());
    return v;
  }

  JValue array() {
    JValue v;
    v.type = JValue::Type::kArray;
    eat('[');
    skip();
    if (eat(']')) return v;
    while (ok) {
      v.array.push_back(value());
      skip();
      if (eat(']')) break;
      if (!eat(',')) { ok = false; break; }
    }
    return v;
  }

  JValue object() {
    JValue v;
    v.type = JValue::Type::kObject;
    eat('{');
    skip();
    if (eat('}')) return v;
    while (ok) {
      skip();
      std::string key = quoted();
      if (!eat(':')) { ok = false; break; }
      v.object.emplace_back(key, value());
      skip();
      if (eat('}')) break;
      if (!eat(',')) { ok = false; break; }
    }
    return v;
  }
};

}  // namespace

JValue parse_json(const std::string& text, bool* ok) {
  Parser p(text);
  JValue v = p.value();
  p.skip();
  const bool good = p.ok && p.i >= text.size();
  if (ok) *ok = good;
  return good ? v : JValue{};
}

}  // namespace printsdf
