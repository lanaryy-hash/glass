// Glass pour Windows : fenêtre sans bordure + DirectX 11, Media Foundation, WebView2 (lecteur Spotify), WIC (images).
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <propvarutil.h>
#include <psapi.h>
#include <dbghelp.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <timeapi.h>
#include <wininet.h>
#include <wincodec.h>
#include <mutex>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <mferror.h>
#include <atomic>
#include <cmath>
#include <fstream>
#include <thread>
#include <initguid.h>  // définit les PKEY_* de propkey.h
#include <propkey.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <vector>
namespace Gdiplus { using std::min; using std::max; }  // gdiplus.h en a besoin (NOMINMAX)
#include <gdiplus.h>
#include "platform.h"
#include "eq.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include <wrl.h>
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#undef GetCurrentTime  // macro de windows.h qui casse les en-têtes C++/WinRT
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>
#include <systemmediatransportcontrolsinterop.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static HWND g_hwnd;
static HANDLE g_job, g_engIn, g_engProc;
static IMFMediaEngine *g_mf, *g_tail;  // g_tail : le titre précédent qui s'éteint (fondu enchaîné)
static ID3D11Device* g_dev;
static std::atomic<bool> g_wakePending{false};
static double g_lastInput = 0;

static double nowS() {
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / q.QuadPart; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);  // GetTickCount64 avance par pas de 15,6 ms : images irrégulières
    return c.QuadPart * f;
}
static std::wstring widen(const std::string& s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), (int)w.size());
    return w;
}
static std::string narrow(const std::wstring& w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}

void plat::wake() { if (g_hwnd && !g_wakePending.exchange(true)) PostMessageW(g_hwnd, WM_APP, 0, 0); }

std::string plat::wallpaper() {
    wchar_t wall[MAX_PATH] = {};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wall, 0);
    return narrow(wall);
}

// ---------- réseau ----------
std::string plat::httpGet(const std::string& url, const std::string& headers) {
    std::string out;
    std::wstring wh = widen(headers);
    HINTERNET net = InternetOpenW(L"Glass", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    HINTERNET h = net ? InternetOpenUrlW(net, widen(url).c_str(), wh.empty() ? nullptr : wh.c_str(), wh.empty() ? 0 : (DWORD)-1L,
                                         INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_COOKIES | (wh.empty() ? 0 : INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE), 0) : nullptr;  // avec une session : jamais de cache ; sans cookies : certaines API (NetEase) renvoient de faux résultats aux clients qui en gardent
    char buf[16384]; DWORD n;
    while (h && InternetReadFile(h, buf, sizeof buf, &n) && n) out.append(buf, n);
    if (h) InternetCloseHandle(h);
    if (net) InternetCloseHandle(net);
    return out;
}

int plat::httpSend(const std::string& method, const std::string& url, const std::string& headers) {
    wchar_t host[256], path[2048], extra[2048];
    URL_COMPONENTSW u{sizeof u};
    u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 2048; u.lpszExtraInfo = extra; u.dwExtraInfoLength = 2048;
    std::wstring wurl = widen(url);
    if (!InternetCrackUrlW(wurl.c_str(), 0, 0, &u)) return 0;
    std::wstring target = std::wstring(path) + extra, wh = widen(headers + "Content-Length: 0\r\n");
    DWORD code = 0, len = sizeof code;
    HINTERNET net = InternetOpenW(L"Glass", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    HINTERNET con = net ? InternetConnectW(net, host, u.nPort, nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0) : nullptr;
    HINTERNET req = con ? HttpOpenRequestW(con, widen(method).c_str(), target.c_str(), nullptr, nullptr, nullptr,
                                           (u.nScheme == INTERNET_SCHEME_HTTPS ? INTERNET_FLAG_SECURE : 0) | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0) : nullptr;
    if (req && HttpSendRequestW(req, wh.c_str(), (DWORD)-1L, nullptr, 0)) HttpQueryInfoW(req, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &len, nullptr);
    for (HINTERNET x : {req, con, net}) if (x) InternetCloseHandle(x);
    return (int)code;
}

std::string plat::httpPost(const std::string& url, const std::string& body, const std::string& headers) {
    wchar_t host[256], path[2048], extra[4096];
    URL_COMPONENTSW u{sizeof u};
    u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 2048; u.lpszExtraInfo = extra; u.dwExtraInfoLength = 4096;
    std::wstring wurl = widen(url);
    std::string out;
    if (!InternetCrackUrlW(wurl.c_str(), 0, 0, &u)) return out;
    std::wstring target = std::wstring(path) + extra, wh = widen(headers);
    HINTERNET net = InternetOpenW(L"Glass", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    HINTERNET con = net ? InternetConnectW(net, host, u.nPort, nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0) : nullptr;
    HINTERNET req = con ? HttpOpenRequestW(con, L"POST", target.c_str(), nullptr, nullptr, nullptr,
                                           (u.nScheme == INTERNET_SCHEME_HTTPS ? INTERNET_FLAG_SECURE : 0) | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES, 0) : nullptr;
    if (req && HttpSendRequestW(req, wh.empty() ? nullptr : wh.c_str(), wh.empty() ? 0 : (DWORD)-1L, (LPVOID)body.data(), (DWORD)body.size())) {
        char buf[16384]; DWORD n;
        while (InternetReadFile(req, buf, sizeof buf, &n) && n) out.append(buf, n);
    }
    for (HINTERNET x : {req, con, net}) if (x) InternetCloseHandle(x);
    return out;
}

void plat::httpStream(const std::string& url, const std::function<bool(const std::string&)>& onLine) {
    HINTERNET net = InternetOpenW(L"Glass", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    DWORD to = 120000;  // le relais envoie un signe de vie toutes les 45 s
    if (net) InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &to, sizeof to);
    HINTERNET h = net ? InternetOpenUrlW(net, widen(url).c_str(), nullptr, 0, INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES, 0) : nullptr;
    std::string buf;
    char b[8192];
    DWORD avail = 0, n = 0;
    bool go = true;
    while (go && h && InternetQueryDataAvailable(h, &avail, 0, 0) && avail) {  // attend qu'il arrive quelque chose
        if (!InternetReadFile(h, b, std::min<DWORD>(avail, sizeof b), &n) || !n) break;
        buf.append(b, n);
        for (size_t e; go && (e = buf.find('\n')) != std::string::npos;) { go = onLine(buf.substr(0, e)); buf.erase(0, e + 1); }
    }
    if (h) InternetCloseHandle(h);
    if (net) InternetCloseHandle(net);
}

bool plat::download(const std::string& url, const fs::path& path, const std::function<void(int)>& progress) {
    HINTERNET net = InternetOpenW(L"Glass", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    HINTERNET h = net ? InternetOpenUrlW(net, widen(url).c_str(), nullptr, 0, INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD, 0) : nullptr;
    wchar_t len[32] = {}; DWORD ls = sizeof len;
    double total = h && HttpQueryInfoW(h, HTTP_QUERY_CONTENT_LENGTH, len, &ls, nullptr) ? _wtof(len) : 0;
    fs::path part = path; part += ".part";
    FILE* f = h ? _wfopen(part.c_str(), L"wb") : nullptr;
    char buf[65536]; DWORD n; double got = 0; int lastPct = -1;
    bool ok = f != nullptr;
    while (ok && InternetReadFile(h, buf, sizeof buf, &n) && n) {
        ok = fwrite(buf, 1, n, f) == n;
        got += n;
        int pct = total > 0 ? (int)(got * 100 / total) : 0;
        if (pct != lastPct) { lastPct = pct; progress(pct); }
    }
    if (f) fclose(f);
    if (h) InternetCloseHandle(h);
    if (net) InternetCloseHandle(net);
    ok = ok && got > 0 && (total == 0 || got >= total);
    std::error_code ec;
    if (ok) fs::rename(part, path, ec); else fs::remove(part, ec);
    return ok && !ec;
}

// ---------- processus ----------
fs::path plat::findTool(const char* name) {
    std::wstring n = widen(name) + L".exe";
    wchar_t buf[MAX_PATH];
    return SearchPathW(nullptr, n.c_str(), nullptr, MAX_PATH, buf, nullptr) ? fs::path(buf) : fs::path();
}

static std::wstring quoteArg(const std::wstring& a) {  // règles de CommandLineToArgvW
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    for (size_t i = 0;; i++) {
        size_t bs = 0;
        while (i < a.size() && a[i] == L'\\') { i++; bs++; }
        if (i == a.size()) { q.append(bs * 2, L'\\'); break; }
        if (a[i] == L'"') { q.append(bs * 2 + 1, L'\\'); q += L'"'; }
        else { q.append(bs, L'\\'); q += a[i]; }
    }
    return q + L"\"";
}

bool plat::run(const std::vector<std::string>& args, int timeoutMs, std::string* out) {
    std::wstring cmd;
    for (auto& a : args) cmd += (cmd.empty() ? L"" : L" ") + quoteArg(widen(a));
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    HANDLE rd = nullptr, wr = nullptr;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    if (out && CreatePipe(&rd, &wr, &sa, 1 << 20)) {
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = wr;
    }
    BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, wr != nullptr, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi);
    if (!started && out) *out = "ERROR: can't start (" + std::to_string(GetLastError()) + ")";
    if (wr) CloseHandle(wr);
    if (!started) { if (rd) CloseHandle(rd); return false; }
    AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    bool ok = WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0;
    if (!ok) TerminateProcess(pi.hProcess, 1);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    if (rd) {  // seulement ce qui est déjà écrit : jamais d'attente ici
        DWORD n = 0;
        if (PeekNamedPipe(rd, nullptr, 0, nullptr, &n, nullptr) && n) { out->resize(n); if (!ReadFile(rd, out->data(), n, &n, nullptr)) n = 0; out->resize(n); }
        CloseHandle(rd);
    }
    return ok && code == 0;
}

bool plat::engineStart(const fs::path& exe, std::function<void(const std::string&)> onLine, std::function<void()> onExit) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE outR, outW, inR, inW;
    CreatePipe(&outR, &outW, &sa, 0); SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    CreatePipe(&inR, &inW, &sa, 0); SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inR; si.hStdOutput = outW; si.hStdError = outW;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    // DETACHED_PROCESS : aucune console (CREATE_NO_WINDOW en crée une cachée, conhost.exe) ; le moteur ne parle que par les tubes et ne lance rien
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, DETACHED_PROCESS | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, g_dir.c_str(), &si, &pi)) {
        for (HANDLE x : {outR, outW, inR, inW}) CloseHandle(x);
        return false;
    }
    AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread); CloseHandle(inR); CloseHandle(outW);
    if (g_engProc) CloseHandle(g_engProc);
    g_engProc = pi.hProcess;
    g_engIn = inW;
    std::thread([outR, onLine, onExit] {
        std::string buf; char c[8192]; DWORD n;
        while (ReadFile(outR, c, sizeof c, &n, nullptr) && n) {
            buf.append(c, n);
            for (size_t p; (p = buf.find('\n')) != std::string::npos; buf.erase(0, p + 1)) onLine(buf.substr(0, p));
            plat::wake();
        }
        CloseHandle(outR);
        onExit();
        plat::wake();
    }).detach();
    return true;
}

void plat::engineSend(const std::string& s) {
    if (!g_engIn) return;
    DWORD w;
    WriteFile(g_engIn, s.data(), (DWORD)s.size(), &w, nullptr);
}

void plat::engineStop() {  // stdin fermé = le moteur s'arrête
    if (g_engIn) { CloseHandle(g_engIn); g_engIn = nullptr; }
    if (g_engProc) WaitForSingleObject(g_engProc, 3000);
}

size_t plat::memMB(bool engine) {
    HANDLE p = engine ? g_engProc : GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX m{sizeof m};
    return p && K32GetProcessMemoryInfo(p, (PROCESS_MEMORY_COUNTERS*)&m, sizeof m) ? m.PrivateUsage >> 20 : 0;
}

// ---------- son : Media Foundation ----------
bool plat::toWav(const fs::path& in, const fs::path& out) {  // le décodeur de Windows, celui qui joue déjà nos fichiers : pas besoin de ffmpeg
    using Microsoft::WRL::ComPtr;
    static thread_local bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    (void)com;
    const DWORD st = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    ComPtr<IMFSourceReader> rd;
    ComPtr<IMFMediaType> mt;
    if (FAILED(MFCreateSourceReaderFromURL(in.c_str(), nullptr, &rd)) || FAILED(MFCreateMediaType(&mt))) return false;
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    mt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 16000); mt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1); mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    mt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2); mt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 32000);
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(rd->SetStreamSelection(st, TRUE)) || FAILED(rd->SetCurrentMediaType(st, nullptr, mt.Get()))) return false;
    std::ofstream f(out, std::ios::binary);
    char head[44] = {};
    f.write(head, 44);
    uint32_t total = 0;
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> smp;
        if (FAILED(rd->ReadSample(st, 0, nullptr, &flags, nullptr, &smp)) || (flags & MF_SOURCE_READERF_ERROR)) return false;
        ComPtr<IMFMediaBuffer> buf;
        BYTE* p; DWORD n;
        if (smp && SUCCEEDED(smp->ConvertToContiguousBuffer(&buf)) && SUCCEEDED(buf->Lock(&p, nullptr, &n))) { f.write((char*)p, n); total += n; buf->Unlock(); }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    struct { char riff[4]; uint32_t size; char wave[8]; uint32_t fmt; uint16_t pcm, ch; uint32_t hz, bps; uint16_t align, bits; char data[4]; uint32_t n; }
        h{{'R','I','F','F'}, total + 36, {'W','A','V','E','f','m','t',' '}, 16, 1, 1, 16000, 32000, 2, 16, {'d','a','t','a'}, total};
    static_assert(sizeof h == 44);
    f.seekp(0); f.write((char*)&h, 44);
    return f.good() && total > 0;
}

