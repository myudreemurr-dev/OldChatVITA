#include <cassert>
#include <cstdio>
#include "json.hpp"
int main() {
    Json j = Json::parse("{\"a\":{\"x\":\"}\\\"]\"},\"turns\":[{\"t\":\"h\\u00e9\\ud83d\\ude00\\n\",\"f\":true},{\"t\":\"two\"}],"
                         "\"id\":123456789012345678,\"z\":null,\"e\":[],\"o\":{}}");
    assert(j.is_object());
    assert(j["turns"].at(0)["t"].str() == "h\xc3\xa9\xf0\x9f\x98\x80\n" && j["turns"].at(0)["f"].truth());
    assert(j["turns"].at(1)["t"].str() == "two" && j["turns"].at(5).is_null() && j["nope"]["deep"].is_null());
    assert(j["a"]["x"].str() == "}\"]" && j["id"].str() == "123456789012345678");
    std::string out = j.dump();
    assert(Json::parse(out).dump() == out);
    assert(Json::parse("{\"a\":1").is_null() && Json::parse("junk").is_null() && Json::parse("{\"a\":1}x").is_null());
    Json m = Json::object();
    m.set("a", 1).set("b", "x\ny\x01").set("a", true);
    assert(m.dump() == "{\"a\":true,\"b\":\"x\\ny\\u0001\"}");
    m.erase("a");
    assert(m.size() == 1);
    puts("JSON OK");
}
