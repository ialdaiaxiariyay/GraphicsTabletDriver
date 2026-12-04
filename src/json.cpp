#include "json.h"
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>

namespace gtd {

Json Json::MakeArray() { Json j; j.t_ = Type::Array; return j; }
Json Json::MakeObject() { Json j; j.t_ = Type::Object; return j; }

bool Json::has(const std::string& key) const { return find(key) != nullptr; }

const Json* Json::find(const std::string& key) const {
    for (auto& kv : obj_) if (kv.first == key) return &kv.second;
    return nullptr;
}

Json& Json::set(const std::string& key, const Json& value) {
    if (t_ != Type::Object) { t_ = Type::Object; obj_.clear(); }
    for (auto& kv : obj_) if (kv.first == key) { kv.second = value; return *this; }
    obj_.emplace_back(key, value);
    return *this;
}

Json& Json::push(const Json& value) {
    if (t_ != Type::Array) { t_ = Type::Array; arr_.clear(); }
    arr_.push_back(value);
    return *this;
}

const Json& Json::at(size_t i) const {
    static const Json kNull;
    return (i < arr_.size()) ? arr_[i] : kNull;
}

size_t Json::size() const {
    if (t_ == Type::Array)  return arr_.size();
    if (t_ == Type::Object) return obj_.size();
    if (t_ == Type::String) return s_.size();
    return 0;
}

std::string Json::asString(const std::string& def) const {
    if (t_ == Type::String) return s_;
    if (t_ == Type::Number) { char b[64]; snprintf(b, sizeof b, "%.10g", n_); return b; }
    if (t_ == Type::Bool)   return b_ ? "true" : "false";
    return def;
}

double Json::asNumber(double def) const {
    if (t_ == Type::Number) return n_;
    if (t_ == Type::Bool)   return b_ ? 1.0 : 0.0;
    if (t_ == Type::String) { char* e = nullptr; double v = strtod(s_.c_str(), &e); if (e && e != s_.c_str()) return v; }
    return def;
}

int Json::asInt(int def) const {
    double d = asNumber((double)def);
    return (int)d;
}

bool Json::asBool(bool def) const {
    if (t_ == Type::Bool)   return b_;
    if (t_ == Type::Number) return n_ != 0.0;
    if (t_ == Type::String) return s_ == "true" || s_ == "1";
    return def;
}

// ------------------------------------------------------------------ dump
static void escapeTo(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out += (char)c;
        }
    }
    out += '"';
}

void Json::dumpTo(std::string& out, int indent, int level) const {
    auto pad = [&](int lv) { if (indent > 0) { out += '\n'; out.append((size_t)(lv * indent), ' '); } };
    switch (t_) {
        case Type::Null:   out += "null"; break;
        case Type::Bool:   out += b_ ? "true" : "false"; break;
        case Type::Number: {
            if (std::isfinite(n_) && n_ == std::floor(n_) && std::fabs(n_) < 1e15) {
                char b[32]; snprintf(b, sizeof b, "%lld", (long long)n_); out += b;
            } else {
                char b[64]; snprintf(b, sizeof b, "%.10g", n_); out += b;
            }
            break;
        }
        case Type::String: escapeTo(out, s_); break;
        case Type::Array: {
            out += '[';
            for (size_t i = 0; i < arr_.size(); ++i) {
                if (i) out += ',';
                pad(level + 1);
                arr_[i].dumpTo(out, indent, level + 1);
            }
            if (!arr_.empty()) pad(level);
            out += ']';
            break;
        }
        case Type::Object: {
            out += '{';
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) out += ',';
                pad(level + 1);
                escapeTo(out, obj_[i].first);
                out += indent > 0 ? ": " : ":";
                obj_[i].second.dumpTo(out, indent, level + 1);
            }
            if (!obj_.empty()) pad(level);
            out += '}';
            break;
        }
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    out.reserve(256);
    dumpTo(out, indent, 0);
    return out;
}

// ------------------------------------------------------------------ parse
namespace {

struct Parser {
    const char* p;
    const char* end;
    std::string err;

    void ws() {
        while (p < end) {
            char c = *p;
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++p;
            else break;
        }
    }

    bool fail(const char* m) { if (err.empty()) err = m; return false; }

    bool str(std::string& out) {
        if (p >= end || *p != '"') return fail("expected string");
        ++p;
        out.clear();
        while (p < end) {
            char c = *p++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p >= end) return fail("bad escape");
                char e = *p++;
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (end - p < 4) return fail("bad \\u");
                        unsigned v = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = *p++;
                            v <<= 4;
                            if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
                            else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
                            else return fail("bad \\u digit");
                        }
                        // encode as UTF-8 (BMP only, surrogates passed through)
                        if (v < 0x80) out += (char)v;
                        else if (v < 0x800) { out += (char)(0xC0 | (v >> 6)); out += (char)(0x80 | (v & 0x3F)); }
                        else { out += (char)(0xE0 | (v >> 12)); out += (char)(0x80 | ((v >> 6) & 0x3F)); out += (char)(0x80 | (v & 0x3F)); }
                        break;
                    }
                    default: return fail("bad escape char");
                }
            } else {
                out += c;
            }
        }
        return fail("unterminated string");
    }

    bool value(Json& out, int depth) {
        if (depth > 64) return fail("nesting too deep");
        ws();
        if (p >= end) return fail("unexpected end");
        char c = *p;
        if (c == '{') {
            ++p;
            out = Json::MakeObject();
            ws();
            if (p < end && *p == '}') { ++p; return true; }
            for (;;) {
                ws();
                std::string key;
                if (!str(key)) return false;
                ws();
                if (p >= end || *p != ':') return fail("expected ':'");
                ++p;
                Json v;
                if (!value(v, depth + 1)) return false;
                out.set(key, v);
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++p;
            out = Json::MakeArray();
            ws();
            if (p < end && *p == ']') { ++p; return true; }
            for (;;) {
                Json v;
                if (!value(v, depth + 1)) return false;
                out.push(v);
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') { std::string s; if (!str(s)) return false; out = Json(s); return true; }
        if (end - p >= 4 && !strncmp(p, "true", 4))  { p += 4; out = Json(true);  return true; }
        if (end - p >= 5 && !strncmp(p, "false", 5)) { p += 5; out = Json(false); return true; }
        if (end - p >= 4 && !strncmp(p, "null", 4))  { p += 4; out = Json();      return true; }
        // number
        const char* start = p;
        if (p < end && (*p == '-' || *p == '+')) ++p;
        bool digits = false;
        while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '-' || *p == '+')) { ++p; digits = true; }
        if (!digits) return fail("unexpected character");
        std::string num(start, p);
        out = Json(strtod(num.c_str(), nullptr));
        return true;
    }
};

} // namespace

bool Json::parse(const std::string& text, Json& out, std::string* err) {
    Parser ps{ text.c_str(), text.c_str() + text.size(), {} };
    Json tmp;
    if (!ps.value(tmp, 0)) { if (err) *err = ps.err; return false; }
    ps.ws();
    if (ps.p != ps.end) { if (err) *err = "trailing characters"; return false; }
    out = tmp;
    return true;
}

} // namespace gtd
