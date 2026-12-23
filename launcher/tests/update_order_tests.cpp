// The update check's version order and release choice: rc13 is newer than rc12 and rc9 (plain text order says rc9 is
// newer), test releases are offered only when asked for, drafts never are.
#include "update_order.h"

#include <cstdio>
#include <string>

namespace
{
    int failures = 0;

    void check(bool ok, const char *what)
    {
        if (!ok)
        {
            std::printf("FAILED: %s\n", what);
            ++failures;
        }
    }

    void newer(const char *remote, const char *local, bool expected)
    {
        const bool got = update_order::newerVersion(remote, local);
        if (got != expected)
        {
            std::printf("FAILED: newerVersion(%s, %s) = %s, expected %s\n", remote, local, got ? "true" : "false",
                        expected ? "true" : "false");
            ++failures;
        }
    }
}

int main()
{
    // Stable releases come after their pre-releases; version numbers count.
    newer("0.1.0", "0.1.0-rc13", true);
    newer("0.1.0-rc13", "0.1.0", false);
    newer("0.1.1-rc1", "0.1.0", true);
    newer("0.1.0", "0.1.0", false);

    // The project numbers its test releases rcN: rc13 > rc12 > rc9 > rc4.
    newer("v0.1.0-rc13", "v0.1.0-rc9", true);
    newer("v0.1.0-rc9", "v0.1.0-rc13", false);
    newer("v0.1.0-rc13", "v0.1.0-rc12", true);
    newer("v0.1.0-rc12", "v0.1.0-rc9", true);
    newer("v0.1.0-rc10", "v0.1.0-rc9", true);
    newer("v0.1.0-rc9", "v0.1.0-rc9", false);
    newer("v0.1.0-rc13", "v0.1.0-rc13", false);

    // Dot-separated pre-release identifiers follow semantic versioning.
    newer("1.0.0-test.10", "1.0.0-test.9", true);
    newer("1.0.0-test.beta", "1.0.0-test.1", true); // numeric identifiers sort before alphanumeric ones
    newer("1.0.0-test.1", "1.0.0-test", true);
    newer("1.0.0-test", "1.0.0-test.1", false);
    newer("1.0.0-test+built.2", "1.0.0-test", false); // build metadata is ignored

    // A development launcher takes anything released; an unparseable remote tag is never newer.
    newer("0.1.0-rc1", "dev", true);
    newer("not-a-version", "0.1.0", false);

    // The releases list as GitHub answers it (newest first; only pre-releases so far).
    const std::string releases = R"([
  {"id": 10, "tag_name": "v0.1.0-rc13", "name": "Test 0.1.0-rc13", "body": "A test release: early, may have bugs.",
   "draft": false, "prerelease": true, "author": {"login": "someone", "id": 1, "full_name": ""}, "assets": []},
  {"id": 9, "tag_name": "v0.1.0-rc12", "draft": false, "prerelease": true},
  {"id": 8, "tag_name": "v0.1.0-rc9", "draft": false, "prerelease": true},
  {"id": 7, "tag_name": "v0.1.0-rc8", "draft": false, "prerelease": true}
])";
    check(update_order::newestRelease(releases, true) == "v0.1.0-rc13", "newest test release is v0.1.0-rc13");
    check(update_order::newestRelease(releases, false).empty(), "no stable release in a pre-release-only list");

    // A stable release beats a newer-versioned pre-release unless test releases were asked for; drafts never count.
    const std::string mixed = R"([
  {"tag_name": "v0.2.0-rc2", "body": "quote \"} brace }", "draft": false, "prerelease": true,
   "author": {"login": "someone"}},
  {"tag_name": "v0.1.1", "draft": false, "prerelease": false},
  {"tag_name": "v0.2.0-rc10", "draft": false, "prerelease": true},
  {"tag_name": "v0.9.0", "draft": true, "prerelease": false}
])";
    check(update_order::newestRelease(mixed, false) == "v0.1.1", "stable release picked without test releases");
    check(update_order::newestRelease(mixed, true) == "v0.2.0-rc10", "newest test release is v0.2.0-rc10");
    check(update_order::newestRelease(R"({"tag_name": "v0.1.1", "draft": false, "prerelease": false})", false) ==
              "v0.1.1",
          "one release object");
    check(update_order::newestRelease("[]", true).empty(), "empty releases list");

    if (failures)
        return 1;
    std::printf("launcher update order tests passed\n");
    return 0;
}
