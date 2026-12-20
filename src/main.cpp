// HellraiserStutterFix - dsound.dll proxy for Clive Barker's Hellraiser: Revival (UE 5.6, Steam)
// Reduces traversal stutter: runtime engine settings, adaptive streaming budget, Engine.ini startup
// settings, async VirtualFree, thread priorities, timer resolution, frame time log.
#include <windows.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include <math.h>

#define FIX_VERSION "1.72"
#define FIX_NAME "HellraiserStutterFix"

#include "default_ini.h"
static std::string NameOf(const void* fnameAddr);


// ---------------------------------------------------------------- dsound proxy
extern "C" {
void* p_DirectSoundCreate; void* p_DirectSoundEnumerateA; void* p_DirectSoundEnumerateW;
void* p_DllCanUnloadNow; void* p_DllGetClassObject; void* p_DirectSoundCaptureCreate;
void* p_DirectSoundCaptureEnumerateA; void* p_DirectSoundCaptureEnumerateW; void* p_GetDeviceID;
void* p_DirectSoundFullDuplexCreate; void* p_DirectSoundCreate8; void* p_DirectSoundCaptureCreate8;
HRESULT WINAPI ProxyFail() { return E_FAIL; }
}
#define THUNK(n) ".globl " #n "\n" #n ":\n jmp *p_" #n "(%rip)\n"
asm(".text\n"
    THUNK(DirectSoundCreate) THUNK(DirectSoundEnumerateA) THUNK(DirectSoundEnumerateW)
    THUNK(DllCanUnloadNow) THUNK(DllGetClassObject) THUNK(DirectSoundCaptureCreate)
    THUNK(DirectSoundCaptureEnumerateA) THUNK(DirectSoundCaptureEnumerateW) THUNK(GetDeviceID)
    THUNK(DirectSoundFullDuplexCreate) THUNK(DirectSoundCreate8) THUNK(DirectSoundCaptureCreate8));

static void LoadRealDsound() {
    wchar_t path[MAX_PATH];
    GetSystemDirectoryW(path, MAX_PATH);
    wcscat(path, L"\\dsound.dll");
    HMODULE h = LoadLibraryW(path);
    void* fail = (void*)&ProxyFail;
#define R(n) p_##n = h ? (void*)GetProcAddress(h, #n) : nullptr; if (!p_##n) p_##n = fail;
    R(DirectSoundCreate) R(DirectSoundEnumerateA) R(DirectSoundEnumerateW) R(DllCanUnloadNow)
    R(DllGetClassObject) R(DirectSoundCaptureCreate) R(DirectSoundCaptureEnumerateA)
    R(DirectSoundCaptureEnumerateW) R(GetDeviceID) R(DirectSoundFullDuplexCreate)
    R(DirectSoundCreate8) R(DirectSoundCaptureCreate8)
#undef R
}

// ---------------------------------------------------------------- utils / log
static HMODULE g_self;
static std::wstring g_dir;            // folder of this DLL (with trailing backslash)
static FILE* g_log;
static CRITICAL_SECTION g_logCs;
static LARGE_INTEGER g_qpf, g_t0;
static volatile LONG64 g_lastTickQpc;

static double NowSec() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return double(t.QuadPart - g_t0.QuadPart) / g_qpf.QuadPart; }

static void Log(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_logCs);
    fprintf(g_log, "[%9.1fs] ", NowSec());
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_logCs);
}

static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\xEF\xBB\xBF"); if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n"); return s.substr(a, b - a + 1);
}
static std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
static std::string Narrow(const std::wstring& s) { std::string r; for (wchar_t c : s) r += c < 128 ? (char)c : '?'; return r; }

static bool ReadFileStr(const std::wstring& p, std::string& out) {
    FILE* f = _wfopen(p.c_str(), L"rb"); if (!f) return false;
    char buf[65536]; size_t n; out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f); return true;
}
static bool WriteFileStr(const std::wstring& p, const std::string& s) {
    FILE* f = _wfopen(p.c_str(), L"wb"); if (!f) return false;
    bool ok = fwrite(s.data(), 1, s.size(), f) == s.size(); fclose(f); return ok;
}

// ---------------------------------------------------------------- config
struct KV { std::string k, v; };
struct Section { std::string name; std::vector<KV> items; };
static std::vector<Section> g_ini;

static void ParseIni(const std::string& text) {
    g_ini.clear(); Section* cur = nullptr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size();
        std::string line = Trim(text.substr(pos, e - pos)); pos = e + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[' && line.back() == ']') { size_t r = line.find(']'); g_ini.push_back({Lower(Trim(line.substr(1, r - 1))), {}}); cur = &g_ini.back(); continue; }
        size_t eq = line.find('='); if (eq == std::string::npos || !cur) continue;
        std::string v = Trim(line.substr(eq + 1));
        size_t sc = v.find(" ;"); if (sc != std::string::npos) v = Trim(v.substr(0, sc));
        cur->items.push_back({Trim(line.substr(0, eq)), v});
    }
}
static Section* Sec(const char* n) { std::string l = Lower(n); for (auto& s : g_ini) if (s.name == l) return &s; return nullptr; }
static double Num(const char* sec, const char* key, double def) {
    Section* s = Sec(sec); if (!s) return def;
    std::string k = Lower(key);
    for (auto& kv : s->items) if (Lower(kv.k) == k) return atof(kv.v.c_str());
    return def;
}
static bool On(const char* sec) { return Num(sec, "Enable", 1) != 0; }

// ---------------------------------------------------------------- persistent state (VRAM of last session)
static int g_vramMB;   // dedicated VRAM, MB
static int LoadSavedVram() {
    std::string s; if (!ReadFileStr(g_dir + L"" FIX_NAME ".state", s)) return 0;
    size_t p = s.find("vram_mb="); return p == std::string::npos ? 0 : atoi(s.c_str() + p + 8);
}
static void SaveVram(int mb) { char b[64]; sprintf(b, "vram_mb=%d\n", mb); WriteFileStr(g_dir + L"" FIX_NAME ".state", b); }
// dedicated VRAM from the display driver's registry entries: no DXGI, safe inside DllMain
static int RegistryVramMB() {
    const wchar_t* cls = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    uint64_t best = 0;
    for (int i = 0; i < 16; i++) {
        wchar_t key[160]; swprintf(key, 160, L"%ls\\%04d", cls, i);
        uint64_t v = 0; DWORD sz = sizeof v;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"HardwareInformation.qwMemorySize", RRF_RT_REG_QWORD, nullptr, &v, &sz) == ERROR_SUCCESS) {
            if (v > best) best = v;
        } else {
            DWORD d = 0; sz = sizeof d;
            if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"HardwareInformation.MemorySize", RRF_RT_REG_DWORD | RRF_RT_REG_BINARY, nullptr, &d, &sz) == ERROR_SUCCESS && d > best) best = d;
        }
    }
    return (int)(best >> 20);
}
static int PoolFromVram(int mb) { if (mb < 3000) return 0; int p = mb / 2; return std::min(16000, std::max(1500, p)); }
// GPU vendor: 'N' NVIDIA, 'A' AMD, 'I' Intel, 0 unknown (driver registry first, DXGI later)
static volatile char g_vendor;
static char RegistryVendor() {
    const wchar_t* cls = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    uint64_t best = 0; char v = 0;
    for (int i = 0; i < 16; i++) {
        wchar_t key[160]; swprintf(key, 160, L"%ls\\%04d", cls, i);
        uint64_t m = 0; DWORD sz = sizeof m;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"HardwareInformation.qwMemorySize", RRF_RT_REG_QWORD, nullptr, &m, &sz) != ERROR_SUCCESS) {
            DWORD d = 0; sz = sizeof d;
            if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"HardwareInformation.MemorySize", RRF_RT_REG_DWORD | RRF_RT_REG_BINARY, nullptr, &d, &sz) == ERROR_SUCCESS) m = d;
        }
        wchar_t prov[128] = L""; sz = sizeof prov;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"ProviderName", RRF_RT_REG_SZ, nullptr, prov, &sz) != ERROR_SUCCESS) continue;
        if (m < best) continue;
        best = m;
        if (wcsstr(prov, L"NVIDIA")) v = 'N'; else if (wcsstr(prov, L"Advanced Micro") || wcsstr(prov, L"AMD") || wcsstr(prov, L"ATI")) v = 'A'; else if (wcsstr(prov, L"Intel")) v = 'I';
    }
    return v;
}
static bool g_scskiller;  // SCSKiller (d3d12.dll proxy) in the game folder: it suballocates D3D12 memory itself
static int CpuThreads() { DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS); return n ? (int)n : 4; }
static int RamGB() { MEMORYSTATUSEX m = {sizeof m}; return GlobalMemoryStatusEx(&m) ? (int)((m.ullTotalPhys + (512ull << 20)) >> 30) : 0; }
// "auto" values: chosen from this PC's video memory, CPU threads, RAM and GPU brand. "" = keep the game's own value.
static std::string AutoValue(const std::string& key, int vram) {
    std::string k = Lower(key); int t = CpuThreads(), ram = RamGB();
    auto S = [](int v) { return std::to_string(v); };
    if (k == "r.streaming.poolsize") { int p = PoolFromVram(vram); return p ? S(p) : ""; }
    if (k == "r.streaming.usefixedpoolsize") return PoolFromVram(vram) ? "1" : "";
    if (k == "r.rendertargetpoolmin") return vram >= 16000 ? "4096" : vram >= 11000 ? "2048" : vram >= 7500 ? "1024" : vram >= 5500 ? "512" : "";
    if (k == "r.shadow.virtual.maxphysicalpages") return vram >= 10000 ? "8192" : vram >= 7500 ? "6144" : "";
    if (k == "r.nanite.streaming.streamingpoolsize") return vram >= 11000 ? "1024" : vram >= 7500 ? "768" : "";
    if (k == "taskgraph.numforegroundworkers") return CpuThreads() >= 8 ? "4" : "";   // 1.41
    if (k == "d3d12.residencymanagement") return vram >= 20000 ? "0" : "";   // 1.39: only 20 GB+ (12 GB cards can run out of VRAM without it)
    if (k == "s.iodispatcherdecompressionworkercount") return S(std::min(6, std::max(4, t / 2)));
    if (k == "r.pso.precompilethreadpoolpercentofhardwarethreads") return t >= 6 ? "75" : "";
    if (k == "r.pso.evictiontime") return ram >= 15 || ram == 0 ? "0" : "300";
    if (k == "r.streaming.maxnumtexturestostreamperframe") return vram >= 11000 ? "48" : vram >= 7500 ? "32" : "";
    if (k == "r.streaming.maxtempmemoryallowed") return vram >= 11000 ? "512" : vram >= 7500 ? "256" : "";
    if (k == "r.streaming.numstaticcomponentsprocessedperframe") return t >= 8 ? "200" : t >= 6 ? "100" : "";
    if (k == "r.vt.maxuploadsperframe") return vram >= 7500 ? "128" : "";
    if (k == "r.vt.maxtilesproducedperframe") return vram >= 7500 ? "60" : "";
    if (k == "r.vt.poolsizescale") return vram >= 11000 ? "2" : "";
    if (k == "s.iodispatchercachesizemb") return ram >= 31 ? "1024" : ram >= 15 ? "512" : "";
    if (k == "r.shadow.wholesceneshadowcachemb") return vram >= 10000 ? "600" : "";
    if (k == "r.viewdistancescale") return vram >= 10000 ? "1.5" : vram >= 7500 ? "1.25" : "";
    if (k == "r.staticmeshloddistancescale") return vram >= 10000 ? "0.6" : vram >= 7500 ? "0.8" : "";
    if (k == "foliage.loddistancescale") return vram >= 10000 ? "2.0" : vram >= 7500 ? "1.5" : "";
    if (k == "r.skeletalmeshlodbias") return vram >= 10000 ? "-1" : "";
    if (g_scskiller && (k.rfind("d3d12.poolallocator.", 0) == 0 || k.rfind("d3d12.readonlytextureallocator.", 0) == 0)) return "";
    if (k == "d3d12.readonlytextureallocator.minnumtopool") return "2";
    if (k == "d3d12.readonlytextureallocator.maxpoolsize") return vram >= 10000 ? "134217728" : "";
    if (k == "d3d12.poolallocator.readonlytexturevrampoolsize") return vram >= 10000 ? "268435456" : "";
    if (k == "d3d12.poolallocator.rtuavtexturevrampoolsize") return vram >= 16000 ? "268435456" : "";
    if (k == "d3d12.poolallocator.rtuavtexturemaxallocationsize") return vram >= 16000 ? "67108864" : "";
    if (k == "t.streamline.reflex.enable") return g_vendor == 'N' ? "1" : "";
    if (k == "t.streamline.reflex.mode") return g_vendor == 'N' ? "2" : "";
    return "";
}

// ---------------------------------------------------------------- Engine.ini

// ---------------------------------------------------------------- crash guard (1.38): if the game closes in the first 90 s
// two starts in a row, the next start runs in safe mode (no Engine.ini lines, no file/door hooks, no thread changes);
// four in a row: also no console settings. Safe mode stays until HellraiserStutterFix.guard is deleted.
static int g_safe; static int g_guardStarts;
static void SetIniVal(const char* sec, const char* key, const char* val) {
    Section* s = Sec(sec);
    if (!s) { g_ini.push_back({Lower(sec), {}}); s = &g_ini.back(); }
    for (auto& kv : s->items) if (Lower(kv.k) == Lower(key)) { kv.v = val; return; }
    s->items.push_back({key, val});
}
static void GuardStart() {
    std::string s; ReadFileStr(g_dir + L"" FIX_NAME ".guard", s);
    int starts = 0, safe = 0; sscanf(s.c_str(), "starts=%d safe=%d", &starts, &safe);
    if (starts > 0 && !safe) {   // the game's own log of the last session tells a normal close from a crash
        wchar_t la[MAX_PATH]; std::string gl;
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH) && ReadFileStr(std::wstring(la) + L"\\Hellraiser\\Saved\\Logs\\Hellraiser.log", gl)) {
            std::string tail = gl.size() > 65536 ? gl.substr(gl.size() - 65536) : gl;
            bool crash = tail.find("UnhandledException") != std::string::npos || tail.find("Fatal error") != std::string::npos;
            bool clean = tail.find("Log file closed") != std::string::npos;
            if (clean && !crash) { Log("crash guard: last session was closed normally"); starts = 0; }
        }
    }
    if (Num("CrashGuard", "Enable", 1) == 0) { starts = 0; safe = 0; }
    else if (starts >= 4) safe = 2; else if (starts >= 2 && safe < 1) safe = 1;
    g_safe = safe; g_guardStarts = starts;
    char b[64]; sprintf(b, "starts=%d safe=%d\n", starts + 1, safe); WriteFileStr(g_dir + L"" FIX_NAME ".guard", b);
    if (safe) {
        Log("crash guard: the game closed early %d times in a row, SAFE MODE %d (delete " FIX_NAME ".guard to try the full mod again)", starts, safe);
        for (const char* sec : {"EngineIni", "Prewarm", "Door", "FreeAsync", "Threads", "Timer", "Profiler", "DisplayCache", "EngineFixes"}) SetIniVal(sec, "Enable", "0");
        if (safe >= 2) if (Section* c = Sec("CVars")) c->items.clear();
    } else if (starts) Log("crash guard: last start closed within 90 s (%d in a row)", starts);
}
static void GuardStable() {   // 90 s of engine ticks: this start is fine
    char b[64]; sprintf(b, "starts=0 safe=%d\n", g_safe); WriteFileStr(g_dir + L"" FIX_NAME ".guard", b);
}
static void UpdateEngineIni(int savedVram) {
    wchar_t la[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) { Log("engine.ini: LOCALAPPDATA not set"); return; }
    std::wstring dir = std::wstring(la) + L"\\Hellraiser\\Saved\\Config\\Windows";
    std::wstring p = dir + L"\\Engine.ini";
    std::string text; bool exists = ReadFileStr(p, text);
    if (exists) {
        std::wstring bak = p + L".hrfix.bak";
        if (GetFileAttributesW(bak.c_str()) == INVALID_FILE_ATTRIBUTES) WriteFileStr(bak, text);
    }
    bool enable = On("EngineIni");
    std::vector<KV> items;
    if (Section* s = Sec("StartupCVars")) items = s->items;
    std::vector<std::string> keys; for (auto& kv : items) keys.push_back(Lower(kv.k));

    // drop our old block and any copy of a startup key the engine may have saved back without our markers
    std::string out; int removed = 0, staleN = 0; bool inBlock = false; size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size() - 1;
        std::string raw = text.substr(pos, e - pos + 1); pos = e + 1;
        std::string t = Trim(raw);
        if (t == "; " FIX_NAME " begin") { inBlock = true; continue; }
        if (t == "; " FIX_NAME " end") { inBlock = false; continue; }
        if (inBlock) { removed++; continue; }
        size_t eq = t.find('=');
        if (eq != std::string::npos && t[0] != ';' && t[0] != '[') {
            std::string k = Lower(Trim(t.substr(0, eq)));
            if (std::find(keys.begin(), keys.end(), k) != keys.end()) { removed++; continue; }
            // 1.72: lines older builds wrote that the game saved back without our markers (no longer used)
            std::string v = Lower(Trim(t.substr(eq + 1)));
            bool stale = k == "enable" || k == "taskgraph.numforegroundworkers" || k == "r.rhithread.enable" ||
                         k == "rhi.usesubmissionthread" ||
                         (k == "r.streaming.poolsize" && v == "16000") ||
                         (k == "r.streaming.usefixedpoolsize" && std::find(keys.begin(), keys.end(), k) == keys.end()) ||
                         (k == "d3d12.residencymanagement" && v == "0");
            if (stale) { removed++; staleN++; continue; }
        }
        out += raw;
    }
    if (staleN) Log("engine.ini: %d stale lines from older versions removed", staleN);
    if (enable && !items.empty()) {
        if (!out.empty() && out.back() != '\n') out += "\r\n";
        out += "; " FIX_NAME " begin\r\n[SystemSettings]\r\n";
        int n = 0;
        for (auto& kv : items) {
            std::string v = kv.v;
            if (Lower(v) == "auto") {
                v = AutoValue(kv.k, savedVram);
                if (v.empty()) continue;  // keep the game's own value on this PC
            }
            out += kv.k + "=" + v + "\r\n"; n++;
        }
        // streaming keys also in their own config section (read there by the loader at startup)
        std::string ss;
        for (auto& kv : items) if (Lower(kv.k).rfind("s.", 0) == 0) {
            std::string v = Lower(kv.v) == "auto" ? AutoValue(kv.k, savedVram) : kv.v;
            if (!v.empty()) ss += kv.k + "=" + (v == "1" && Lower(kv.k) == "s.asyncloadingthreadenabled" ? std::string("True") : v) + "\r\n";
        }
        if (!ss.empty()) out += "[/Script/Engine.StreamingSettings]\r\n" + ss;
        out += "; " FIX_NAME " end\r\n";
        CreateDirectoryW((std::wstring(la) + L"\\Hellraiser").c_str(), nullptr);
        CreateDirectoryW((std::wstring(la) + L"\\Hellraiser\\Saved").c_str(), nullptr);
        CreateDirectoryW((std::wstring(la) + L"\\Hellraiser\\Saved\\Config").c_str(), nullptr);
        CreateDirectoryW(dir.c_str(), nullptr);
        if (WriteFileStr(p, out)) Log("engine.ini: %d startup settings written (%d old lines replaced)", n, removed);
        else Log("engine.ini: cannot write the game's Engine.ini");
    } else if (exists && out != text) {
        WriteFileStr(p, out); Log("engine.ini: off, %d managed lines removed", removed);
    }
}