void plat::audioPlay(const std::string& path) {
    BSTR src = SysAllocString(widen(path).c_str());
    g_mf->SetSource(src); SysFreeString(src);
    g_mf->Play();
}
void plat::audioPause() { g_mf->Pause(); }
void plat::audioResume() { g_mf->Play(); }
bool plat::audioPaused() { return g_mf->IsPaused(); }
bool plat::audioEnded() { return g_mf->IsEnded(); }
bool plat::audioFailed() {
    IMFMediaError* err = nullptr;
    if (FAILED(g_mf->GetError(&err)) || !err) return false;
    err->Release();
    return true;
}
double plat::audioPos() { return g_mf->GetCurrentTime(); }
double plat::audioDur() { double d = g_mf->GetDuration(); return d > 0 && std::isfinite(d) ? d : 0; }
void plat::audioSeek(double s) { g_mf->SetCurrentTime(s); }
static std::atomic<float> g_vol{1};
static std::mutex g_fadeMx;
static int g_fadeGen = 0;
void plat::audioVolume(float v) { g_vol = v; g_mf->SetVolume(v); }
void plat::audioRate(float r) { g_mf->SetDefaultPlaybackRate(r); g_mf->SetPlaybackRate(r); }
void plat::audioFade(double secs) {
    IMFMediaEngine *out, *in;
    int gen;
    {
        std::lock_guard lk(g_fadeMx);
        std::swap(g_mf, g_tail);
        out = g_tail; in = g_mf; gen = ++g_fadeGen;
        in->SetVolume(0);
    }
    std::thread([=] {
        for (ULONGLONG t0 = GetTickCount64();;) {
            Sleep(30);
            double k = std::min(1.0, (GetTickCount64() - t0) / 1000.0 / secs);
            std::lock_guard lk(g_fadeMx);
            if (gen != g_fadeGen) return;  // un autre fondu a commencé
            out->SetVolume(g_vol * cos(k * 1.5708));  // puissance constante : pas de creux au milieu
            in->SetVolume(g_vol * sin(k * 1.5708));
            if (k >= 1) { out->Pause(); return; }
        }
    }).detach();
}

// ---------- égaliseur : un effet audio (MFT) inséré dans chaque moteur Media Foundation ----------
// Media Foundation convertit le son en flottants 32 bits pour nous ; on le modifie sur place et on rend le même échantillon.
struct EqMFT : IMFTransform {
    LONG ref = 1;
    IMFMediaType *in = nullptr, *out = nullptr;
    IMFSample* held = nullptr;  // échantillon reçu, rendu au prochain ProcessOutput
    UINT32 rate = 0, ch = 0;
    eq::Filter f;
    ~EqMFT() { for (IUnknown* u : {(IUnknown*)in, (IUnknown*)out, (IUnknown*)held}) if (u) u->Release(); }
    static bool isFloat(IMFMediaType* t) {
        GUID m{}, s{};
        return t && SUCCEEDED(t->GetGUID(MF_MT_MAJOR_TYPE, &m)) && m == MFMediaType_Audio && SUCCEEDED(t->GetGUID(MF_MT_SUBTYPE, &s)) && s == MFAudioFormat_Float;
    }
    static HRESULT floatType(IMFMediaType** t) {  // type partiel proposé : « du son en flottants », le reste au choix
        HRESULT hr = MFCreateMediaType(t);
        if (SUCCEEDED(hr)) { (*t)->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); (*t)->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float); }
        return hr;
    }
    STDMETHODIMP QueryInterface(REFIID r, void** p) override {
        if (r == __uuidof(IUnknown) || r == __uuidof(IMFTransform)) { *p = this; AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { ULONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP GetStreamLimits(DWORD* a, DWORD* b, DWORD* c, DWORD* d) override { *a = *b = *c = *d = 1; return S_OK; }
    STDMETHODIMP GetStreamCount(DWORD* a, DWORD* b) override { *a = *b = 1; return S_OK; }
    STDMETHODIMP GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetInputStreamInfo(DWORD, MFT_INPUT_STREAM_INFO* i) override { *i = {}; i->dwFlags = MFT_INPUT_STREAM_PROCESSES_IN_PLACE; return S_OK; }
    STDMETHODIMP GetOutputStreamInfo(DWORD, MFT_OUTPUT_STREAM_INFO* o) override { *o = {}; o->dwFlags = MFT_OUTPUT_STREAM_PROVIDES_SAMPLES; return S_OK; }
    STDMETHODIMP GetAttributes(IMFAttributes**) override { return E_NOTIMPL; }
    STDMETHODIMP GetInputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    STDMETHODIMP GetOutputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    STDMETHODIMP DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP GetInputAvailableType(DWORD, DWORD i, IMFMediaType** t) override {
        if (i > 0) return MF_E_NO_MORE_TYPES;
        if (out) { *t = out; out->AddRef(); return S_OK; }  // la sortie est déjà fixée : même format en entrée
        return floatType(t);
    }
    STDMETHODIMP GetOutputAvailableType(DWORD, DWORD i, IMFMediaType** t) override {
        if (i > 0) return MF_E_NO_MORE_TYPES;
        if (in) { *t = in; in->AddRef(); return S_OK; }
        return floatType(t);
    }
    STDMETHODIMP SetInputType(DWORD, IMFMediaType* t, DWORD fl) override {
        if (t && !isFloat(t)) return MF_E_INVALIDMEDIATYPE;
        if (held) return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
        if (fl & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        if (in) in->Release();
        in = t; rate = ch = 0;
        if (in) { in->AddRef(); in->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate); in->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch); }
        return S_OK;
    }
    STDMETHODIMP SetOutputType(DWORD, IMFMediaType* t, DWORD fl) override {
        if (t && !isFloat(t)) return MF_E_INVALIDMEDIATYPE;
        DWORD same = 0;
        if (t && in && in->IsEqual(t, &same) != S_OK) return MF_E_INVALIDMEDIATYPE;  // sortie = entrée
        if (fl & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        if (out) out->Release();
        out = t;
        if (out) out->AddRef();
        return S_OK;
    }
    STDMETHODIMP GetInputCurrentType(DWORD, IMFMediaType** t) override { if (!in) return MF_E_TRANSFORM_TYPE_NOT_SET; *t = in; in->AddRef(); return S_OK; }
    STDMETHODIMP GetOutputCurrentType(DWORD, IMFMediaType** t) override { if (!out) return MF_E_TRANSFORM_TYPE_NOT_SET; *t = out; out->AddRef(); return S_OK; }
    STDMETHODIMP GetInputStatus(DWORD, DWORD* f) override { *f = held ? 0 : MFT_INPUT_STATUS_ACCEPT_DATA; return S_OK; }
    STDMETHODIMP GetOutputStatus(DWORD* f) override { *f = held ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0; return S_OK; }
    STDMETHODIMP SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    STDMETHODIMP ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }
    STDMETHODIMP ProcessMessage(MFT_MESSAGE_TYPE m, ULONG_PTR) override {
        if (m == MFT_MESSAGE_COMMAND_FLUSH) { if (held) { held->Release(); held = nullptr; } f.reset(); }  // saut dans le titre
        return S_OK;
    }
    STDMETHODIMP ProcessInput(DWORD, IMFSample* s, DWORD) override {
        if (!in || !out) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (held) return MF_E_NOTACCEPTING;
        held = s; held->AddRef();
        return S_OK;
    }
    STDMETHODIMP ProcessOutput(DWORD, DWORD, MFT_OUTPUT_DATA_BUFFER* o, DWORD* st) override {
        *st = 0;
        if (!held) return MF_E_TRANSFORM_NEED_MORE_INPUT;
        IMFMediaBuffer* b = nullptr;
        if (SUCCEEDED(held->ConvertToContiguousBuffer(&b))) {
            BYTE* p; DWORD len;
            if (SUCCEEDED(b->Lock(&p, nullptr, &len))) { if (ch) f.process((float*)p, len / sizeof(float) / ch, (int)rate, (int)ch); b->Unlock(); }
            b->Release();
        }
        o[0].pSample = held; o[0].dwStatus = 0; o[0].pEvents = nullptr;  // la référence passe à l'appelant
        held = nullptr;
        return S_OK;
    }
};

void plat::setEq(const float* gains, bool on) { eq::set(gains, on); }

// ---------- Discord : canaux nommés locaux, un par Discord ouvert (normal, Canary...) ----------
static HANDLE g_ipc[10];  // nullptr = fermé
bool plat::ipcOpen(int i) {
    HANDLE h = CreateFileW((L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i)).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    g_ipc[i] = h == INVALID_HANDLE_VALUE ? nullptr : h;
    return g_ipc[i] != nullptr;
}
bool plat::ipcWrite(int i, const void* p, size_t n) { DWORD w; return WriteFile(g_ipc[i], p, (DWORD)n, &w, nullptr) && w == n; }
bool plat::ipcRead(int i, void* p, size_t n) {
    for (DWORD r; n; n -= r, p = (char*)p + r)
        if (!ReadFile(g_ipc[i], p, (DWORD)n, &r, nullptr) || !r) return false;
    return true;
}
void plat::ipcClose(int i) { if (g_ipc[i]) CloseHandle(g_ipc[i]); g_ipc[i] = nullptr; }

struct Notify : IMFMediaEngineNotify {  // fin de piste / erreur : on réveille la boucle principale
    STDMETHODIMP QueryInterface(REFIID r, void** p) override {
        if (r == __uuidof(IUnknown) || r == __uuidof(IMFMediaEngineNotify)) { *p = this; return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP EventNotify(DWORD ev, DWORD_PTR, DWORD) override {
        if (ev == MF_MEDIA_ENGINE_EVENT_ENDED || ev == MF_MEDIA_ENGINE_EVENT_ERROR || ev == MF_MEDIA_ENGINE_EVENT_PLAYING || ev == MF_MEDIA_ENGINE_EVENT_PAUSE) plat::wake();
        return S_OK;
    }
} g_notify;

// ---------- lecteurs officiels (Spotify, Apple Music) : pages web dans des WebView2 ----------
// Masqué, un lecteur web ne joue rien (il reste « loading ») : il doit être affiché.
// On l'affiche donc dans une petite fenêtre hors de l'écran, absente de la barre des tâches et d'Alt+Tab ;
// pour se connecter à un compte, la même fenêtre vient au centre de l'écran.
struct Web { ICoreWebView2Controller* c = nullptr; ICoreWebView2* wv = nullptr; HWND host = nullptr; bool on = false, shown = false; };
static Web g_webs[4];  // 0 Spotify, 1 Apple Music, 2 connexion SoundCloud, 3 lecteur web Spotify (Free)

static void fitWeb(int id) {
    RECT r; GetClientRect(g_webs[id].host, &r);
    if (g_webs[id].c) g_webs[id].c->put_Bounds(r);
}

static LRESULT WINAPI webProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    int id = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_SIZE) { fitWeb(id); return 0; }
    if (msg == WM_CLOSE) { plat::webShow(id, false); app::onWeb(id, R"({"t":"hidden"})"); plat::wake(); return 0; }  // fermer = recacher
    return DefWindowProcW(h, msg, wp, lp);
}

void plat::webShow(int id, bool show) {
    g_webs[id].shown = show;
    // lecteur web Spotify (3) : rien n'est dessiné tant qu'il est caché (le son continue), gros gain de processeur
    if (id == 3 && g_webs[id].c) g_webs[id].c->put_IsVisible(show);
    HWND h = g_webs[id].host;
    if (!h) return;
    if (show) {
        SetWindowLongPtrW(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowLongPtrW(h, GWL_EXSTYLE, 0);
        MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        int w = (int)(1000 * S), hh = (int)(760 * S);
        SetWindowPos(h, HWND_TOP, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - hh) / 2, w, hh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(h);  // l'utilisateur vient de cliquer « Se connecter »
    } else {
        SetWindowLongPtrW(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowLongPtrW(h, GWL_EXSTYLE, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
        SetWindowPos(h, HWND_BOTTOM, -4000, -4000, 320, 240, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    fitWeb(id);
}

void plat::webStop(int id) {
    Web& w = g_webs[id];
    if (w.c) { w.c->Close(); w.c->Release(); }
    if (w.wv) w.wv->Release();
    if (w.host) DestroyWindow(w.host);
    w = Web{};
}

void plat::webPost(int id, const std::string& json) { if (g_webs[id].wv) g_webs[id].wv->PostWebMessageAsJson(widen(json).c_str()); }

void plat::webStart(int id, const std::string& html, const std::string& url, const std::string& inject, float vol) {  // thread de la fenêtre uniquement
    using Microsoft::WRL::Callback;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof wc, 0, webProc, 0, 0, GetModuleHandleW(nullptr), LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)), LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"GlassWeb"};
        RegisterClassExW(&wc);
        registered = true;
    }
    Web& w = g_webs[id];
    w.on = true;
    std::wstring web = (g_dir / "web").wstring();
    CreateDirectoryW(web.c_str(), nullptr);
    std::wstring nav = widen(url);
    if (!html.empty()) {  // page locale servie par un faux site (https://glass.player/)
        std::ofstream(web + L"\\player.html") << html;
        nav = L"https://glass.player/player.html?v=" + std::to_wstring(vol);  // volume dès le départ
    }
    w.host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"GlassWeb", id == 2 ? L"SoundCloud - Glass" : id == 1 ? L"Apple Music - Glass" : L"Spotify - Glass", WS_POPUP,
                             -4000, -4000, 320, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(w.host, GWLP_USERDATA, id);
    ShowWindow(w.host, SW_SHOWNOACTIVATE);
    auto opts = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    // Moins de processus et de mémoire : pas de GPU, un seul processus de rendu, pas d'isolation par site.
    // HardwareMediaKeyHandling : sinon le lecteur caché ajoute son propre encart « Glass » vide dans l'encart multimédia de Windows.
    opts->put_AdditionalBrowserArguments(L"--autoplay-policy=no-user-gesture-required --disable-background-timer-throttling --disable-renderer-backgrounding "
                                         L"--disable-gpu --disable-gpu-compositing --renderer-process-limit=1 --disable-site-isolation-trials --disable-extensions --no-first-run "
                                         L"--disable-features=IsolateOrigins,site-per-process,SpareRendererForSitePerProcess,msSmartScreenProtection,HardwareMediaKeyHandling");
    std::wstring winject = widen(inject);
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, (g_dir / "webview-data").c_str(), opts.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([id, web, nav, winject](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(hr) || !env) { app::onWeb(id, R"({"t":"error","msg":"WebView2 unavailable: audio via YouTube"})"); return S_OK; }
            env->CreateCoreWebView2Controller(g_webs[id].host, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [id, web, nav, winject](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                    Web& w = g_webs[id];
                    if (FAILED(hr) || !c || !w.on) return S_OK;
                    w.c = c; w.c->AddRef();
                    fitWeb(id);
                    w.c->put_IsVisible(id != 3 || w.shown);
                    w.c->get_CoreWebView2(&w.wv);
                    if (id == 3) {  // lecteur web Spotify caché : pas d'images ni de polices à télécharger (sauf fenêtre de connexion ouverte)
                        w.wv->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE);
                        w.wv->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_FONT);
                        EventRegistrationToken rt;
                        w.wv->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                            [](ICoreWebView2* sender, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
                                if (g_webs[3].shown) return S_OK;
                                ICoreWebView2_2* v2; ICoreWebView2Environment* env = nullptr; ICoreWebView2WebResourceResponse* resp = nullptr;
                                if (SUCCEEDED(sender->QueryInterface(IID_PPV_ARGS(&v2)))) { v2->get_Environment(&env); v2->Release(); }
                                if (env && SUCCEEDED(env->CreateWebResourceResponse(nullptr, 204, L"No Content", L"", &resp))) { a->put_Response(resp); resp->Release(); }
                                if (env) env->Release();
                                return S_OK;
                            }).Get(), &rt);
                    }
                    ICoreWebView2_19* wv19;  // lecteur toujours caché : WebView2 libère tout ce qu'il peut (le son continue)
                    if (SUCCEEDED(w.wv->QueryInterface(IID_PPV_ARGS(&wv19)))) {
                        wv19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
                        wv19->Release();
                    }
                    ICoreWebView2_3* wv3;
                    if (SUCCEEDED(w.wv->QueryInterface(IID_PPV_ARGS(&wv3)))) {
                        wv3->SetVirtualHostNameToFolderMapping(L"glass.player", web.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                        wv3->Release();
                    }
                    if (!winject.empty()) w.wv->AddScriptToExecuteOnDocumentCreated(winject.c_str(), nullptr);
                    EventRegistrationToken tok;
                    w.wv->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [id](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            LPWSTR s;
                            if (SUCCEEDED(a->get_WebMessageAsJson(&s))) { app::onWeb(id, narrow(s)); CoTaskMemFree(s); plat::wake(); }
                            return S_OK;
                        }).Get(), &tok);
                    w.wv->Navigate(nav.c_str());
                    return S_OK;
                }).Get());
            return S_OK;
        }).Get());
    if (FAILED(hr)) app::onWeb(id, R"({"t":"error","msg":"WebView2 unavailable: audio via YouTube"})");
}

