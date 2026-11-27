// obs.hpp: the observability pieces of SBCollide (D:\Projects\AGENTS.md rules 1-4, 6) with NO UE4SS dependency, so
// test_obs.cpp can check them offline:  cl /EHsc /std:c++20 test_obs.cpp && test_obs.exe
//   FileLog      own SBCollide.log: header, timestamps, size cap + one rotated copy (.1), unwritable location never throws
//   parseConfig  config.txt text -> setter calls + a report of every rejected / clamped / unknown line
//   Waiter       "waiting for X" with a start line, interval counters, and a "ready after N s" line
//   Site         one hook / callback boundary: counts faults, rate-limits the log lines, trips a circuit breaker
//   sehRun       runs a callback under SEH (access violation etc.) without taking the game down
//   sha256File   host identity (UE4SS.dll hash) without bcrypt.lib
#pragma once
#include <cerrno>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace obs
{
    inline double nowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    inline std::string toUtf8(const std::wstring& m)
    {
        if (m.empty()) return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, m.c_str(), static_cast<int>(m.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return {};
        std::string u(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, m.c_str(), static_cast<int>(m.size()), u.data(), n, nullptr, nullptr);
        return u;
    }
    inline std::wstring widen(const char* s)
    {   // narrow (what() texts, hex) -> wide; bytes above 127 become '?'
        std::wstring w; for (; s && *s; ++s) w += (static_cast<unsigned char>(*s) < 128) ? wchar_t(*s) : L'?'; return w;
    }
    inline std::wstring fmtf(const wchar_t* f, double a = 0, double b = 0, double c = 0)
    {   wchar_t buf[512]; swprintf(buf, 512, f, a, b, c); return buf; }

    // ------------------------------------------------------------------------------------------------ FileLog
    class FileLog
    {
        std::wstring path_; size_t cap_ = 0, bytes_ = 0; unsigned long dropped_ = 0, rotations_ = 0; bool ok_ = false; std::mutex mu_;
        void rotate()
        {   // one previous copy: <path>.1 is replaced
            std::error_code ec; std::filesystem::path p(path_), old(path_ + L".1");
            std::filesystem::remove(old, ec); ec.clear();
            std::filesystem::rename(p, old, ec);
            if (ec) std::filesystem::remove(p, ec);   // could not move: start over rather than grow without bound
            bytes_ = 0; ++rotations_;
        }
        bool write(const std::wstring& m)
        {
            std::ofstream f(path_, std::ios::app | std::ios::binary);
            if (!f) return false;
            std::time_t t = std::time(nullptr); std::tm lt{}; localtime_s(&lt, &t); char ts[32]; std::strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S ", &lt);
            std::string u = ts + toUtf8(m); while (!u.empty() && (u.back() == '\n' || u.back() == '\r')) u.pop_back();
            u += "\r\n"; f.write(u.data(), static_cast<std::streamsize>(u.size())); f.flush();
            if (!f) return false;
            bytes_ += u.size(); return true;
        }
    public:
        // false = the location is not writable (the mod keeps running, lines only go to UE4SS.log)
        bool open(const std::wstring& path, size_t cap, const std::wstring& header)
        {
            std::lock_guard<std::mutex> g(mu_);
            try
            {
                path_ = path; cap_ = cap; dropped_ = 0; std::error_code ec;
                auto sz = std::filesystem::file_size(path_, ec); bytes_ = ec ? 0 : static_cast<size_t>(sz);
                if (!ec && bytes_ > cap_) rotate();
                ok_ = write(header);
            }
            catch (...) { ok_ = false; }
            return ok_;
        }
        void line(const std::wstring& m)
        {
            std::lock_guard<std::mutex> g(mu_);
            if (path_.empty()) return;
            try
            {
                if (bytes_ > cap_) rotate();
                if (write(m)) ok_ = true; else { ok_ = false; ++dropped_; }
            }
            catch (...) { ok_ = false; ++dropped_; }
        }
        bool ok() const { return ok_; }
        unsigned long dropped() const { return dropped_; }
        unsigned long rotations() const { return rotations_; }
        const std::wstring& path() const { return path_; }
    };

    // ------------------------------------------------------------------------------------------------ config
    struct CfgReport
    {
        std::vector<std::wstring> lines;                          // one per problem, ready to log
        std::vector<std::pair<std::wstring, float>> applied;      // key, value actually set (after clamping), file order
        int rejected = 0, unknown = 0, clamped = 0;
    };
    using CfgSetter = std::function<bool(const std::wstring& key, float value)>;   // false = not a known key

    // rules: '#' starts a comment; keys are case-insensitive; a value must be ONE finite number that fits a float (nan, inf,
    // overflow, "1,5", "2x" are rejected and the key keeps its default); negative -> 0; above maxVal -> maxVal; a UTF-8 BOM
    // at the start of the file is ignored (Notepad adds one); the last duplicate wins.
    inline CfgReport parseConfig(std::wstring text, const CfgSetter& set, float maxVal = 10000.0f, const std::function<float(const std::wstring&)>& limitFor = nullptr)
    {
        CfgReport r;
        if (text.size() >= 3 && text[0] == 0xEF && text[1] == 0xBB && text[2] == 0xBF) text.erase(0, 3);   // BOM bytes read as chars
        if (!text.empty() && text[0] == 0xFEFF) text.erase(0, 1);                                          // BOM decoded
        auto trim = [](std::wstring s) {
            size_t a = 0, b = s.size(); while (a < b && std::iswspace(s[a])) ++a; while (b > a && std::iswspace(s[b - 1])) --b; return s.substr(a, b - a); };
        size_t pos = 0; int ln = 0;
        while (pos <= text.size())
        {
            size_t e = text.find(L'\n', pos); if (e == std::wstring::npos) e = text.size();
            std::wstring line = trim(text.substr(pos, e - pos)); pos = e + 1; ++ln;
            if (line.empty() || line[0] == L'#') continue;
            auto eq = line.find(L'=');
            if (eq == std::wstring::npos) { r.lines.push_back(fmtf(L"config line %.0f: no '=' (ignored)", ln)); ++r.rejected; continue; }
            std::wstring k = trim(line.substr(0, eq)), v = line.substr(eq + 1);
            for (auto& c : k) c = static_cast<wchar_t>(std::towlower(c));
            if (auto h = v.find(L'#'); h != std::wstring::npos) v.erase(h);
            v = trim(v);
            if (v.empty()) { r.lines.push_back(L"config: " + k + L" has no value (default kept)"); ++r.rejected; continue; }
            wchar_t* end = nullptr; errno = 0; double d = std::wcstod(v.c_str(), &end);
            bool bad = end == v.c_str() || (end && *end != 0) || errno == ERANGE || !std::isfinite(d) || std::fabs(d) > FLT_MAX;
            if (bad) { r.lines.push_back(L"config: " + k + L" = '" + v + L"' is not a usable number (nan / inf / too large / text); default kept"); ++r.rejected; continue; }
            float x = static_cast<float>(d);
            if (x < 0) { r.lines.push_back(L"config: " + k + L" = " + v + L" is negative, using 0"); x = 0; ++r.clamped; }
            float lim = limitFor ? limitFor(k) : 0.0f; if (!(lim > 0)) lim = maxVal;   // per-key sanity limit, else the global one
            if (x > lim) { r.lines.push_back(L"config: " + k + L" = " + v + L" is above its limit, using " + fmtf(L"%g", lim)); x = lim; ++r.clamped; }
            if (!set(k, x)) { r.lines.push_back(L"config: unknown setting '" + k + L"' (ignored; typo or a key of another version)"); ++r.unknown; continue; }
            r.applied.emplace_back(k, x);
        }
        return r;
    }
    // keys of `universe` (the defaults text parsed with a setter that accepts everything) that the file did not set
    inline std::wstring missingKeys(const CfgReport& file, const CfgReport& universe)
    {
        std::wstring o;
        for (auto& [k, v] : universe.applied)
        {
            bool has = false; for (auto& [fk, fv] : file.applied) if (fk == k) { has = true; break; }
            if (!has) o += k + L" ";
        }
        return o.empty() ? L"none" : o;
    }
    inline std::wstring appliedList(const CfgReport& r)
    {
        std::wstring o; wchar_t b[48];
        for (auto& [k, v] : r.applied) { swprintf(b, 48, L"%g", double(v)); o += k + L"=" + b + L" "; }
        return o.empty() ? L"(nothing)" : o;
    }
    inline bool readFileWide(const std::wstring& path, std::wstring& out)
    {   // whole file, one char per byte (config keys and numbers are ASCII)
        std::ifstream f(path, std::ios::binary); if (!f) return false;
        std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        out.assign(s.begin(), s.end()); for (auto& c : out) c = static_cast<wchar_t>(static_cast<unsigned char>(c)); return true;
    }

    // ------------------------------------------------------------------------------------------------ Waiter
    // update(now, met) returns "" or a line to log. Lines: "waiting for X", "still waiting for X, 30 s (check 3)", "X ready after 42 s".
    // `grace` seconds pass before the first line, so a 1-frame gap (stage change) stays silent. Checks at 5, 15, 30, 60 s, then every 60 s.
    class Waiter
    {
        std::wstring what_; double grace_, start_ = 0, next_ = 0; bool waiting_ = false, said_ = false; int checks_ = 0;
        static double nextAfter(double el) { return el < 5 ? 5 : el < 15 ? 15 : el < 30 ? 30 : el < 60 ? 60 : std::floor(el / 60) * 60 + 60; }
    public:
        Waiter(std::wstring what, double grace = 0.0) : what_(std::move(what)), grace_(grace) {}
        std::wstring update(double now, bool met)
        {
            if (met)
            {
                std::wstring m; if (waiting_ && said_) m = what_ + fmtf(L": ready after %.0f s", now - start_);
                waiting_ = said_ = false; return m;
            }
            if (!waiting_) { waiting_ = true; said_ = false; start_ = now; checks_ = 0; }
            double el = now - start_;
            if (!said_ && el >= grace_) { said_ = true; next_ = nextAfter(el); return L"waiting for " + what_; }
            if (said_ && el >= next_)
            {
                ++checks_; next_ = nextAfter(el);
                return L"still waiting for " + what_ + fmtf(L", %.0f s (check %.0f)", el, checks_);
            }
            return {};
        }
        bool waiting() const { return waiting_; }
        int checks() const { return checks_; }
    };

    // ------------------------------------------------------------------------------------------------ Site (hook boundary)
    struct Verdict { bool emit = false, trip = false; std::wstring text; };
    struct Site
    {
        const char* name; unsigned total = 0, consec = 0, quiet = 0, burst = 3; double lastLog = -1e9, quietS = 10; bool tripped = false; int tripAt = 10;
        explicit Site(const char* n) : name(n) {}
        void ok() { consec = 0; }
        // weight: a C++ exception counts 1, an SEH fault 4 (3 in a row trip the breaker, 10 C++ ones do)
        Verdict fault(const std::wstring& what, int weight, double now)
        {
            Verdict v; ++total; consec += weight;
            if (total <= burst || now - lastLog >= quietS)
            {
                v.emit = true; lastLog = now;
                v.text = L"EXCEPTION in " + widen(name) + L": " + what + fmtf(L" (fault %.0f, in a row %.0f", total, consec) +
                         (quiet ? fmtf(L", %.0f more not logged since the last line", quiet) : L"") + L")";
                quiet = 0;
            }
            else ++quiet;
            if (consec >= static_cast<unsigned>(tripAt) && !tripped) { tripped = true; v.trip = true; }
            return v;
        }
        void reset() { consec = 0; tripped = false; }
    };

    // SEH: a POD-only frame so /EHsc accepts __try. C++ exceptions (0xE06D7363) are NOT swallowed here, the caller's catch gets them.
    inline int sehFilter(EXCEPTION_POINTERS* p, unsigned long* code, void** addr)
    {
        unsigned long c = p->ExceptionRecord->ExceptionCode;
        // only real faults (0xC...): not C++ / CLR exceptions (0xE...), debugger traps and thread-name raises (0x4... / 0x8...), and not a stack overflow
        // (0xC00000FD: the handler could not run on that stack)
        if ((c & 0xF0000000UL) != 0xC0000000UL || c == 0xC00000FDUL) return EXCEPTION_CONTINUE_SEARCH;
        *code = c; *addr = p->ExceptionRecord->ExceptionAddress; return EXCEPTION_EXECUTE_HANDLER;
    }
    inline int sehRun(void (*fn)(void*), void* ctx, unsigned long* code, void** addr)
    {
        __try { fn(ctx); return 0; }
        __except (sehFilter(GetExceptionInformation(), code, addr)) { return 1; }
    }
    inline std::wstring sehText(unsigned long code, void* addr)
    {
        wchar_t b[96]; swprintf(b, 96, L"SEH fault 0x%08lX at %p", code, addr);
        HMODULE m = nullptr; wchar_t mod[MAX_PATH]{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(addr), &m) && m && GetModuleFileNameW(m, mod, MAX_PATH))
        {   std::wstring s = mod; auto sl = s.find_last_of(L"\\/"); wchar_t o[64]; swprintf(o, 64, L" (%ls+0x%llX)", s.substr(sl == std::wstring::npos ? 0 : sl + 1).c_str(), (unsigned long long)(reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(m))); return std::wstring(b) + o; }
        return b;
    }

    // ------------------------------------------------------------------------------------------------ SHA-256 (host identity)
    class Sha256
    {
        uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        uint8_t buf[64]; size_t n = 0; uint64_t total = 0;
        static uint32_t ror(uint32_t x, int r) { return (x >> r) | (x << (32 - r)); }
        void block(const uint8_t* p)
        {
            static const uint32_t K[64] = {
                0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
                0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
                0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
                0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
            uint32_t w[64];
            for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
            for (int i = 16; i < 64; ++i) { uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10); w[i] = w[i - 16] + s0 + w[i - 7] + s1; }
            uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
            for (int i = 0; i < 64; ++i)
            {
                uint32_t t1 = hh + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i], t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
                hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
            }
            h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
        }
    public:
        void add(const void* d, size_t len)
        {
            auto p = static_cast<const uint8_t*>(d); total += len;
            while (len) { size_t k = std::min(len, 64 - n); std::memcpy(buf + n, p, k); n += k; p += k; len -= k; if (n == 64) { block(buf); n = 0; } }
        }
        std::string hex()
        {
            uint64_t bits = total * 8; uint8_t pad = 0x80; add(&pad, 1); pad = 0; while (n != 56) add(&pad, 1);
            uint8_t l[8]; for (int i = 0; i < 8; ++i) l[i] = uint8_t(bits >> (56 - 8 * i)); add(l, 8);
            std::string o; static const char* dg = "0123456789ABCDEF";
            for (uint32_t x : h) for (int s = 24; s >= 0; s -= 8) { uint8_t b = uint8_t(x >> s); o += dg[b >> 4]; o += dg[b & 15]; }
            return o;
        }
    };
    inline std::string sha256Of(const std::string& s) { Sha256 h; h.add(s.data(), s.size()); return h.hex(); }
    inline std::string sha256File(const std::wstring& path, uint64_t* size = nullptr)
    {   // uppercase hex, "" on any failure
        std::ifstream f(path, std::ios::binary); if (!f) return {};
        Sha256 h; std::vector<char> b(1 << 20); uint64_t tot = 0;
        while (f) { f.read(b.data(), static_cast<std::streamsize>(b.size())); auto n = f.gcount(); if (n > 0) { h.add(b.data(), size_t(n)); tot += uint64_t(n); } }
        if (size) *size = tot;
        return h.hex();
    }
}
