// Versions and GitHub's answers (src/monado/update). Never uses the network. The self-test at the end of
// update_checker.cpp (target monado_update_test) also covers what is private there.

#include "monado/update/update_checker.hpp"
#include "test_support.hpp"

#include <monado_version.h>

#include <string>

using namespace monado::update;

namespace {

const std::string PAGE = "https://github.com/Aelbannan/ReplicaMonado/releases/tag/v0.2.0";

int sign(int value) { return (value > 0) - (value < 0); }

void testParsing() {
    const auto version = parseVersion("v1.22.333-rc.1+build.5");
    if (CHECK(version.has_value())) {
        CHECK(version->major == 1);
        CHECK(version->minor == 22);
        CHECK(version->patch == 333);
        CHECK(version->prerelease == "rc.1");
    }
    const auto final = parseVersion("0.1.0");
    CHECK(final && final->prerelease.empty());
    CHECK(parseVersion(MONADO_VERSION_STRING).has_value());

    for (const char* bad : {"", "v", "1", "1.2", "1.2.3.4", "1..3", "1.2.", "a.b.c", "vv1.2.3", "1.2.3-", "1.2.3+",
                            "1.2.3-a..b", "1.2.3-rc 1", "-1.2.3", " 1.2.3", "1.2.3\n", "4294967296.0.0", "latest",
                            "nightly", "1.2.x"}) {
        CHECK_NOTE(!parseVersion(bad), bad);
    }
}

void testOrder() {
    // Each comes before the next
    const char* const ordered[] = {"0.1.0-alpha", "0.1.0", "0.1.1", "v0.2.0", "0.10.0", "1.0.0-2", "1.0.0-10",
                                   "1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta.2",
                                   "1.0.0-beta.11", "v1.0.0-rc1", "1.0.0", "1.0.1-rc1", "2.0.0"};
    const int count = static_cast<int>(std::size(ordered));
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < count; j++) {
            const auto a = parseVersion(ordered[i]);
            const auto b = parseVersion(ordered[j]);
            CHECK_NOTE(a && b && sign(compareVersions(*a, *b)) == sign(i - j),
                       std::string(ordered[i]) + " <=> " + ordered[j]);
        }
    }
    CHECK(compareVersions(*parseVersion("0.1.0"), *parseVersion("0.2.0")) < 0);
    CHECK(compareVersions(*parseVersion("v1.2.3+a"), *parseVersion("1.2.3+b")) == 0);
}

void testReleases() {
    const std::string members = R"("tag_name":"v0.2.0","html_url":")" + PAGE + '"';
    const std::string complete =
        R"({"author":{"tag_name":"v9.9.9"},)" + members + R"(,"body":"\"\u00e9\ud83d\ude00","n":[1,-2.5e3,null,{}]})";
    const auto release = parseRelease(complete);
    if (CHECK(release.has_value())) {
        CHECK(release->tag == "v0.2.0"); // not that of the inner object
        CHECK(release->url == PAGE);
    }
    for (size_t size = 0; size < complete.size(); size++) {
        CHECK_NOTE(!parseRelease(complete.substr(0, size)), "cut off at " + std::to_string(size));
    }

    const std::string malformed[] = {
        "null", "[]", "{}", "<html></html>", "[{" + members + "}]", "{" + members + "} x", "{" + members + ",}",
        "{" + members + ",\"a\":}", "{" + members + ",\"a\":01}", "{" + members + ",\"a\":tru}",
        "{" + members + ",\"a\":\"\\x\"}", "{" + members + ",\"a\":\"\\ud800\"}",
        "{" + members + ",\"a\":" + std::string(100000, '[') + "}", // must not use up the stack
        R"({"message":"Not Found","status":"404"})", R"({"tag_name":"v0.2.0"})",
        R"({"tag_name":"nightly","html_url":")" + PAGE + "\"}",
        R"({"tag_name":5,"html_url":")" + PAGE + "\"}"};
    for (const std::string& json : malformed) {
        CHECK_NOTE(!parseRelease(json), json.substr(0, 160));
    }
    // The browser opens the page, so it has to be one of this project
    for (const char* url : {"", "file:///etc/passwd", "http://github.com/Aelbannan/ReplicaMonado/releases/tag/v0.2.0",
                            "https://github.com.example.com/", "https://github.com/other/releases/tag/v1"}) {
        CHECK_NOTE(!parseRelease(R"({"tag_name":"v0.2.0","html_url":")" + std::string(url) + "\"}"), url);
    }
}

} // namespace

int main() {
    testParsing();
    testOrder();
    testReleases();
    CHECK(getStatus().state == State::Idle); // nothing above has asked GitHub
    return test::finish("test_update_semver");
}