// ---------- images : WIC ----------
bool plat::decodeImage(const std::string& s, int size, std::vector<uint8_t>& px, int& outW, int& outH) {
    static thread_local IWICImagingFactory* wic = [] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IWICImagingFactory* f = nullptr;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
        return f;
    }();
    if (!wic) return false;
    IWICBitmapSource* src = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* frame = nullptr;
    IStream* stm = nullptr; IWICBitmap* hb = nullptr;
    std::string bytes;
    if (s.rfind("http", 0) == 0) {
        bytes = plat::httpGet(s);
        stm = SHCreateMemStream((const BYTE*)bytes.data(), (UINT)bytes.size());
        if (stm && SUCCEEDED(wic->CreateDecoderFromStream(stm, nullptr, WICDecodeMetadataCacheOnLoad, &dec))) dec->GetFrame(0, &frame);
        src = frame;
    } else if (s == "icon:") {  // logo de Glass (icône intégrée à l'exe)
        if (HICON hi = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0)) {
            wic->CreateBitmapFromHICON(hi, &hb);
            DestroyIcon(hi);
        }
        src = hb;
    } else if (s.rfind("thumb:", 0) == 0) {  // pochette intégrée d'un fichier audio local
        IShellItemImageFactory* f;
        if (SUCCEEDED(SHCreateItemFromParsingName(widen(s.substr(6)).c_str(), nullptr, IID_PPV_ARGS(&f)))) {
            HBITMAP bmp;
            if (SUCCEEDED(f->GetImage({256, 256}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bmp))) {
                wic->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapIgnoreAlpha, &hb);
                DeleteObject(bmp);
            }
            f->Release();
        }
        src = hb;
    } else {  // fichier image (fond d'écran, pochette personnalisée)
        if (SUCCEEDED(wic->CreateDecoderFromFilename(widen(s).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec))) dec->GetFrame(0, &frame);
        src = frame;
    }
    bool ok = false;
    UINT w, h;
    if (src && SUCCEEDED(src->GetSize(&w, &h)) && w && h) {
        float k = (float)size / std::max(w, h);
        UINT tw = std::max(1u, (UINT)(w * k)), th = std::max(1u, (UINT)(h * k));
        IWICBitmapScaler* sc; IWICFormatConverter* cv;
        wic->CreateBitmapScaler(&sc); sc->Initialize(src, tw, th, WICBitmapInterpolationModeFant);
        wic->CreateFormatConverter(&cv); cv->Initialize(sc, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        px.resize(tw * th * 4);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, tw * 4, (UINT)px.size(), px.data()));
        outW = tw; outH = th;
        cv->Release(); sc->Release();
    }
    for (IUnknown* u : std::initializer_list<IUnknown*>{frame, dec, stm, hb}) if (u) u->Release();
    return ok;
}

void plat::freeTexture(ImTextureID id) { if (id) ((ID3D11ShaderResourceView*)id)->Release(); }
ImTextureID plat::makeTexture(const uint8_t* px, int w, int h) {
    D3D11_TEXTURE2D_DESC d{(UINT)w, (UINT)h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA init{px, (UINT)w * 4, 0};
    ID3D11Texture2D* t; ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, &init, &t))) { g_dev->CreateShaderResourceView(t, nullptr, &srv); t->Release(); }
    return (ImTextureID)srv;
}

// Police lue directement depuis le fichier (mappé en mémoire) : pas de copie, Windows ne charge que les pages utilisées.
static ImFont* addFont(const char* file, bool merge = false) {  // nom d'une police de Windows, ou chemin complet (UTF-8)
    std::string p = strchr(file, ':') ? file : std::string("C:\\Windows\\Fonts\\") + file;
    HANDLE f = CreateFileW(widen(p).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER sz; GetFileSizeEx(f, &sz);
    HANDLE m = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(f);
    void* data = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (m) CloseHandle(m);
    if (!data) return nullptr;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.MergeMode = merge;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, (int)sz.QuadPart, 16, &cfg);
}

static void addFallbacks() { for (const char* fb : {"msyh.ttc", "YuGothM.ttc", "malgun.ttf", "seguisym.ttf", "seguiemj.ttf"}) addFont(fb, true); }  // chinois, japonais, coréen, symboles

ImFont* plat::loadFont(const std::string& path) {  // police choisie dans les réglages, avec les mêmes secours
    ImFont* f = addFont(path.c_str());
    if (f) addFallbacks();
    return f;
}

void plat::loadFonts(ImFont** regular, ImFont** bold, ImFont** icons) {
    auto font = [](const char* file, const char* old) {  // police de Windows 11, sinon celle de Windows 10
        ImFont* f = addFont(file);
        if (!f) f = addFont(old);
        addFallbacks();
        return f;
    };
    *regular = font("SegUIVar.ttf", "segoeui.ttf");  // Segoe UI Variable
    *bold = font("seguisb.ttf", "segoeuib.ttf");     // demi-gras : titres plus doux que le gras
    *icons = addFont("SegoeIcons.ttf");              // Segoe Fluent Icons (mêmes codes que MDL2, dessin arrondi)
    if (!*icons) *icons = addFont("segmdl2.ttf");
}

// ---------- fichiers locaux ----------
void plat::readTags(const fs::path& path, std::string& title, std::string& artist, std::string& album, int& ms) {
    static thread_local bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    (void)com;
    IPropertyStore* ps;
    if (FAILED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&ps)))) return;
    auto str = [&](REFPROPERTYKEY k) {
        PROPVARIANT v; PropVariantInit(&v); std::string r; PWSTR s;
        if (SUCCEEDED(ps->GetValue(k, &v)) && v.vt != VT_EMPTY && SUCCEEDED(PropVariantToStringAlloc(v, &s))) { r = narrow(s); CoTaskMemFree(s); }
        PropVariantClear(&v);
        return r;
    };
    if (auto s = str(PKEY_Title); !s.empty()) title = s;
    artist = str(PKEY_Music_Artist); album = str(PKEY_Music_AlbumTitle);
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(PKEY_Media_Duration, &v)) && v.vt == VT_UI8) ms = (int)(v.uhVal.QuadPart / 10000);
    PropVariantClear(&v);
    ps->Release();
}

std::vector<fs::path> plat::pick(int kind) {
    std::vector<fs::path> paths;
    IFileOpenDialog* d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return paths;
    COMDLG_FILTERSPEC audio{L"Audio", L"*.mp3;*.m4a;*.aac;*.flac;*.wav;*.wma;*.ogg;*.opus"}, image{L"Images", L"*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.webp"}, theme{L"Glass theme", L"*.glasstheme;*.json"}, backup{L"Glass backup", L"*.glassbackup"};
    DWORD o; d->GetOptions(&o);
    d->SetOptions(o | (kind == 1 ? FOS_ALLOWMULTISELECT : 0) | (kind == 2 ? FOS_PICKFOLDERS : 0));
    if (kind != 2) d->SetFileTypes(1, kind == 1 ? &audio : kind == 6 ? &theme : kind == 10 ? &backup : &image);
    IShellItemArray* arr;
    if (SUCCEEDED(d->Show(g_hwnd)) && SUCCEEDED(d->GetResults(&arr))) {
        DWORD n = 0; arr->GetCount(&n);
        for (DWORD i = 0; i < n; i++) {
            IShellItem* it; PWSTR s;
            if (SUCCEEDED(arr->GetItemAt(i, &it))) {
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &s))) { paths.push_back(s); CoTaskMemFree(s); }
                it->Release();
            }
        }
        arr->Release();
    }
    d->Release();
    return paths;
}

// ---------- fenêtre ----------
static RECT g_normalRect;
static bool g_wasZoomed = false;

