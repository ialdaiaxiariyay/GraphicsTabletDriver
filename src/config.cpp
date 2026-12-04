#include "config.h"

namespace gtd {

// ------------------------------------------------------------------ JSON
Json Config::toJson() const {
    Json root = Json::MakeObject();

    Json w = Json::MakeObject();
    w.set("enabled", web.enabled);
    w.set("port", web.port);
    w.set("bind", web.bind);
    root.set("web", w);

    Json d = Json::MakeObject();
    d.set("mode", device.mode);
    d.set("vid", (unsigned)device.vid);
    d.set("pid", (unsigned)device.pid);
    d.set("pathContains", device.pathContains);
    d.set("reconnectMs", device.reconnectMs);
    root.set("device", d);

    Json m = Json::MakeObject();
    m.set("monitor", mapping.monitor);
    m.set("left", mapping.left);
    m.set("top", mapping.top);
    m.set("right", mapping.right);
    m.set("bottom", mapping.bottom);
    m.set("flipX", mapping.flipX);
    m.set("flipY", mapping.flipY);
    m.set("leftHanded", mapping.leftHanded);
    root.set("mapping", m);

    Json p = Json::MakeObject();
    p.set("pressureAuto", pen.pressureAuto);
    p.set("pressureMin", pen.pressureMin);
    p.set("pressureMax", pen.pressureMax);
    p.set("curve", pen.curve);
    p.set("smooth", pen.smooth);
    p.set("mode", pen.mode);
    p.set("inject", pen.inject);
    root.set("pen", p);

    Json wl = Json::MakeObject();
    wl.set("source", wheel.source);
    wl.set("mode", wheel.mode);
    wl.set("step", wheel.step);
    wl.set("invert", wheel.invert);
    root.set("wheel", wl);

    Json arr = Json::MakeArray();
    for (auto& b : buttons) {
        Json o = Json::MakeObject();
        o.set("index", b.index);
        o.set("action", b.action);
        arr.push(o);
    }
    root.set("buttons", arr);

    root.set("verbose", verbose);
    return root;
}

static void ReadDouble(const Json* o, const char* key, double& dst) {
    if (o && o->has(key)) dst = o->find(key)->asNumber(dst);
}
static void ReadInt(const Json* o, const char* key, int& dst) {
    if (o && o->has(key)) dst = o->find(key)->asInt(dst);
}
static void ReadBool(const Json* o, const char* key, bool& dst) {
    if (o && o->has(key)) dst = o->find(key)->asBool(dst);
}
static void ReadStr(const Json* o, const char* key, std::string& dst) {
    if (o && o->has(key)) dst = o->find(key)->asString(dst);
}

bool Config::fromJson(const Json& j, std::string* err) {
    if (!j.isObject()) { if (err) *err = "config root must be an object"; return false; }

    if (auto* w = j.find("web"); w && w->isObject()) {
        ReadBool(w, "enabled", web.enabled);
        ReadInt(w, "port", web.port);
        ReadStr(w, "bind", web.bind);
    }
    if (auto* d = j.find("device"); d && d->isObject()) {
        ReadStr(d, "mode", device.mode);
        if (d->has("vid")) device.vid = (unsigned)d->find("vid")->asInt(0);
        if (d->has("pid")) device.pid = (unsigned)d->find("pid")->asInt(0);
        ReadStr(d, "pathContains", device.pathContains);
        ReadInt(d, "reconnectMs", device.reconnectMs);
    }
    if (auto* m = j.find("mapping"); m && m->isObject()) {
        ReadStr(m, "monitor", mapping.monitor);
        ReadDouble(m, "left", mapping.left);
        ReadDouble(m, "top", mapping.top);
        ReadDouble(m, "right", mapping.right);
        ReadDouble(m, "bottom", mapping.bottom);
        ReadBool(m, "flipX", mapping.flipX);
        ReadBool(m, "flipY", mapping.flipY);
        ReadBool(m, "leftHanded", mapping.leftHanded);
    }
    if (auto* p = j.find("pen"); p && p->isObject()) {
        ReadBool(p, "pressureAuto", pen.pressureAuto);
        ReadInt(p, "pressureMin", pen.pressureMin);
        ReadInt(p, "pressureMax", pen.pressureMax);
        ReadDouble(p, "curve", pen.curve);
        ReadDouble(p, "smooth", pen.smooth);
        ReadStr(p, "mode", pen.mode);
        ReadStr(p, "inject", pen.inject);
    }
    if (auto* w = j.find("wheel"); w && w->isObject()) {
        ReadStr(w, "source", wheel.source);
        ReadStr(w, "mode", wheel.mode);
        ReadInt(w, "step", wheel.step);
        ReadBool(w, "invert", wheel.invert);
    }
    if (auto* b = j.find("buttons"); b && b->isArray()) {
        buttons.clear();
        for (size_t i = 0; i < b->size(); ++i) {
            const Json& o = b->at(i);
            if (!o.isObject()) continue;
            ButtonBinding bb;
            bb.index = o.has("index") ? o.find("index")->asInt(0) : (int)i + 1;
            bb.action = o.has("action") ? o.find("action")->asString("none") : "none";
            buttons.push_back(bb);
        }
    }
    ReadBool(&j, "verbose", verbose);

    // ---- validation / clamping
    if (web.port < 1 || web.port > 65535) web.port = GTD_DEFAULT_PORT;
    if (web.bind.empty()) web.bind = "127.0.0.1";
    if (device.reconnectMs < 100) device.reconnectMs = 100;
    if (pen.pressureMax <= pen.pressureMin) { pen.pressureMin = 0; pen.pressureMax = 4095; }
    if (pen.curve < 0.05) pen.curve = 0.05;
    if (pen.curve > 20.0) pen.curve = 20.0;
    if (pen.smooth < 0.0) pen.smooth = 0.0;
    if (pen.smooth > 0.98) pen.smooth = 0.98;
    if (mapping.right <= mapping.left) { mapping.left = 0.0; mapping.right = 1.0; }
    if (mapping.bottom <= mapping.top) { mapping.top = 0.0; mapping.bottom = 1.0; }
    if (wheel.step < 1) wheel.step = 1;
    if (wheel.step > 50) wheel.step = 50;
    if (device.mode != "auto" && device.mode != "vidpid" && device.mode != "path") device.mode = "auto";
    if (pen.mode != "relative") pen.mode = "absolute";
    if (pen.inject != "mouse" && pen.inject != "both") pen.inject = "pen";
    return true;
}

// ------------------------------------------------------------------ manager
ConfigManager& ConfigManager::Inst() {
    static ConfigManager inst;
    return inst;
}

void ConfigManager::SetPath(const std::wstring& p) {
    std::lock_guard<std::mutex> lock(mu_);
    path_ = p;
}

std::wstring ConfigManager::Path() const {
    std::lock_guard<std::mutex> lock(mu_);
    return path_.empty() ? DefaultConfigPath() : path_;
}

bool ConfigManager::Load(std::string* err) {
    std::wstring path;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (path_.empty()) path_ = DefaultConfigPath();
        path = path_;
    }

    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) {
        // first run: keep defaults and write them out
        std::string werr;
        Save(werr.empty() ? nullptr : &werr);
        if (err) *err = "config file not found, defaults created";
        return false;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string text((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0) { size_t rd = fread(text.data(), 1, (size_t)n, f); text.resize(rd); }
    fclose(f);

    Json j;
    std::string perr;
    if (!Json::parse(text, j, &perr)) {
        if (err) *err = "config parse error: " + perr;
        return false;
    }
    Config c;
    std::string verr;
    if (!c.fromJson(j, &verr)) {
        if (err) *err = verr;
        return false;
    }
    Set(c);
    return true;
}

bool ConfigManager::Save(std::string* err) {
    std::wstring path;
    Config snapshot;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (path_.empty()) path_ = DefaultConfigPath();
        path = path_;
        snapshot = cfg_;
    }

    std::string text = snapshot.toJson().dump(2);
    text += "\n";

    std::wstring tmp = path + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) {
        if (err) *err = "cannot write " + WstrToUtf8(path);
        return false;
    }
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        if (err) *err = "cannot replace " + WstrToUtf8(path);
        return false;
    }
    return true;
}

Config ConfigManager::Get() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_;
}

void ConfigManager::Set(const Config& c) {
    std::lock_guard<std::mutex> lock(mu_);
    cfg_ = c;
}

void ConfigManager::Mutate(const std::function<void(Config&)>& fn, bool persist) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        fn(cfg_);
    }
    if (persist) {
        std::string err;
        if (!Save(&err) && !err.empty()) LOGW("config save failed: %s", err.c_str());
    }
}

} // namespace gtd