// ---------------------------------------------------------------- pattern scan
static uint8_t* g_base; static size_t g_textBeg, g_textEnd, g_rdBeg, g_rdEnd;
static void ReadSections() {
    g_base = (uint8_t*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    auto s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!memcmp(s->Name, ".text", 6)) { g_textBeg = s->VirtualAddress; g_textEnd = s->VirtualAddress + s->Misc.VirtualSize; }
        if (!memcmp(s->Name, ".rdata", 7)) { g_rdBeg = s->VirtualAddress; g_rdEnd = s->VirtualAddress + s->Misc.VirtualSize; }
    }
}
static uint8_t* Scan(const char* sig) {
    std::vector<int> p;
    for (const char* c = sig; *c;) {
        while (*c == ' ') c++;
        if (!*c) break;
        if (*c == '?') { p.push_back(-1); while (*c == '?') c++; }
        else { p.push_back((int)strtol(c, nullptr, 16)); c += 2; }
    }
    if (p.empty() || p[0] < 0 || !g_textEnd) return nullptr;
    uint8_t* b = g_base + g_textBeg; uint8_t* e = g_base + g_textEnd - p.size();
    uint8_t first = (uint8_t)p[0];
    for (uint8_t* x = b; x < e; x++) {
        x = (uint8_t*)memchr(x, first, e - x); if (!x) return nullptr;
        size_t i = 1; for (; i < p.size(); i++) if (p[i] >= 0 && x[i] != p[i]) break;
        if (i == p.size()) return x;
    }
    return nullptr;
}
static uint8_t* Rip(uint8_t* ins, int dispOff, int len) { return ins + len + *(int32_t*)(ins + dispOff); }

// ---------------------------------------------------------------- console variables (UE 5.6 layout, checked on the exe)
// IConsoleManager: slot 24 FindConsoleVariable(Name, bTrackFrequentCalls)
// IConsoleObject:  slot 3  GetFlags
// IConsoleVariable: slot 21 Set(Value, SetBy, Tag), slot 25 GetFloat
static void** g_cmSingleton;  // &IConsoleManager::Singleton
static const uint32_t ECVF_ReadOnly = 0x4, ECVF_SetByConsole = 0x0E000000;
typedef void* (*FindCVarFn)(void*, const wchar_t*, bool);
typedef uint32_t (*GetFlagsFn)(void*);
typedef void (*SetFn)(void*, const wchar_t*, uint32_t, uint64_t);
typedef float (*GetFloatFn)(void*);
static void** VT(void* o) { return *(void***)o; }

static void* FindCVar(const char* name) {
    if (!g_cmSingleton || !*g_cmSingleton) return nullptr;
    void* cm = *g_cmSingleton;
    std::wstring w = Widen(name);
    return ((FindCVarFn)VT(cm)[24])(cm, w.c_str(), false);
}
enum SetResult { SR_OK, SR_MISSING, SR_READONLY };
static SetResult SetCVar(const char* name, const std::string& value, bool quiet = false) {
    void* v = FindCVar(name);
    if (!v) return SR_MISSING;
    uint32_t flags = ((GetFlagsFn)VT(v)[3])(v);
    float before = ((GetFloatFn)VT(v)[25])(v);
    if (flags & ECVF_ReadOnly) {
        if (!quiet) Log("cvar %s=%s: read-only while the game runs (stays %g); put it in [StartupCVars]", name, value.c_str(), before);
        return SR_READONLY;
    }
    std::wstring w = Widen(value);
    ((SetFn)VT(v)[21])(v, w.c_str(), ECVF_SetByConsole, 0);
    if (!quiet) Log("cvar %s: %g -> %g", name, before, ((GetFloatFn)VT(v)[25])(v));
    return SR_OK;
}

static bool CheckConsoleManager() {
    void* cm = *g_cmSingleton;
    if (!cm) { Log("engine: console manager not created yet"); return false; }
    // FConsoleManager::FindConsoleVariable: push rbx; sub rsp,20h; mov rax,[rcx]; call [rax+0C8h] (FindConsoleObject)
    static const uint8_t expect[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x01, 0xFF, 0x90, 0xC8, 0x00, 0x00, 0x00};
    const uint8_t* f = (const uint8_t*)VT(cm)[24];
    if ((uint8_t*)f < g_base + g_textBeg || (uint8_t*)f >= g_base + g_textEnd || memcmp(f, expect, sizeof expect)) {
        Log("engine: console manager layout differs from UE 5.6 (game updated?)"); return false;
    }
    return true;
}

// ---------------------------------------------------------------- VRAM
static int QueryVramMB() {
    wchar_t path[MAX_PATH]; GetSystemDirectoryW(path, MAX_PATH); wcscat(path, L"\\dxgi.dll");
    HMODULE h = LoadLibraryW(path); if (!h) return 0;
    typedef HRESULT(WINAPI * CF)(REFIID, void**);
    CF cf = (CF)GetProcAddress(h, "CreateDXGIFactory1"); if (!cf) return 0;
    IDXGIFactory1* f = nullptr; if (FAILED(cf(__uuidof(IDXGIFactory1), (void**)&f))) return 0;
    size_t best = 0; IDXGIAdapter1* a; char name[128] = "";
    for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && d.DedicatedVideoMemory > best) {
            best = d.DedicatedVideoMemory; g_vendor = d.VendorId == 0x10DE ? 'N' : d.VendorId == 0x1002 ? 'A' : d.VendorId == 0x8086 ? 'I' : g_vendor; WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, 0, 0);
        }
        a->Release();
    }
    f->Release();
    int mb = (int)(best >> 20);
    Log("gpu: %s, %d MB of video memory -> texture pool %d MB", name, mb, PoolFromVram(mb));
    return mb;
}

// ---------------------------------------------------------------- free async (IAT hook of VirtualFree in the exe)
typedef BOOL(WINAPI* VirtualFreeFn)(LPVOID, SIZE_T, DWORD);
static VirtualFreeFn g_realVirtualFree;
static CRITICAL_SECTION g_freeCs; static HANDLE g_freeEvent;
static std::vector<void*> g_freeQueue; static size_t g_freePending, g_freeMin, g_freeMaxPending;
static volatile LONG64 g_freeCount, g_freeBytes;

static BOOL WINAPI HkVirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    if (type == MEM_RELEASE && size == 0 && addr) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.AllocationBase == addr && mbi.RegionSize >= g_freeMin) {
            // the whole reservation: sum its regions
            size_t total = 0; uint8_t* p = (uint8_t*)addr;
            while (VirtualQuery(p, &mbi, sizeof mbi) && mbi.AllocationBase == addr) { total += mbi.RegionSize; p += mbi.RegionSize; }
            EnterCriticalSection(&g_freeCs);
            if (g_freePending + total <= g_freeMaxPending) {
                g_freeQueue.push_back(addr); g_freePending += total;
                LeaveCriticalSection(&g_freeCs);
                InterlockedIncrement64(&g_freeCount); InterlockedAdd64(&g_freeBytes, (LONG64)total);
                SetEvent(g_freeEvent);
                return TRUE;
            }
            LeaveCriticalSection(&g_freeCs);
        }
    }
    return g_realVirtualFree(addr, size, type);
}
static DWORD WINAPI FreeThread(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        WaitForSingleObject(g_freeEvent, INFINITE);
        for (;;) {
            EnterCriticalSection(&g_freeCs);
            if (g_freeQueue.empty()) { g_freePending = 0; LeaveCriticalSection(&g_freeCs); break; }
            void* a = g_freeQueue.back(); g_freeQueue.pop_back();
            LeaveCriticalSection(&g_freeCs);
            MEMORY_BASIC_INFORMATION mbi; size_t total = 0; uint8_t* p = (uint8_t*)a;
            while (VirtualQuery(p, &mbi, sizeof mbi) && mbi.AllocationBase == a) { total += mbi.RegionSize; p += mbi.RegionSize; }
            g_realVirtualFree(a, 0, MEM_RELEASE);
            EnterCriticalSection(&g_freeCs); g_freePending = g_freePending > total ? g_freePending - total : 0; LeaveCriticalSection(&g_freeCs);
        }
    }
}
static bool HookIat(const char* dll, const char* fn, void* hook, void** orig) {
    auto nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    auto& dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return false;
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(g_base + dd.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char*)(g_base + imp->Name), dll)) continue;
        auto names = (IMAGE_THUNK_DATA*)(g_base + imp->OriginalFirstThunk);
        auto addrs = (IMAGE_THUNK_DATA*)(g_base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto ibn = (IMAGE_IMPORT_BY_NAME*)(g_base + names->u1.AddressOfData);
            if (strcmp((char*)ibn->Name, fn)) continue;
            DWORD old; if (!VirtualProtect(&addrs->u1.Function, 8, PAGE_READWRITE, &old)) return false;
            *orig = (void*)addrs->u1.Function; addrs->u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&addrs->u1.Function, 8, old, &old);
            return true;
        }
    }
    return false;
}


// ---------------------------------------------------------------- display info cache (1.43, idea from Ultra+ DisplayMetricsStutterFix)
// When the game or its UI asks for display information, the engine asks Windows for every display device and display mode.
// Each of those calls goes into the kernel (win32u) and can take milliseconds. The answers only change when the monitor setup
// changes, so they are remembered; the cache is emptied when the current mode or the desktop size of any monitor changes.
typedef BOOL(WINAPI* EnumDisplaySettingsWFn)(LPCWSTR, DWORD, DEVMODEW*);
typedef BOOL(WINAPI* EnumDisplayDevicesWFn)(LPCWSTR, DWORD, PDISPLAY_DEVICEW, DWORD);
static EnumDisplaySettingsWFn g_realEds; static EnumDisplayDevicesWFn g_realEdd;
static CRITICAL_SECTION g_dcCs;
struct DcMode { BOOL ok; DEVMODEW dm; };
struct DcDev { BOOL ok; DISPLAY_DEVICEW dd; };
static std::map<std::wstring, DcMode> g_dcModes;   // key: device + mode number
static std::map<std::wstring, DcDev> g_dcDevs;     // key: device + index + flags
static std::map<std::wstring, std::wstring> g_dcCur; // device -> last current-mode signature
static LONG64 g_dcSig;                              // desktop size signature
static bool g_dcOn; static volatile LONG g_dcCalls, g_dcHits; static volatile LONG64 g_dcRealQpc;
static void DcCheckDesktop() {   // under g_dcCs
    LONG64 s = ((LONG64)GetSystemMetrics(SM_CXVIRTUALSCREEN) << 32) ^ ((LONG64)GetSystemMetrics(SM_CYVIRTUALSCREEN) << 16)
             ^ GetSystemMetrics(SM_CMONITORS) ^ ((LONG64)GetSystemMetrics(SM_XVIRTUALSCREEN) << 48);
    if (s != g_dcSig) { g_dcSig = s; g_dcModes.clear(); g_dcDevs.clear(); }
}
static BOOL WINAPI HkEnumDisplaySettingsW(LPCWSTR dev, DWORD mode, DEVMODEW* dm) {
    if (!dm || dm->dmSize < sizeof(DEVMODEW) - sizeof(dm->dmPanningWidth) * 2) return g_realEds(dev, mode, dm);
    InterlockedIncrement(&g_dcCalls);
    std::wstring d = dev ? dev : L"";
    if (mode == ENUM_CURRENT_SETTINGS || mode == ENUM_REGISTRY_SETTINGS) {   // always asked of Windows (cheap, and tells a mode change)
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
        BOOL r = g_realEds(dev, mode, dm);
        QueryPerformanceCounter(&b); InterlockedAdd64(&g_dcRealQpc, b.QuadPart - a.QuadPart);
        if (r && mode == ENUM_CURRENT_SETTINGS) {
            wchar_t sig[96]; swprintf(sig, 96, L"%lux%lu@%lu %ld,%ld %lu", dm->dmPelsWidth, dm->dmPelsHeight, dm->dmDisplayFrequency,
                                      dm->dmPosition.x, dm->dmPosition.y, dm->dmBitsPerPel);
            EnterCriticalSection(&g_dcCs);
            auto it = g_dcCur.find(d);
            if (it == g_dcCur.end()) g_dcCur[d] = sig;
            else if (it->second != sig) { it->second = sig; g_dcModes.clear(); g_dcDevs.clear(); }
            LeaveCriticalSection(&g_dcCs);
        }
        return r;
    }
    wchar_t k[16]; swprintf(k, 16, L"|%lu", mode); std::wstring key = d + k;
    WORD want = dm->dmSize, extra = dm->dmDriverExtra;
    EnterCriticalSection(&g_dcCs);
    DcCheckDesktop();
    auto it = g_dcModes.find(key);
    if (it != g_dcModes.end() && extra == 0) {
        BOOL ok = it->second.ok;
        if (ok) { memcpy(dm, &it->second.dm, std::min<size_t>(want, sizeof(DEVMODEW))); dm->dmSize = want; dm->dmDriverExtra = 0; }
        LeaveCriticalSection(&g_dcCs); InterlockedIncrement(&g_dcHits);
        if (!ok) SetLastError(ERROR_NO_MORE_FILES);
        return ok;
    }
    LeaveCriticalSection(&g_dcCs);
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    BOOL r = g_realEds(dev, mode, dm);
    QueryPerformanceCounter(&b); InterlockedAdd64(&g_dcRealQpc, b.QuadPart - a.QuadPart);
    if (extra == 0 && want >= sizeof(DEVMODEW)) {
        DcMode m; m.ok = r; memset(&m.dm, 0, sizeof m.dm); if (r) memcpy(&m.dm, dm, sizeof(DEVMODEW));
        EnterCriticalSection(&g_dcCs); if (g_dcModes.size() < 20000) g_dcModes[key] = m; LeaveCriticalSection(&g_dcCs);
    }
    return r;
}
static BOOL WINAPI HkEnumDisplayDevicesW(LPCWSTR dev, DWORD idx, PDISPLAY_DEVICEW dd, DWORD flags) {
    if (!dd || dd->cb != sizeof(DISPLAY_DEVICEW)) return g_realEdd(dev, idx, dd, flags);
    InterlockedIncrement(&g_dcCalls);
    wchar_t k[32]; swprintf(k, 32, L"|%lu|%lu", idx, flags); std::wstring key = std::wstring(dev ? dev : L"") + k;
    EnterCriticalSection(&g_dcCs);
    DcCheckDesktop();
    auto it = g_dcDevs.find(key);
    if (it != g_dcDevs.end()) {
        BOOL ok = it->second.ok; if (ok) *dd = it->second.dd;
        LeaveCriticalSection(&g_dcCs); InterlockedIncrement(&g_dcHits);
        return ok;
    }
    LeaveCriticalSection(&g_dcCs);
    LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
    BOOL r = g_realEdd(dev, idx, dd, flags);
    QueryPerformanceCounter(&b); InterlockedAdd64(&g_dcRealQpc, b.QuadPart - a.QuadPart);
    DcDev v; v.ok = r; if (r) v.dd = *dd; else memset(&v.dd, 0, sizeof v.dd);
    EnterCriticalSection(&g_dcCs); if (g_dcDevs.size() < 4096) g_dcDevs[key] = v; LeaveCriticalSection(&g_dcCs);
    return r;
}
static void InstallDisplayCache() {
    if (!On("DisplayCache")) return;
    InitializeCriticalSection(&g_dcCs);
    HMODULE u = GetModuleHandleW(L"user32.dll"); if (!u) u = LoadLibraryW(L"user32.dll");
    g_realEds = (EnumDisplaySettingsWFn)GetProcAddress(u, "EnumDisplaySettingsW");
    g_realEdd = (EnumDisplayDevicesWFn)GetProcAddress(u, "EnumDisplayDevicesW");
    if (!g_realEds || !g_realEdd) { Log("display cache: user32 functions not found, off"); return; }
    int n = 0; void* o = nullptr;
    if (HookIat("USER32.dll", "EnumDisplaySettingsW", (void*)&HkEnumDisplaySettingsW, &o)) { if (o) g_realEds = (EnumDisplaySettingsWFn)o; n++; }
    o = nullptr;
    if (HookIat("USER32.dll", "EnumDisplayDevicesW", (void*)&HkEnumDisplayDevicesW, &o)) { if (o) g_realEdd = (EnumDisplayDevicesWFn)o; n++; }
    g_dcOn = n > 0;
    Log("display cache: %d of 2 display queries cached (monitor and mode lists are remembered until the display setup changes)", n);
}
static void DisplayCacheReport(double sec) {   // from the worker, about once a minute
    if (!g_dcOn) return;
    LONG c = InterlockedExchange(&g_dcCalls, 0), h = InterlockedExchange(&g_dcHits, 0);
    LONG64 q = InterlockedExchange64(&g_dcRealQpc, 0);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    if (c) Log("display cache: %ld display queries in the last %.0f s, %ld answered from the cache, %.1f ms spent in Windows", c, sec, h, q * 1000.0 / f.QuadPart);
}