bool plat::maximized() { return IsZoomed(g_hwnd); }
void plat::minimize() { ShowWindow(g_hwnd, SW_MINIMIZE); }
void plat::toggleMaximize() { ShowWindow(g_hwnd, IsZoomed(g_hwnd) ? SW_RESTORE : SW_MAXIMIZE); }
void plat::setFullscreen(bool on) {  // fenêtre sur tout l'écran (barre des tâches comprise), puis remise exactement comme avant
    static WINDOWPLACEMENT saved{sizeof saved};
    if (!on) { SetWindowPlacement(g_hwnd, &saved); return; }
    GetWindowPlacement(g_hwnd, &saved);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    if (IsZoomed(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    const RECT& r = mi.rcMonitor;
    SetWindowPos(g_hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
}
void plat::close() { PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
void plat::setTopmost(bool on) { SetWindowPos(g_hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }

void plat::enterMini(int w, int h) {
    WINDOWPLACEMENT wp{sizeof wp};
    GetWindowPlacement(g_hwnd, &wp);
    g_normalRect = wp.rcNormalPosition;  // taille « normale », même si la fenêtre était agrandie
    g_wasZoomed = IsZoomed(g_hwnd);
    if (g_wasZoomed) ShowWindow(g_hwnd, SW_RESTORE);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowPos(g_hwnd, nullptr, mi.rcWork.right - w - (int)(20 * S), mi.rcWork.bottom - h - (int)(20 * S), w, h, SWP_NOZORDER);
}

void plat::leaveMini() {
    RECT r = g_normalRect;
    SetWindowPos(g_hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER);
    if (g_wasZoomed) ShowWindow(g_hwnd, SW_MAXIMIZE);
}

void plat::setMiniHeight(int h) {
    RECT r;
    GetWindowRect(g_hwnd, &r);
    SetWindowPos(g_hwnd, nullptr, r.left, r.bottom - h, r.right - r.left, h, SWP_NOZORDER);
}

bool plat::wallpaperUV(ImVec2& uv0, ImVec2& uv1) {
    RECT wr; GetWindowRect(g_hwnd, &wr);
    MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    float mw = float(mi.rcMonitor.right - mi.rcMonitor.left), mh = float(mi.rcMonitor.bottom - mi.rcMonitor.top);
    uv0 = {(wr.left - mi.rcMonitor.left) / mw, (wr.top - mi.rcMonitor.top) / mh};
    uv1 = {(wr.right - mi.rcMonitor.left) / mw, (wr.bottom - mi.rcMonitor.top) / mh};
    return true;
}

// ---------- système ----------
void plat::openUrl(const std::string& url) { ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

void plat::setMediaKeys(bool on) {
    for (int i = 1; i <= 3; i++) UnregisterHotKey(g_hwnd, i);
    if (!on) return;
    RegisterHotKey(g_hwnd, 1, 0, VK_MEDIA_PLAY_PAUSE);
    RegisterHotKey(g_hwnd, 2, 0, VK_MEDIA_NEXT_TRACK);
    RegisterHotKey(g_hwnd, 3, 0, VK_MEDIA_PREV_TRACK);
}

static UINT vkOf(int k) {  // touche ImGui -> touche Windows
    if (k >= ImGuiKey_A && k <= ImGuiKey_Z) return 'A' + (k - ImGuiKey_A);
    if (k >= ImGuiKey_0 && k <= ImGuiKey_9) return '0' + (k - ImGuiKey_0);
    if (k >= ImGuiKey_F1 && k <= ImGuiKey_F24) return VK_F1 + (k - ImGuiKey_F1);
    if (k >= ImGuiKey_Keypad0 && k <= ImGuiKey_Keypad9) return VK_NUMPAD0 + (k - ImGuiKey_Keypad0);
    switch (k) {
    case ImGuiKey_Space: return VK_SPACE; case ImGuiKey_Enter: return VK_RETURN; case ImGuiKey_Tab: return VK_TAB; case ImGuiKey_Backspace: return VK_BACK;
    case ImGuiKey_LeftArrow: return VK_LEFT; case ImGuiKey_RightArrow: return VK_RIGHT; case ImGuiKey_UpArrow: return VK_UP; case ImGuiKey_DownArrow: return VK_DOWN;
    case ImGuiKey_PageUp: return VK_PRIOR; case ImGuiKey_PageDown: return VK_NEXT; case ImGuiKey_Home: return VK_HOME; case ImGuiKey_End: return VK_END;
    case ImGuiKey_Insert: return VK_INSERT; case ImGuiKey_Delete: return VK_DELETE; case ImGuiKey_Pause: return VK_PAUSE; case ImGuiKey_ScrollLock: return VK_SCROLL;
    case ImGuiKey_Comma: return VK_OEM_COMMA; case ImGuiKey_Period: return VK_OEM_PERIOD; case ImGuiKey_Minus: return VK_OEM_MINUS; case ImGuiKey_Equal: return VK_OEM_PLUS;
    case ImGuiKey_Semicolon: return VK_OEM_1; case ImGuiKey_Slash: return VK_OEM_2; case ImGuiKey_GraveAccent: return VK_OEM_3; case ImGuiKey_LeftBracket: return VK_OEM_4;
    case ImGuiKey_Backslash: return VK_OEM_5; case ImGuiKey_RightBracket: return VK_OEM_6; case ImGuiKey_Apostrophe: return VK_OEM_7;
    case ImGuiKey_KeypadAdd: return VK_ADD; case ImGuiKey_KeypadSubtract: return VK_SUBTRACT; case ImGuiKey_KeypadMultiply: return VK_MULTIPLY; case ImGuiKey_KeypadDivide: return VK_DIVIDE;
    }
    return 0;
}

int plat::setHotkeys(const int* hk, int n) {  // id 11, 12... : WM_HOTKEY -> app::media
    int bad = 0;
    for (int i = 0; i < n; i++) {
        UnregisterHotKey(g_hwnd, 11 + i);
        UINT vk = vkOf(hk[i * 2 + 1]), m = hk[i * 2];
        if (!vk) continue;
        UINT mods = MOD_NOREPEAT | (m & 1 ? MOD_CONTROL : 0) | (m & 2 ? MOD_SHIFT : 0) | (m & 4 ? MOD_ALT : 0) | (m & 8 ? MOD_WIN : 0);
        if (!RegisterHotKey(g_hwnd, 11 + i, mods, vk)) bad |= 1 << i;
    }
    return bad;
}

void plat::setStartup(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &k)) return;
    std::wstring v = L"\"" + (g_bin / "Glass.exe").wstring() + L"\"";
    if (on) RegSetValueExW(k, L"Glass", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)(v.size() + 1) * 2);
    else RegDeleteValueW(k, L"Glass");
    RegCloseKey(k);
}

// ---------- icône près de l'horloge (option « fermer = réduire ») ----------
static NOTIFYICONDATAW g_nid{sizeof g_nid};
static HICON g_customIcon;  // logo choisi dans les réglages
static bool g_trayShown = false, g_quitting = false;

static void showTray(bool on) {
    if (on == g_trayShown) return;
    g_nid.hWnd = g_hwnd; g_nid.uID = 1; g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP + 1;
    g_nid.hIcon = g_customIcon ? g_customIcon : LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Glass");
    Shell_NotifyIconW(on ? NIM_ADD : NIM_DELETE, &g_nid);
    g_trayShown = on;
}

// Encart multimédia de Windows (volume, écran de verrouillage) : titre, pochette, boutons ⏮ ⏯ ⏭.
static void smtcUpdate(const std::string& title, const std::string& artist, const std::string& image, bool playing) {
    using namespace winrt::Windows::Media;
    static SystemMediaTransportControls smtc{nullptr};
    static bool failed = false;
    static std::string last;
    static int lastPlaying = -1;
    if (failed) return;
    try {
        if (!smtc) {
            auto interop = winrt::get_activation_factory<SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
            winrt::check_hresult(interop->GetForWindow(g_hwnd, winrt::guid_of<SystemMediaTransportControls>(), winrt::put_abi(smtc)));
            smtc.IsEnabled(true); smtc.IsPlayEnabled(true); smtc.IsPauseEnabled(true); smtc.IsNextEnabled(true); smtc.IsPreviousEnabled(true);
            smtc.ButtonPressed([](auto&&, SystemMediaTransportControlsButtonPressedEventArgs const& a) {
                auto b = a.Button();  // appelé sur un autre fil : on passe par le même chemin que les touches du clavier
                int c = b == SystemMediaTransportControlsButton::Play || b == SystemMediaTransportControlsButton::Pause ? 1
                      : b == SystemMediaTransportControlsButton::Next ? 2 : b == SystemMediaTransportControlsButton::Previous ? 3 : 0;
                if (c) PostMessageW(g_hwnd, WM_HOTKEY, c, 0);
            });
        }
        std::string key = title + '\n' + artist + '\n' + image;
        if (key != last) {
            last = key;
            auto u = smtc.DisplayUpdater();
            u.Type(MediaPlaybackType::Music);
            u.MusicProperties().Title(winrt::to_hstring(title));
            u.MusicProperties().Artist(winrt::to_hstring(artist));
            // shortcut: seulement les pochettes en ligne, pas celles des fichiers locaux ; passer par StorageFile si besoin
            if (image.rfind("http", 0) == 0)
                u.Thumbnail(winrt::Windows::Storage::Streams::RandomAccessStreamReference::CreateFromUri(winrt::Windows::Foundation::Uri(winrt::to_hstring(image))));
            else u.Thumbnail(nullptr);
            u.Update();
        }
        if (lastPlaying != (int)playing) {
            lastPlaying = playing;
            smtc.PlaybackStatus(playing ? MediaPlaybackStatus::Playing : MediaPlaybackStatus::Paused);
        }
    } catch (...) { failed = true; }  // Windows sans ces fonctions (éditions N...) : on s'en passe
}

// Notification Windows « nouveau titre » : silencieuse, remplace la précédente au lieu de s'empiler.
// Logo de Glass en PNG sur le disque (les notifications ne lisent que des fichiers) : tiré de l'icône de l'exe, une fois.
static fs::path logoPng() {
    fs::path f = g_dir / "glass-logo.png";
    if (fs::exists(f)) return f;
    IWICImagingFactory* wic = nullptr; IWICBitmap* bmp = nullptr; IWICStream* st = nullptr; IWICBitmapEncoder* enc = nullptr; IWICBitmapFrameEncode* fr = nullptr;
    HICON hi = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0);
    bool ok = hi && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))
        && SUCCEEDED(wic->CreateBitmapFromHICON(hi, &bmp)) && SUCCEEDED(wic->CreateStream(&st))
        && SUCCEEDED(st->InitializeFromFilename(f.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))
        && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr))
        && SUCCEEDED(fr->WriteSource(bmp, nullptr)) && SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    for (IUnknown* u : std::initializer_list<IUnknown*>{fr, enc, st, bmp, wic}) if (u) u->Release();
    if (hi) DestroyIcon(hi);
    if (!ok) { std::error_code ec; fs::remove(f, ec); return {}; }
    return f;
}

// Raccourci « Glass » du menu Démarrer, avec l'identité des notifications : les interfaces qui remplacent celles de Windows
// (Seelen UI...) y prennent le logo au lieu du registre. Réécrit seulement s'il manque ou pointe vers une autre copie de Glass.
static void startMenuShortcut() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::wstring app = (g_bin / "Glass.exe").wstring();
    const wchar_t* exe = app.c_str();
    wchar_t cur[MAX_PATH] = {};
    PWSTR dir = nullptr; IShellLinkW* ln = nullptr; IPersistFile* pf = nullptr; IPropertyStore* ps = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &dir)) && SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ln)))
        && SUCCEEDED(ln->QueryInterface(IID_PPV_ARGS(&pf)))) {
        std::wstring lnk = std::wstring(dir) + L"\\Glass.lnk";
        if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) ln->GetPath(cur, MAX_PATH, nullptr, 0);
        PROPVARIANT id;
        if (_wcsicmp(cur, exe) && SUCCEEDED(ln->QueryInterface(IID_PPV_ARGS(&ps))) && SUCCEEDED(InitPropVariantFromString(L"Glass.Player", &id))) {
            ln->SetPath(exe);
            ln->SetWorkingDirectory(fs::path(exe).parent_path().c_str());
            ln->SetIconLocation(exe, 0);
            ps->SetValue(PKEY_AppUserModel_ID, id);
            ps->Commit();
            pf->Save(lnk.c_str(), TRUE);
            PropVariantClear(&id);
        }
    }
    for (IUnknown* u : std::initializer_list<IUnknown*>{ps, pf, ln}) if (u) u->Release();
    CoTaskMemFree(dir);
    CoUninitialize();
}

// Le toast affiché : gardé pour recevoir les clics sur ses boutons tant que Glass tourne.
static winrt::Windows::UI::Notifications::ToastNotification g_toast{nullptr};
static std::mutex g_toastMx;
void plat::notify(const std::string& title, const std::string& artist, const std::string& album, const std::string& image, bool release) {
    if (!release && GetForegroundWindow() == g_hwnd) return;  // tu regardes déjà Glass
    std::thread([=] {
        try {
            using namespace winrt::Windows::UI::Notifications;
            using namespace winrt::Windows::Data::Xml::Dom;
            winrt::init_apartment();
            static bool mta = [] { CO_MTA_USAGE_COOKIE c; return SUCCEEDED(CoIncrementMTAUsage(&c)); }();  // les clics arrivent après la fin de ce thread
            (void)mta;
            // Glass n'est pas installé comme une app du Store : on déclare son nom pour les notifications
            static bool registered = [] {
                HKEY k;
                if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\AppUserModelId\\Glass.Player", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr)) return false;
                RegSetValueExW(k, L"DisplayName", 0, REG_SZ, (const BYTE*)L"Glass", sizeof L"Glass");
                std::wstring icon = logoPng().wstring();  // logo à côté de « Glass » en haut de la notification
                if (!icon.empty()) RegSetValueExW(k, L"IconUri", 0, REG_SZ, (const BYTE*)icon.c_str(), (DWORD)((icon.size() + 1) * sizeof(wchar_t)));
                RegCloseKey(k);
                std::thread(startMenuShortcut).join();  // son propre thread : les raccourcis veulent un autre mode COM que les notifications
                return true;
            }();
            if (!registered) return;
            fs::path cover;  // les notifications n'affichent que des images sur le disque
            if (image.rfind("http", 0) == 0) {
                static std::atomic<int> n{0};
                std::string bytes = plat::httpGet(image);
                if (!bytes.empty()) { cover = g_dir / ("notify-cover" + std::to_string(n++ % 3) + ".jpg"); std::ofstream(cover, std::ios::binary) << bytes; }
            }
            if (cover.empty()) cover = logoPng();  // pas de pochette : le logo à la place
            // titre en gras sur une ligne, artiste, album en petit en bas ; trois boutons de lecture
            XmlDocument doc;
            doc.LoadXml(L"<toast launch=\"open\"><visual><binding template=\"ToastGeneric\">"
                        L"<text hint-maxLines=\"1\"/><text hint-maxLines=\"1\"/><text placement=\"attribution\"/></binding></visual>"
                        L"<actions><action content=\"⏮  Previous\" arguments=\"prev\"/><action content=\"⏯  Pause\" arguments=\"pause\"/>"
                        L"<action content=\"Next  ⏭\" arguments=\"next\"/></actions><audio silent=\"true\"/></toast>");
            if (release) { auto a = doc.GetElementsByTagName(L"actions").Item(0); a.ParentNode().RemoveChild(a); }  // pas un titre en cours : sans boutons
            auto texts = doc.GetElementsByTagName(L"text");
            texts.Item(0).AppendChild(doc.CreateTextNode(winrt::to_hstring(title)));
            texts.Item(1).AppendChild(doc.CreateTextNode(winrt::to_hstring(artist)));
            texts.Item(2).AppendChild(doc.CreateTextNode(winrt::to_hstring(album.empty() ? std::string("Now playing") : album)));
            if (!cover.empty()) {
                XmlElement img = doc.CreateElement(L"image");
                img.SetAttribute(L"placement", L"appLogoOverride");
                img.SetAttribute(L"src", cover.wstring());
                doc.GetElementsByTagName(L"binding").Item(0).AppendChild(img);
            }
            ToastNotification toast(doc);
            toast.Tag(release ? L"release" : L"track"); toast.Group(L"glass");
            toast.Activated([](auto const&, winrt::Windows::Foundation::IInspectable const& args) {  // un bouton, ou la notification elle-même
                std::wstring a = args.as<ToastActivatedEventArgs>().Arguments().c_str();
                if (a == L"prev") PostMessageW(g_hwnd, WM_HOTKEY, 3, 0);
                else if (a == L"pause") PostMessageW(g_hwnd, WM_HOTKEY, 1, 0);
                else if (a == L"next") PostMessageW(g_hwnd, WM_HOTKEY, 2, 0);
                else PostMessageW(g_hwnd, WM_APP + 3, 0, 0);  // ramène Glass devant
            });
            ToastNotificationManager::CreateToastNotifier(L"Glass.Player").Show(toast);
            std::lock_guard lk(g_toastMx);
            g_toast = toast;
        } catch (...) {}  // notifications coupées ou indisponibles : on s'en passe
    }).detach();
}

