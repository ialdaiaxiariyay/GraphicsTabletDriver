// Minimal ordered JSON DOM (parse + serialize) - no external dependencies.
#pragma once

#include <string>
#include <vector>
#include <utility>

namespace gtd {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() : t_(Type::Null), b_(false), n_(0) {}
    Json(bool v) : t_(Type::Bool), b_(v), n_(0) {}
    Json(int v) : t_(Type::Number), b_(false), n_((double)v) {}
    Json(unsigned v) : t_(Type::Number), b_(false), n_((double)v) {}
    Json(long long v) : t_(Type::Number), b_(false), n_((double)v) {}
    Json(double v) : t_(Type::Number), b_(false), n_(v) {}
    Json(const char* v) : t_(Type::String), b_(false), n_(0), s_(v ? v : "") {}
    Json(const std::string& v) : t_(Type::String), b_(false), n_(0), s_(v) {}

    static Json MakeArray();
    static Json MakeObject();

    Type type() const { return t_; }
    bool isNull()   const { return t_ == Type::Null; }
    bool isBool()   const { return t_ == Type::Bool; }
    bool isNumber() const { return t_ == Type::Number; }
    bool isString() const { return t_ == Type::String; }
    bool isArray()  const { return t_ == Type::Array; }
    bool isObject() const { return t_ == Type::Object; }

    // object access ------------------------------------------------------
    bool has(const std::string& key) const;
    const Json* find(const std::string& key) const;
    Json& set(const std::string& key, const Json& value);
    const std::vector<std::pair<std::string, Json>>& items() const { return obj_; }

    // array access -------------------------------------------------------
    Json& push(const Json& value);
    const Json& at(size_t i) const;

    size_t size() const;

    // typed getters with defaults ----------------------------------------
    std::string asString(const std::string& def = "") const;
    double      asNumber(double def = 0.0) const;
    int         asInt(int def = 0) const;
    bool        asBool(bool def = false) const;

    std::string dump(int indent = 2) const;

    static bool parse(const std::string& text, Json& out, std::string* err = nullptr);

private:
    void dumpTo(std::string& out, int indent, int level) const;

    Type t_;
    bool b_;
    double n_;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

} // namespace gtd