static bool g_uplus, g_uplusSf;
// ---------------------------------------------------------------- engine fixes (1.48): the stutter fixes of UltraPlusStutterFix,
// rebuilt here so players get them without Ultra+. Every patch checks the exact bytes first and is skipped when they differ
// (game update) or when UltraPlusStutterFix is installed (it applies its own version).
static bool PatchBytes(uint32_t rva, const uint8_t* expect, size_t n, const uint8_t* repl, size_t rn, size_t at) {
    uint8_t* p = g_base + rva;
    if ((size_t)(p - g_base) < g_textBeg || (size_t)(p - g_base) + n > g_textEnd) return false;
    if (memcmp(p, expect, n)) return false;
    DWORD old; if (!VirtualProtect(p + at, rn, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(p + at, repl, rn);
    VirtualProtect(p + at, rn, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p + at, rn);
    return true;
}
static uint8_t* AllocNear(size_t size) {   // executable memory within +-2 GB of the exe, for call stubs
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity;
    auto nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    uintptr_t start = ((uintptr_t)g_base + nt->OptionalHeader.SizeOfImage + gran) & ~(gran - 1);
    for (uintptr_t a = start; a < (uintptr_t)g_base + 0x70000000; a += gran) {
        void* p = VirtualAlloc((void*)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return (uint8_t*)p;
    }
    return nullptr;
}
typedef void* (*DfResizeFn)(void*, void*, uint32_t, const wchar_t*);
static DfResizeFn g_dfResize; static CRITICAL_SECTION g_dfCs; static std::map<void*, uint32_t> g_dfKept; static volatile LONG g_dfSaved;
static void* HkDfResize(void* gb, void* buf, uint32_t bytes, const wchar_t* name) {
    EnterCriticalSection(&g_dfCs);
    uint32_t& kept = g_dfKept[buf];
    uint32_t use = bytes;
    if (kept > bytes && bytes >= kept / 4) { use = kept; InterlockedIncrement(&g_dfSaved); }   // keep the bigger buffer
    kept = use;
    LeaveCriticalSection(&g_dfCs);
    return g_dfResize(gb, buf, use, name);
}

// 4. (1.49) virtual texture transcode retirement: the render thread's virtual texture update retires finished transcode
//    tasks every frame (freeing their staging memory). On a frame that is already long, that work is held for the next
//    frames (at most VtRetireMaxDefer in a row), so it does not land on top of a spike. Same work, a few frames later.
typedef void (*VtRetireFn)(void*, void*, void*);
static VtRetireFn g_vtRetire; static int g_vtMaxDefer = 4, g_vtBusyMs = 12; static volatile LONG g_vtDeferRun, g_vtDeferred, g_vtCalls;
static volatile LONG64 g_vtQpc, g_vtMaxQpc;
static void HkVtRetire(void* a, void* b, void* c) {
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    LONG64 gt = g_lastTickQpc;
    double sinceGt = gt ? double(q.QuadPart - gt) * 1000.0 / g_qpf.QuadPart : 0;
    if (gt && sinceGt > g_vtBusyMs && sinceGt < 1000 && g_vtDeferRun < g_vtMaxDefer) { g_vtDeferRun++; InterlockedIncrement(&g_vtDeferred); return; }
    g_vtDeferRun = 0;
    g_vtRetire(a, b, c);
    LARGE_INTEGER e; QueryPerformanceCounter(&e);
    LONG64 d = e.QuadPart - q.QuadPart;
    InterlockedAdd64(&g_vtQpc, d); if (d > g_vtMaxQpc) g_vtMaxQpc = d; InterlockedIncrement(&g_vtCalls);
}
static bool RedirectCall(uint32_t site, uint32_t target, void* hook) {   // call rel32 at site (to target) -> hook, via a stub near the exe
    uint8_t* p = g_base + site;
    if ((size_t)site < g_textBeg || (size_t)site + 5 > g_textEnd || p[0] != 0xE8) return false;
    if ((uint32_t)(p + 5 + *(int32_t*)(p + 1) - g_base) != target) return false;
    uint8_t* stub = AllocNear(16); if (!stub) return false;
    stub[0] = 0x48; stub[1] = 0xB8; *(uint64_t*)(stub + 2) = (uint64_t)hook; stub[10] = 0xFF; stub[11] = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), stub, 12);
    DWORD old; if (!VirtualProtect(p + 1, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    InterlockedExchange((volatile LONG*)(p + 1), (LONG)(int32_t)((intptr_t)stub - (intptr_t)(p + 5)));
    VirtualProtect(p + 1, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), p + 1, 4);
    return true;
}

// 5. (1.49) light function materials kept loaded: materials used as light functions (flickering lamps, projected light
//    patterns) are unloaded by the garbage collector when their area goes and loaded and set up again when it returns.
//    This finds them among the loaded objects a little per frame and marks them as roots (the engine's own flag set
//    function, the same as UObject::AddToRoot), so they stay in memory. Costs a few MB at most.
static const uint32_t kGUObjectArray = 0xB593770, kSetItemFlags = 0x16DBAD0, kFNameCtor = 0x1553980;
static const uint32_t kRootSet = 0x40000000;
typedef void (*SetItemFlagsFn)(void*, uint32_t);
typedef void* (*FNameCtorFn)(uint64_t*, const wchar_t*, int);
static bool g_lfpOn; static uint64_t g_fnMaterial, g_fnMaterialInst; static int g_lfpDomainOff = -1, g_lfpParentOff = -1;
static int g_lfpCursor, g_lfpPinned, g_lfpMax = 4000, g_lfpPerTick = 3000; static double g_lfpScanMs;
static std::set<void*> g_lfpSet;
static int FindPropOffset(void* cls, const wchar_t* name) {   // walk the class and its parents' ChildProperties
    uint64_t fn = 0; ((FNameCtorFn)(g_base + kFNameCtor))(&fn, name, 1);
    if (!fn) return -1;
    for (uint8_t* c = (uint8_t*)cls; c; c = *(uint8_t**)(c + 0x40))
        for (uint8_t* f = *(uint8_t**)(c + 0x50); f; f = *(uint8_t**)(f + 0x18))
            if (*(uint64_t*)(f + 0x20) == fn) return *(int32_t*)(f + 0x44);
    return -1;
}
static bool IsA(void* obj, uint64_t clsName, void** hitCls) {
    uint8_t* c = *(uint8_t**)((uint8_t*)obj + 0x10);
    for (int d = 0; c && d < 16; d++, c = *(uint8_t**)(c + 0x40))
        if (*(uint64_t*)(c + 0x18) == clsName) { if (hitCls) *hitCls = c; return true; }
    return false;
}
static void InstallLightFunctionPins() {
    if (!On("EngineFixes") || Num("EngineFixes", "LightFunctionPins", 1) == 0 || g_uplusSf) return;
    // verify the flag function (prologue + lock + test of the root/keep flags) and the object array layout
    static const uint8_t e[] = {0x40, 0x53, 0x56, 0x48, 0x83, 0xEC, 0x48, 0x48, 0x8B, 0xD9};
    static const uint8_t e2[] = {0x8B, 0x43, 0x08, 0xA9, 0x00, 0x00, 0x50, 0x6E};
    if (memcmp(g_base + kSetItemFlags, e, sizeof e) || memcmp(g_base + kSetItemFlags + 0x1E, e2, sizeof e2)) { Log("engine fixes: light function pins: engine code differs (game updated?), skipped"); return; }
    uint8_t* fc = g_base + kFNameCtor;
    if ((size_t)kFNameCtor < g_textBeg || (size_t)kFNameCtor >= g_textEnd) { Log("engine fixes: light function pins: name function not found, skipped"); return; }
    (void)fc;
    g_lfpMax = (int)Num("EngineFixes", "LightFunctionPinsMax", 4000);
    g_lfpOn = true;
    Log("engine fixes: light function materials will be kept loaded (found a little per frame after the first world loads)");
}
static void LfpTick() {   // game thread, between frames: no garbage collection is running
    if (!g_lfpOn) return;
    LARGE_INTEGER a; QueryPerformanceCounter(&a);
    uint8_t* arr = g_base + kGUObjectArray;
    uint8_t** chunks = *(uint8_t***)(arr + 0x10);
    int num = *(int32_t*)(arr + 0x24), nchunks = *(int32_t*)(arr + 0x2C);
    if (!chunks || num <= 0 || nchunks <= 0 || num > nchunks * 65536) return;
    if (!g_fnMaterial) {
        ((FNameCtorFn)(g_base + kFNameCtor))(&g_fnMaterial, L"Material", 1);
        ((FNameCtorFn)(g_base + kFNameCtor))(&g_fnMaterialInst, L"MaterialInstance", 1);
        if (!g_fnMaterial || !g_fnMaterialInst) { g_lfpOn = false; Log("engine fixes: light function pins: class names not found, off"); return; }
    }
    for (int n = 0; n < g_lfpPerTick; n++) {
        if (g_lfpCursor >= num) { g_lfpCursor = 0; break; }
        int i = g_lfpCursor++;
        uint8_t* chunk = chunks[i >> 16]; if (!chunk) continue;
        uint8_t* item = chunk + (size_t)(i & 0xFFFF) * 0x18;
        void* obj = *(void**)item; if (!obj) continue;
        uint32_t iflags = *(uint32_t*)(item + 8);
        if (iflags & (kRootSet | 0x80000000u | 0x10000000u | 0x00200000u | 0x00400000u | 0x08000000u | 0x04000000u)) continue;  // root, pending construction, unreachable, garbage, loading, async
        void* cls = nullptr;
        bool lf = false;
        if (IsA(obj, g_fnMaterial, &cls)) {
            if (g_lfpDomainOff < 0) g_lfpDomainOff = FindPropOffset(cls, L"MaterialDomain");
            if (g_lfpDomainOff > 0) lf = *((uint8_t*)obj + g_lfpDomainOff) == 2;   // MD_LightFunction
        } else if (IsA(obj, g_fnMaterialInst, &cls)) {
            if (g_lfpParentOff < 0) g_lfpParentOff = FindPropOffset(cls, L"Parent");
            if (g_lfpDomainOff > 0 && g_lfpParentOff > 0) {
                void* p = *(void**)((uint8_t*)obj + g_lfpParentOff);
                for (int d = 0; p && d < 8; d++) {
                    if (IsA(p, g_fnMaterial, nullptr)) { lf = *((uint8_t*)p + g_lfpDomainOff) == 2; break; }
                    if (!IsA(p, g_fnMaterialInst, nullptr)) break;
                    p = *(void**)((uint8_t*)p + g_lfpParentOff);
                }
            }
        }
        if (!lf || g_lfpPinned >= g_lfpMax || g_lfpSet.count(obj)) continue;
        {   // 1.70b: never pin anything that lives inside a map/sublevel package (it kept rooms from unloading -> "Couldn't find ULevel" hang)
            bool inMap = false; uint8_t* o = *(uint8_t**)((uint8_t*)obj + 0x20); std::string last;
            for (int d = 0; o && d < 16; d++, o = *(uint8_t**)(o + 0x20)) { last = NameOf(o + 0x18); if (last == "PersistentLevel") inMap = true; }
            if (inMap || last.rfind("/Game/Maps", 0) == 0 || last.find("/Maps/") != std::string::npos) { g_lfpSet.insert(obj); continue; }
        }
        ((SetItemFlagsFn)(g_base + kSetItemFlags))(item, kRootSet);
        g_lfpSet.insert(obj); g_lfpPinned++;
        if (g_lfpPinned <= 3 || g_lfpPinned % 50 == 0) Log("engine fixes: light function materials kept loaded: %d", g_lfpPinned);
    }
    LARGE_INTEGER b; QueryPerformanceCounter(&b);
    g_lfpScanMs += double(b.QuadPart - a.QuadPart) * 1000.0 / g_qpf.QuadPart;
}

// (1.51) diagnosis: list the game's scene capture components (second cameras that render a separate image: mirrors,
//    screens, reflections). Logs each one once with its owner, image size and capture flags, so the capture behind the
//    post-door render thread hitches can be identified. Read only: nothing is changed.
static const uint32_t kFNameToString = 0x15648A0;
struct FStr { wchar_t* d; int32_t n, m; };
typedef FStr* (*FNameToStrFn)(const void*, FStr*);
static std::string NameOf(const void* fnameAddr) {
    FStr s = {nullptr, 0, 0};
    ((FNameToStrFn)(g_base + kFNameToString))(fnameAddr, &s);
    std::string r;
    if (s.d && s.n > 0 && s.n < 512) for (int i = 0; i < s.n && s.d[i]; i++) r += (s.d[i] < 128 ? (char)s.d[i] : '?');
    return r;   // the engine string is left allocated (a few bytes per capture, logged once)
}
static bool g_scOn; static uint64_t g_fnSceneCap, g_fnRT2D; static int g_scCursor, g_scFound;
static std::set<void*> g_scSet;
static void* FindPropField(void* cls, const wchar_t* name) {
    uint64_t fn = 0; ((FNameCtorFn)(g_base + kFNameCtor))(&fn, name, 1);
    if (!fn) return nullptr;
    for (uint8_t* c = (uint8_t*)cls; c; c = *(uint8_t**)(c + 0x40))
        for (uint8_t* f = *(uint8_t**)(c + 0x50); f; f = *(uint8_t**)(f + 0x18))
            if (*(uint64_t*)(f + 0x20) == fn) return f;
    return nullptr;
}
static int ReadBoolProp(void* obj, void* cls, const wchar_t* name) {   // -1 = not found
    uint8_t* f = (uint8_t*)FindPropField(cls, name); if (!f) return -1;
    int off = *(int32_t*)(f + 0x44);
    uint8_t fs = f[0x70], bo = f[0x71], bm = f[0x72], fm = f[0x73];
    uint8_t v = *((uint8_t*)obj + off + (fs == 1 && bo < 8 ? bo : 0));
    if (fs == 1 && bm && bm == fm && (bm & (bm - 1)) == 0) return (v & bm) ? 1 : 0;
    return v ? 1 : 0;
}
static int ReadIntProp(void* obj, void* cls, const wchar_t* name, int size) {
    uint8_t* f = (uint8_t*)FindPropField(cls, name); if (!f) return -9999;
    uint8_t* p = (uint8_t*)obj + *(int32_t*)(f + 0x44);
    return size == 1 ? *p : *(int32_t*)p;
}
static void InstallSceneCaptureDiag() {
    if (Num("Diag", "SceneCaptures", 0) == 0) return;
    if ((size_t)kFNameToString < g_textBeg || (size_t)kFNameToString >= g_textEnd || memcmp(g_base + kFNameToString, "\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18\x57", 11)) { Log("diag: scene captures: engine code differs, skipped"); return; }
    g_scOn = true; Log("diag: scene capture components will be listed as they load");
}
static void ScTick() {
    if (!g_scOn) return;
    uint8_t* arr = g_base + kGUObjectArray;
    uint8_t** chunks = *(uint8_t***)(arr + 0x10);
    int num = *(int32_t*)(arr + 0x24), nchunks = *(int32_t*)(arr + 0x2C);
    if (!chunks || num <= 0 || nchunks <= 0 || num > nchunks * 65536) return;
    if (!g_fnSceneCap) {
        ((FNameCtorFn)(g_base + kFNameCtor))(&g_fnSceneCap, L"SceneCaptureComponent", 1);
        ((FNameCtorFn)(g_base + kFNameCtor))(&g_fnRT2D, L"TextureRenderTarget2D", 1);
        if (!g_fnSceneCap) { g_scOn = false; return; }
    }
    for (int n = 0; n < 3000; n++) {
        if (g_scCursor >= num) { g_scCursor = 0; break; }
        int i = g_scCursor++;
        uint8_t* chunk = chunks[i >> 16]; if (!chunk) continue;
        uint8_t* item = chunk + (size_t)(i & 0xFFFF) * 0x18;
        void* obj = *(void**)item; if (!obj) continue;
        uint32_t iflags = *(uint32_t*)(item + 8);
        if (iflags & (0x10000000u | 0x00200000u | 0x00400000u | 0x08000000u | 0x04000000u)) continue;
        void* cls = nullptr;
        if (!IsA(obj, g_fnSceneCap, &cls) || g_scSet.count(obj)) continue;
        void* realCls = *(void**)((uint8_t*)obj + 0x10);
        std::string nm = NameOf((uint8_t*)obj + 0x18), cn = NameOf((uint8_t*)realCls + 0x18);
        if (nm.rfind("Default__", 0) == 0) { g_scSet.insert(obj); continue; }   // class default object
        g_scSet.insert(obj); g_scFound++;
        std::string owner;
        uint8_t* o = *(uint8_t**)((uint8_t*)obj + 0x20);
        for (int d = 0; o && d < 3; d++, o = *(uint8_t**)(o + 0x20)) { if (d) owner += " < "; owner += NameOf(o + 0x18); }
        int every = ReadBoolProp(obj, realCls, L"bCaptureEveryFrame"), move = ReadBoolProp(obj, realCls, L"bCaptureOnMovement");
        int src = ReadIntProp(obj, realCls, L"CaptureSource", 1);
        int sx = -1, sy = -1; std::string tn = "none";
        uint8_t* tf = (uint8_t*)FindPropField(realCls, L"TextureTarget");
        if (tf) {
            void* tex = *(void**)((uint8_t*)obj + *(int32_t*)(tf + 0x44));
            if (tex) {
                void* tc = *(void**)((uint8_t*)tex + 0x10);
                tn = NameOf((uint8_t*)tex + 0x18);
                sx = ReadIntProp(tex, tc, L"SizeX", 4); sy = ReadIntProp(tex, tc, L"SizeY", 4);
            }
        }
        Log("diag: scene capture #%d %s (%s) owner %s | every frame %d, on movement %d, source %d, target %s %dx%d",
            g_scFound, nm.c_str(), cn.c_str(), owner.c_str(), every, move, src, tn.c_str(), sx, sy);
    }
}

static void EngineFixesReport() {   // once a minute from the worker
    if (g_vtRetire) {
        LONG c = InterlockedExchange(&g_vtCalls, 0), dfr = InterlockedExchange(&g_vtDeferred, 0);
        LONG64 q = InterlockedExchange64(&g_vtQpc, 0), mx = InterlockedExchange64(&g_vtMaxQpc, 0);
        if (c) Log("engine fixes: virtual texture retire %ld calls, %.1f ms total, longest %.2f ms, %ld held to a calmer frame", c, q * 1000.0 / g_qpf.QuadPart, mx * 1000.0 / g_qpf.QuadPart, dfr);
    }
    if (g_lfpOn) { Log("engine fixes: light function materials kept loaded: %d (scan %.1f ms in the last minute)", g_lfpPinned, g_lfpScanMs); g_lfpScanMs = 0; }
}
typedef void (*UpCleanupFn)(void*, uint64_t, uint64_t);
static UpCleanupFn g_upCleanup; static uint64_t g_upKeep = 3600;
static void HkUploadCleanup(void* pool, uint64_t frames, uint64_t force) { g_upCleanup(pool, frames < g_upKeep ? g_upKeep : frames, force); }
static void InstallEngineFixes() {
    if (!On("EngineFixes")) return;
    if (g_uplusSf) { Log("engine fixes: UltraPlusStutterFix is installed and applies its own versions, ours stay off"); return; }
    int n = 0, want = 0;
    // 1. pooled render targets: the engine frees one after 2 unused frames and recreates it when the pass comes back
    //    (scene captures, post effects). Keep it for N frames (cmp r9d,2 -> N), the same peak memory.
    if (Num("EngineFixes", "RenderTargetKeepFrames", 120) > 2) {
        want++;
        int f = std::min(127, (int)Num("EngineFixes", "RenderTargetKeepFrames", 120));
        static const uint8_t e[] = {0x44, 0x8B, 0x4A, 0x6C, 0x41, 0x83, 0xF9, 0x02, 0x76};
        uint8_t r = (uint8_t)f;
        if (PatchBytes(0x337A130, e, sizeof e, &r, 1, 7)) { n++; Log("engine fixes: pooled render targets kept for %d unused frames (game: 2)", f); }
        else Log("engine fixes: render target pool code differs (game updated?), skipped");
    }
    // 2. upload memory: empty big upload blocks were given back after 20 frames and requested again at the next streaming
    //    burst (a D3D12 heap creation each; at 200+ fps 20 frames are 0.1 s, so the burst after a door re-creates them).
    //    The cleanup call gets N frames instead (1.50: through a small wrapper, so more than 127 frames are possible).
    if (Num("EngineFixes", "UploadKeepFrames", 3600) > 20) {
        want++;
        g_upKeep = (uint64_t)Num("EngineFixes", "UploadKeepFrames", 3600);
        static const uint8_t e[] = {0x48, 0x8D, 0x8F, 0xE8, 0x00, 0x00, 0x00, 0x41, 0x8D, 0x50, 0x14, 0xE8};
        if (!memcmp(g_base + 0x3141D16, e, sizeof e) && RedirectCall(0x3141D21, 0x3164F70, (void*)&HkUploadCleanup)) {
            g_upCleanup = (UpCleanupFn)(g_base + 0x3164F70); n++;
            Log("engine fixes: empty upload blocks kept for %llu frames (game: 20)", (unsigned long long)g_upKeep);
        } else Log("engine fixes: upload block code differs (game updated?), skipped");
    }
    // 3. distance field object buffers (Lumen): re-made each time the object count crosses a power of two, both ways.
    //    Keep the bigger buffer until use drops below a quarter (the two resize calls go through a small wrapper).
    if (Num("EngineFixes", "DistanceFieldBufferKeep", 1) != 0) {
        want++;
        const uint32_t sites[2] = {0x27C831F, 0x27C833D}; const uint32_t target = 0x33A0C50;
        bool ok = true;
        for (uint32_t s : sites) {
            uint8_t* p = g_base + s;
            if (p[0] != 0xE8 || (uint32_t)(p + 5 + *(int32_t*)(p + 1) - g_base) != target) ok = false;
        }
        static const uint8_t fe[] = {0x48, 0x8B, 0xC4, 0x48, 0x83, 0xEC, 0x58, 0x41, 0xC1, 0xE8, 0x04};
        if (ok && memcmp(g_base + target, fe, sizeof fe)) ok = false;
        uint8_t* stub = ok ? AllocNear(64) : nullptr;
        if (ok && stub) {
            InitializeCriticalSection(&g_dfCs);
            g_dfResize = (DfResizeFn)(g_base + target);
            stub[0] = 0x48; stub[1] = 0xB8; *(uint64_t*)(stub + 2) = (uint64_t)&HkDfResize; stub[10] = 0xFF; stub[11] = 0xE0;
            FlushInstructionCache(GetCurrentProcess(), stub, 12);
            int done = 0;
            for (uint32_t s : sites) {
                uint8_t* p = g_base + s;
                int32_t rel = (int32_t)((intptr_t)stub - (intptr_t)(p + 5));
                DWORD old;
                if (VirtualProtect(p + 1, 4, PAGE_EXECUTE_READWRITE, &old)) {
                    InterlockedExchange((volatile LONG*)(p + 1), rel);   // aligned or not, a single 4-byte store
                    VirtualProtect(p + 1, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), p + 1, 4); done++;
                }
            }
            if (done == 2) { n++; Log("engine fixes: Lumen distance field object buffers keep their size until use drops to a quarter"); }
            else Log("engine fixes: distance field buffer patch incomplete (%d of 2)", done);
        } else Log("engine fixes: distance field buffer code differs (game updated?) or no memory near the exe, skipped");
    }
    if (Num("EngineFixes", "VtRetireDefer", 1) != 0) {
        want++;
        g_vtMaxDefer = (int)Num("EngineFixes", "VtRetireMaxDefer", 4); g_vtBusyMs = (int)Num("EngineFixes", "VtRetireBusyMs", 12);
        static const uint8_t e[] = {0x48, 0x8B, 0x09, 0x4C, 0x8D, 0x41, 0x10, 0x48, 0x81, 0xC1, 0xE0, 0x00, 0x00, 0x00, 0xE8};
        g_vtRetire = (VtRetireFn)(g_base + 0x47BBFD0);
        if (!memcmp(g_base + 0x4799318, e, sizeof e) && RedirectCall(0x4799326, 0x47BBFD0, (void*)&HkVtRetire)) { n++; Log("engine fixes: virtual texture transcode retire held on long frames (up to %d frames)", g_vtMaxDefer); }
        else { g_vtRetire = nullptr; Log("engine fixes: virtual texture retire code differs (game updated?), skipped"); }
    }
    Log("engine fixes: %d of %d applied", n, want);
    InstallLightFunctionPins();
}

// ---------------------------------------------------------------- prewarm (1.35): learn which parts of the .ucas paks each
// loading screen reads, then read them into the Windows file cache in the background at the next game start
typedef HANDLE(WINAPI* CreateFileWFn)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE(WINAPI* CreateFile2Fn)(LPCWSTR, DWORD, DWORD, DWORD, LPCREATEFILE2_EXTENDED_PARAMETERS);
typedef BOOL(WINAPI* ReadFileFn)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static CreateFileWFn g_realCreateFileW; static CreateFile2Fn g_realCreateFile2; static ReadFileFn g_realReadFile;
static const int kPwFiles = 96;
static HANDLE volatile g_pwH[kPwFiles];          // newest open handle of each .ucas file
static std::wstring g_pwPath[kPwFiles];
static volatile LONG g_pwN, g_pwUnbuffered;  // (unbuffered: not detectable without CreateFile hooks, stays 0)
static CRITICAL_SECTION g_pwCs;
struct PwRec { LONG64 qpc; int file; DWORD g0, g1; };   // 1 MB granules g0..g1
static const LONG64 kPwRing = 1 << 18; static PwRec* g_pwRing; static volatile LONG64 g_pwW;
static volatile LONG64 g_pwFrom, g_pwUntil;
static HANDLE g_pwEvent; static bool g_pwOn; static double g_pwMaxMB = 8192, g_pwDelay = 5;

static bool IsUcas(LPCWSTR p) { size_t n = p ? wcslen(p) : 0; return n > 5 && !_wcsicmp(p + n - 5, L".ucas"); }
// 1.36: no CreateFile hooks. ReadFile looks each new handle up once (GetFinalPathNameByHandleW) and caches the answer.
static const int kPwHandles = 512;
static HANDLE volatile g_pwSeenH[kPwHandles]; static volatile LONG g_pwSeenFile[kPwHandles];   // file slot, or -1 = not a pak
static volatile LONG g_pwSeenN;
static int PwFileOf(HANDLE h) {
    LONG n = g_pwSeenN; if (n > kPwHandles) n = kPwHandles;
    for (LONG i = 0; i < n; i++) if (g_pwSeenH[i] == h) return g_pwSeenFile[i];
    wchar_t p[1024]; DWORD len = GetFinalPathNameByHandleW(h, p, 1023, FILE_NAME_NORMALIZED);
    int slot = -1;
    if (len && len < 1023 && IsUcas(p)) {
        EnterCriticalSection(&g_pwCs);
        for (int i = 0; i < g_pwN; i++) if (!_wcsicmp(g_pwPath[i].c_str(), p)) { slot = i; break; }
        if (slot < 0 && g_pwN < kPwFiles) { slot = g_pwN; g_pwPath[slot] = p; MemoryBarrier(); InterlockedIncrement(&g_pwN); }
        LeaveCriticalSection(&g_pwCs);
    }
    LONG i = InterlockedIncrement(&g_pwSeenN) - 1;
    if (i < kPwHandles) { g_pwSeenFile[i] = slot; MemoryBarrier(); g_pwSeenH[i] = h; }
    return slot;
}
static volatile LONG64 g_pakBytes;   // 1.59: pak bytes read (busy signal for the capture deferral)
static BOOL WINAPI HkReadFile(HANDLE h, LPVOID b, DWORD n, LPDWORD rd, LPOVERLAPPED ov) {
    if (ov && n >= 4096 && g_pwRing) {
        int f = PwFileOf(h);
        if (f >= 0) {
            InterlockedAdd64(&g_pakBytes, n);
            ULONG64 off = ((ULONG64)ov->OffsetHigh << 32) | ov->Offset;
            LARGE_INTEGER q; QueryPerformanceCounter(&q);
            LONG64 w = InterlockedIncrement64(&g_pwW) - 1;
            PwRec& r = g_pwRing[w & (kPwRing - 1)];
            r.file = f; r.g0 = (DWORD)(off >> 20); r.g1 = (DWORD)((off + n - 1) >> 20); r.qpc = q.QuadPart;
        }
    }
    return g_realReadFile(h, b, n, rd, ov);
}
// the tick saw a blocked frame (loading screen): learn the pak reads from just before it until 10 s after it
static void PwOnBlocked(LONG64 from) {
    if (!g_pwOn) return;
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    g_pwFrom = from - g_qpf.QuadPart / 2; g_pwUntil = q.QuadPart + g_qpf.QuadPart * 10;
    SetEvent(g_pwEvent);
}

static std::map<std::wstring, std::vector<uint8_t>> g_pwLearned;   // full path -> 1 MB granule bitmap
static size_t PwCount(const std::vector<uint8_t>& v) { size_t n = 0; for (auto x : v) n += x; return n; }
static void PwLoad() {
    std::string s; if (!ReadFileStr(g_dir + L"" FIX_NAME ".warm", s)) return;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p); if (e == std::string::npos) e = s.size();
        std::string line = Trim(s.substr(p, e - p)); p = e + 1;
        size_t tab = line.find('\t'); if (line.empty() || line[0] == ';' || tab == std::string::npos) continue;
        wchar_t w[1024]; int n = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)tab, w, 1023); w[n] = 0;
        std::wstring key = w; if (key.size() > 1 && key[0] == L'.') key = g_dir + key;   // shipped list: relative to Win64
        auto& bm = g_pwLearned[key];
        const char* c = line.c_str() + tab + 1;
        while (*c) {
            char* x; unsigned long a = strtoul(c, &x, 10), b = a; if (x == c) break; c = x;
            if (*c == '-') { b = strtoul(c + 1, &x, 10); c = x; }
            if (b < a || b > 4000000) break;
            if (bm.size() <= b) bm.resize(b + 1);
            for (unsigned long g = a; g <= b; g++) bm[g] = 1;
            if (*c == ',') c++;
        }
    }
}
static void PwSave() {
    std::string out = "; " FIX_NAME ": parts of the game paks read by loading screens (1 MB blocks). Delete this file to forget them.\n";
    for (auto& kv : g_pwLearned) {
        char p8[2048]; WideCharToMultiByte(CP_UTF8, 0, kv.first.c_str(), -1, p8, sizeof p8, 0, 0);
        out += p8; out += '\t'; bool first = true;
        auto& v = kv.second;
        for (size_t g = 0; g < v.size();) {
            if (!v[g]) { g++; continue; }
            size_t e = g; while (e + 1 < v.size() && v[e + 1]) e++;
            char b[48]; sprintf(b, e > g ? "%s%zu-%zu" : "%s%zu", first ? "" : ",", g, e); out += b; first = false; g = e + 1;
        }
        out += '\n';
    }
    WriteFileStr(g_dir + L"" FIX_NAME ".warm", out);
}
static void PwPrefetch() {
    size_t total = 0; for (auto& kv : g_pwLearned) total += PwCount(kv.second);
    if (!total) { Log("prewarm: nothing learned yet (it learns at each loading screen and pre-reads it at the next start)"); return; }
    if (g_pwUnbuffered) { Log("prewarm: the game reads its paks without the Windows cache, pre-reading would not help, skipped"); return; }
    size_t cap = (size_t)std::min(g_pwMaxMB, (double)RamGB() * 1024 / 4);
    Log("prewarm: pre-reading %zu MB of %zu learned pak blocks (cap %zu MB) at background priority", std::min(total, cap), total, cap);
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    double t0 = NowSec(); size_t done = 0; int files = 0;
    std::vector<char> buf(1 << 20);
    for (auto& kv : g_pwLearned) {
        if (done >= cap) break;
        HANDLE h = g_realCreateFileW(kv.first.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        files++;
        auto& v = kv.second;
        for (size_t g = 0; g < v.size() && done < cap; g++) {
            if (!v[g]) continue;
            OVERLAPPED o = {}; ULONG64 off = (ULONG64)g << 20; o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32);
            DWORD rd = 0;
            if (!g_realReadFile(h, buf.data(), (DWORD)buf.size(), &rd, &o) || !rd) continue;
            done++;
        }
        CloseHandle(h);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    Log("prewarm: %zu MB from %d pak files now in the Windows cache (%.1f s)", done, files, NowSec() - t0);
}
static DWORD WINAPI PwThread(void*) {
    PwLoad();
    // wait for the game to open its paks (and the menu to settle), then pre-read
    while (NowSec() < g_pwDelay) Sleep(250);
    for (int i = 0; i < g_pwN; i++) {   // learned names from another install path: match by file name
        std::wstring nm = g_pwPath[i].substr(g_pwPath[i].find_last_of(L"\\/") + 1);
        for (auto it = g_pwLearned.begin(); it != g_pwLearned.end(); ++it) {
            std::wstring ln = it->first.substr(it->first.find_last_of(L"\\/") + 1);
            if (!_wcsicmp(ln.c_str(), nm.c_str()) && _wcsicmp(it->first.c_str(), g_pwPath[i].c_str())) {
                auto v = it->second; g_pwLearned.erase(it); g_pwLearned[g_pwPath[i]] = v; break;
            }
        }
    }
    Log("prewarm: ready (%ld pak files seen so far)", g_pwN);
    PwPrefetch();
    LONG64 scan = g_pwW; bool active = false; size_t newG = 0; std::set<std::pair<int, DWORD>> seen;
    for (;;) {
        bool ev = WaitForSingleObject(g_pwEvent, 1000) == WAIT_OBJECT_0;
        LONG64 w = g_pwW, from = g_pwFrom, until = g_pwUntil;
        LONG64 start = ev ? std::max<LONG64>(0, w - kPwRing) : std::max<LONG64>(scan, w - kPwRing);
        if (ev) active = true;
        if (active) {
            for (LONG64 i = start; i < w; i++) {
                PwRec r = g_pwRing[i & (kPwRing - 1)];
                if (r.qpc < from || r.qpc >= until || r.file < 0 || r.file >= g_pwN || r.g1 < r.g0 || r.g1 - r.g0 > 64) continue;
                auto& v = g_pwLearned[g_pwPath[r.file]];
                if (v.size() <= r.g1) v.resize(r.g1 + 1);
                for (DWORD g = r.g0; g <= r.g1; g++) { seen.insert({r.file, g}); if (!v[g]) { v[g] = 1; newG++; } }
            }
        }
        scan = w;
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        if (active && q.QuadPart > until) {
            active = false;
            size_t total = 0; for (auto& kv : g_pwLearned) total += PwCount(kv.second);
            Log("prewarm: this loading read %zu MB of paks, %zu MB of it new (total learned %zu MB)", seen.size(), newG, total);
            if (newG) PwSave();
            newG = 0; seen.clear();
        }
    }
}
static void InstallPrewarm() {
    g_pwOn = On("Prewarm"); if (!g_pwOn) { Log("prewarm: off in the ini"); return; }
    g_pwMaxMB = Num("Prewarm", "MaxMB", 16384); g_pwDelay = Num("Prewarm", "StartDelaySec", 5);
    InitializeCriticalSection(&g_pwCs); g_pwEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_pwRing = (PwRec*)VirtualAlloc(nullptr, sizeof(PwRec) * kPwRing, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    g_realCreateFileW = (CreateFileWFn)GetProcAddress(k, "CreateFileW"); g_realCreateFile2 = (CreateFile2Fn)GetProcAddress(k, "CreateFile2");
    g_realReadFile = (ReadFileFn)GetProcAddress(k, "ReadFile");
    void* o = nullptr; bool ok = true;
    if (HookIat("KERNEL32.dll", "ReadFile", (void*)&HkReadFile, &o) && o) g_realReadFile = (ReadFileFn)o; else ok = false;
    if (!ok) { Log("prewarm: file imports not found, off"); g_pwOn = false; return; }
    CloseHandle(CreateThread(nullptr, 0, PwThread, nullptr, 0, nullptr));
    Log("prewarm: learning pak reads of loading screens (file %s.warm), max %.0f MB pre-read per start", FIX_NAME, g_pwMaxMB);
}

// ---------------------------------------------------------------- engine tick (vtable hook of UGameEngine::Tick)
typedef void (*TickFn)(void*, float, bool);
static TickFn g_origTick;
static DWORD g_gameThreadId;
static uint64_t g_frame;

// frame statistics
static std::vector<float> g_frameMs;     // frames since last summary
static int g_hitches, g_hitchLines; static float g_worst;
static double g_hitchMs = 25, g_summarySec = 60, g_maxHitchLines = 300;
static double g_lastSummary;

// adaptive streaming
static double g_fixedMs = 0, g_fixedActorsMs = 2.5;
static bool g_adaptive; static double g_share = 0.45, g_minMs = 1.5, g_maxMs = 8, g_loadMs = 25;
static double g_ema = 0, g_backoffUntil = 0, g_loadingUntil = 0, g_lastBudgetSet = 0, g_curBudget = -1;
static bool g_loading;
static bool g_budgetCvarsOk = true;
static bool g_gcOnLoading = false; static std::string g_gcInterval = "600";

static std::vector<KV> g_pending;        // cvars not registered yet
static double g_nextRetry; static int g_retries;
static int g_applied, g_total;

// ---------------------------------------------------------------- living with other mods (1.44): Ultra+ (UE4SS) and others
// Ultra+ is detected in ue4ss\Mods. Settings that Ultra+ manages are left to it, and any engine setting of this mod that
// another mod changes later is left to that mod: this mod never sets it again (no tug of war, which is itself a stutter).
static std::set<std::string> g_uplusSkip;
struct Owned { std::string k; double v; bool gone; std::string sv; int reapplied; };
static std::set<std::string> g_enforce;   // user-choice image settings: put back when the game's quality presets reset them
static std::vector<Owned> g_owned; static double g_nextOwnCheck; static int g_ownLost;
static bool ModEnabled(const std::wstring& mods, const wchar_t* name) {
    std::wstring d = mods + name;
    if (GetFileAttributesW(d.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    if (GetFileAttributesW((d + L"\\enabled.txt").c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    std::string t; if (!ReadFileStr(mods + L"mods.txt", t)) return false;
    std::string n = Lower(Narrow(name)); std::string lt = Lower(t);
    size_t p = lt.find(n); if (p == std::string::npos) return false;
    size_t e = lt.find('\n', p); std::string line = lt.substr(p, e == std::string::npos ? std::string::npos : e - p);
    return line.find(": 1") != std::string::npos || line.find(":1") != std::string::npos;
}
static void DetectUltraPlus() {
    {
        std::string list = "r.filmgrain,r.motionblurquality,r.motionblur.max,r.motionblur.amount,r.scenecolorfringequality,r.maxanisotropy";
        if (Section* sec = Sec("UltraPlus")) for (auto& kv : sec->items) if (Lower(kv.k) == "keepimagechoices") list = Lower(kv.v);
        size_t a = 0;
        while (a <= list.size()) {
            size_t b = list.find(',', a); if (b == std::string::npos) b = list.size();
            std::string x = list.substr(a, b - a); x.erase(std::remove(x.begin(), x.end(), ' '), x.end());
            if (!x.empty()) g_enforce.insert(x);
            a = b + 1;
        }
    }
    int mode = (int)Num("UltraPlus", "Mode", 1);
    std::wstring mods = g_dir + L"ue4ss\\Mods\\";
    // 1.55: UE4SS only runs if its loader is in the game folder (dwmapi.dll or xinput1_3.dll); without it Ultra+ is off
    if (GetFileAttributesW((g_dir + L"dwmapi.dll").c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((g_dir + L"xinput1_3.dll").c_str()) == INVALID_FILE_ATTRIBUTES) mode = 0;
    g_uplus = mode != 0 && ModEnabled(mods, L"UltraPlusExtensions");
    g_uplusSf = mode != 0 && ModEnabled(mods, L"UltraPlusStutterFix");
    if (!g_uplus && !g_uplusSf) return;
    std::string list = "t.streamline.reflex.enable,t.streamline.reflex.mode,r.vsync,r.oneframethreadlag,r.mipmaplodbias,r.lightmaxdrawdistancescale,wp.runtime.overrideruntimespatialhashloadingrange,r.fog,r.volumetricfog";
    if (Section* sec = Sec("UltraPlus")) for (auto& kv : sec->items) if (Lower(kv.k) == "leavetoultraplus") list = Lower(kv.v);
    size_t a = 0;
    while (a <= list.size()) {
        size_t b = list.find(',', a); if (b == std::string::npos) b = list.size();
        std::string x = list.substr(a, b - a); x.erase(std::remove(x.begin(), x.end(), ' '), x.end());
        if (!x.empty()) g_uplusSkip.insert(x);
        a = b + 1;
    }
    Log("ultra+: found (%s%s): %zu settings it manages are left to it, D3D12/PSO fixes stay with Ultra+/SCSKiller%s",
        g_uplus ? "UltraPlusExtensions" : "", g_uplusSf ? (g_uplus ? " + UltraPlusStutterFix" : "UltraPlusStutterFix") : "", g_uplusSkip.size(),
        g_uplusSf ? ", display cache off (Ultra+ has its own)" : "");
    if (g_uplusSf) SetIniVal("DisplayCache", "Enable", "0");
}
// ---------------------------------------------------------------- low-latency frame cap (1.47)
// t.MaxFPS is enforced by NVIDIA Reflex's own sleep when Reflex is on (t.Streamline.Reflex.HandleMaxTickRate=1): the wait
// happens before the game reads input, the lowest-latency way. With frame generation the cap counts rendered frames, so
// it is divided by (generated + 1) to keep the screen output just under the monitor's refresh (G-SYNC/VRR range).
static int g_vrrBase, g_vrrSet = -1;
// 1.63 [TraversalCap]: while the game streams an area (pak reads or a level load just ended) the frame cap is lowered for a
// few seconds, so the CPU has spare time each frame and the area's loading work fits without a long frame.
static bool g_travOn, g_travActive, g_travLog = true; static int g_travFps; static double g_travUntil, g_travBusyBytes = 4.0 * 1048576, g_travHold = 3.0;
static double g_travStart; static int g_travCount;
static int g_travRef, g_capNow, g_travStep = 10; static double g_travStepSec = 0.1;   // 1.65: gradual ramp (Step fps every StepMs)
static double CVarNum(const char* n, double def) { void* c = FindCVar(n); return c ? ((GetFloatFn)VT(c)[25])(c) : def; }
static void VrrUpdate() {
    int base = g_vrrBase;
    if (g_travOn && g_capNow > 0) base = (g_vrrBase <= 0 && g_capNow >= g_travRef) ? 0 : g_capNow;
    if (!g_cmSingleton) return;
    if (base <= 0) {   // no cap wanted (limit off and no traversal cap): undo ours if one is set
        if (g_vrrSet > 0) { SetCVar("t.MaxFPS", "0", true); g_vrrSet = -1; }
        return;
    }
    int mult = 1; const char* fg = "off";
    if (CVarNum("r.Streamline.DLSSG.Enable", 0) > 0) { mult = 1 + std::max(1, (int)CVarNum("r.Streamline.DLSSG.FramesToGenerate", 1)); fg = "DLSS FG"; }
    else if (CVarNum("r.FidelityFX.FI.Enabled", 0) > 0) { mult = 2; fg = "FSR FG"; }
    else if (CVarNum("r.XeFG.Enabled", 0) > 0) { mult = 2; fg = "XeSS FG"; }
    int cap = base / mult;
    static int reapplied = 0;
    if (g_vrrSet > 0 && cap == g_vrrSet) {
        double cur = CVarNum("t.MaxFPS", cap);
        if (fabs(cur - cap) < 0.5 || reapplied >= 10) return;
        reapplied++;
        Log("fps limit: the game changed t.MaxFPS to %g, set back to %d (set the game's own frame limit to Unlimited)", cur, cap);
        g_vrrSet = -1;
    }
    if (cap == g_vrrSet) return;
    char b[16]; sprintf(b, "%d", cap);
    if (SetCVar("t.MaxFPS", b, true) != SR_OK) return;
    g_vrrSet = cap;
    if (g_travCount > 0) return;   // ramp steps are logged by the traversal tick
    bool reflex = CVarNum("t.Streamline.Reflex.Enable", 0) > 0;
    Log("fps limit: %d rendered fps (frame generation %s, x%d = %d on screen), limiter: %s", cap, fg, mult, cap * mult,
        reflex ? "NVIDIA Reflex (low latency)" : "engine (turn Reflex on in the game for lower latency)");
}
static bool ParseNum(const std::string& v, double& out) { char* e = nullptr; out = strtod(v.c_str(), &e); return e && e != v.c_str() && *e == 0; }
static void CheckOwned(double now) {   // game thread, every 5 s
    for (auto& o : g_owned) {
        if (o.gone) continue;
        void* c = FindCVar(o.k.c_str()); if (!c) continue;
        double cur = ((GetFloatFn)VT(c)[25])(c);
        if (fabs(cur - o.v) > 1e-3 * std::max(1.0, fabs(o.v))) {
            if (g_enforce.count(Lower(o.k)) && o.reapplied < 50) {
                o.reapplied++;
                ((SetFn)VT(c)[21])(c, Widen(o.sv).c_str(), ECVF_SetByConsole, 0);
                if (o.reapplied <= 3) Log("cvar %s was reset by the game (%g -> %g), put back to %s", o.k.c_str(), o.v, cur, o.sv.c_str());
                continue;
            }
            o.gone = true; g_ownLost++;
            Log("cvar %s was changed by the game or another mod (%g -> %g): left to it, not set again", o.k.c_str(), o.v, cur);
        }
    }
}
static std::string ResolveValue(const KV& kv) {
    if (Lower(kv.v) == "auto") return AutoValue(kv.k, g_vramMB);
    return kv.v;
}
static void ApplyList(std::vector<KV>& list, bool final) {
    std::vector<KV> left;
    for (auto& kv : list) {
        std::string v = ResolveValue(kv);
        if (v.empty()) {
            if (final) Log("cvar %s=auto: game value kept on this PC", kv.k.c_str()); else left.push_back(kv);
            continue;
        }
        if (g_uplusSkip.count(Lower(kv.k))) { Log("cvar %s: left to Ultra+", kv.k.c_str()); continue; }
        SetResult r = SetCVar(kv.k.c_str(), v);
        if (r == SR_OK) {
            g_applied++;
            double d; void* c = FindCVar(kv.k.c_str());
            std::string lk = Lower(kv.k);
            bool selfWritten = lk == "gc.timebetweenpurgingpendingkillobjects" || lk == "s.asyncloadingtimelimit" || lk == "s.levelstreamingactorsupdatetimelimit" || lk == "t.maxfps";
            if (!selfWritten && ParseNum(v, d) && c) g_owned.push_back({kv.k, ((GetFloatFn)VT(c)[25])(c), false, v, 0});
        }
        else if (r == SR_MISSING) { if (final) Log("cvar %s: not in this game, skipped", kv.k.c_str()); else left.push_back(kv); }
    }
    list.swap(left);
}
static void SetBudget(double ms) {
    if (g_curBudget >= 0 && fabs(ms - g_curBudget) < 0.25) return;
    if (g_curBudget >= 0) if (void* c = FindCVar("s.AsyncLoadingTimeLimit")) {
        double cur = ((GetFloatFn)VT(c)[25])(c);
        if (fabs(cur - g_curBudget) > 0.02) {
            g_budgetCvarsOk = false;
            Log("adaptive streaming: s.AsyncLoadingTimeLimit was changed by another mod (%.2f -> %.2f): left to it, adaptive budget off", g_curBudget, cur);
            return;
        }
    }
    char b[32]; sprintf(b, "%.2f", ms);
    bool ok = SetCVar("s.AsyncLoadingTimeLimit", b, true) == SR_OK;
    char b2[32]; sprintf(b2, "%.2f", (g_fixedMs > 0 && fabs(ms - g_fixedMs) < 0.01) ? g_fixedActorsMs : std::max(1.0, ms * 0.5));
    SetCVar("s.LevelStreamingActorsUpdateTimeLimit", b2, true);
    if (!ok) { g_budgetCvarsOk = false; Log("adaptive streaming: s.AsyncLoadingTimeLimit unavailable, off"); }
    g_curBudget = ms;
}


// ---------------------------------------------------------------- hitch profiler (samples the game thread)
struct Sample { LONG64 qpc; int n; int t; int nx; uint32_t rva[24]; uint64_t ext[6]; };
static const int kRing = 65536;
static Sample* g_ring; static volatile LONG g_ringHead;
static HANDLE g_gtHandle; static HANDLE g_profThreads[3]; static const char* g_profNames[3] = {"GT", "RT", "RHI"}; static bool g_prof; static int g_profReports, g_profMax = 200, g_profTop = 12;
static double g_profIntervalMs = 1.0;

// CPU time of every thread of the process, snapshotted every 250 ms, to see who works during a blocked frame
struct TSnap { LONG64 qpc; ULONG64 ioRead, ioOps; int n; DWORD tid[512]; ULONG64 cpu[512]; };
static const int kSnaps = 256; static TSnap* g_snaps; static volatile LONG g_snapHead = -1;
static std::vector<std::pair<DWORD, HANDLE>> g_thrH;
static HANDLE ThrHandle(DWORD tid) {
    for (auto& p : g_thrH) if (p.first == tid) return p.second;
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    g_thrH.push_back({tid, h}); return h;
}
static void TakeSnap(TSnap& sn) {
    sn.n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = {}; te.dwSize = sizeof te; DWORD pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(snap, &te); ok && sn.n < 512; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE h = ThrHandle(te.th32ThreadID); if (!h) continue;
        FILETIME c, e, k, u;
        if (!GetThreadTimes(h, &c, &e, &k, &u)) continue;
        sn.tid[sn.n] = te.th32ThreadID;
        sn.cpu[sn.n++] = (((ULONG64)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONG64)u.dwHighDateTime << 32) | u.dwLowDateTime);
    }
    CloseHandle(snap);
    IO_COUNTERS io = {}; GetProcessIoCounters(GetCurrentProcess(), &io); sn.ioRead = io.ReadTransferCount; sn.ioOps = io.ReadOperationCount;
    LARGE_INTEGER q; QueryPerformanceCounter(&q); sn.qpc = q.QuadPart;
}
static CRITICAL_SECTION g_snapCs;
static void ThreadCpuReport(LONG64 from, double ms) {
    if (!g_snaps || g_snapHead < 0) return;
    EnterCriticalSection(&g_snapCs);
    const TSnap* a = nullptr;
    for (int k = 0; k < kSnaps; k++) {
        const TSnap& s = g_snaps[(g_snapHead - k + kSnaps * 1000) % kSnaps];
        if (s.qpc && s.qpc <= from) { a = &s; break; }
    }
    static TSnap now; TakeSnap(now);
    if (!a) { LeaveCriticalSection(&g_snapCs); Log("threads cpu: no snapshot before the block"); return; }
    double wall = double(now.qpc - a->qpc) * 1000.0 / g_qpf.QuadPart;
    typedef HRESULT(WINAPI * GTD)(HANDLE, PWSTR*);
    static auto gtd = (GTD)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    struct G { std::string name; double ms; int n; }; std::vector<G> g; double total = 0;
    for (int i = 0; i < now.n; i++) {
        ULONG64 before = 0; bool found = false;
        for (int j = 0; j < a->n; j++) if (a->tid[j] == now.tid[i]) { before = a->cpu[j]; found = true; break; }
        double d = (now.cpu[i] - before) / 10000.0; if (!found) d = now.cpu[i] / 10000.0;
        if (d < 0.5) continue;
        total += d;
        std::string nm = "?";
        HANDLE h = ThrHandle(now.tid[i]); PWSTR w = nullptr;
        if (gtd && h && SUCCEEDED(gtd(h, &w)) && w) {
            char b[96]; WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof b, 0, 0); LocalFree(w); nm = b;
            while (!nm.empty() && (isdigit((unsigned char)nm.back()) || nm.back() == '#' || nm.back() == ' ' || nm.back() == '_' || nm.back() == '-')) nm.pop_back();
            if (nm.empty()) nm = "?";
        }
        if (nm == "?") { char b[24]; sprintf(b, "tid%lu", now.tid[i]); nm = b; }
        bool m = false; for (auto& x : g) if (x.name == nm) { x.ms += d; x.n++; m = true; break; }
        if (!m) g.push_back({nm, d, 1});
    }
    std::sort(g.begin(), g.end(), [](const G& x, const G& y) { return x.ms > y.ms; });
    std::string line; char b[160];
    for (size_t i = 0; i < g.size() && i < 14; i++) { sprintf(b, " | %s x%d: %.0f ms", g[i].name.c_str(), g[i].n, g[i].ms); line += b; }
    LeaveCriticalSection(&g_snapCs);  // g_thrH (thread handles) is shared with the snapshot thread
    Log("threads cpu over %.0f ms (%.1f cores busy on average), disk/cache reads %.0f MB in %llu reads%s", wall, total / std::max(1.0, wall),
        (now.ioRead - a->ioRead) / 1048576.0, (unsigned long long)(now.ioOps - a->ioOps), line.c_str());
}
static DWORD WINAPI SnapThread(void*) {
    for (;;) {
        Sleep(50);
        EnterCriticalSection(&g_snapCs);
        LONG i = (g_snapHead + 1) % kSnaps;
        TakeSnap(g_snaps[i]); g_snapHead = i;
        LeaveCriticalSection(&g_snapCs);
    }
}
// 1.57: stack bounds of each sampled thread (from its TEB), so the unwinder never reads outside the thread's stack
typedef LONG (WINAPI *NtQIT)(HANDLE, int, PVOID, ULONG, PULONG);
struct TBI { LONG ExitStatus; PVOID TebBaseAddress; PVOID UniqueProcess, UniqueThread; ULONG_PTR AffinityMask; LONG Priority, BasePriority; };
static bool StackBounds(HANDLE h, uint64_t* lo, uint64_t* hi) {
    static NtQIT q = (NtQIT)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    TBI bi = {}; if (!q || q(h, 0, &bi, sizeof bi, nullptr) < 0 || !bi.TebBaseAddress) return false;
    NT_TIB* tib = (NT_TIB*)bi.TebBaseAddress;
    *hi = (uint64_t)tib->StackBase; *lo = (uint64_t)tib->StackLimit;
    return *hi > *lo;
}
static volatile bool g_profArmed = true;
static DWORD WINAPI ProfThread(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    uint64_t exeBase = (uint64_t)g_base;
    for (;;) {
        Sleep((DWORD)std::max(1.0, g_profIntervalMs));
        if (!g_profArmed) continue;
        for (int th = 0; th < 3; th++) {
        HANDLE hth = th == 0 ? g_gtHandle : g_profThreads[th];
        if (!hth) continue;
        uint64_t slo = 0, shi = 0;
        if (!StackBounds(hth, &slo, &shi)) continue;
        if (SuspendThread(hth) == (DWORD)-1) continue;
        CONTEXT ctx; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        Sample sm; sm.n = 0; sm.nx = 0;
        sm.t = th;
        if (GetThreadContext(hth, &ctx)) {
            for (int f = 0; f < 24 && ctx.Rip; f++) {
                if (ctx.Rsp < slo || ctx.Rsp + 512 > shi) break;   // outside the thread's committed stack: stop
                DWORD64 ib = 0;
                PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(ctx.Rip, &ib, nullptr);
                if (ib == exeBase && rf && sm.n < 24) sm.rva[sm.n++] = rf->BeginAddress;
                else if (ib != exeBase) {
                    if (f == 0 && sm.n < 24) sm.rva[sm.n++] = 0xFFFFFFFF;  // outside the exe (driver, OS)
                    if (sm.nx < 6 && sm.n <= 1) sm.ext[sm.nx++] = ctx.Rip;  // module frames above the first exe frame
                }
                if (!rf) { if (f > 0) break; ctx.Rip = *(DWORD64*)ctx.Rsp; ctx.Rsp += 8; continue; }
                PVOID hd; DWORD64 est;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, ctx.Rip, rf, &ctx, &hd, &est, nullptr);
            }
        }
        ResumeThread(hth);
        LARGE_INTEGER q; QueryPerformanceCounter(&q); sm.qpc = q.QuadPart;
        LONG i = InterlockedIncrement(&g_ringHead) % kRing;
        g_ring[i] = sm;
        }
    }
}
static void StartProfiler() {
    if (!g_prof) return;
    if (Num("Profiler", "StartAfterLoad", 1) != 0) g_profArmed = false;   // 1.57: menus/startup not sampled (shader compiling there)
    g_ring = (Sample*)VirtualAlloc(nullptr, sizeof(Sample) * kRing, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_gtHandle,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    CloseHandle(CreateThread(nullptr, 0, ProfThread, nullptr, 0, nullptr));
    InitializeCriticalSection(&g_snapCs);
    g_snaps = (TSnap*)VirtualAlloc(nullptr, sizeof(TSnap) * kSnaps, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (g_snaps) CloseHandle(CreateThread(nullptr, 0, SnapThread, nullptr, 0, nullptr));
    Log("profiler: sampling the game thread every %.1f ms, report for each hitch", g_profIntervalMs);
}
static void ProfileThreadReport(int th, LONG64 from, LONG64 to, double ms);
static void ProfileReport(LONG64 from, LONG64 to, double ms) {
    if (!g_prof || !g_ring || g_profReports >= g_profMax) return;
    g_profReports++;
    for (int th = 0; th < 3; th++) ProfileThreadReport(th, from, to, ms);
}
static void ProfileThreadReport(int th, LONG64 from, LONG64 to, double ms) {
    struct C { uint32_t rva; int incl, self; };
    static C c[1024]; int nc = 0, total = 0;
    LONG head = g_ringHead;
    for (int k = 0; k < kRing; k++) {
        const Sample& sm = g_ring[(head - k + kRing) % kRing];
        if (sm.qpc < from) { if (sm.qpc) break; else continue; }
        if (sm.qpc > to || sm.t != th) continue;
        total++;
        for (int f = 0; f < sm.n; f++) {
            bool dup = false; for (int g = 0; g < f; g++) if (sm.rva[g] == sm.rva[f]) dup = true;
            if (dup) continue;
            int j = 0; for (; j < nc; j++) if (c[j].rva == sm.rva[f]) break;
            if (j == nc) { if (nc == 1024) continue; c[nc++] = {sm.rva[f], 0, 0}; }
            c[j].incl++; if (f == 0) c[j].self++;
        }
    }
    if (!total) return;
    std::sort(c, c + nc, [](const C& a, const C& b) { return a.incl > b.incl; });
    std::string line; char b[64];
    for (int j = 0; j < nc && j < g_profTop; j++) { sprintf(b, " %x:%d%%", c[j].rva, c[j].incl * 100 / total); line += b; }
    std::sort(c, c + nc, [](const C& a, const C& b) { return a.self > b.self; });
    std::string self;
    for (int j = 0; j < nc && j < 5 && c[j].self; j++) { sprintf(b, " %x:%d%%", c[j].rva, c[j].self * 100 / total); self += b; }
    // modules outside the exe (driver / OS), by name
    struct M { HMODULE h; int n; }; M mods[16]; int nm = 0;
    for (int k = 0; k < kRing; k++) {
        const Sample& sm = g_ring[(head - k + kRing) % kRing];
        if (sm.qpc < from) { if (sm.qpc) break; else continue; }
        if (sm.qpc > to || sm.t != th) continue;
        HMODULE seen[6]; int ns = 0;
        for (int x = 0; x < sm.nx; x++) {
            HMODULE hm = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)sm.ext[x], &hm);
            bool dup = false; for (int y = 0; y < ns; y++) if (seen[y] == hm) dup = true;
            if (dup) continue; seen[ns++] = hm;
            int j = 0; for (; j < nm; j++) if (mods[j].h == hm) break;
            if (j == nm) { if (nm == 16) continue; mods[nm++] = {hm, 0}; }
            mods[j].n++;
        }
    }
    std::sort(mods, mods + nm, [](const M& a, const M& b) { return a.n > b.n; });
    std::string ml;
    for (int j = 0; j < nm && j < 5; j++) {
        char nmb[MAX_PATH] = "?";
        if (mods[j].h) { GetModuleFileNameA(mods[j].h, nmb, MAX_PATH); }
        const char* bn = strrchr(nmb, '\\'); bn = bn ? bn + 1 : nmb;
        sprintf(b, " %s:%d%%", bn, mods[j].n * 100 / total); ml += b;
    }
    Log("profile %s: %.1f ms, %d samples | inclusive%s | self%s | modules%s", g_profNames[th], ms, total, line.c_str(), self.c_str(), ml.c_str());
}

// most frequent full game-thread stacks (exe frames, innermost first) during a blocked frame
static void GtStacks(LONG64 from, LONG64 to) {
    if (!g_ring) return;
    struct St { uint32_t r[24]; int n, c; }; std::vector<St> v; int total = 0;
    LONG head = g_ringHead;
    for (int k = 0; k < kRing; k++) {
        const Sample& sm = g_ring[(head - k + kRing) % kRing];
        if (sm.qpc < from) { if (sm.qpc) break; else continue; }
        if (sm.qpc > to || sm.t != 0) continue;
        total++;
        bool m = false;
        for (auto& x : v) if (x.n == sm.n && !memcmp(x.r, sm.rva, sm.n * 4)) { x.c++; m = true; break; }
        if (!m && v.size() < 4096) { St x; x.n = sm.n; x.c = 1; memcpy(x.r, sm.rva, sm.n * 4); v.push_back(x); }
    }
    std::sort(v.begin(), v.end(), [](const St& a, const St& b) { return a.c > b.c; });
    for (size_t i = 0; i < v.size() && i < 4; i++) {
        std::string l; char b[16];
        for (int f = 0; f < v[i].n; f++) { sprintf(b, " %x", v[i].r[f]); l += b; }
        Log("GT stack %d%%:%s", total ? v[i].c * 100 / total : 0, l.c_str());
    }
}

// reports are written by a background thread, so the game thread doesn't pay for them in the next frame
struct Rep { LONG64 from, to; double ms; bool blocked; };
static Rep g_rep[64]; static volatile LONG g_repW, g_repR; static HANDLE g_repEv;
static DWORD WINAPI ReportThread(void*) {
    for (;;) {
        WaitForSingleObject(g_repEv, INFINITE);
        while (g_repR != g_repW) {
            Rep r = g_rep[g_repR % 64];
            Sleep(5);  // let the profiler take the samples of the frame's end
            ProfileReport(r.from, r.to, r.ms);
            if (g_prof && (r.blocked || r.ms >= 40)) GtStacks(r.from, r.to);
            if (g_prof && (r.blocked || r.ms >= 20)) ThreadCpuReport(r.from, r.ms);
            InterlockedIncrement(&g_repR);
        }
    }
}
static void QueueReport(LONG64 from, LONG64 to, double ms, bool blocked) {
    if (!g_prof || !g_ring) return;
    if (!g_repEv) { g_repEv = CreateEventW(nullptr, FALSE, FALSE, nullptr); CloseHandle(CreateThread(nullptr, 0, ReportThread, nullptr, 0, nullptr)); }
    if (g_repW - g_repR >= 64) return;
    g_rep[g_repW % 64] = {from, to, ms, blocked};
    InterlockedIncrement(&g_repW);
    SetEvent(g_repEv);
}

static void Summary(double now) {
    if (g_frameMs.empty()) return;
    std::vector<float> v = g_frameMs; std::sort(v.begin(), v.end());
    double sum = 0; for (float f : v) sum += f;
    size_t n1 = std::max<size_t>(1, v.size() / 100);
    double low = 0; for (size_t i = v.size() - n1; i < v.size(); i++) low += v[i]; low /= n1;
    double avg = sum / v.size();
    Log("summary: %zu frames, avg %.2f ms (%.0f fps), 1%% low %.2f ms, p99 %.2f ms, hitches %d (worst %.1f ms), loading budget %.2f ms, async frees %lld (%lld MB)",
        v.size(), avg, 1000.0 / avg, low, v[v.size() - n1], g_hitches, g_worst, g_curBudget,
        (long long)g_freeCount, (long long)(g_freeBytes >> 20));
    g_frameMs.clear(); g_hitches = 0; g_worst = 0; g_lastSummary = now;
}


// 1.40: [Dump] Enable=1 -> on the first engine tick (before our settings), write every console variable the game
// registered, with the game's own value, to HellraiserStutterFix.cvars.txt (names found in the exe's text).
static void DumpCVars(const char* suffix = "cvars") {
    double t0 = NowSec();
    static const char* pre[] = {"s.", "wp.", "gc.", "r.", "LevelStreaming.", "t.", "fx.", "p.", "au.", "Slate.", "D3D12.", "d3d12.", "rhi.", "RHI.", "foliage.", "grass.", "a.", "ai.", "tick.", "TaskGraph.", "Streaming.", "IoStore.", "zen.", "pso.", "Niagara.", "niagara.", "sg.", "con.", "Wwise.", "MHG.", "Inferno.", "inferno.", nullptr};
    std::set<std::wstring> seen; std::string out; int n = 0;
    uint8_t* b = g_base + g_rdBeg; uint8_t* e = g_base + g_rdEnd;
    for (uint8_t* p = b; p + 8 < e; p += 2) {
        wchar_t* w = (wchar_t*)p; int len = 0;
        while (p + 2 * len + 2 < e && len < 120) {
            wchar_t c = w[len];
            if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'_')) break;
            len++;
        }
        if (len < 4 || w[len] != 0) { if (len > 0) p += 2 * (len - 1); continue; }
        std::wstring s(w, len); p += 2 * (len - 1);
        bool ok = false;
        for (int i = 0; pre[i] && !ok; i++) { std::wstring wp = Widen(pre[i]); ok = s.compare(0, wp.size(), wp) == 0; }
        if (!ok || s.find(L'.') == std::wstring::npos || seen.count(s)) continue;
        seen.insert(s);
        void* cm = *g_cmSingleton;
        void* v = ((FindCVarFn)VT(cm)[24])(cm, s.c_str(), false);
        if (!v) continue;
        uint32_t flags = ((GetFlagsFn)VT(v)[3])(v);
        if (flags & 0x8000) continue;   // ECVF_Unregistered? skip anything odd
        float f = ((GetFloatFn)VT(v)[25])(v);
        char nm[256]; WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, nm, sizeof nm, 0, 0);
        char line[400]; snprintf(line, sizeof line, "%s=%g%s\n", nm, f, (flags & ECVF_ReadOnly) ? " ; read-only" : "");
        out += line; n++;
    }
    WriteFileStr(g_dir + L"" FIX_NAME "." + Widen(suffix) + L".txt", out);
    Log("dump: %d console variables written to " FIX_NAME ".%s.txt (%.0f ms)", n, suffix, (NowSec() - t0) * 1000);
}