// ---------- barre des tâches : boutons sous l'aperçu de la fenêtre (précédent, lecture / pause, suivant) ----------
static bool g_playing = false;
static UINT g_taskMsg = 0;  // Windows vient de créer notre bouton dans la barre des tâches (aussi après un redémarrage de l'Explorateur)
static HICON glyphIcon(wchar_t c) {  // un caractère de la police d'icônes de Windows, clair ou foncé selon la barre des tâches
    const int n = GetSystemMetrics(SM_CXSMICON);
    DWORD light = 0, sz = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz);
    BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), n, -n, 1, 32};
    DWORD* px = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0), mask = CreateBitmap(n, n, 1, 1, std::vector<BYTE>(n * n).data());
    HFONT f = CreateFontW(-n, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe MDL2 Assets");
    HGDIOBJ ob = SelectObject(dc, bmp), of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, 0xFFFFFF);
    RECT r{0, 0, n, n};
    DrawTextW(dc, &c, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP | DT_NOPREFIX);
    GdiFlush();
    if (px) for (int i = 0; i < n * n; i++) px[i] = (px[i] & 255) << 24 | (light ? 0x202020 : 0xFFFFFF);  // luminosité -> transparence
    SelectObject(dc, of); SelectObject(dc, ob);
    ICONINFO ii{TRUE, 0, 0, mask, bmp};
    HICON h = CreateIconIndirect(&ii);
    DeleteObject(f); DeleteObject(bmp); DeleteObject(mask); DeleteDC(dc);
    return h;
}
static void taskButtons(bool add) {  // add : bouton tout neuf ; sinon, seulement si lecture / pause a changé
    static ITaskbarList3* bar = nullptr;
    static int last = -1;  // -1 : pas encore de boutons
    if (!add && (last < 0 || last == (int)g_playing)) return;
    if (!bar && (FAILED(CoCreateInstance(__uuidof(TaskbarList), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&bar))) || FAILED(bar->HrInit()))) return;
    const struct { int cmd; wchar_t glyph; const wchar_t* tip; } k[3] = {{3, 0xE892, L"Previous"}, {1, g_playing ? (wchar_t)0xE769 : (wchar_t)0xE768, g_playing ? L"Pause" : L"Play"}, {2, 0xE893, L"Next"}};
    THUMBBUTTON b[3]{};
    for (int i = 0; i < 3; i++) {
        b[i].dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS; b[i].dwFlags = THBF_ENABLED;
        b[i].iId = k[i].cmd; b[i].hIcon = glyphIcon(k[i].glyph); wcscpy_s(b[i].szTip, k[i].tip);
    }
    if (SUCCEEDED(add ? bar->ThumbBarAddButtons(g_hwnd, 3, b) : bar->ThumbBarUpdateButtons(g_hwnd, 3, b))) last = g_playing;
    for (auto& x : b) if (x.hIcon) DestroyIcon(x.hIcon);  // la barre des tâches garde sa copie
}
// Glass épinglé : l'épingle ouvre Glass.exe, mais la fenêtre est à GlassPlayer.exe. La même identité des deux côtés, sinon Windows montre deux icônes.
static void fixPins() {
    using Microsoft::WRL::ComPtr;
    PWSTR dir = nullptr;
    const std::wstring app = (g_bin / "Glass.exe").wstring(), player = (g_bin / "GlassPlayer.exe").wstring();
    std::error_code ec;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_UserPinned, 0, nullptr, &dir))) for (auto& e : fs::directory_iterator(fs::path(dir) / "TaskBar", ec)) {
        ComPtr<IShellLinkW> ln; ComPtr<IPersistFile> pf; ComPtr<IPropertyStore> ps;
        wchar_t cur[MAX_PATH] = {};
        if (_wcsicmp(e.path().extension().c_str(), L".lnk") || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ln))) || FAILED(ln.As(&pf)) || FAILED(ln.As(&ps)) ||
            FAILED(pf->Load(e.path().c_str(), STGM_READWRITE)) || FAILED(ln->GetPath(cur, MAX_PATH, nullptr, 0)) || (_wcsicmp(cur, app.c_str()) && _wcsicmp(cur, player.c_str()))) continue;  // seulement les épingles de ce Glass
        PROPVARIANT id;
        PropVariantInit(&id);
        ps->GetValue(PKEY_AppUserModel_ID, &id);
        bool ok = id.vt == VT_LPWSTR && !wcscmp(id.pwszVal, L"Glass.Player");
        PropVariantClear(&id);
        if (ok || FAILED(InitPropVariantFromString(L"Glass.Player", &id))) continue;
        ln->SetPath(app.c_str());
        ps->SetValue(PKEY_AppUserModel_ID, id); ps->Commit();
        PropVariantClear(&id);
        if (SUCCEEDED(pf->Save(nullptr, TRUE))) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    CoTaskMemFree(dir);
}

void plat::nowPlaying(const std::string& title, const std::string& artist, const std::string& image, bool playing) {
    g_playing = playing;
    if (title.empty()) return;
    smtcUpdate(title, artist, image, playing);
    if (!g_trayShown) return;  // infobulle de l'icône = titre en cours
    std::wstring tip = widen(title + " - " + artist).substr(0, 120);
    if (tip != g_nid.szTip) { wcscpy_s(g_nid.szTip, tip.c_str()); Shell_NotifyIconW(NIM_MODIFY, &g_nid); }
}

void plat::setAppIcon(const uint8_t* px, int w, int h) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    HICON big = nullptr, smallIco = nullptr;
    if (px) {  // image RGBA -> icône 32 bits avec transparence
        BITMAPV5HEADER bi{};
        bi.bV5Size = sizeof bi; bi.bV5Width = w; bi.bV5Height = -h; bi.bV5Planes = 1; bi.bV5BitCount = 32; bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
        void* bits = nullptr;
        HDC dc = GetDC(nullptr);
        HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, dc);
        if (color && bits) {
            auto* d = (uint8_t*)bits;
            for (int i = 0; i < w * h; i++) { d[i * 4] = px[i * 4 + 2]; d[i * 4 + 1] = px[i * 4 + 1]; d[i * 4 + 2] = px[i * 4]; d[i * 4 + 3] = px[i * 4 + 3]; }
            HBITMAP mask = CreateBitmap(w, h, 1, 1, nullptr);
            ICONINFO ii{TRUE, 0, 0, mask, color};
            big = smallIco = CreateIconIndirect(&ii);
            DeleteObject(mask);
        }
        if (color) DeleteObject(color);
    }
    if (!big) {  // logo d'origine
        big = LoadIconW(inst, MAKEINTRESOURCEW(1));
        smallIco = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    }
    SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
    SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)smallIco);
    HICON old = g_customIcon;
    g_customIcon = px ? big : nullptr;
    if (g_trayShown) { g_nid.hIcon = big; Shell_NotifyIconW(NIM_MODIFY, &g_nid); }
    if (old) DestroyIcon(old);
}

void plat::restart() {
    std::wstring cmd = L"\"" + (g_bin / "Glass.exe").wstring() + L"\" --after-update";
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_bin.c_str(), &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    PostMessageW(g_hwnd, WM_APP + 2, 0, 0);  // on quitte pour de bon (même si « fermer = réduire »)
}

// Mise à jour : les nouveaux fichiers remplacent les anciens (un programme lancé peut être renommé, pas écrasé), puis Glass se relance.
std::string plat::installUpdate(const fs::path& zip) {
    fs::path tmp = g_bin / "update";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);
    if (!plat::run({"tar.exe", "-xf", zip.u8string(), "-C", tmp.u8string()}, 120000)) return "couldn't extract the archive";
    if (!fs::exists(tmp / "Glass.exe")) return "invalid archive";
    for (auto& e : fs::directory_iterator(tmp, ec)) {
        fs::path dst = g_bin / e.path().filename(), old = dst;
        old += ".old";
        fs::remove(old, ec);
        if (fs::exists(dst)) { fs::rename(dst, old, ec); if (ec) return "couldn't replace " + dst.filename().u8string(); }
        fs::copy_file(e.path(), dst, fs::copy_options::overwrite_existing, ec);
        if (ec) { fs::rename(old, dst, ec); return "couldn't copy " + dst.filename().u8string(); }
    }
    fs::remove_all(tmp, ec);
    fs::remove(zip, ec);
    restart();
    return "";
}

static void showWindowAgain() {
    showTray(false);
    ShowWindow(g_hwnd, SW_SHOW);
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

static HWND findGlassHere() {  // fenêtre (même cachée près de l'horloge) du Glass lancé depuis ce dossier
    struct Q { HWND found; } q{nullptr};
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        auto& q = *(Q*)p;
        wchar_t cls[16], path[MAX_PATH];
        DWORD pid, n = MAX_PATH;
        if (!GetClassNameW(h, cls, 16) || wcscmp(cls, L"Glass")) return TRUE;
        GetWindowThreadProcessId(h, &pid);
        HANDLE pr = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        bool same = pr && QueryFullProcessImageNameW(pr, 0, path, &n) && !_wcsicmp(fs::path(path).parent_path().c_str(), g_bin.c_str());
        if (pr) CloseHandle(pr);
        if (same) q.found = h;
        return !same;
    }, (LPARAM)&q);
    return q.found;
}

// ---------- fenêtre sans bordure + DirectX 11 ----------
static ID3D11DeviceContext* g_ctx;
static IDXGISwapChain* g_swap;
static HANDLE g_frameWait;  // signalé quand le compositeur peut prendre une nouvelle image (latence 1)
static const UINT kSwapFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

// Surface transparente posée sur une fenêtre (DirectComposition) : on voit ce qu'il y a derrière partout où rien n'est dessiné.
struct Clear {
    IDXGISwapChain1* swap = nullptr; ID3D11RenderTargetView* rtv = nullptr; IDCompositionDevice* dev = nullptr; IDCompositionTarget* tgt = nullptr; IDCompositionVisual* vis = nullptr;
    void close() {
        for (IUnknown* x : {(IUnknown*)rtv, (IUnknown*)vis, (IUnknown*)tgt, (IUnknown*)dev, (IUnknown*)swap}) if (x) x->Release();
        *this = {};
    }
    bool open(HWND hwnd, int w, int h) {
        using Microsoft::WRL::ComPtr;
        ComPtr<IDXGIDevice> dd; ComPtr<IDXGIAdapter> ad; ComPtr<IDXGIFactory2> f; ComPtr<ID3D11Texture2D> bb;
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = w; sd.Height = h; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(g_dev->QueryInterface(IID_PPV_ARGS(&dd))) || FAILED(dd->GetAdapter(&ad)) || FAILED(ad->GetParent(IID_PPV_ARGS(&f))) || FAILED(f->CreateSwapChainForComposition(g_dev, &sd, nullptr, &swap)) ||
            FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&bb))) || FAILED(g_dev->CreateRenderTargetView(bb.Get(), nullptr, &rtv)) ||
            FAILED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&dev))) || FAILED(dev->CreateTargetForHwnd(hwnd, TRUE, &tgt)) || FAILED(dev->CreateVisual(&vis))) { close(); return false; }
        vis->SetContent(swap); tgt->SetRoot(vis); dev->Commit();
        return true;
    }
};

// ---------- fond d'écran animé : une fenêtre glissée derrière les icônes du bureau (WorkerW), dessinée ~30 fois par seconde ----------
// clear : posée sur le fond d'écran de Windows (ou d'un autre logiciel), sans le remplacer ; elle ne couvre alors que l'écran principal (x, y).
static struct Desk { HWND hwnd = nullptr; IDXGISwapChain* swap = nullptr; ID3D11RenderTargetView* rtv = nullptr; Clear clear; int x = 0, y = 0, w = 0, h = 0; double last = 0; std::vector<ImVec4> mons; bool still = false, hidden = false; } g_desk;
static HWND deskParent() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, nullptr);  // demande à l'Explorateur la couche entre l'image du bureau et les icônes
    HWND worker = nullptr;
    EnumWindows([](HWND top, LPARAM lp) -> BOOL {
        if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) *(HWND*)lp = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        return TRUE;
    }, (LPARAM)&worker);
    if (!worker) worker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);  // Windows 11 récent : elle est dans Progman
    return worker ? worker : progman;
}
void plat::setDesktopBg(bool on, bool clear) {
    if (g_desk.hwnd) {
        const bool was = g_desk.clear.swap != nullptr;
        g_desk.clear.close();
        if (g_desk.rtv) g_desk.rtv->Release();
        if (g_desk.swap) g_desk.swap->Release();
        DestroyWindow(g_desk.hwnd);
        g_desk = {};
        if (!was) {  // l'image du bureau revient
            std::wstring wall = widen(plat::wallpaper());
            SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, (void*)wall.c_str(), 0);
        }
    }
    if (!on || !g_dev) return;
    HWND parent = deskParent();
    if (!parent) return;
    static bool reg = [] { WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GlassDesktop"; return RegisterClassW(&wc) != 0; }();
    (void)reg;
    RECT r;
    GetClientRect(parent, &r);
    g_desk.w = std::max(1L, r.right); g_desk.h = std::max(1L, r.bottom);
    struct Mons { std::vector<ImVec4>* v; int vx, vy; } ms{&g_desk.mons, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN)};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM lp) -> BOOL {  // chaque écran, en coordonnées du bureau (le principal d'abord)
        auto* c = (Mons*)lp;
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(hm, &mi);
        ImVec4 rc{(float)(mi.rcMonitor.left - c->vx), (float)(mi.rcMonitor.top - c->vy), (float)(mi.rcMonitor.right - mi.rcMonitor.left), (float)(mi.rcMonitor.bottom - mi.rcMonitor.top)};
        if (mi.dwFlags & MONITORINFOF_PRIMARY) c->v->insert(c->v->begin(), rc); else c->v->push_back(rc);
        return TRUE;
    }, (LPARAM)&ms);
    if (clear && !g_desk.mons.empty()) {
        const ImVec4 m = g_desk.mons[0];
        g_desk.hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, L"GlassDesktop", L"", WS_CHILD | WS_VISIBLE, (int)m.x, (int)m.y, (int)m.z, (int)m.w, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (g_desk.hwnd && g_desk.clear.open(g_desk.hwnd, (int)m.z, (int)m.w)) {
            g_desk.x = (int)m.x; g_desk.y = (int)m.y; g_desk.w = (int)m.z; g_desk.h = (int)m.w;
            g_desk.mons = {{0, 0, m.z, m.w}};
            return;
        }
        if (g_desk.hwnd) DestroyWindow(g_desk.hwnd);  // transparence refusée : comme avant, avec une copie de l'image du bureau
    }
    g_desk.hwnd = CreateWindowExW(0, L"GlassDesktop", L"", WS_CHILD | WS_VISIBLE, 0, 0, g_desk.w, g_desk.h, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_desk.hwnd) return;
    IDXGIDevice* dd = nullptr; IDXGIAdapter* ad = nullptr; IDXGIFactory* f = nullptr;
    if (SUCCEEDED(g_dev->QueryInterface(IID_PPV_ARGS(&dd))) && SUCCEEDED(dd->GetAdapter(&ad)) && SUCCEEDED(ad->GetParent(IID_PPV_ARGS(&f)))) {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2; sd.BufferDesc.Width = g_desk.w; sd.BufferDesc.Height = g_desk.h; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = g_desk.hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;  // modèle flip : pas de copie en plus dans le compositeur
        f->CreateSwapChain(g_dev, &sd, &g_desk.swap);
    }
    for (IUnknown* x : {(IUnknown*)f, (IUnknown*)ad, (IUnknown*)dd}) if (x) x->Release();
    ID3D11Texture2D* bb = nullptr;
    if (g_desk.swap && SUCCEEDED(g_desk.swap->GetBuffer(0, IID_PPV_ARGS(&bb)))) { g_dev->CreateRenderTargetView(bb, nullptr, &g_desk.rtv); bb->Release(); }
}
static bool notGame(DWORD pid) {  // Discord (PTB, Canary) et les navigateurs : en grand, leur fenêtre peut couvrir tout l'écran comme un jeu
    wchar_t path[MAX_PATH * 2] = L"";
    DWORD n = MAX_PATH * 2;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) { QueryFullProcessImageNameW(h, 0, path, &n); CloseHandle(h); }
    const wchar_t* exe = PathFindFileNameW(path);
    for (const wchar_t* k : {L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe", L"arc.exe", L"zen.exe", L"librewolf.exe", L"waterfox.exe", L"chromium.exe", L"thorium.exe", L"browser.exe"}) if (!_wcsicmp(exe, k)) return true;
    return !_wcsnicmp(exe, L"Discord", 7);
}
static double g_gameAt = -1;  // dernière vérification ; -1 : tout de suite
// Écran couvert par un jeu en plein écran, nullptr sinon. Vérifié 4 fois par seconde au plus.
static HMONITOR gameScreen() {
    static HMONITOR found = nullptr;
    if (nowS() - g_gameAt < 0.25) return found;
    g_gameAt = nowS(); found = nullptr;
    HWND h = GetForegroundWindow();
    DWORD pid = 0;
    if (!h || !IsWindowVisible(h) || !GetWindowThreadProcessId(h, &pid) || pid == GetCurrentProcessId()) return found;
    LONG st = GetWindowLongW(h, GWL_STYLE), ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((st & WS_CAPTION) == WS_CAPTION || (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return found;  // fenêtre agrandie (barre des tâches masquée), bureau, docks
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return found;
    RECT r;
    HMONITOR m = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof mi};
    if (GetWindowRect(h, &r) && GetMonitorInfoW(m, &mi) && r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom && !notGame(pid)) found = m;
    return found;
}

// Fenêtres opaques placées devant (toutes, ou seulement celles au-dessus de "stop") : ce qu'elles cachent n'a pas besoin d'être dessiné.
static std::vector<RECT> coveringWindows(HWND stop) {
    struct Ctx { HWND stop; std::vector<RECT> v; } c{stop, {}};
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        Ctx& c = *(Ctx*)lp;
        if (w == c.stop) return FALSE;
        if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
        // calques, barres, superpositions : peuvent être transparentes, elles ne cachent rien
        if (GetWindowLongW(w, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP)) return TRUE;
        RECT r;
        if (!GetWindowRect(w, &r) || r.right - r.left < 300 || r.bottom - r.top < 150) return TRUE;
        int cloaked = 0;  // autre bureau virtuel, application du Store en veille
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
        wchar_t cls[64] = L"";
        GetClassNameW(w, cls, 64);
        for (const wchar_t* k : {L"Progman", L"WorkerW", L"Windows.UI.Core.CoreWindow", L"CASCADIA_HOSTING_WINDOW_CLASS"}) if (!wcscmp(cls, k)) return TRUE;  // bureau, menu Démarrer, terminal (parfois transparent)
        c.v.push_back(r);
        return TRUE;
    }, (LPARAM)&c);
    return c.v;
}
static bool inside(const RECT& k, const std::vector<RECT>& over) {  // k entièrement caché par une seule fenêtre
    for (const RECT& r : over) if (r.left <= k.left && r.top <= k.top && r.right >= k.right && r.bottom >= k.bottom) return true;
    return false;
}
static std::vector<ImVec4> deskSeen() {  // parties du bureau encore visibles : écrans entiers, ou la bande de la barre des tâches (translucide) sous une fenêtre agrandie
    std::vector<ImVec4> seen;
    const std::vector<RECT> over = coveringWindows(nullptr);
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN) + g_desk.x, vy = GetSystemMetrics(SM_YVIRTUALSCREEN) + g_desk.y;
    for (const ImVec4& m : g_desk.mons) {
        MONITORINFO mi{sizeof mi};
        if (!GetMonitorInfoW(MonitorFromPoint({(LONG)(m.x + m.z / 2) + vx, (LONG)(m.y + m.w / 2) + vy}, MONITOR_DEFAULTTONEAREST), &mi) || !inside(mi.rcWork, over)) { seen.push_back(m); continue; }
        if (inside(mi.rcMonitor, over)) continue;
        const RECT &a = mi.rcMonitor, &w = mi.rcWork;
        for (const RECT& r : {RECT{a.left, a.top, a.right, w.top}, RECT{a.left, w.bottom, a.right, a.bottom}, RECT{a.left, w.top, w.left, w.bottom}, RECT{w.right, w.top, a.right, w.bottom}})
            if (r.right > r.left && r.bottom > r.top) seen.push_back({(float)(r.left - vx), (float)(r.top - vy), (float)(r.right - r.left), (float)(r.bottom - r.top)});
    }
    return seen;
}
static bool glassShown() {  // la fenêtre se voit : ni réduite, ni entièrement cachée derrière une autre
    if (!IsWindowVisible(g_hwnd) || IsIconic(g_hwnd)) return false;
    if (GetForegroundWindow() == g_hwnd) return true;
    static double at = 0;
    static bool seen = true;
    RECT r;
    if (nowS() - at > 0.05) { at = nowS(); seen = !GetWindowRect(g_hwnd, &r) || !inside(r, coveringWindows(g_hwnd)); }  // 20 fois par seconde au plus
    return seen;
}

