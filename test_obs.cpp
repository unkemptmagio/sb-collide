// check (run in this folder, it reads dllmain.cpp): cl /EHsc /std:c++20 test_obs.cpp && test_obs.exe   (observability pieces: log file, config parser, waiter, fault sites, SEH, SHA-256)
#include "obs.hpp"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static std::string slurp(const std::wstring& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
static bool has(const obs::CfgReport& r, const wchar_t* needle) { for (auto& l : r.lines) if (l.find(needle) != std::wstring::npos) return true; return false; }

int main()
{
    std::wstring dir = (std::filesystem::temp_directory_path() / L"sbcollide_test_obs").wstring();
    std::filesystem::remove_all(dir); std::filesystem::create_directories(dir);

    {   // ---- FileLog: header, lines, rotation, unwritable location
        std::wstring p = dir + L"\\SBCollide.log"; obs::FileLog L;
        CHECK(L.open(p, 400, L"=== SBCollide 0.46 start | Windows | args none"));
        std::string s = slurp(p); CHECK(s.find("=== SBCollide 0.46 start") != std::string::npos);
        CHECK(s.find("20") == 0);                                     // timestamp first
        for (int i = 0; i < 20; ++i) L.line(L"[SBCollide] line number " + std::to_wstring(i) + L" with some padding text");
        CHECK(std::filesystem::exists(p + L".1"));                    // rotated once the cap was exceeded
        CHECK(std::filesystem::file_size(p) <= 400 + 120);            // never grows far past the cap
        CHECK(L.rotations() >= 1 && L.ok());
        CHECK(slurp(p).find("line number 19") != std::string::npos);  // newest line is in the live file
        obs::FileLog big; std::wstring p2 = dir + L"\\old.log"; { std::ofstream o(p2, std::ios::binary); o << std::string(5000, 'x'); }
        CHECK(big.open(p2, 1000, L"hdr"));                            // an oversized log from a previous run is rotated at open
        CHECK(std::filesystem::exists(p2 + L".1") && std::filesystem::file_size(p2) < 200);
        obs::FileLog bad;                                             // unwritable: no throw, ok() false, drops are counted
        CHECK(!bad.open(dir + L"\\no_such_dir\\x\\SBCollide.log", 1000, L"hdr"));
        bad.line(L"must not crash"); bad.line(L"nor this"); CHECK(!bad.ok() && bad.dropped() == 2);
        obs::FileLog unopened; unopened.line(L"never opened"); CHECK(!unopened.ok());
        obs::FileLog u; CHECK(u.open(dir + L"\\utf8.log", 1000, L"h")); u.line(L"C:\\Users\\J\u00fcrgen\\mods \u2603"); CHECK(slurp(dir + L"\\utf8.log").find("J\xC3\xBCrgen") != std::string::npos);
    }

    {   // ---- parseConfig
        std::map<std::wstring, float> got; auto set = [&](const std::wstring& k, float v) { if (k == L"strength" || k == L"enabled" || k == L"max_hip" || k == L"log") { got[k] = v; return true; } return false; };
        auto r = obs::parseConfig(L"# c\r\nenabled = 1\r\n strength=2.5 # trailing comment\r\nSTRENGTH = 3\r\nmax_hip = nan\r\nlog = inf\r\nbogus = 1\r\nmax_hip\r\n", set);
        CHECK(got[L"strength"] == 3.0f && got[L"enabled"] == 1.0f);   // case-insensitive, CRLF, last duplicate wins
        CHECK(!got.count(L"max_hip") && !got.count(L"log"));          // nan / inf rejected: default kept
        CHECK(r.rejected == 3 && r.unknown == 1);                     // nan, inf, "max_hip" without '='
        CHECK(has(r, L"max_hip = 'nan'") && has(r, L"unknown setting 'bogus'") && has(r, L"no '='"));
        got.clear(); r = obs::parseConfig(L"strength = -4\nmax_hip = 1e40\nlog = 99999\nenabled = 2x\n", set);
        CHECK(got[L"strength"] == 0.0f && r.clamped == 2 + 0);        // negative -> 0 (clamped), 99999 -> cap
        CHECK(!got.count(L"max_hip") && got[L"log"] == 10000.0f && !got.count(L"enabled"));   // overflow rejected, huge capped, "2x" rejected
        CHECK(r.rejected == 2 && has(r, L"is negative") && has(r, L"above its limit") && has(r, L"'1e40'"));
        got.clear(); std::wstring bom; bom += wchar_t(0xEF); bom += wchar_t(0xBB); bom += wchar_t(0xBF); bom += L"enabled = 0\n";
        r = obs::parseConfig(bom, set); CHECK(got.count(L"enabled") && got[L"enabled"] == 0.0f && r.unknown == 0);   // Notepad's BOM no longer eats the first key
        got.clear(); r = obs::parseConfig(L"strength = 1,5\nlog =\n", set); CHECK(r.rejected == 2 && got.empty());
        {   got.clear(); auto lim = [](const std::wstring& k) { return k == L"strength" ? 10.0f : 0.0f; };
            r = obs::parseConfig(L"strength = 50\nlog = 50\n", set, 10000.0f, lim);
            CHECK(got[L"strength"] == 10.0f && got[L"log"] == 50.0f && r.clamped == 1 && has(r, L"strength = 50 is above its limit, using 10")); }
        auto all = [](const std::wstring&, float) { return true; };
        auto file = obs::parseConfig(L"strength = 1\n", all), uni = obs::parseConfig(L"strength = 1\nmax_hip = 3\nlog = 0\n", all);
        CHECK(obs::missingKeys(file, uni) == L"max_hip log ");
        CHECK(obs::appliedList(uni) == L"strength=1 max_hip=3 log=0 ");
        std::wstring t; CHECK(!obs::readFileWide(dir + L"\\nope.txt", t));
        {   std::ofstream o(dir + L"\\c.txt", std::ios::binary); o << "\xEF\xBB\xBF" "enabled = 1\r\n"; }
        CHECK(obs::readFileWide(dir + L"\\c.txt", t)); got.clear(); obs::parseConfig(t, set); CHECK(got.count(L"enabled"));
    }

    {   // ---- static consistency of dllmain.cpp: every CFG_DEFAULTS key has a setter branch in loadCfg, and the other way round
        //      (a key written to every new config.txt but never read would be a silent no-op; a branch without a default would be "unknown")
        std::ifstream f("dllmain.cpp", std::ios::binary); std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(!src.empty());
        size_t a = src.find("CFG_DEFAULTS ="), b = src.find("static constexpr float FIT_OK_CM", a);
        std::string lit = src.substr(a, b - a), text;
        for (size_t i = 0; i < lit.size(); ++i)
            if (lit[i] == 'L' && i + 1 < lit.size() && lit[i + 1] == '"')
            {   // the text of one L"..." piece, \n unescaped
                size_t j = i + 2;
                while (j < lit.size() && lit[j] != '"') { if (lit[j] == '\\' && j + 1 < lit.size() && lit[j + 1] == 'n') { text += '\n'; ++j; } else text += lit[j]; ++j; }
                i = j;
            }
        std::set<std::string> defKeys, codeKeys;
        auto uni = obs::parseConfig(std::wstring(text.begin(), text.end()), [&](const std::wstring& k, float) { defKeys.insert(std::string(k.begin(), k.end())); return true; });
        CHECK(uni.rejected == 0 && uni.unknown == 0 && defKeys.size() >= 28);
        size_t l0 = src.find("void loadCfg()"), l1 = src.find("auto rep = obs::parseConfig(text, setter", l0);
        CHECK(l0 != std::string::npos && l1 != std::string::npos);
        for (size_t p = l0; (p = src.find("k == L\"", p)) != std::string::npos && p < l1; p += 7) { size_t q = src.find('"', p + 7); codeKeys.insert(src.substr(p + 7, q - p - 7)); }
        for (auto& k : defKeys) if (!codeKeys.count(k)) { std::printf("  CFG_DEFAULTS key without a setter branch: %s\n", k.c_str()); ++fails; }
        for (auto& k : codeKeys) if (!defKeys.count(k)) { std::printf("  setter branch without a CFG_DEFAULTS key: %s\n", k.c_str()); ++fails; }
    }

    {   // ---- Waiter: start line, counters, ready line; a short gap stays silent (grace)
        obs::Waiter w(L"Eve", 0.0); std::vector<std::wstring> out;
        for (double t = 0; t <= 130; t += 1) { auto m = w.update(t, false); if (!m.empty()) out.push_back(m); }
        CHECK(out.size() >= 6 && out[0] == L"waiting for Eve");
        CHECK(out[1].find(L"still waiting for Eve, 5 s (check 1)") == 0 && out[2].find(L"15 s") != std::wstring::npos && out[3].find(L"30 s") != std::wstring::npos && out[4].find(L"60 s") != std::wstring::npos);
        CHECK(out[5].find(L"120 s") != std::wstring::npos);          // then once a minute
        auto m = w.update(131, true); CHECK(m == L"Eve: ready after 131 s");
        CHECK(w.update(132, true).empty());                          // quiet while it stays met
        obs::Waiter g(L"springs", 3.0); CHECK(g.update(0, false).empty() && g.update(2, false).empty()); CHECK(g.update(1.5 + 2, false) == L"waiting for springs");
        obs::Waiter h(L"gap", 3.0); h.update(0, false); CHECK(h.update(1, true).empty());   // recovered inside the grace: no lines at all
        CHECK(h.update(10, false).empty() && h.update(13, false) == L"waiting for gap");     // grace restarts on the next gap
    }

    {   // ---- Site: first faults always logged, then rate-limited with a count; breaker trips; ok() resets the streak
        obs::Site s("tick-pre"); int emitted = 0; bool tripped = false; std::wstring last;
        for (int i = 0; i < 9; ++i) { auto v = s.fault(L"boom", 1, 100.0 + i * 0.01); if (v.emit) { ++emitted; last = v.text; } tripped |= v.trip; }
        CHECK(emitted == 3 && !tripped);                              // 3 in the burst, the other 6 are counted but quiet
        CHECK(last.find(L"EXCEPTION in tick-pre: boom (fault 3") == 0);
        auto v = s.fault(L"boom", 1, 100.5); CHECK(!v.emit && v.trip && s.tripped);   // 10th in a row trips the breaker
        auto v2 = s.fault(L"boom", 1, 111.0); CHECK(v2.emit && v2.text.find(L"more not logged") != std::wstring::npos);   // 10 s later one line says how many were skipped
        s.reset(); CHECK(!s.tripped && s.consec == 0 && s.total == 11);
        obs::Site t("late"); t.fault(L"x", 1, 0); t.fault(L"x", 1, 0); t.ok(); CHECK(t.consec == 0);   // success breaks the streak
        obs::Site q("seh"); bool tr = false; for (int i = 0; i < 3; ++i) tr |= q.fault(L"av", 4, 0.0 + i * 20).trip; CHECK(tr);   // 3 SEH faults trip
    }

    {   // ---- SEH: an access violation is caught and described; a C++ exception is NOT swallowed; normal return is 0
        struct Ctx { int mode; int ran = 0; } c{0};
        auto fn = [](void* p) { auto* x = static_cast<Ctx*>(p); ++x->ran; if (x->mode == 1) *static_cast<volatile int*>(nullptr) = 1; if (x->mode == 2) throw std::runtime_error("cxx"); if (x->mode == 3) RaiseException(0xC0000094UL, 0, 0, nullptr); };
        unsigned long code = 0; void* addr = nullptr;
        CHECK(obs::sehRun(+fn, &c, &code, &addr) == 0 && c.ran == 1);
        c.mode = 1; CHECK(obs::sehRun(+fn, &c, &code, &addr) == 1 && code == 0xC0000005UL && c.ran == 2);
        CHECK(obs::sehText(code, addr).find(L"SEH fault 0xC0000005") == 0 && obs::sehText(code, reinterpret_cast<void*>(&main)).find(L"test_obs.exe+0x") != std::wstring::npos);   // module + offset
        c.mode = 3; CHECK(obs::sehRun(+fn, &c, &code, &addr) == 1 && code == 0xC0000094UL);   // integer divide by zero
        c.mode = 2; bool caught = false; try { obs::sehRun(+fn, &c, &code, &addr); } catch (const std::runtime_error&) { caught = true; } CHECK(caught);
    }

    {   // ---- SHA-256 known vectors + a file
        CHECK(obs::sha256Of("abc") == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
        CHECK(obs::sha256Of("") == "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
        CHECK(obs::sha256Of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
        std::string mil(1000000, 'a'); CHECK(obs::sha256Of(mil) == "CDC76E5C9914FB9281A1C7E284D73E67F1809A48A497200E046D39CCC7112CD0");
        { std::ofstream o(dir + L"\\h.bin", std::ios::binary); o << "abc"; }
        uint64_t sz = 0; CHECK(obs::sha256File(dir + L"\\h.bin", &sz) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD" && sz == 3);
        CHECK(obs::sha256File(dir + L"\\missing.bin").empty());
    }

    std::filesystem::remove_all(dir);
    std::printf(fails ? "test_obs: %d FAILED\n" : "test_obs: all checks passed\n", fails);
    return fails ? 1 : 0;
}