// (1.59) scene capture deferral: the game's second cameras (player depth camera, item preview, etc.) render through
//    USceneCaptureComponent*::UpdateSceneCaptureContents (component vtable slot 0x640/8, seen in CaptureScene at
//    +0x3ede1b0). When that lands while a room is loading (pak reads in the last 250 ms, or a heavy last frame), the
//    render thread waits behind the loading work. The call is skipped and the camera is captured again on a calm
//    frame (at most MaxFrames later) through the engine's own CaptureScene. The images are off screen.
static const uint32_t kCaptureScene = 0x3EDE1B0, kUpdCapSlot = 0x640 / 8;
static double g_lastFrameMs, g_avgFrameMs = 5; static bool g_capOn, g_capLog; static int g_capScanned, g_capMaxDefer = 6;
static double g_capBusy = 1.6; static LONG64 g_capBusyBytes = 4 << 20;
typedef void (*UpdCapFn)(void*, void*, void*);
struct CapVt { void** vt; UpdCapFn orig; };
static CapVt g_capVt[16]; static int g_capVtN;
struct CapPending { void* obj; int32_t idx; int frames; };
static std::vector<CapPending> g_capPend; static LONG g_capDeferred, g_capCalls, g_capReplayed; static bool g_capReplaying;
static bool g_capBusyNow;
static bool ObjAlive(void* obj, int32_t idx) {
    uint8_t* arr = g_base + kGUObjectArray;
    uint8_t** chunks = *(uint8_t***)(arr + 0x10); int num = *(int32_t*)(arr + 0x24);
    if (!chunks || idx < 0 || idx >= num) return false;
    uint8_t* chunk = chunks[idx >> 16]; if (!chunk) return false;
    uint8_t* item = chunk + (size_t)(idx & 0xFFFF) * 0x18;
    if (*(void**)item != obj) return false;
    return !(*(uint32_t*)(item + 8) & (0x10000000u | 0x00200000u));
}
static void HkUpdCap(void* comp, void* scene, void* builder) {
    void** vt = *(void***)comp; UpdCapFn orig = nullptr;
    for (int i = 0; i < g_capVtN; i++) if (g_capVt[i].vt == vt) { orig = g_capVt[i].orig; break; }
    if (!orig) return;   // cannot happen: only hooked vtables land here
    InterlockedIncrement(&g_capCalls);
    if (g_capBusyNow && !g_capReplaying && GetCurrentThreadId() == g_gameThreadId) {
        for (auto& p : g_capPend) if (p.obj == comp) { if (p.frames < g_capMaxDefer) return; goto run; }
        if (g_capPend.size() < 32) {
            g_capPend.push_back({comp, *(int32_t*)((uint8_t*)comp + 0xC), 0}); InterlockedIncrement(&g_capDeferred);
            if (g_capLog) { uint8_t* o = *(uint8_t**)((uint8_t*)comp + 0x20); Log("capture: %s of %s held (frame %llu, last frame %.1f ms)", NameOf((uint8_t*)comp + 0x18).c_str(), o ? NameOf(o + 0x18).c_str() : "?", (unsigned long long)g_frame, g_lastFrameMs); }
            return;
        }
    }
run:
    for (size_t i = 0; i < g_capPend.size(); i++) if (g_capPend[i].obj == comp) { g_capPend.erase(g_capPend.begin() + i); break; }
    orig(comp, scene, builder);
}
// 1.68 StreamGuard: the UE log repeats "Couldn't find ULevel object in package" when a room is re-entered
// right after it was unloaded (package still in memory, level object gone). It can end in a hang.
// A background thread watches the UE log; the game thread then forces one garbage collection so the
// stale package is purged and the room loads again from scratch.
static double g_sgLast = -100; static volatile LONG g_sgHits = 0; static bool g_sgOn = false; static int g_sgFrames = 2; static double g_sgCool = 3;
static DWORD WINAPI SgThread(LPVOID) {
    wchar_t la[MAX_PATH]; if (!GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) return 0;
    std::wstring path = std::wstring(la) + L"\\Hellraiser\\Saved\\Logs\\Hellraiser.log";
    LONG64 pos = -1; std::string carry;
    for (;;) {
        Sleep(200);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        LARGE_INTEGER sz; if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); continue; }
        if (pos < 0 || sz.QuadPart < pos) { pos = sz.QuadPart; carry.clear(); }   // start at the end / log rotated
        if (sz.QuadPart > pos) {
            LONG64 n = std::min<LONG64>(sz.QuadPart - pos, 4 << 20);
            std::string buf((size_t)n, '\0'); LARGE_INTEGER o; o.QuadPart = pos; DWORD got = 0;
            if (SetFilePointerEx(h, o, nullptr, FILE_BEGIN) && ReadFile(h, &buf[0], (DWORD)n, &got, nullptr)) {
                buf.resize(got); pos += got;
                std::string all = carry + buf; size_t cut = all.find_last_of('\n');
                std::string done = cut == std::string::npos ? std::string() : all.substr(0, cut + 1);
                carry = cut == std::string::npos ? all : all.substr(cut + 1);
                if (carry.size() > 8192) carry.clear();
                size_t at = 0; int hits = 0; static bool named = false;
                while ((at = done.find("Couldn't find ULevel object", at)) != std::string::npos) {
                    if (!named) { size_t e = done.find('\n', at); Log("stream guard: UE log: %s", done.substr(at, std::min<size_t>(e - at, 220)).c_str()); named = true; }
                    hits++; at += 20;
                }
                if (hits) InterlockedExchangeAdd(&g_sgHits, hits);
            }
        }
        CloseHandle(h);
    }
}
static void SgTick(double now) {   // game thread
    static LONG seen = 0; static int left = 0; static double next = 0; static int episodes = 0;
    if (left > 0) { if (--left == 0) SetCVar("gc.CollectGarbageEveryFrame", "0", true); return; }
    LONG h = g_sgHits; if (h == seen || now < next) return;
    LONG n = h - seen; seen = h; next = now + g_sgCool; episodes++; g_sgLast = now;
    if (SetCVar("gc.CollectGarbageEveryFrame", "1", true) == SR_OK) { left = g_sgFrames; Log("stream guard: room stuck (%ld warnings), forcing a garbage collection to reload it (#%d)", (long)n, episodes); }
    else Log("stream guard: room stuck (%ld warnings) but gc.CollectGarbageEveryFrame could not be set", (long)n);
}