// Une liste de dessin à part, rendue dans une autre fenêtre que celle de Glass (même si Glass est réduit).
static void renderTo(ID3D11RenderTargetView* rtv, IDXGISwapChain* swap, ImVec2 size, UINT sync, const std::function<void(ImDrawList*)>& draw) {
    static ImDrawList* dl = new ImDrawList(ImGui::GetDrawListSharedData());
    dl->_ResetForNewFrame();
    dl->PushTexture(ImGui::GetIO().Fonts->TexRef);
    dl->PushClipRect({0, 0}, size);
    draw(dl);
    dl->PopClipRect();
    dl->PopTexture();
    ImDrawData dd;
    dd.Valid = true; dd.CmdListsCount = 1; dd.CmdLists.push_back(dl);
    dd.TotalVtxCount = dl->VtxBuffer.Size; dd.TotalIdxCount = dl->IdxBuffer.Size;
    dd.DisplayPos = {0, 0}; dd.DisplaySize = size; dd.FramebufferScale = {1, 1};
    dd.Textures = &ImGui::GetIO().Fonts->TexList;  // la liste à jour : celle de GetPlatformIO() ne suit que les images de la fenêtre (lettres absentes quand Glass est réduit)
    const float clear[4] = {0, 0, 0, 0};
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(&dd);
    swap->Present(sync, 0);
}

static void deskRender() {
    const bool clear = g_desk.clear.swap != nullptr;
    if ((!g_desk.rtv && !clear) || ImGui::GetFrameCount() == 0) return;
    bool still = gameScreen() && app::gamePause();
    if (still && g_desk.still) return;  // jeu en plein écran : plus rien à dessiner
    double t = nowS();
    if (still == g_desk.still && t - g_desk.last < (g_desk.hidden ? 0.1 : 1.0 / std::max(1, app::desktopFps())) - 0.005) return;
    g_desk.last = t; g_desk.still = still;
    const std::vector<ImVec4> seen = still ? g_desk.mons : deskSeen();  // image figée : entière, elle reste en place au retour du jeu
    if ((g_desk.hidden = seen.empty())) return;  // tout est caché derrière des fenêtres : la dernière image reste en place
    ImVec2 size{(float)g_desk.w, (float)g_desk.h};
    if (clear && GetWindow(g_desk.hwnd, GW_HWNDPREV)) SetWindowPos(g_desk.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // devant le fond animé d'un autre logiciel, même ouvert après
    renderTo(clear ? g_desk.clear.rtv : g_desk.rtv, clear ? g_desk.clear.swap : g_desk.swap, size, 1, [&](ImDrawList* dl) { app::desktopFrame(dl, size, g_desk.mons, seen, still, clear); });
}

// ---------- bandeau par-dessus les jeux : petite fenêtre transparente (DirectComposition), traversée par la souris ; rien n'est injecté dans le jeu ----------
static struct Over { HWND hwnd = nullptr; Clear c; int w = 0, h = 0; float s = 0; bool shown = false; } g_over;
static void overlayClose() {
    g_over.c.close();
    if (g_over.hwnd) DestroyWindow(g_over.hwnd);
    g_over = {};
}
static bool overlayOpen(float s) {
    static bool reg = [] { WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GlassOverlay"; return RegisterClassW(&wc) != 0; }();
    (void)reg;
    overlayClose();
    g_over.s = s; g_over.w = (int)(560 * s); g_over.h = (int)(72 * s);
    g_over.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, L"GlassOverlay", L"", WS_POPUP, 0, 0, g_over.w, g_over.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_over.hwnd) return false;
    SetLayeredWindowAttributes(g_over.hwnd, 0, 255, LWA_ALPHA);
    if (!g_over.c.open(g_over.hwnd, g_over.w, g_over.h)) return false;
    return true;
}
static int overlayRender() {  // délai avant la prochaine vérification, -1 = rien à surveiller
    static bool broken = false;
    if (broken || ImGui::GetFrameCount() == 0) return -1;
    HMONITOR game = gameScreen();
    app::Overlay o = app::overlay(game != nullptr, GetForegroundWindow() == g_hwnd);
    if (!o.show) { if (g_over.shown) { ShowWindow(g_over.hwnd, SW_HIDE); g_over.shown = false; } return -1; }
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(game ? game : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT m = game ? mi.rcMonitor : mi.rcWork;
    float s = std::max(1.f, std::min(mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top) / 1080.f) * o.scale;
    bool fresh = !g_over.shown;
    if (!g_over.hwnd || std::fabs(s - g_over.s) > 0.01f) { if (!overlayOpen(s)) { overlayClose(); broken = true; return -1; } fresh = true; }
    static int pos = -1;
    if (fresh || o.draw || pos != o.pos) {
        pos = o.pos;
        int gap = (int)(18 * s), col = pos % 3, x = col == 0 ? m.left + gap : col == 1 ? (m.left + m.right - g_over.w) / 2 : m.right - g_over.w - gap;
        SetWindowPos(g_over.hwnd, HWND_TOPMOST, x, pos < 3 ? m.top + gap : m.bottom - g_over.h - gap, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);  // repassé devant à chaque phrase
        g_over.shown = true;
        ImVec2 size{(float)g_over.w, (float)g_over.h};
        renderTo(g_over.c.rtv, g_over.c.swap, size, 0, [&](ImDrawList* dl) { app::overlayFrame(dl, size, s); });
    }
    return o.waitMs;
}
static ID3D11RenderTargetView* g_rtv;
static UINT g_resizeW, g_resizeH;

static void createRTV() {
    ID3D11Texture2D* back;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
}

static LRESULT WINAPI wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    if (g_taskMsg && msg == g_taskMsg) { taskButtons(true); return 0; }
    switch (msg) {
    case WM_COMMAND: if (HIWORD(wp) == THBN_CLICKED) { PostMessageW(hwnd, WM_HOTKEY, LOWORD(wp), 0); return 0; } break;  // boutons sous l'aperçu de la barre des tâches
    case WM_APP: g_wakePending = false; return 0;
    case WM_APP + 2: g_quitting = true; DestroyWindow(hwnd); return 0;  // après une mise à jour
    case WM_APP + 3: showWindowAgain(); return 0;                         // Glass relancé alors qu'il tournait déjà
    case WM_APP + 1:  // clic sur l'icône près de l'horloge
        if (LOWORD(lp) == WM_LBUTTONUP) showWindowAgain();
        else if (LOWORD(lp) == WM_RBUTTONUP) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, 1, L"Play / pause");
            AppendMenuW(m, MF_STRING, 2, L"Next");
            AppendMenuW(m, MF_STRING, 3, L"Previous");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, 4, L"Show Glass");
            AppendMenuW(m, MF_STRING, 5, L"Quit");
            POINT pt; GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(m);
            if (c >= 1 && c <= 3) app::media(c);
            else if (c == 4) showWindowAgain();
            else if (c == 5) { g_quitting = true; PostMessageW(hwnd, WM_CLOSE, 0, 0); }
        }
        return 0;
    case WM_CLOSE:
        if (app::trayOn() && !g_quitting) { ShowWindow(hwnd, SW_HIDE); showTray(true); return 0; }
        break;
    case WM_NCCALCSIZE:  // pas de cadre Windows : on dessine notre propre barre de titre
        if (wp) {
            if (IsZoomed(hwnd)) {
                auto& r = ((NCCALCSIZE_PARAMS*)lp)->rgrc[0];
                int f = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                r.left += f; r.top += f; r.right -= f; r.bottom -= f;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(hwnd, &pt);
        RECT rc; GetClientRect(hwnd, &rc);
        int b = (int)(6 * S);
        if (!app::mini() && !IsZoomed(hwnd)) {
            bool l = pt.x < b, r = pt.x >= rc.right - b, t = pt.y < b, bo = pt.y >= rc.bottom - b;
            if (t && l) return HTTOPLEFT; if (t && r) return HTTOPRIGHT;
            if (bo && l) return HTBOTTOMLEFT; if (bo && r) return HTBOTTOMRIGHT;
            if (l) return HTLEFT; if (r) return HTRIGHT; if (t) return HTTOP; if (bo) return HTBOTTOM;
        }
        return app::caption((float)pt.x, (float)pt.y, (float)rc.right, (float)rc.bottom) ? HTCAPTION : HTCLIENT;
    }
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize = app::mini() ? POINT{(LONG)(380 * S), (LONG)(140 * S)} : POINT{(LONG)(960 * S), (LONG)(620 * S)}; return 0;
    case WM_SIZE: if (wp != SIZE_MINIMIZED) { g_resizeW = LOWORD(lp); g_resizeH = HIWORD(lp); } return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        std::vector<fs::path> paths;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) { wchar_t p[MAX_PATH * 4]; if (DragQueryFileW(d, i, p, MAX_PATH * 4)) paths.push_back(p); }
        DragFinish(d);
        app::dropped(paths);
        return 0;
    }
    case WM_HOTKEY: app::media((int)wp); return 0;  // touches multimédia du clavier
    case WM_SYSCOMMAND: if ((wp & 0xfff0) == SC_KEYMENU) return 0; break;
    case WM_DESTROY: showTray(false); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// yt-dlp a pu être installé après l'ouverture de la session : on relit le PATH du registre.
