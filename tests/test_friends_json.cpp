#include "test_framework.hpp"
#include "okay/Platform/Friends.hpp"

#include <string>
#include <vector>

// Friends.hpp reads and writes profile rows (username, bio, status, ...) as
// JSON. The bio is a multi-line text box in the launcher, and any field may hold
// quotes or braces.
int main() {
    RUN_SUITE("friends_json");
    using F = okay::Friends;

    // Writing: a newline (Enter in the bio box) must be escaped, or PostgREST
    // rejects the PATCH and the profile never saves.
    CHECK(F::JStr("line one\nline two") == "\"line one\\nline two\"");
    CHECK(F::JStr("tab\there\r") == "\"tab\\there\\r\"");
    CHECK(F::JStr("say \"hi\" \\o/") == "\"say \\\"hi\\\" \\\\o/\"");
    CHECK(F::JStr(std::string("bell\x07", 5)) == "\"bell\\u0007\"");
    CHECK(F::JStr("caf\xC3\xA9") == "\"caf\xC3\xA9\"");   // UTF-8 passes through

    // Reading: escapes are decoded, an escaped quote doesn't end the string.
    const std::string row =
        "[{\"username\":\"bob\",\"bio\":\"He said \\\"hi\\\"\\nSecond line\",\"status\":\"\\ud83c\\udfae on\","
        "\"accent\":3,\"location\":null}]";
    auto objs = F::SplitObjects(row);
    CHECK(objs.size() == 1);
    if (!objs.empty()) {
        CHECK(F::Field(objs[0], "username") == "bob");
        CHECK(F::Field(objs[0], "bio") == "He said \"hi\"\nSecond line");
        CHECK(F::Field(objs[0], "status") == "\xF0\x9F\x8E\xAE on");
        CHECK(F::Field(objs[0], "accent") == "3");
        CHECK(F::Field(objs[0], "location").empty());
    }

    // A brace inside a bio used to unbalance SplitObjects: the profile came back
    // empty and that friend vanished from the friends list.
    const std::string braces =
        "[{\"username\":\"ann\",\"bio\":\"I code { all day\",\"status\":\"x\"},"
        "{\"username\":\"cy\",\"bio\":\"smile :-}\",\"status\":\"y\"}]";
    objs = F::SplitObjects(braces);
    CHECK(objs.size() == 2);
    if (objs.size() == 2) {
        CHECK(F::Field(objs[0], "username") == "ann" && F::Field(objs[0], "status") == "x");
        CHECK(F::Field(objs[1], "username") == "cy" && F::Field(objs[1], "bio") == "smile :-}");
    }

    // What JStr writes, Field reads back.
    const std::string bio = "Two\nlines with \"quotes\", a \\ and {braces}";
    objs = F::SplitObjects("[{\"bio\":" + F::JStr(bio) + "}]");
    CHECK(objs.size() == 1 && F::Field(objs[0], "bio") == bio);

    // Server times: counted by hand (detail::ParseIsoUtc), so every platform reads the same number. A fraction and a zone are
    // read as UTC; anything that is not "YYYY-MM-DDTHH:MM:SS" (short fields, signs, out-of-range parts, before 1970) is 0,
    // where sscanf and timegm / _mkgmtime used to differ by platform.
    CHECK(F::ParseIso("2023-11-14T22:13:20") == 1700000000L);
    CHECK(F::ParseIso("2023-11-14T22:13:20.123456+00:00") == 1700000000L);
    CHECK(F::ParseIso("2023-11-14 22:13:20Z") == 1700000000L);
    CHECK(F::ParseIso("2024-02-29T00:00:00") == 1709164800L);
    CHECK(F::ParseIso("2023-1-14T22:13:20xx") == 0 && F::ParseIso("2023-13-01T00:00:00") == 0);
    CHECK(F::ParseIso("1969-12-31T23:59:59") == 0 && F::ParseIso("+023-11-14T22:13:20") == 0 && F::ParseIso("") == 0);

    TEST_MAIN_RESULT();
}