static void CapTick() {   // game thread, every engine tick
    if (!g_capOn) return;
    static LONG64 hist[64]; static LONG64 histQ[64]; static int hi;
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    hist[hi & 63] = g_pakBytes; histQ[hi & 63] = q.QuadPart; hi++;
    LONG64 old = g_pakBytes;
    for (int k = 1; k < 64 && k < hi; k++) { int j = (hi - 1 - k) & 63; if (q.QuadPart - histQ[j] > g_qpf.QuadPart / 4) break; old = hist[j]; }
    g_capBusyNow = g_loading || g_lastFrameMs > g_avgFrameMs * g_capBusy || (g_pakBytes - old) > g_capBusyBytes;
    if (!g_capPend.empty()) {
        for (auto& p : g_capPend) p.frames++;
        bool ran = false;
        for (size_t i = 0; i < g_capPend.size(); ) {
            CapPending p = g_capPend[i];
            if ((!g_capBusyNow && !ran) || p.frames > g_capMaxDefer) {
                g_capPend.erase(g_capPend.begin() + i);
                if (ObjAlive(p.obj, p.idx)) { g_capReplaying = true; ((void(*)(void*))(g_base + kCaptureScene))(p.obj); g_capReplaying = false; ran = true; InterlockedIncrement(&g_capReplayed);
                    if (g_capLog) Log("capture: %s captured %d frames later", NameOf((uint8_t*)p.obj + 0x18).c_str(), p.frames); }
            } else i++;
        }
    }
    if (g_capScanned >= 0 && g_frame > 300 && !g_loading) {   // hook the vtables of the capture component classes, a slice per tick
        uint8_t* arr = g_base + kGUObjectArray;
        uint8_t** chunks = *(uint8_t***)(arr + 0x10);
        int num = *(int32_t*)(arr + 0x24), nchunks = *(int32_t*)(arr + 0x2C);
        if (!chunks || num <= 0 || num > nchunks * 65536) return;
        if (!g_fnSceneCap) ((FNameCtorFn)(g_base + kFNameCtor))(&g_fnSceneCap, L"SceneCaptureComponent", 1);
        for (int n = 0; n < 20000 && g_capScanned < num; n++) {
            int i = g_capScanned++;
            uint8_t* chunk = chunks[i >> 16]; if (!chunk) continue;
            void* obj = *(void**)(chunk + (size_t)(i & 0xFFFF) * 0x18); if (!obj) continue;
            if (!IsA(obj, g_fnSceneCap, nullptr)) continue;
            void** vt = *(void***)obj;
            if ((uint8_t*)vt < g_base + g_rdBeg || (uint8_t*)vt >= g_base + g_rdEnd) continue;
            bool have = false; for (int k = 0; k < g_capVtN; k++) if (g_capVt[k].vt == vt) have = true;
            if (have || g_capVtN >= 16) continue;
            uint8_t* f = (uint8_t*)vt[kUpdCapSlot];
            if (f < g_base + g_textBeg || f >= g_base + g_textEnd || f == (uint8_t*)&HkUpdCap) continue;
            DWORD oldp; if (!VirtualProtect(&vt[kUpdCapSlot], 8, PAGE_READWRITE, &oldp)) continue;
            g_capVt[g_capVtN].vt = vt; g_capVt[g_capVtN].orig = (UpdCapFn)f; MemoryBarrier(); g_capVtN++;
            InterlockedExchangePointer(&vt[kUpdCapSlot], (void*)&HkUpdCap);
            VirtualProtect(&vt[kUpdCapSlot], 8, oldp, &oldp);
            uint8_t* cls = *(uint8_t**)((uint8_t*)obj + 0x10);
            Log("capture: %s cameras held while a room loads (up to %d frames)", cls ? NameOf(cls + 0x18).c_str() : "?", g_capMaxDefer);
        }
        if (g_capScanned >= num) { if (!g_capVtN) Log("capture: no capture components found yet"); g_capScanned = -1; }
    }
}
static void CapReport() { if (g_capOn && (g_capCalls || g_capDeferred)) { Log("capture: %ld captures in the last minute, %ld held, %ld made later", g_capCalls, g_capDeferred, g_capReplayed); g_capCalls = g_capDeferred = g_capReplayed = 0; } }
static void InstallCaptureDefer() {
    if (!On("CaptureDefer")) return;
    static const uint8_t e[] = {0x40, 0x53, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x48, 0x8B, 0xB9, 0xA8, 0x00, 0x00, 0x00};
    static const uint8_t e2[] = {0xFF, 0x90, 0x40, 0x06, 0x00, 0x00};   // call [rax+0x640] inside CaptureScene
    if (memcmp(g_base + kCaptureScene, e, sizeof e) || memcmp(g_base + 0x3EDE235, e2, sizeof e2)) { Log("capture: engine code differs (game updated?), off"); return; }
    g_capMaxDefer = (int)Num("CaptureDefer", "MaxFrames", 6); g_capBusy = Num("CaptureDefer", "BusyFactor", 1.6); g_capLog = Num("CaptureDefer", "Log", 0) != 0;
    g_capBusyBytes = (LONG64)(Num("CaptureDefer", "BusyReadMB", 4) * 1048576);
    g_capOn = true;
}
static void OnTick() {
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    LONG64 prev = InterlockedExchange64(&g_lastTickQpc, q.QuadPart);
    double now = double(q.QuadPart - g_t0.QuadPart) / g_qpf.QuadPart;
    g_frame++;
    if (g_frame == 1) {
        g_gameThreadId = GetCurrentThreadId();
        Log("game: first engine tick on thread %lu", g_gameThreadId);
        if (On("Threads")) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); }
        StartProfiler();
        if (g_cmSingleton && !CheckConsoleManager()) g_cmSingleton = nullptr;
        if (!g_cmSingleton) { g_adaptive = false; Log("engine: console manager unusable, engine settings and adaptive streaming off"); }
        if (g_cmSingleton && Num("Dump", "Enable", 0) != 0) DumpCVars();
        if (On("Engine") && g_cmSingleton) {
            if (Section* s = Sec("CVars")) g_pending = s->items;
            g_total = (int)g_pending.size();
            ApplyList(g_pending, false);
            Log("engine: %d of %d settings applied (%zu not registered yet, retried later)", g_applied, g_total, g_pending.size());
            g_nextRetry = now + 5;
        }
        {
            // [FpsLimit] Limit = off | auto | half | <fps>;  older inis: [VRR] Enable + FpsCap
            std::string lim = "off";
            if (Section* sec = Sec("FpsLimit")) { lim = "auto"; for (auto& kv : sec->items) if (Lower(kv.k) == "limit") lim = Lower(kv.v); }
            else if (On("VRR")) { int c = (int)Num("VRR", "FpsCap", 0); lim = c > 0 ? std::to_string(c) : "auto"; }
            lim.erase(std::remove(lim.begin(), lim.end(), ' '), lim.end());
            double hz = 0; DEVMODEW dm = {}; dm.dmSize = sizeof dm;
            if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) hz = dm.dmDisplayFrequency;
            int cap = 0;
            if (lim == "auto") cap = hz > 0 ? (int)floor(hz - hz * hz / 3600.0) : 0;
            else if (lim == "half") cap = hz > 0 ? (int)floor(hz / 2) : 0;
            else if (lim != "off" && lim != "0" && lim != "") cap = atoi(lim.c_str());
            if (cap > 0 && cap < 20) cap = 20;
            g_vrrBase = cap;
            if (cap > 0) Log("fps limit: %s -> %d fps on screen (monitor %.0f Hz); with frame generation the rendered cap is divided by the generated frames", lim.c_str(), cap, hz);
            else Log("fps limit: off");
            if (On("TraversalCap")) {
                std::string tf = "auto"; if (Section* sec = Sec("TraversalCap")) for (auto& kv : sec->items) if (Lower(kv.k) == "fps") tf = Lower(kv.v);
                int ref = cap > 0 ? cap : (hz > 0 ? (int)floor(hz - hz * hz / 3600.0) : 0);
                g_travFps = tf == "auto" ? (int)floor(ref * Num("TraversalCap", "Percent", 65) / 100.0) : atoi(tf.c_str());
                if (tf == "auto" && g_vramMB > 0 && g_vramMB < 3000) { g_travFps = 0; Log("traversal cap: off on this PC (under 3 GB of video memory, e.g. Steam Deck: the frame rate is already low)"); }
                if (g_travFps > 0 && g_travFps < 30) g_travFps = 30;
                g_travBusyBytes = Num("TraversalCap", "BusyMB", 4) * 1048576.0;
                g_travHold = Num("TraversalCap", "HoldSec", 3);
                g_travLog = Num("TraversalCap", "Log", 1) != 0;
                g_travRef = ref; g_travStep = std::max(1, (int)Num("TraversalCap", "StepFps", 8)); g_travStepSec = std::max(0.016, Num("TraversalCap", "StepMs", 40) / 1000.0);
                g_travOn = g_travFps > 0;
                if (g_travOn) Log("traversal cap: %d fps on screen while an area streams (pak reads over %.0f MB in 250 ms or a level load), held %.1f s after, changed %d fps every %.0f ms", g_travFps, g_travBusyBytes / 1048576.0, g_travHold, g_travStep, g_travStepSec * 1000);
            }
            VrrUpdate();
        }
        g_lastSummary = now;
        return;
    }
    double ms = double(q.QuadPart - prev) * 1000.0 / g_qpf.QuadPart;
    if (ms > 0 && ms < 1000) { g_lastFrameMs = ms; if (!g_loading) g_avgFrameMs = g_avgFrameMs * 0.98 + std::min(ms, 50.0) * 0.02; }
    CapTick();
    if (g_sgOn) SgTick(now);
    if (g_travOn && g_frame > 300) {
        static LONG64 th[64]; static LONG64 tq[64]; static int ti;
        th[ti & 63] = g_pakBytes; tq[ti & 63] = q.QuadPart; ti++;
        LONG64 old = g_pakBytes;
        for (int k = 1; k < 64 && k < ti; k++) { int j = (ti - 1 - k) & 63; if (q.QuadPart - tq[j] > g_qpf.QuadPart / 4) break; old = th[j]; }
        bool busy = g_loading || (double)(g_pakBytes - old) > g_travBusyBytes;
        if (busy) g_travUntil = now + g_travHold;
        bool want = now < g_travUntil;
        if (want != g_travActive) {
            g_travActive = want;
            if (want) { g_travStart = now; g_travCount++; }
            if (g_travLog) { if (want) Log("traversal cap: area streaming, lowering the frame cap in steps of %d fps to %d", g_travStep, g_travFps);
                             else Log("traversal cap: streaming over after %.1f s, raising the frame cap back in steps of %d fps", now - g_travStart, g_travStep); }
        }
        int full = g_vrrBase > 0 ? g_vrrBase : g_travRef;
        int target = g_travActive ? std::min(full, g_travFps) : full;
        if (g_capNow <= 0) g_capNow = full;
        static double nextStep = 0;
        if (g_capNow != target && now >= nextStep && now - g_sgLast > 3) {   // 1.68: cap frozen while a stuck room recovers
            nextStep = now + g_travStepSec;
            int d = target - g_capNow; d = std::max(-g_travStep, std::min(g_travStep, d));
            g_capNow += d;
            VrrUpdate();
            if (g_capNow == target && g_travLog) Log("traversal cap: frame cap now %d fps on screen", g_capNow);
        }
    }

    if (!g_owned.empty() && now >= g_nextOwnCheck) { g_nextOwnCheck = now + 5; CheckOwned(now); }
    if (g_lfpOn && g_frame > 300 && !g_loading) LfpTick();
    if (g_scOn && g_frame > 300 && !g_loading) ScTick();
    static double nextVrr = 0; if (g_vrrBase > 0 && now >= nextVrr) { nextVrr = now + 1; VrrUpdate(); }
    if (!g_pending.empty() && now >= g_nextRetry) {
        g_retries++;
        bool final = g_retries >= 4;
        size_t before = g_pending.size();
        ApplyList(g_pending, final);
        if (g_pending.size() != before) Log("engine: %d of %d settings applied", g_applied, g_total);
        g_nextRetry = now + (g_retries == 1 ? 25 : 90);
    }

    // statistics (loading stalls are not counted as gameplay frames)
    if (ms >= 1000) { Log("blocked: %.2f s without a frame (frame %llu): loading screen or blocking load", ms / 1000, (unsigned long long)g_frame); QueueReport(prev, q.QuadPart, ms, true); PwOnBlocked(prev);
        static bool lateDone = false;   // 1.54: second dump at the first map load (cost hidden in the loading screen): shows what other mods changed
        if (!g_profArmed && now > 12) { g_profArmed = true; Log("profiler: armed after the map load"); }
        if (!lateDone && g_cmSingleton && Num("Dump", "AtLoad", 0) != 0 && now > 30) { lateDone = true; DumpCVars("cvars_atload"); } }
    else {
        g_frameMs.push_back((float)ms);
        if (ms > g_hitchMs) {
            g_hitches++; g_worst = std::max(g_worst, (float)ms);
            if (g_hitchLines < g_maxHitchLines) { g_hitchLines++; Log("hitch: %.1f ms (frame %llu, loading budget %.2f ms%s)", ms, (unsigned long long)g_frame, g_curBudget, g_loading ? ", loading" : ""); }
            QueueReport(prev, q.QuadPart, ms, false);
        }
    }
    if (now - g_lastSummary >= g_summarySec) Summary(now);

    // adaptive loading budget
    if (g_adaptive && g_budgetCvarsOk && g_applied > 0) {
        if (ms < 250) g_ema = g_ema <= 0 ? ms : g_ema * 0.9 + ms * 0.1;
        if (ms >= 250) {
            if (!g_loading) {
                Log("loading: game stalled %.0f ms, loading budget raised to %.1f ms%s", ms, g_loadMs, g_gcOnLoading ? ", garbage collection moved into the loading" : "");
                if (g_gcOnLoading) SetCVar("gc.TimeBetweenPurgingPendingKillObjects", "1", true);
            }
            g_loading = true; g_loadingUntil = now + 2.0;
        } else if (ms > g_hitchMs) g_backoffUntil = now + 1.0;
        if (g_loading && now >= g_loadingUntil) {
            g_loading = false; Log("loading: done, adaptive budget again");
            if (g_gcOnLoading) SetCVar("gc.TimeBetweenPurgingPendingKillObjects", g_gcInterval, true);
        }
        if (now - g_lastBudgetSet >= 0.25 || g_loading) {
            g_lastBudgetSet = now;
            double target;
            if (g_loading) target = g_loadMs;
            else if (g_fixedMs > 0) target = g_fixedMs;   // 1.70: Ultra+ style fixed budget in gameplay
            else if (now < g_backoffUntil) target = g_minMs;
            else target = std::min(g_maxMs, std::max(g_minMs, g_ema * g_share));
            SetBudget(target);
        }
    }
}

