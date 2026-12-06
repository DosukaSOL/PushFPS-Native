// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The app's update rules (src/core/UpdateRules.h): what it takes from GitHub and what it refuses.
#include <cstdio>
#include <string>

#include "../../src/core/UpdateRules.h"

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

static std::string asset(const std::string& name, const std::string& url) {
    return "{\"url\":\"https://api.github.com/x\",\"id\":1,\"name\":\"" + name + "\",\"label\":null,\"uploader\":{\"login\":\"DosukaSOL\",\"site_admin\":false},"
           "\"size\":123,\"digest\":\"sha256:ab\",\"browser_download_url\":\"" + url + "\"}";
}
static std::string release(const std::string& tag, bool draft, bool pre, const std::string& assets) {
    return "{\"url\":\"https://api.github.com/repos/DosukaSOL/PushFPS-Native/releases/1\",\"tag_name\":\"" + tag + "\",\"name\":\"PushFPS Native \\u00e9 \\\"quoted\\\"\","
           "\"draft\":" + (draft ? "true" : "false") + ",\"prerelease\":" + (pre ? "true" : "false") + ",\"author\":{\"login\":\"x\",\"id\":5},"
           "\"body\":\"line\\nline\",\"assets\":[" + assets + "],\"reactions\":{\"+1\":0}}";
}
static std::string good(const std::string& tag) {
    const std::string base = "https://github.com/DosukaSOL/PushFPS-Native/releases/download/" + tag + "/";
    return asset("PushFPS-Native-1.2.0-win64.zip", base + "PushFPS-Native-1.2.0-win64.zip") + "," + asset("SHA256SUMS.txt", base + "SHA256SUMS.txt") + "," +
           asset("SHA256SUMS.txt.sig", base + "SHA256SUMS.txt.sig") + "," + asset("PushFPS-Native.exe", base + "PushFPS-Native.exe") + "," +
           asset("pushfps-native-dxgi.dll", base + "pushfps-native-dxgi.dll") + "," + asset("pushfps-native-x86.dll", base + "pushfps-native-x86.dll");
}

