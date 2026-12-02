#pragma once
#include "core/text.h"
#include <string_view>
#include "core/vector.h"

namespace px {
struct Json {
    enum Kind { Null, True, False, Number, String, Array, Object };
    Kind kind = Null;
    Text name, text;
    double scalar = 0;
    Vector<Json> children;
    bool taken = false;
    explicit Json(Kind k = Null) : kind(k) {}
    Json(Json&&) = default;
    Json& operator=(Json&&) = default;
    const Json* find(std::string_view key) const;
    // Claim a member during schema decoding. Unclaimed members remain serializable.
    Json* take(std::string_view key, Text& error);
    bool require(Kind type, Text& error) const;
};
Json parseJson(std::string_view text, Text& error);
Text writeJson(const Json& json, Text& error);
void appendJsonString(Text& out, std::string_view text, Text& error);
}