static void HkTick(void* self, float dt, bool idle) {
    OnTick();
    g_origTick(self, dt, idle);
}

// ---------------------------------------------------------------- door / map change: loading screen wait
// FDefaultGameMoviePlayer::WaitForMovieToFinish (called from the PostLoadMap delegate inside LoadMap). The profiler
// showed the game thread spends most of the 5.3 s door freeze in this loop, with ~1.4 CPU cores busy (no real work).
// Fields of LoadingScreenAttributes in the movie player: +0xc8 MinimumLoadingScreenDisplayTime (float),
// +0xcc bAutoCompleteWhenLoadingCompletes, +0xce bWaitForManualStop, +0xd0 bAllowEngineTick, +0xd1 PlaybackType,
// +0xa1 bUserCalledFinish, +0x150 LastPlayTime (double).
typedef void (*WaitFn)(void*, uint64_t, uint64_t, uint64_t);
static WaitFn g_origWait; static int g_doorMode; static double g_doorMaxMin; static int g_doorLogs;
static void HkWait(void* self, uint64_t a, uint64_t b, uint64_t c) {
    uint8_t* m = (uint8_t*)self;
    float minT = *(float*)(m + 0xc8); uint8_t autoC = m[0xcc], manual = m[0xce], tick = m[0xd0], type = m[0xd1], fin = m[0xa1];
    bool changed = false;
    if (g_doorMode >= 1) {
        if (minT > g_doorMaxMin) { *(float*)(m + 0xc8) = (float)g_doorMaxMin; changed = true; }
        if (g_doorMode >= 2 && manual) { m[0xce] = 0; changed = true; }
        if (g_doorMode >= 2 && !autoC) { m[0xcc] = 1; changed = true; }
    }
    LARGE_INTEGER t0, t1; QueryPerformanceCounter(&t0);
    g_origWait(self, a, b, c);
    QueryPerformanceCounter(&t1);
    double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / g_qpf.QuadPart;
    if (g_doorLogs < 200 && ms >= 50) {
        g_doorLogs++;
        Log("door: loading screen wait %.0f ms (minimum time %.2f s, auto complete %d, manual stop %d, finished %d, engine tick %d, type %d)%s",
            ms, minT, autoC, manual, fin, tick, type, changed ? " -> shortened" : "");
    }
}
static void InstallDoorHook() {
    g_doorMode = (int)Num("Door", "Mode", 1); g_doorMaxMin = Num("Door", "MaxMinimumSeconds", 0.0);
    uint8_t* fn = Scan("40 55 53 57 41 54 48 8D 6C 24 A8 48 81 EC 58 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 20 48 8B 01 0F 57 C0 0F 2F 81 C8 00 00 00");
    if (!fn) { Log("door: loading screen wait NOT found: off"); return; }
    if (Num("Door", "Enable", 1) == 0) { Log("door: off in the ini"); return; }
    // 1.39: vtable hook (the function is virtual: IGameMoviePlayer::WaitForMovieToFinish), no code patching.
    // The old inline patch crashed at start on some PCs (code pages that cannot be made writable).
    g_origWait = (WaitFn)fn;
    int slots = 0;
    for (size_t off = g_rdBeg; off + 8 <= g_rdEnd; off += 8) {
        void** slot = (void**)(g_base + off);
        if (*slot != fn) continue;
        DWORD old;
        if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) continue;
        *slot = (void*)&HkWait; VirtualProtect(slot, 8, old, &old); slots++;
    }
    if (!slots) { Log("door: loading screen wait found but no vtable uses it: off"); return; }
    Log("door: loading screen wait hooked at +0x%llx (mode %d, minimum time capped at %.2f s)", (unsigned long long)(fn - g_base), g_doorMode, g_doorMaxMin);
}