int main() {
    using namespace pfn::update;
    check(parseVersion("v1.2.3").ok && parseVersion("1.10.0").minor == 10, "versions read");
    check(!parseVersion("1.2").ok && !parseVersion("1.2.3-beta").ok && !parseVersion("v1.2.3.4").ok && !parseVersion("1..3").ok && !parseVersion("").ok &&
              !parseVersion("123456.0.0").ok,
          "anything but a plain version is refused");
    check(newer(parseVersion("1.10.0"), parseVersion("1.9.9")) && !newer(parseVersion("1.1.0"), parseVersion("1.1.0")) && !newer(parseVersion("1.0.9"), parseVersion("1.1.0")),
          "newer compares by number, not text");
    const std::string h = std::string(64, 'a');
    check(sumFor(h + "  PushFPS Native.exe\r\n" + std::string(64, 'B') + " *x.dll\n", "PushFPS Native.exe") == h && sumFor(std::string(64, 'B') + " *x.dll\n", "x.dll") == std::string(64, 'b'),
          "checksum lines read, either form");
    check(!sumFor(h + "  a\n" + h + "  a\n", "a") && !sumFor(h + "  ab\n", "a") && !sumFor("zz" + h.substr(2) + "  a\n", "a"), "a file listed twice, a longer name, or a bad sum is refused");

    Release r;
    check(parseRelease(release("v1.2.0", false, false, good("v1.2.0")), r) && r.tag == "v1.2.0" && !r.draft && !r.prerelease && r.assets.size() == 6,
          "GitHub's release answer read (nested objects, escapes, unicode)");
    const Plan p = plan(r, parseVersion("1.1.0"));
    check(p.ok && p.files.size() == 3 && p.files[0].url == "https://github.com/DosukaSOL/PushFPS-Native/releases/download/v1.2.0/PushFPS-Native.exe" && installedName(p.files[0].name) == "PushFPS Native.exe", "a newer, complete, signed release is taken");
    check(!plan(r, parseVersion("1.2.0")).ok && plan(r, parseVersion("1.2.0")).why == "up to date", "the same version is not taken again");
    Release pre;
    parseRelease(release("v1.2.0", false, true, good("v1.2.0")), pre);
    check(!plan(pre, parseVersion("1.1.0")).ok, "a pre-release is refused");
    Release other;
    std::string assets = good("v1.2.0");
    const std::string evil = assets;
    size_t at = assets.find("https://github.com/DosukaSOL/PushFPS-Native/releases/download/v1.2.0/pushfps-native-dxgi.dll");
    assets.replace(at, std::string("https://github.com/DosukaSOL/PushFPS-Native").size(), "https://github.com/someone/PushFPS-Native");
    parseRelease(release("v1.2.0", false, false, assets), other);
    check(!plan(other, parseVersion("1.1.0")).ok, "a file from another repository is refused");
    std::string http = evil;
    http.replace(http.find("https://github.com/DosukaSOL/PushFPS-Native/releases/download/v1.2.0/SHA256SUMS.txt\""), 5, "http");
    parseRelease(release("v1.2.0", false, false, http), other);
    check(!plan(other, parseVersion("1.1.0")).ok, "a plain http address is refused");
    std::string oldTag = evil;
    const std::string from = "download/v1.2.0/pushfps-native-x86.dll";
    oldTag.replace(oldTag.find(from), from.size(), "download/v1.0.0/pushfps-native-x86.dll");
    parseRelease(release("v1.2.0", false, false, oldTag), other);
    check(!plan(other, parseVersion("1.1.0")).ok, "a file of another release is refused");
    std::string unsigned_ = evil;
    unsigned_.replace(unsigned_.find("\"name\":\"SHA256SUMS.txt.sig\""), 26, "\"name\":\"SHA256SUMS.txt.asc\"");
    parseRelease(release("v1.2.0", false, false, unsigned_), other);
    check(!plan(other, parseVersion("1.1.0")).ok && plan(other, parseVersion("1.1.0")).why == "the release is not signed", "an unsigned release is refused");
    parseRelease(release("v1.2.0", false, false, good("v1.2.0") + "," + asset("PushFPS-Native.exe", "https://github.com/DosukaSOL/PushFPS-Native/releases/download/v1.2.0/PushFPS-Native.exe")), other);
    check(!plan(other, parseVersion("1.1.0")).ok, "two files of the same name are refused");

    const std::string sums = h + "  PushFPS-Native-1.2.0-win64.zip\n" + h + "  PushFPS-Native.exe\n" + h + "  pushfps-native-dxgi.dll\n" + h + "  pushfps-native-x86.dll\n";
    check(checkSums(sums, parseVersion("1.2.0")).empty(), "the signed list of this release is accepted");
    check(!checkSums(sums, parseVersion("1.3.0")).empty(), "an older signed list under a newer tag is refused (no downgrade)");
    check(!checkSums(h + "  PushFPS-Native-1.2.0-win64.zip\n", parseVersion("1.2.0")).empty(), "a list without every file is refused");

    Release junk;
    check(!parseRelease("{\"tag_name\":\"v1.2.0\",\"draft\":false", junk) && !parseRelease(std::string(40, '[') + std::string(40, ']'), junk) &&
              !parseRelease("{\"tag_name\":\"v1.2.0\",\"draft\":false,\"prerelease\":false,\"x\":" + std::string(40, '[') + std::string(40, ']') + "}", junk) &&
              !parseRelease("{\"tag_name\":\"v1.2.0\",\"assets\":[]}", junk) && !parseRelease("", junk),
          "cut-off, deeply nested or incomplete answers are refused");
    Release odd;
    parseRelease(release("v1.2.0/../../x", false, false, good("v1.2.0")), odd);
    check(!plan(odd, parseVersion("1.1.0")).ok, "a tag that is not a plain version is refused");
    check(assetUrl("v1.2.0", "a b.exe").empty() && assetUrl("v1.2.0", "../x").empty() && assetUrl("v1.2.0", "x?y").empty(), "asset names are plain");
    check(allowedRedirectHost("objects.githubusercontent.com") && allowedRedirectHost("GitHub.com") && !allowedRedirectHost("github.com.evil.example") &&
              !allowedRedirectHost("evilgithub.com"),
          "downloads follow only GitHub's own hosts");
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