static void refreshPath() {
    auto get = [](HKEY root, const wchar_t* sub) {
        std::vector<wchar_t> buf(32767); DWORD sz = (DWORD)buf.size() * sizeof(wchar_t);
        return RegGetValueW(root, sub, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf.data(), &sz) == ERROR_SUCCESS ? std::wstring(buf.data()) : L"";
    };
    std::wstring p = get(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment") + L";" + get(HKEY_CURRENT_USER, L"Environment");
    SetEnvironmentVariableW(L"PATH", p.c_str());
}

// Rapport de plantage : écrit la pile d'appels (fonctions + lignes) dans crash.txt.
static void writeCrash(const char* what, CONTEXT* ctx) {
    FILE* f = _wfopen((g_dir / "crash.txt").c_str(), L"w");
    if (!f) return;
    fprintf(f, "Glass crashed: %s\n\n", what);
    HANDLE proc = GetCurrentProcess(), th = GetCurrentThread();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(proc, nullptr, TRUE);
    CONTEXT c;
    if (ctx) c = *ctx; else RtlCaptureContext(&c);
    STACKFRAME64 sf{};
    sf.AddrPC.Offset = c.Rip; sf.AddrFrame.Offset = c.Rbp; sf.AddrStack.Offset = c.Rsp;
    sf.AddrPC.Mode = sf.AddrFrame.Mode = sf.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, th, &sf, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && sf.AddrPC.Offset; i++) {
        char buf[sizeof(SYMBOL_INFO) + 256]{};
        auto* sym = (SYMBOL_INFO*)buf; sym->SizeOfStruct = sizeof(SYMBOL_INFO); sym->MaxNameLen = 255;
        IMAGEHLP_LINE64 line{sizeof line}; DWORD disp = 0; DWORD64 d64 = 0;
        bool hasSym = SymFromAddr(proc, sf.AddrPC.Offset, &d64, sym);
        bool hasLine = SymGetLineFromAddr64(proc, sf.AddrPC.Offset, &disp, &line);
        fprintf(f, "%2d  %s", i, hasSym ? sym->Name : "?");
        if (hasLine) fprintf(f, "  (%s:%lu)", strrchr(line.FileName, '\\') ? strrchr(line.FileName, '\\') + 1 : line.FileName, line.LineNumber);
        fprintf(f, "\n");
    }
    fclose(f);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    timeBeginPeriod(1);  // attentes à la milliseconde près (sinon ~15,6 ms) : images régulières pendant les animations
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // STA : requis par la boîte de dialogue de fichiers et WebView2
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e) -> LONG {
        char what[64]; snprintf(what, sizeof what, "exception 0x%08lX", e->ExceptionRecord->ExceptionCode);
        writeCrash(what, e->ContextRecord);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    std::set_terminate([] { writeCrash("std::terminate (uncaught C++ exception)", nullptr); abort(); });
    ImGui_ImplWin32_EnableDpiAwareness();

    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_dir = g_bin = fs::path(exe).parent_path();
    // Discord prend « Glass\Glass.exe » pour un jeu du même nom : Glass.exe ne fait qu'ouvrir sa copie GlassPlayer.exe, livrée à côté.
    // Glass.exe doit rester : les raccourcis, le démarrage avec Windows et les mises à jour des anciennes versions passent par lui.
    if (fs::path player = g_bin / "GlassPlayer.exe"; _wcsicmp(exe, player.c_str()) && fs::exists(player)) {
        std::wstring cmd = L"\"" + player.wstring() + L"\"" + (wcsstr(GetCommandLineW(), L"--after-update") ? L" --after-update" : L"");
        STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_bin.c_str(), &si, &pi)) {
            AllowSetForegroundWindow(pi.dwProcessId);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            return 0;
        }
    }
    SetCurrentProcessExplicitAppUserModelID(L"Glass.Player");  // la même identité que les raccourcis et les notifications
    {  // un seul Glass par dossier : relancer Glass remontre celui qui tourne (par ex. caché près de l'horloge)
        std::wstring key = (g_bin / "Glass.exe").wstring();  // le même nom que les anciennes versions : la mise à jour attend leur fermeture
        CharLowerW(key.data());
        HANDLE one = CreateMutexW(nullptr, FALSE, (L"Local\\Glass-" + std::to_wstring(std::hash<std::wstring>{}(key))).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (wcsstr(GetCommandLineW(), L"--after-update")) WaitForSingleObject(one, 15000);  // l'ancienne version se ferme
            else {
                if (HWND other = findGlassHere()) {
                    DWORD pid; GetWindowThreadProcessId(other, &pid);
                    AllowSetForegroundWindow(pid);  // c'est toi qui as lancé Glass : il a le droit de passer devant
                    PostMessageW(other, WM_APP + 3, 0, 0);
                }
                return 0;
            }
        }
    }
    if (wcsstr(GetCommandLineW(), L"--after-update")) Sleep(1500);  // laisse l'ancienne version se fermer
    for (const char* f : {"Glass.exe.old", "GlassPlayer.exe.old", "glass-engine.exe.old", "Glass.pdb.old"}) { std::error_code ec; fs::remove(g_bin / f, ec); }
    refreshPath();

    g_job = CreateJobObjectW(nullptr, nullptr);  // le moteur et yt-dlp meurent avec Glass
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl{}; jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &jl, sizeof jl);

    if (!LoadLibraryW(L"mfplat.dll") || !LoadLibraryW(L"mfreadwrite.dll")) {  // Windows « N » : vendu sans la partie multimédia
        MessageBoxW(nullptr, L"This Windows has no media support (\"N\" edition).\n\nIn the page that opens, add the \"Media Feature Pack\", restart the PC, then open Glass again.", L"Glass", MB_ICONWARNING);
        ShellExecuteW(nullptr, L"open", L"ms-settings:optionalfeatures", nullptr, nullptr, SW_SHOWNORMAL);
        return 1;
    }
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    IMFMediaEngineClassFactory* factory; IMFAttributes* attr;
    CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&factory));
    MFCreateAttributes(&attr, 1);
    attr->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, &g_notify);
    if (FAILED(factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attr, &g_mf)) || FAILED(factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attr, &g_tail))) { MessageBoxW(nullptr, L"Media Foundation unavailable.", L"Glass", MB_ICONERROR); return 1; }
    attr->Release(); factory->Release();
    for (IMFMediaEngine* e : {g_mf, g_tail}) {  // égaliseur dans chaque moteur (s'applique aux titres chargés ensuite)
        IMFMediaEngineEx* x = nullptr;
        if (SUCCEEDED(e->QueryInterface(IID_PPV_ARGS(&x)))) { EqMFT* m = new EqMFT; x->InsertAudioEffect(m, TRUE); m->Release(); x->Release(); }  // TRUE : facultatif, la lecture marche sans
    }

    app::init();
    fixPins();
    g_taskMsg = RegisterWindowMessageW(L"TaskbarButtonCreated");

    WNDCLASSEXW wc{sizeof wc, CS_CLASSDC, wndProc, 0, 0, inst, LoadIconW(inst, MAKEINTRESOURCEW(1)), LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"Glass",
                   (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0)};
    RegisterClassExW(&wc);
    S = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
    g_hwnd = CreateWindowW(L"Glass", L"Glass", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, (int)(1320 * S), (int)(840 * S), nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE; DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    int corner = DWMWCP_ROUND; DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
    MARGINS margins{0, 0, 1, 0}; DwmExtendFrameIntoClientArea(g_hwnd, &margins);  // garde l'ombre Windows
    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    DragAcceptFiles(g_hwnd, TRUE);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = kSwapFlags;  // modèle flip
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, nullptr, &g_ctx)) &&
        FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, nullptr, &g_ctx))) {
        MessageBoxW(nullptr, L"DirectX 11 unavailable.", L"Glass", MB_ICONERROR); return 1;
    }
    createRTV();
    {
        IDXGISwapChain2* sc2;  // une image d'avance au plus, et un signal pour démarrer chaque image au bon moment
        if (SUCCEEDED(g_swap->QueryInterface(IID_PPV_ARGS(&sc2)))) { sc2->SetMaximumFrameLatency(1); g_frameWait = sc2->GetFrameLatencyWaitableObject(); sc2->Release(); }
        IDXGIDevice* dxd;  // priorité GPU plus haute : un jeu passe moins souvent devant Glass
        if (SUCCEEDED(g_dev->QueryInterface(IID_PPV_ARGS(&dxd)))) { dxd->SetGPUThreadPriority(7); dxd->Release(); }
    }
    ShowWindow(g_hwnd, SW_SHOWDEFAULT); UpdateWindow(g_hwnd);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    app::initUI();

    // Alt+Tab : réveille la boucle tout de suite, le bureau et le bandeau n'attendent plus leur prochaine vérification (jusqu'à 1 s)
    HWINEVENTHOOK fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, [](HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { g_gameAt = -1; }, 0, 0, WINEVENT_OUTOFCONTEXT);

    // Boucle à la demande : on ne redessine que s'il se passe quelque chose (0 % CPU au repos).
    double last = 0;     // fin de la dernière image (ou dernier réveil si la fenêtre ne se voit pas)
    bool wanted = true;  // une image est demandée
    int ovWait = -1;     // bandeau par-dessus les jeux : délai avant sa prochaine vérification
    for (bool done = false; !done;) {
        bool visible = glassShown();
        int tm = app::timeoutMs(visible, GetForegroundWindow() == g_hwnd);
        if (visible && nowS() - g_lastInput < 1.0) tm = tm < 0 ? 15 : std::min(tm, 15);  // survol : fluide, plafonné à ~60 images/s
        if (visible && g_resizeW) tm = 15;
        auto left = [&](double ms) { return std::max(0, (int)std::ceil(ms - (nowS() - last) * 1000)); };  // temps restant depuis la dernière image
        int t = visible && wanted ? left(14.5) : tm < 0 ? -1 : left(tm);
        if (g_desk.hwnd) { int dt = g_desk.still ? 1000 : g_desk.hidden ? 100 : 1000 / std::max(1, app::desktopFps()); t = t < 0 ? dt : std::min(t, dt); }  // bureau : ~30 images/s animé, 1/s immobile ou figé par un jeu ; caché : on regarde s'il réapparaît
        if (ovWait >= 0) t = t < 0 ? ovWait : std::min(t, ovWait);
        if (!visible && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd)) t = t < 0 ? 100 : std::min(t, 100);  // cachée derrière une autre : on regarde si elle réapparaît
        // On ne redessine que pour : nos propres messages (souris, clavier, peinture), un réveil (WM_APP) ou le délai de la fenêtre écoulé (pas celui du bureau).
        // Le lecteur web poste beaucoup de messages internes sur ce thread : ils ne doivent pas déclencher d'image.
        MsgWaitForMultipleObjectsEx(0, nullptr, t < 0 ? INFINITE : (DWORD)t, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
            else if (msg.message == WM_APP) wanted = true;
            else if (msg.hwnd == g_hwnd) {
                wanted = true;
                if ((msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) || (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST) || msg.message == WM_MOUSELEAVE || msg.message == WM_NCMOUSEMOVE)
                    g_lastInput = nowS();
            }
        }
        if (done) break;
        bool was = visible;
        visible = glassShown();
        if ((tm >= 0 && !left(tm)) || (visible && !was)) wanted = true;
        if (visible && wanted && !g_resizeW && left(14.5)) continue;  // trop tôt : la souris envoie jusqu'à 1000 messages/s
        deskRender();
        ovWait = overlayRender();
        const bool box = app::tick();
        taskButtons(false);
        if (box) continue;  // une boîte de dialogue s'est ouverte
        if (!visible) { if (wanted) last = nowS(); wanted = false; continue; }
        if (!wanted && !g_resizeW) continue;
        wanted = false;
        if (g_resizeW) {
            g_rtv->Release();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, kSwapFlags);  // mêmes options qu'à la création
            g_resizeW = g_resizeH = 0; createRTV();
        }
        if (g_frameWait) WaitForSingleObjectEx(g_frameWait, 100, TRUE);  // image régulière : on attend que l'écran soit prêt
        ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
        app::frame();
        ImGui::Render();
        const float clear[4] = {0, 0, 0, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
        last = nowS();
    }

    app::quit();
    if (fgHook) UnhookWinEvent(fgHook);
    showTray(false);
    overlayClose();
    plat::setDesktopBg(false);  // l'image du bureau revient
    timeEndPeriod(1);
    if (g_engIn) CloseHandle(g_engIn);  // le moteur s'arrête seul
    if (g_frameWait) CloseHandle(g_frameWait);
    ImGui_ImplDX11_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext();
    g_mf->Shutdown();
    CloseHandle(g_job);
    return 0;
}

// ---------- carte à partager : GDI+ (dégradé, pochette arrondie, texte lissé), presse-papiers et fichier PNG ----------
namespace {
using namespace Gdiplus;
ULONG_PTR gdipStart() { static ULONG_PTR tok = [] { ULONG_PTR t = 0; GdiplusStartupInput in; GdiplusStartup(&t, &in, nullptr); return t; }(); return tok; }
void roundRect(GraphicsPath& p, REAL x, REAL y, REAL w, REAL h, REAL r) {
    p.AddArc(x, y, r * 2, r * 2, 180, 90); p.AddArc(x + w - r * 2, y, r * 2, r * 2, 270, 90);
    p.AddArc(x + w - r * 2, y + h - r * 2, r * 2, r * 2, 0, 90); p.AddArc(x, y + h - r * 2, r * 2, r * 2, 90, 90); p.CloseFigure();
}
Bitmap* loadBitmap(const std::string& src) {  // l'appelant libère
    if (src.rfind("http", 0) == 0) {
        std::string b = plat::httpGet(src);
        if (b.empty()) return nullptr;
        IStream* st = SHCreateMemStream((const BYTE*)b.data(), (UINT)b.size());
        if (!st) return nullptr;
        Bitmap* bm = Bitmap::FromStream(st); st->Release();
        if (bm && bm->GetLastStatus() != Ok) { delete bm; return nullptr; }
        return bm;
    }
    if (src.empty() || src.find(':') == std::string::npos) return nullptr;
    Bitmap* bm = Bitmap::FromFile(widen(src).c_str());
    if (bm && bm->GetLastStatus() != Ok) { delete bm; return nullptr; }
    return bm;
}
bool pngClsid(CLSID& id) {
    UINT n = 0, sz = 0; GetImageEncodersSize(&n, &sz);
    std::vector<BYTE> buf(sz);
    auto* e = (ImageCodecInfo*)buf.data(); GetImageEncoders(n, sz, e);
    for (UINT i = 0; i < n; i++) if (wcscmp(e[i].MimeType, L"image/png") == 0) { id = e[i].Clsid; return true; }
    return false;
}
// Texte centré sur une ligne, rétréci jusqu'à tenir dans la largeur.
void centerText(Graphics& g, const std::wstring& s, FontFamily* fam, int style, REAL size, REAL cx, REAL y, REAL maxW, Color c) {
    StringFormat f; f.SetAlignment(StringAlignmentCenter); f.SetFormatFlags(StringFormatFlagsNoWrap);
    for (; size > 14; size *= 0.92f) {
        Font font(fam, size, style, UnitPixel); RectF r;
        g.MeasureString(s.c_str(), -1, &font, PointF(0, 0), &f, &r);
        if (r.Width <= maxW) break;
    }
    Font font(fam, size, style, UnitPixel); SolidBrush b(c);
    g.DrawString(s.c_str(), -1, &font, RectF(cx - maxW / 2, y, maxW, size * 1.6f), &f, &b);
}
}