static bool InstallTickHook() {
    // UGameEngine::Tick(float DeltaSeconds, bool bIdleMode)
    uint8_t* fn = Scan("4C 8B DC 55 53 41 54 41 55 41 57 49 8D 6B 98 48 81 EC 40 01 00 00 41 0F 29 7B A8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 00 41 0F 29 73 B8 0F 28 F9 0F 57 F6 44 88 44 24 30 0F 2F FE 45 0F B6 F8 4C 8B E1");
    if (!fn) { Log("init: engine tick NOT found (game updated?): engine settings, adaptive streaming and frame log off"); return false; }
    g_origTick = (TickFn)fn;
    int n = 0;
    for (size_t off = g_rdBeg; off + 8 <= g_rdEnd; off += 8) {
        void** slot = (void**)(g_base + off);
        if (*slot != fn) continue;
        DWORD old; if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) continue; *slot = (void*)&HkTick; VirtualProtect(slot, 8, old, &old); n++;
    }
    if (!n) { Log("init: engine tick found at +0x%llx but no vtable uses it: off", (unsigned long long)(fn - g_base)); return false; }
    Log("init: engine tick hooked at +0x%llx (%d vtable slot%s)", (unsigned long long)(fn - g_base), n, n > 1 ? "s" : "");
    return true;
}

