// A small JSON value: enough to read Character.AI and to send objects back unchanged.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

struct Json {
    enum Type { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };
    Type type = NUL;
    bool b = false;
    std::string s;                                    // text of a string, or a number as it was written
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;

    Json() {}
    Json(const char *v) : type(STRING), s(v) {}
    Json(const std::string &v) : type(STRING), s(v) {}
    Json(bool v) : type(BOOL), b(v) {}
    Json(int v) : type(NUMBER), s(std::to_string(v)) {}
    Json(long long v) : type(NUMBER), s(std::to_string(v)) {}
    static Json object() { Json j; j.type = OBJECT; return j; }
    static Json array() { Json j; j.type = ARRAY; return j; }

    static const Json &none() { static const Json n; return n; }
    const Json &operator[](const char *key) const {
        for (auto &p : o) if (p.first == key) return p.second;
        return none();
    }
    const Json &operator[](const std::string &key) const { return (*this)[key.c_str()]; }
    const Json &at(size_t i) const { return i < a.size() ? a[i] : none(); }
    bool is_null() const { return type == NUL; }
    bool is_object() const { return type == OBJECT; }
    bool is_array() const { return type == ARRAY; }
    size_t size() const { return type == ARRAY ? a.size() : o.size(); }
    // "" unless it is a string or a number
    std::string str() const { return type == STRING || type == NUMBER ? s : std::string(); }
    long long num() const { return type == NUMBER || type == STRING ? std::atoll(s.c_str()) : 0; }
    bool truth() const { return type == BOOL && b; }

    Json &set(const std::string &key, const Json &value) {
        type = OBJECT;
        for (auto &p : o) if (p.first == key) { p.second = value; return *this; }
        o.push_back({key, value});
        return *this;
    }
    void erase(const std::string &key) {
        for (size_t i = 0; i < o.size(); i++)
            if (o[i].first == key) { o.erase(o.begin() + i); return; }
    }
    Json &add(const Json &value) { type = ARRAY; a.push_back(value); return *this; }

    static void quote(const std::string &in, std::string &out) {
        out += '"';
        for (unsigned char c : in) {
            if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else if (c < 32) { char u[8]; std::snprintf(u, sizeof u, "\\u%04x", c); out += u; }
            else out += (char)c;
        }
        out += '"';
    }
    void dump(std::string &out) const {
        switch (type) {
        case NUL: out += "null"; break;
        case BOOL: out += b ? "true" : "false"; break;
        case NUMBER: out += s; break;
        case STRING: quote(s, out); break;
        case ARRAY:
            out += '[';
            for (size_t i = 0; i < a.size(); i++) { if (i) out += ','; a[i].dump(out); }
            out += ']';
            break;
        case OBJECT:
            out += '{';
            for (size_t i = 0; i < o.size(); i++) {
                if (i) out += ',';
                quote(o[i].first, out);
                out += ':';
                o[i].second.dump(out);
            }
            out += '}';
            break;
        }
    }
    std::string dump() const { std::string out; dump(out); return out; }

    // NUL when the text is not valid JSON
    static Json parse(const std::string &text) {
        const char *p = text.c_str();
        Json j;
        if (!read(p, j, 0)) return Json();
        space(p);
        return *p ? Json() : j;
    }

private:
    static void space(const char *&p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; }
    static bool hex4(const char *p, unsigned &v) {
        v = 0;
        for (int i = 0; i < 4; i++) {
            char c = p[i];
            if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
            else if ((c | 32) >= 'a' && (c | 32) <= 'f') v = v * 16 + ((c | 32) - 'a' + 10);
            else return false;
        }
        return true;
    }
    static void utf8(unsigned c, std::string &o) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63));
        } else {
            o += (char)(0xF0 | c >> 18); o += (char)(0x80 | (c >> 12 & 63));
            o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63));
        }
    }
    static bool text(const char *&p, std::string &out) {
        if (*p != '"') return false;
        for (p++; *p && *p != '"';) {
            if (*p != '\\') { out += *p++; continue; }
            p++;
            unsigned c, low;
            if (*p == 'u') {
                if (!hex4(p + 1, c)) return false;
                p += 5;
                if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u' && hex4(p + 2, low)) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                    p += 6;
                }
                utf8(c, out);
                continue;
            }
            if (!*p) return false;
            out += *p == 'n' ? '\n' : *p == 't' ? '\t' : *p == 'r' ? '\r' : *p == 'b' ? '\b' : *p == 'f' ? '\f' : *p;
            p++;
        }
        if (*p != '"') return false;
        p++;
        return true;
    }
    static bool read(const char *&p, Json &j, int depth) {
        if (depth > 60) return false;
        space(p);
        if (*p == '"') { j.type = STRING; return text(p, j.s); }
        if (*p == '{' || *p == '[') {
            bool obj = *p == '{';
            char close = obj ? '}' : ']';
            j.type = obj ? OBJECT : ARRAY;
            p++;
            space(p);
            if (*p == close) { p++; return true; }
            for (;;) {
                if (obj) {
                    std::string key;
                    space(p);
                    if (!text(p, key)) return false;
                    space(p);
                    if (*p++ != ':') return false;
                    j.o.push_back({std::move(key), Json()});
                    if (!read(p, j.o.back().second, depth + 1)) return false;
                } else {
                    j.a.push_back(Json());
                    if (!read(p, j.a.back(), depth + 1)) return false;
                }
                space(p);
                if (*p == ',') { p++; continue; }
                if (*p == close) { p++; return true; }
                return false;
            }
        }
        if (!__builtin_strncmp(p, "true", 4)) { j.type = BOOL; j.b = true; p += 4; return true; }
        if (!__builtin_strncmp(p, "false", 5)) { j.type = BOOL; j.b = false; p += 5; return true; }
        if (!__builtin_strncmp(p, "null", 4)) { p += 4; return true; }
        const char *start = p;
        while (*p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E' || (*p >= '0' && *p <= '9')) p++;
        if (p == start) return false;
        j.type = NUMBER;
        j.s.assign(start, p - start);
        return true;
    }
};