bool plat::shareCard(const ShareCard& c, std::string& savedTo) {
    gdipStart();
    const int W = 1080, H = 1350;
    Bitmap img(W, H, PixelFormat32bppARGB);
    Graphics g(&img);
    g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit); g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    auto C = [](const float* v, float k, BYTE a = 255) { return Color(a, (BYTE)std::clamp(v[0] * k * 255, 0.f, 255.f), (BYTE)std::clamp(v[1] * k * 255, 0.f, 255.f), (BYTE)std::clamp(v[2] * k * 255, 0.f, 255.f)); };
    // fond : dégradé en diagonale + halo de la couleur du thème
    { LinearGradientBrush bg(Point(0, 0), Point(W, H), C(c.c1, 1), C(c.c2, 1)); g.FillRectangle(&bg, 0, 0, W, H); }
    {
        GraphicsPath halo; halo.AddEllipse(-300, -200, 1200, 1100);
        PathGradientBrush hb(&halo); hb.SetCenterColor(C(c.c1, 1.6f, 110)); Color edge(0, 0, 0, 0); INT n = 1; hb.SetSurroundColors(&edge, &n);
        g.FillPath(&hb, &halo);
    }
    // police de Glass si elle est sur le disque, sinon Segoe UI
    PrivateFontCollection pfc;
    if (!c.fontReg.empty()) pfc.AddFontFile(widen(c.fontReg).c_str());
    if (!c.fontBold.empty() && c.fontBold != c.fontReg) pfc.AddFontFile(widen(c.fontBold).c_str());
    std::vector<FontFamily> fams(std::max(1, pfc.GetFamilyCount())); INT found = 0;
    if (pfc.GetFamilyCount() > 0) pfc.GetFamilies((INT)fams.size(), fams.data(), &found);
    FontFamily segoe(L"Segoe UI");
    FontFamily* fam = found > 0 ? &fams[0] : &segoe;
    int bold = found > 0 && !fam->IsStyleAvailable(FontStyleBold) ? FontStyleRegular : FontStyleBold;

    bool hasRows = !c.rows.empty();
    REAL y = 90;
    centerText(g, widen(c.kicker), fam, bold, 34, W / 2.f, y, 960, Color(200, 255, 255, 255));
    // pochette ou photo, avec ombre douce
    REAL cs = hasRows ? 460.f : 720.f, cx = (W - cs) / 2, cy = y + 90;
    for (int i = 6; i >= 1; i--) {
        GraphicsPath sh;
        if (c.round) sh.AddEllipse(cx - i * 4.f, cy + 18 - i * 2.f, cs + i * 8.f, cs + i * 8.f); else roundRect(sh, cx - i * 4.f, cy + 18 - i * 2.f, cs + i * 8.f, cs + i * 8.f, 40.f + i * 4);
        SolidBrush b(Color(14, 0, 0, 0)); g.FillPath(&b, &sh);
    }
    {
        GraphicsPath clip;
        if (c.round) clip.AddEllipse(cx, cy, cs, cs); else roundRect(clip, cx, cy, cs, cs, 40);
        if (Bitmap* cover = loadBitmap(c.image)) {
            g.SetClip(&clip);
            REAL iw = (REAL)cover->GetWidth(), ih = (REAL)cover->GetHeight(), s = std::min(iw, ih);  // carré du centre
            g.DrawImage(cover, RectF(cx, cy, cs, cs), (iw - s) / 2, (ih - s) / 2, s, s, UnitPixel);
            g.ResetClip(); delete cover;
        } else { SolidBrush b(Color(40, 255, 255, 255)); g.FillPath(&b, &clip); }
    }
    y = cy + cs + 56;
    centerText(g, widen(c.title), fam, bold, hasRows ? 66.f : 72.f, W / 2.f, y, 960, Color(255, 255, 255, 255));
    y += hasRows ? 100 : 110;
    if (!c.sub.empty()) { centerText(g, widen(c.sub), fam, FontStyleRegular, 40, W / 2.f, y, 960, Color(190, 255, 255, 255)); y += 80; }
    // chiffres : deux colonnes de cases
    if (hasRows) {
        REAL bw = 450, bh = 132, gx = 24, x0 = (W - bw * 2 - gx) / 2;
        for (size_t i = 0; i < c.rows.size() && i < 4; i++) {
            REAL bx = x0 + (bw + gx) * (i % 2), by = y + (bh + 20) * (i / 2);
            GraphicsPath box; roundRect(box, bx, by, bw, bh, 26);
            SolidBrush fb(Color(34, 255, 255, 255)); g.FillPath(&fb, &box);
            Font lf(fam, 26, FontStyleRegular, UnitPixel), vf(fam, 42, bold, UnitPixel);
            SolidBrush lb(Color(170, 255, 255, 255)), vb(Color(255, 255, 255, 255));
            StringFormat f; f.SetFormatFlags(StringFormatFlagsNoWrap); f.SetTrimming(StringTrimmingEllipsisCharacter);
            g.DrawString(widen(c.rows[i].first).c_str(), -1, &lf, RectF(bx + 26, by + 18, bw - 52, 40), &f, &lb);
            g.DrawString(widen(c.rows[i].second).c_str(), -1, &vf, RectF(bx + 26, by + 58, bw - 52, 60), &f, &vb);
        }
    }
    // signature : logo + « Glass »
    {
        REAL ly = H - 96;
        Font ff(fam, 30, bold, UnitPixel); RectF r; StringFormat f;
        g.MeasureString(L"Glass", -1, &ff, PointF(0, 0), &f, &r);
        REAL total = 48 + 14 + r.Width, x = (W - total) / 2;
        if (fs::path lp = logoPng(); !lp.empty()) {
            Bitmap logo(lp.c_str());
            if (logo.GetLastStatus() == Ok) g.DrawImage(&logo, RectF(x, ly, 48, 48));
        }
        SolidBrush b(Color(220, 255, 255, 255));
        g.DrawString(L"Glass", -1, &ff, PointF(x + 62, ly + 24 - r.Height / 2), &b);
    }

    // fichier : Images\Glass\glass-<heure>.png
    CLSID png{};
    if (!pngClsid(png)) return false;
    PWSTR pics = nullptr; fs::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics))) { dir = fs::path(pics) / "Glass"; CoTaskMemFree(pics); }
    else dir = g_dir;
    std::error_code ec; fs::create_directories(dir, ec);
    fs::path file = dir / ("glass-" + std::to_string(GetTickCount64()) + ".png");
    bool saved = img.Save(file.c_str(), &png, nullptr) == Ok;
    if (saved) savedTo = narrow(file.wstring());

    // presse-papiers : PNG (Discord, navigateurs) et image classique (Paint, Word...)
    bool copied = false;
    if (OpenClipboard(g_hwnd)) {
        EmptyClipboard();
        if (IStream* st = SHCreateMemStream(nullptr, 0)) {
            if (img.Save(st, &png, nullptr) == Ok) {
                STATSTG ss{}; st->Stat(&ss, STATFLAG_NONAME);
                ULONG n = (ULONG)ss.cbSize.QuadPart;
                if (HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, n)) {
                    LARGE_INTEGER z{}; st->Seek(z, STREAM_SEEK_SET, nullptr);
                    ULONG rd = 0; st->Read(GlobalLock(hg), n, &rd); GlobalUnlock(hg);
                    if (!SetClipboardData(RegisterClipboardFormatW(L"PNG"), hg)) GlobalFree(hg); else copied = true;
                }
            }
            st->Release();
        }
        BitmapData bd; Rect all(0, 0, W, H);
        if (img.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &bd) == Ok) {
            size_t bytes = (size_t)W * H * 4;
            if (HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes)) {
                auto* p = (BYTE*)GlobalLock(hg);
                BITMAPINFOHEADER bi{sizeof bi, W, H, 1, 32, BI_RGB};  // de bas en haut
                memcpy(p, &bi, sizeof bi);
                for (int r = 0; r < H; r++) memcpy(p + sizeof bi + (size_t)(H - 1 - r) * W * 4, (BYTE*)bd.Scan0 + (size_t)r * bd.Stride, (size_t)W * 4);
                GlobalUnlock(hg);
                if (!SetClipboardData(CF_DIB, hg)) GlobalFree(hg); else copied = true;
            }
            img.UnlockBits(&bd);
        }
        CloseClipboard();
    }
    return saved || copied;
}

// ---------- le son qui sort du PC (WASAPI en boucle) : spectre en 16 bandes pour les fonds ASCII ----------
// Marche avec toutes les sources (Spotify, YouTube, fichiers...). La capture ne tourne que si quelqu'un a demandé le spectre il y a moins de 2 s.
namespace {
std::mutex g_specMx;
float g_spec[16];
std::atomic<int64_t> g_specWant{0}, g_specLive{0};
std::atomic<bool> g_specThread{false};
int64_t msNow() { return (int64_t)GetTickCount64(); }
void fft(std::vector<float>& re, std::vector<float>& im) {
    size_t n = re.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        float ang = -6.2831853f / len, wr = cosf(ang), wi = sinf(ang);
        for (size_t i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (size_t k = 0; k < len / 2; k++) {
                float ur = re[i + k], ui = im[i + k], vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci, vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
                re[i + k] = ur + vr; im[i + k] = ui + vi; re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
                float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
}
void loopback() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const int N = 1024;
    std::vector<float> ring;
    float peak = 0.05f, smooth[16] = {};
    while (true) {
        if (msNow() - g_specWant > 2000) { Sleep(200); continue; }  // personne ne regarde : on ne capture pas
        IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* ac = nullptr; IAudioCaptureClient* cc = nullptr; WAVEFORMATEX* wf = nullptr;
        bool ok = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))
               && SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))
               && SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac))
               && SUCCEEDED(ac->GetMixFormat(&wf))
               && SUCCEEDED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 200000, 0, wf, nullptr))
               && SUCCEEDED(ac->GetService(IID_PPV_ARGS(&cc)))
               && SUCCEEDED(ac->Start());
        if (ok) {
            bool isFloat = wf->wBitsPerSample == 32;  // format de mixage : flottant 32 bits presque toujours
            int ch = std::max<int>(1, wf->nChannels);
            float sr = (float)wf->nSamplesPerSec;
            int quiet = 0;
            while (msNow() - g_specWant < 2000) {
                Sleep(16);
                UINT32 n = 0;
                bool err = false, got = false;
                while (true) {
                    HRESULT hr = cc->GetNextPacketSize(&n);
                    if (FAILED(hr)) { err = true; break; }  // casque débranché, autre sortie : on rouvre
                    if (!n) break;
                    BYTE* data; UINT32 frames; DWORD flags;
                    if (FAILED(cc->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) { err = true; break; }
                    for (UINT32 f = 0; f < frames; f++) {
                        float m = 0;
                        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                            for (int c = 0; c < ch; c++) m += isFloat ? ((float*)data)[f * ch + c] : ((int16_t*)data)[f * ch + c] / 32768.f;
                        ring.push_back(m / ch);
                    }
                    cc->ReleaseBuffer(frames);
                    got = true;
                }
                if (err) break;
                if (got) quiet = 0;
                else {  // aucun son nouveau : rien à analyser ; après 80 ms de silence, les barres retombent
                    if (++quiet < 5) continue;
                    std::lock_guard lk(g_specMx);
                    for (int b = 0; b < 16; b++) g_spec[b] = smooth[b] *= 0.82f;
                    continue;
                }
                if (ring.size() > (size_t)N * 4) ring.erase(ring.begin(), ring.end() - N);
                if (ring.size() < (size_t)N) continue;
                std::vector<float> re(ring.end() - N, ring.end()), im(N, 0.f);
                float energy = 0;
                for (int i = 0; i < N; i++) { re[i] *= 0.5f - 0.5f * cosf(6.2831853f * i / (N - 1)); energy += re[i] * re[i]; }
                fft(re, im);
                float out[16];
                for (int b = 0; b < 16; b++) {  // bandes de 40 Hz à 16 kHz, en échelle logarithmique
                    float f0 = 40 * powf(400.f, b / 16.f), f1 = 40 * powf(400.f, (b + 1) / 16.f);
                    int k0 = std::max(1, (int)(f0 * N / sr)), k1 = std::max(k0 + 1, (int)(f1 * N / sr));
                    float m = 0;
                    for (int k = k0; k < k1 && k < N / 2; k++) m = std::max(m, sqrtf(re[k] * re[k] + im[k] * im[k]));
                    out[b] = log10f(1 + m * 4);
                }
                float mx = *std::max_element(out, out + 16);
                peak = std::max(mx, peak * 0.997f);  // gain automatique : le plus fort récent = 1
                for (int b = 0; b < 16; b++) {
                    float v = std::clamp(out[b] / std::max(peak, 0.05f), 0.f, 1.f);
                    smooth[b] = v > smooth[b] ? v : smooth[b] * 0.82f;  // monte vite, retombe doucement
                }
                if (energy > 1e-6f) g_specLive = msNow();
                std::lock_guard lk(g_specMx);
                memcpy(g_spec, smooth, sizeof g_spec);
            }
            ac->Stop();
        }
        if (cc) cc->Release(); if (ac) ac->Release(); if (wf) CoTaskMemFree(wf); if (dev) dev->Release(); if (en) en->Release();
        ring.clear();
        Sleep(ok ? 300 : 2000);
    }
}
}

bool plat::audioSpectrum(float* bands, int n) {
    g_specWant = msNow();
    if (!g_specThread.exchange(true)) std::thread(loopback).detach();
    std::lock_guard lk(g_specMx);
    for (int i = 0; i < n; i++) bands[i] = g_spec[std::min(i, 15)];
    return msNow() - g_specLive < 600;
}