static void FindConsoleManager() {
    // IConsoleManager::SetupSingleton: sub rsp,28h; cmp [Singleton],0; jne; ...; mov ecx,sizeof(FConsoleManager)
    uint8_t* p = Scan("48 83 EC 28 48 83 3D ?? ?? ?? ?? 00 0F 85 ?? ?? ?? ?? 48 89 7C 24 20 B9 F0 01 00 00");
    if (!p) { Log("init: console manager NOT found: engine settings off (Engine.ini still written)"); return; }
    g_cmSingleton = (void**)Rip(p + 4, 3, 8);
    Log("init: console manager at +0x%llx", (unsigned long long)((uint8_t*)g_cmSingleton - g_base));
}

// ---------------------------------------------------------------- worker thread
typedef HRESULT(WINAPI* GetThreadDescriptionFn)(HANDLE, PWSTR*);
static void RaiseEngineThreads(std::vector<DWORD>& done) {
    static auto gtd = (GetThreadDescriptionFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    if (!gtd) return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = {}; te.dwSize = sizeof te; DWORD pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || std::find(done.begin(), done.end(), te.th32ThreadID) != done.end()) continue;
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION | THREAD_SET_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        PWSTR d = nullptr;
        if (SUCCEEDED(gtd(h, &d)) && d) {
            static bool fg = Num("Threads", "ForegroundWorkers", 1) != 0;   // 1.60: render/game tasks run on these 2 workers
            bool isFg = fg && !wcsncmp(d, L"Foreground Worker", 17);
            bool match = !wcsncmp(d, L"RenderThread", 12) || !wcsncmp(d, L"RHIThread", 9) || !wcscmp(d, L"GameThread") || isFg;
            if (match && GetThreadPriority(h) < THREAD_PRIORITY_ABOVE_NORMAL) {
                SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL);
                char n[64]; WideCharToMultiByte(CP_UTF8, 0, d, -1, n, sizeof n, 0, 0);
                Log("threads: %s (%lu) raised to above normal", n, te.th32ThreadID);
            }
            if (match) {
                done.push_back(te.th32ThreadID);
                int slot = !wcsncmp(d, L"RenderThread", 12) ? 1 : !wcsncmp(d, L"RHIThread", 9) ? 2 : 0;
                if (slot && !g_profThreads[slot])
                    g_profThreads[slot] = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
            }
            LocalFree(d);
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
}

static DWORD WINAPI Worker(void*) {
    if (On("Timer")) {
        typedef LONG(NTAPI * NtSetTimerResolutionFn)(ULONG, BOOLEAN, PULONG);
        auto f = (NtSetTimerResolutionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetTimerResolution");
        ULONG cur = 0; if (f && f(5000, TRUE, &cur) == 0) Log("timer: resolution %.2f ms", cur / 10000.0);
    }
    if (On("Threads")) {
        int pp = (int)Num("Threads", "ProcessPriority", 1);
        if (pp == 1) SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
        if (pp == 2) SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    }
    Sleep(3000);  // let the game create its device first
    int mb = QueryVramMB();
    if (mb > 0) { g_vramMB = mb; SaveVram(mb); }
    std::vector<DWORD> raised; bool blockedLogged = false; int ticking = 0;
    for (int i = 0;; i++) {
        Sleep(1000);
        if (g_lastTickQpc && ticking >= 0 && ++ticking >= 90) { GuardStable(); ticking = -1; if (g_guardStarts) Log("crash guard: 90 s without closing, counter reset"); }
        if (On("Threads") && i % 5 == 0 && i < 600) RaiseEngineThreads(raised);
        if (i % 60 == 59) DisplayCacheReport(60);
        if (i % 60 == 59) { EngineFixesReport(); CapReport(); }
        // stall watchdog: game thread silent for more than 1 s
        LONG64 last = g_lastTickQpc;
        if (last) {
            LARGE_INTEGER q; QueryPerformanceCounter(&q);
            double since = double(q.QuadPart - last) / g_qpf.QuadPart;
            if (since > 5 && !blockedLogged) { Log("watchdog: no engine tick for %.0f s (loading or paused)", since); blockedLogged = true; }
            if (since < 1) blockedLogged = false;
        }
    }
}

// ---------------------------------------------------------------- entry
static void Init() {
    QueryPerformanceFrequency(&g_qpf); QueryPerformanceCounter(&g_t0);
    InitializeCriticalSection(&g_logCs);
    wchar_t p[MAX_PATH]; GetModuleFileNameW(g_self, p, MAX_PATH);
    g_dir = p; g_dir = g_dir.substr(0, g_dir.find_last_of(L"\\/") + 1);

    std::wstring logp = g_dir + L"" FIX_NAME ".log", prev = g_dir + L"" FIX_NAME ".prev.log";
    MoveFileExW(logp.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    g_log = _wfopen(logp.c_str(), L"wb");
    if (!g_log) {  // folder not writable: %LOCALAPPDATA%\HellraiserStutterFix
        wchar_t la[MAX_PATH];
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) {
            std::wstring d = std::wstring(la) + L"\\" FIX_NAME; CreateDirectoryW(d.c_str(), nullptr);
            g_log = _wfopen((d + L"\\" FIX_NAME ".log").c_str(), L"wb");
        }
    }
    SYSTEMTIME st; GetLocalTime(&st);
    Log(FIX_NAME " " FIX_VERSION " - %04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);

    std::string ini;
    if (!ReadFileStr(g_dir + L"" FIX_NAME ".ini", ini)) {
        ini.assign((const char*)default_ini, default_ini_len);
        WriteFileStr(g_dir + L"" FIX_NAME ".ini", ini);
        Log("config: " FIX_NAME ".ini not found, defaults written");
    }
    ParseIni(ini);
    GuardStart();
    g_hitchMs = Num("Log", "HitchMs", 25); g_summarySec = Num("Log", "SummarySec", 60); g_maxHitchLines = Num("Log", "MaxHitchLines", 300);
    g_adaptive = On("AdaptiveStreaming");
    g_prof = Num("Profiler", "Enable", 0) != 0; g_profMax = (int)Num("Profiler", "MaxReports", 200);
    g_profTop = (int)Num("Profiler", "TopFunctions", 12); g_profIntervalMs = Num("Profiler", "IntervalMs", 1);
    g_share = Num("AdaptiveStreaming", "Share", 45) / 100.0;
    g_fixedMs = Num("AdaptiveStreaming", "FixedMs", 0); g_fixedActorsMs = Num("AdaptiveStreaming", "FixedActorsMs", 2.5);
    if (g_adaptive && g_fixedMs > 0) Log("adaptive streaming: fixed %.2f ms (actors %.2f ms) in gameplay, raised only during loading", g_fixedMs, g_fixedActorsMs);
    g_minMs = Num("AdaptiveStreaming", "MinMs", 1.5); g_maxMs = Num("AdaptiveStreaming", "MaxMs", 8);
    g_loadMs = Num("AdaptiveStreaming", "LoadingMs", 25);
    g_gcOnLoading = Num("AdaptiveStreaming", "GcOnLoading", 0) != 0;
    if (Section* s = Sec("CVars")) for (auto& kv : s->items) if (Lower(kv.k) == "gc.timebetweenpurgingpendingkillobjects") g_gcInterval = kv.v;

    g_vramMB = RegistryVramMB(); g_vendor = RegistryVendor();
    g_scskiller = GetFileAttributesW((g_dir + L"scskiller.cfg").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_scskiller) {
        std::string cfg; ReadFileStr(g_dir + L"scskiller.cfg", cfg);
        std::string lc = Lower(cfg); lc.erase(std::remove(lc.begin(), lc.end(), ' '), lc.end());
        if (lc.find("\ntraversal_suballocate=0") != std::string::npos || lc.find("\rtraversal_suballocate=0") != std::string::npos) {
            g_scskiller = false;
            Log("scskiller: found, its traversal part is off (traversal_suballocate=0): the D3D12 pool settings of this mod are used");
        }
    }
    if (g_scskiller) Log("scskiller: found in the game folder: it handles D3D12 memory suballocation, the d3d12 pool settings are left to it");
    Log("pc: %d CPU threads, %d GB RAM, GPU brand %s", CpuThreads(), RamGB(), g_vendor == 'N' ? "NVIDIA" : g_vendor == 'A' ? "AMD" : g_vendor == 'I' ? "Intel" : "unknown yet");
    if (g_vramMB > 0) Log("gpu: %d MB of video memory (driver registry) -> texture pool %d MB", g_vramMB, PoolFromVram(g_vramMB));
    else g_vramMB = LoadSavedVram();
    UpdateEngineIni(g_vramMB);

    ReadSections();
    DetectUltraPlus();
    FindConsoleManager();
    InstallTickHook();
    InstallDoorHook();
    InstallPrewarm();
    InstallDisplayCache();
    InstallEngineFixes();
    InstallSceneCaptureDiag();
    InstallCaptureDefer();

    if (On("FreeAsync")) {
        g_freeMin = (size_t)(Num("FreeAsync", "MinMB", 2) * 1048576); g_freeMaxPending = (size_t)(Num("FreeAsync", "MaxPendingMB", 1024) * 1048576);
        InitializeCriticalSection(&g_freeCs); g_freeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g_realVirtualFree = (VirtualFreeFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "VirtualFree");
        void* orig = nullptr;
        if (HookIat("KERNEL32.dll", "VirtualFree", (void*)&HkVirtualFree, &orig)) {
            if (orig) g_realVirtualFree = (VirtualFreeFn)orig;
            CloseHandle(CreateThread(nullptr, 0, FreeThread, nullptr, 0, nullptr));
            Log("free async: blocks of %zu MB and more freed in the background", g_freeMin >> 20);
        } else Log("free async: VirtualFree import not found, off");
    }
    if (On("StreamGuard")) {
        g_sgOn = true; g_sgFrames = std::max(1, (int)Num("StreamGuard", "GcFrames", 4)); g_sgCool = std::max(0.5, Num("StreamGuard", "CooldownSec", 3));
        CloseHandle(CreateThread(nullptr, 0, SgThread, nullptr, 0, nullptr));
        Log("stream guard: watching the UE log for rooms stuck on re-entry (garbage collection on %d frames when found)", g_sgFrames);
    }
    CloseHandle(CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr));
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        LoadRealDsound();
        // only act inside the game itself (not CrashReportClient or tools that load dsound)
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (wcsstr(exe, L"Hellraiser-Win64-Shipping")) Init();
    }
    return TRUE;
}
