// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A preset (src/core/Preset.h): text from somebody else. What it may change, what it never changes, and
// what happens to text that is not one.
#include <cstdio>
#include <random>
#include <string>

#include "../../src/core/Preset.h"

using namespace pfn;
using namespace pfn::preset;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static std::string head() { return std::string(kHeader) + "\n"; }
static const Change* changeOf(const Import& r, const char* key) {
    for (const Change& c : r.changes)
        if (c.key == key) return &c;
    return nullptr;
}

int main() {
    Settings a;                      // somebody's settings for a game
    a.fgMultiplier = 3;
    a.fgMode = 1;
    a.fastMotion = 2;
    a.holdStill = false;
    a.lowLatency = true;
    a.hdr = true;
    a.paperNits = 240;
    a.highlights = 0.8f;
    a.sharpen = 0.35f;
    a.saturation = 1.1f;
    a.look.tone = 80;
    // and what is theirs alone
    a.enabled = false;
    a.pacing = 1;
    a.fgTarget = 144;
    a.fpsLimit = 72;
    a.peakNits = 1000;
    a.enhance = true;
    a.menuKey = 0x4D;
    a.perfOverlay = true;
    a.recordQuality = 3;
    a.replay = true;
    a.recordFolder = "D:\\Their Videos";
    a.gamePath = "D:\\Their Games\\game.exe";

    const std::string text = exportText(a, "game.exe");
    // ---- What a preset holds
    check(text.rfind(head(), 0) == 0 && has(text, "; Game: game.exe\n"), "it begins with what it is, and names the game as a note");
    check(has(text, "FrameGeneration=3\n") && has(text, "NativeHDR=1\n") && has(text, "PaperWhite=240\n") && has(text, "Sharpen=0.35\n") && has(text, "EnhanceTone=80\n"), "the game's look and frame generation are in it");
    for (const char* no : {"Their", "D:\\", "GamePath", "RecordFolder", "Enabled", "Pacing", "FrameGenerationTarget", "FPSLimit", "PeakBrightness", "AIPictureEnhancement=", "MenuKey", "PerformanceOverlay", "Record", "InstantReplay", "Compare"})
        check(!has(text, no), std::string("a preset does not hold: ") + no);
    check(text.size() < 2000, "it is short enough to paste anywhere");

    // ---- Taking it
    Settings b;                      // the person who reads it
    b.pacing = 0;
    b.fpsLimit = 0;
    b.menuKey = 0x50;
    b.recordFolder = "E:\\Mine";
    b.gamePath = "C:\\Games\\game.exe";
    b.recordQuality = 0;
    const Import r = read(text, b);
    check(r.ok && r.madeFor == "game.exe", "a preset that was written here is read");
    check(r.next.fgMultiplier == 3 && r.next.fgMode == 1 && r.next.fastMotion == 2 && !r.next.holdStill && r.next.lowLatency && r.next.hdr && r.next.paperNits == 240 && r.next.sharpen == 0.35f && r.next.look.tone == 80, "what it sets is taken");
    check(r.next.enabled && r.next.pacing == 0 && r.next.fgTarget == 0 && r.next.fpsLimit == 0 && r.next.peakNits == 0 && !r.next.enhance && r.next.menuKey == 0x50 && !r.next.perfOverlay && r.next.recordQuality == 0 && !r.next.replay,
          "what is the reader's own stays the reader's: on or off, pacing, target, limit, peak, the enhancement's switch, keys, readout, recording");
    check(r.next.recordFolder == "E:\\Mine" && r.next.gamePath == "C:\\Games\\game.exe", "both folders stay the reader's");
    check(r.changes.size() == 11 && changeOf(r, "FrameGeneration") && changeOf(r, "FrameGeneration")->before == "1" && changeOf(r, "FrameGeneration")->after == "3" && !changeOf(r, "Brightness"), "every change is listed with the value before and after, and nothing that stays");
    check(r.ignored.empty(), "nothing of a preset written here is ignored");
    {
        const Import twice = read(text, r.next);
        check(twice.ok && twice.changes.empty() && settings_file::write(twice.next) == settings_file::write(r.next), "taking it a second time changes nothing");
        const Import same = read(exportText(b, "x"), b);
        check(same.ok && same.changes.empty(), "one's own preset changes nothing");
    }

    // ---- Text from somebody else
    {
        const std::string wild = head() +
            "FrameGeneration=99\nSharpen=-5\nPaperWhite=100000\nEnhanceTone=100000\n"            // out of range
            "GamePath=\\\\elsewhere\\share\\x.exe\nRecordFolder=C:\\Windows\nEnabled=0\nAIPictureEnhancement=1\nPacing=1\nMenuKey=27\nFPSLimit=1\nRecordSplitMb=1\n"   // not a preset's
            "Contrast=high\nBrightness=1e999999\nSaturation=\nGameGamma=1.5\nHighlights=0x10\n"   // not numbers
            "run this\nUnknownThing=1\n" + std::string("LongLine=") + std::string(300, 'x') + "\n";
        const Import w = read(wild, b);
        check(w.ok, "a preset with lines it should not have is still read");
        check(w.next.fgMultiplier == 4 && w.next.sharpen == 0.0f && w.next.paperNits <= 1000 && w.next.look.tone <= 400, "numbers out of range are put in range");
        check(w.next.gamePath == b.gamePath && w.next.recordFolder == b.recordFolder && w.next.enabled && !w.next.enhance && w.next.pacing == 0 && w.next.menuKey == 0x50 && w.next.fpsLimit == 0 && w.next.recordSplitMb == 0,
              "a path, a switch or a key it has no business with changes nothing");
        check(w.next.contrast == b.contrast && w.next.brightness == b.brightness && w.next.saturation == b.saturation && w.next.gamma == b.gamma && w.next.highlights == b.highlights, "what is not a number changes nothing");
        check(w.ignored.size() == 16, "each such line is told (" + std::to_string(w.ignored.size()) + ")");
        bool shortened = true, told = false;
        for (const std::string& line : w.ignored) {
            shortened = shortened && line.size() < 120;
            told = told || has(line, "GamePath=") ;
        }
        check(shortened && told, "what is told is short, and names the line");
        const Import odd = read(head() + "FrameGeneration=03\nHoldStillPixels=2\nUseDepth=true\nLowerDelay=1\nPaperWhite=0250.0\nSharpen=.5\nContrast=1.\nBrightness=1.2.3\nSaturation=--1\nEnhanceTone=1234567890\nEnhanceHue=-0\n", b);
        check(odd.ok && odd.next.fgMultiplier == 3 && odd.next.paperNits == 250 && odd.next.lowLatency && odd.next.look.hue == 0, "a leading zero is still the decimal number, and a plain switch is taken");
        check(odd.next.holdStill == b.holdStill && odd.next.useDepth == b.useDepth && odd.next.sharpen == b.sharpen && odd.next.contrast == b.contrast && odd.next.brightness == b.brightness && odd.next.saturation == b.saturation && odd.next.look.tone == b.look.tone && odd.ignored.size() == 7,
              "a switch that is not 0 or 1, and numbers written any other way, change nothing (" + std::to_string(odd.ignored.size()) + ")");
        const Import dup = read(head() + "FrameGeneration=2\nFrameGeneration=4\n", b);
        check(dup.ok && dup.next.fgMultiplier == 4 && dup.changes.size() == 1, "a name twice: the last one counts, as one change");
    }
    // ---- Text that is not a preset
    check(!read("", b).ok && !read("FrameGeneration=3\n", b).ok && !read("hello\n" + text, b).ok, "without its first line it is not a preset");
    check(!read("PushFPS Native preset 2\nFrameGeneration=3\n", b).ok && has(read("PushFPS Native preset 2\n", b).why, "update"), "a later kind is refused, and the person is told to update");
    check(!read(head() + std::string(kMostBytes, 'a'), b).ok, "too long is refused");
    check(!read(head() + std::string("Sharpen=0.5\n\0x", 15), b).ok && !read(head() + "Sharpen=0.5\x01\n", b).ok && !read(head() + "Sharpen=\xc3\xa9\n", b).ok, "signs a preset does not have are refused");
    {
        std::string many = head();
        for (int k = 0; k < 300; ++k) many += "; x\n";
        check(!read(many, b).ok, "more lines than a preset has are refused");
        const Import bad = read("not one", b);
        check(!bad.ok && bad.changes.empty() && settings_file::write(bad.next) == settings_file::write(b), "a refused text leaves the settings as given");
        check(read("\xef\xbb\xbf" + text, b).ok && read("\r\n\r\n  " + head() + "FrameGeneration=2\r\n", b).ok, "a byte order mark, empty lines and Windows line ends are fine");
    }
    {
        const Import named = read(head() + "; Game: <b>evil</b>\x7e%s%n ../../x " + std::string(200, 'y') + "\n", b);
        check(named.ok && named.madeFor.size() <= 64 && !has(named.madeFor, "<") && !has(named.madeFor, "%") && !has(named.madeFor, "/"), "the game's name in a preset is shown as plain letters, and not much of it");
    }
    // ---- Any text at all: never more than a preset's own settings change
    {
        std::mt19937 rng(20261207);
        const char alphabet[] = "FrameGeneration=Sharpen=Enabled=GamePath=RecordFolder=AIPictureEnhancement=0123456789.-+eE \n\n\n;=\\:C";
        const auto others = [](const Settings& s) {
            std::string t;
            for (const auto& kv : detail::pairs(settings_file::write(s)))
                if (!keyOf(kv.first)) t += kv.first + "=" + kv.second + "\n";
            return t;
        };
        const std::string mine = others(b);
        bool held = true, ranged = true;
        int read_ = 0;
        for (int round = 0; round < 4000 && held; ++round) {
            std::string t = (round % 4) ? head() : std::string();
            const int n = int(rng() % 400);
            for (int k = 0; k < n; ++k) t += alphabet[rng() % (sizeof alphabet - 1)];
            if (round % 7 == 0)
                for (const Key& k : kKeys)
                    if (rng() % 3 == 0) t += std::string("\n") + k.key + "=" + std::to_string(int(rng() % 2000) - 500) + (rng() % 2 ? ".5" : "") + "\n";
            const Import x = read(t, b);
            read_ += x.ok;
            held = held && others(x.next) == mine;
            Settings c = x.next;
            c.clamp();
            ranged = ranged && settings_file::write(c) == settings_file::write(x.next);
            if (!x.ok) held = held && x.changes.empty() && settings_file::write(x.next) == settings_file::write(b);
        }
        check(held, "4000 made-up texts: nothing but a preset's own settings ever changes");
        check(ranged && read_ > 1000, "and every value taken is in its range (" + std::to_string(read_) + " were read as presets)");
    }
    std::printf(failures ? "%d of %d FAILED\n" : "all %d passed\n", failures ? failures : checks, checks);
    return failures ? 1 : 0;
}
