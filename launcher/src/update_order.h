#pragma once
// The update check's version order and release choice: no UI, no network.
//
// Releases are tagged MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH-prerelease. The project numbers its test releases rcN
// (0.1.0-rc9, 0.1.0-rc13), so pre-release identifiers are compared numerically inside their digit runs: rc13 is newer
// than rc9 (plain text order says the opposite).

#include <cctype>
#include <cstdio>
#include <string>

namespace update_order
{
    // "v1.2.3-rc.1" -> {1, 2, 3} and "rc.1"; false when it does not start with three numbers.
    inline bool parseVersion(std::string v, int (&num)[3], std::string &pre)
    {
        if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
            v.erase(0, 1);
        const size_t plus = v.find('+'); // build metadata: ignored
        if (plus != std::string::npos)
            v.resize(plus);
        const size_t dash = v.find('-');
        pre = dash == std::string::npos ? "" : v.substr(dash + 1);
        const std::string core = v.substr(0, dash);
        return std::sscanf(core.c_str(), "%d.%d.%d", &num[0], &num[1], &num[2]) == 3;
    }

    // One pre-release identifier: digit runs count as numbers ("rc13" > "rc9"), a digit sorts before a letter
    // (semantic versioning: 1.0.0-test.1 < 1.0.0-test.beta), other text ASCII-wise.
    inline int comparePrereleaseIdentifier(const std::string &a, const std::string &b)
    {
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size())
        {
            const bool da = std::isdigit(static_cast<unsigned char>(a[i])) != 0;
            const bool db = std::isdigit(static_cast<unsigned char>(b[j])) != 0;
            if (da != db)
                return da ? -1 : 1;
            size_t ie = i, je = j;
            while (ie < a.size() && (std::isdigit(static_cast<unsigned char>(a[ie])) != 0) == da)
                ++ie;
            while (je < b.size() && (std::isdigit(static_cast<unsigned char>(b[je])) != 0) == db)
                ++je;
            if (da)
            {
                size_t az = i, bz = j;
                while (az + 1 < ie && a[az] == '0')
                    ++az;
                while (bz + 1 < je && b[bz] == '0')
                    ++bz;
                if (ie - az != je - bz)
                    return ie - az < je - bz ? -1 : 1;
                const int c = a.compare(az, ie - az, b, bz, je - bz);
                if (c != 0)
                    return c < 0 ? -1 : 1;
            }
            else
            {
                const int c = a.compare(i, ie - i, b, j, je - j);
                if (c != 0)
                    return c < 0 ? -1 : 1;
            }
            i = ie;
            j = je;
        }
        if (i < a.size())
            return 1;
        if (j < b.size())
            return -1;
        return 0;
    }

    // Pre-release precedence by semver: dot-separated identifiers, fewer identifiers older when the rest match
    // ("1.0.0-rc" < "1.0.0-rc.1").
    inline int comparePrerelease(const std::string &a, const std::string &b)
    {
        size_t i = 0, j = 0;
        for (;;)
        {
            const size_t ie = a.find('.', i), je = b.find('.', j);
            const std::string at = a.substr(i, ie == std::string::npos ? std::string::npos : ie - i);
            const std::string bt = b.substr(j, je == std::string::npos ? std::string::npos : je - j);
            const int c = comparePrereleaseIdentifier(at, bt);
            if (c != 0)
                return c;
            if (ie == std::string::npos && je == std::string::npos)
                return 0;
            if (ie == std::string::npos)
                return -1;
            if (je == std::string::npos)
                return 1;
            i = ie + 1;
            j = je + 1;
        }
    }

    // True when `remote` is a newer version than `local` (semantic versioning: 1.0.0-rc < 1.0.0).
    inline bool newerVersion(const std::string &remote, const std::string &local)
    {
        int r[3], l[3];
        std::string rp, lp;
        if (!parseVersion(remote, r, rp))
            return false;
        if (!parseVersion(local, l, lp))
            return true; // a "dev" launcher: anything released is newer
        for (int i = 0; i < 3; ++i)
            if (r[i] != l[i])
                return r[i] > l[i];
        if (rp.empty() != lp.empty())
            return rp.empty();
        return comparePrerelease(rp, lp) > 0;
    }

    // The value of "key": "..." in a JSON text (the first one; GitHub's release object has tag_name at the top level).
    inline std::string jsonString(const std::string &json, const char *key)
    {
        const std::string needle = std::string("\"") + key + "\"";
        size_t at = json.find(needle);
        if (at == std::string::npos)
            return {};
        at = json.find(':', at + needle.size());
        if (at == std::string::npos)
            return {};
        at = json.find_first_not_of(" \t\r\n", at + 1);
        if (at == std::string::npos || json[at] != '"')
            return {};
        const size_t end = json.find('"', at + 1);
        return end == std::string::npos ? std::string() : json.substr(at + 1, end - at - 1);
    }

    // True when "key": true in a JSON text (the first one).
    inline bool jsonTrue(const std::string &json, const char *key)
    {
        const std::string needle = std::string("\"") + key + "\"";
        size_t at = json.find(needle);
        if (at == std::string::npos || (at = json.find(':', at + needle.size())) == std::string::npos)
            return false;
        at = json.find_first_not_of(" \t\r\n", at + 1);
        return at != std::string::npos && json.compare(at, 4, "true") == 0;
    }

    // The newest release's tag in a list of releases (or one release object): never a draft, a pre-release (a test
    // release) only when `withTests`.
    inline std::string newestRelease(const std::string &json, bool withTests)
    {
        std::string best;
        int depth = 0;
        bool inString = false;
        size_t start = 0;
        for (size_t i = 0; i < json.size(); ++i)
        {
            const char c = json[i];
            if (inString)
            {
                if (c == '\\')
                    ++i;
                else if (c == '"')
                    inString = false;
            }
            else if (c == '"')
                inString = true;
            else if (c == '{' && ++depth == 1)
                start = i;
            else if (c == '}' && --depth == 0)
            {
                const std::string release = json.substr(start, i - start + 1);
                const std::string tag = jsonString(release, "tag_name");
                if (!tag.empty() && !jsonTrue(release, "draft") && (withTests || !jsonTrue(release, "prerelease")) &&
                    (best.empty() || newerVersion(tag, best)))
                    best = tag;
            }
        }
        return best;
    }
}
