// Glass pour macOS : fenêtre GLFW + OpenGL, son AVFoundation, lecteur Spotify dans un WKWebView, images ImageIO.
#define GLFW_INCLUDE_NONE
#import <Cocoa/Cocoa.h>
#import <AVFoundation/AVFoundation.h>
#import <MediaToolbox/MediaToolbox.h>
#import <WebKit/WebKit.h>
#import <MediaPlayer/MediaPlayer.h>
#import <ImageIO/ImageIO.h>
#import <ServiceManagement/ServiceManagement.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <UserNotifications/UserNotifications.h>
#import <CoreText/CoreText.h>
#include <OpenGL/gl3.h>
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>
#include <curl/curl.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/mach.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <objc/message.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <set>
#include <thread>
#include "platform.h"
#include "eq.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

extern char** environ;

static GLFWwindow* g_win;
static NSWindow* g_ns;
static double g_lastInput = 0;

static NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
static void onMain(dispatch_block_t b) { if ([NSThread isMainThread]) b(); else dispatch_async(dispatch_get_main_queue(), b); }

void plat::wake() { glfwPostEmptyEvent(); }

std::string plat::wallpaper() {
    NSURL* u = [[NSWorkspace sharedWorkspace] desktopImageURLForScreen:[NSScreen mainScreen]];
    return u.isFileURL ? std::string(u.path.UTF8String) : "";
}

// ---------- réseau : libcurl (fourni avec macOS) ----------
static size_t curlAppend(char* p, size_t s, size_t n, void* out) { ((std::string*)out)->append(p, s * n); return s * n; }

static CURL* curlFor(const std::string& url) {
    CURL* c = curl_easy_init();
    if (!c) return nullptr;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Glass");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    return c;
}

static curl_slist* curlHeaders(const std::string& headers) {  // "Nom: valeur\r\n..." -> liste curl
    curl_slist* l = nullptr;
    size_t a = 0;
    for (size_t b; (b = headers.find("\r\n", a)) != std::string::npos; a = b + 2)
        if (b > a) l = curl_slist_append(l, headers.substr(a, b - a).c_str());
    return l;
}

std::string plat::httpGet(const std::string& url, const std::string& headers) {
    std::string out;
    CURL* c = curlFor(url);
    if (!c) return out;
    curl_slist* hl = curlHeaders(headers);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curlAppend);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    if (curl_easy_perform(c) != CURLE_OK) out.clear();
    curl_easy_cleanup(c);
    curl_slist_free_all(hl);
    return out;
}

int plat::httpSend(const std::string& method, const std::string& url, const std::string& headers) {
    CURL* c = curlFor(url);
    if (!c) return 0;
    curl_slist* hl = curlHeaders(headers + "Content-Length: 0\r\n");
    std::string sink;
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 0L);  // on veut le code, même 4xx
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curlAppend);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    long code = 0;
    if (curl_easy_perform(c) == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    curl_slist_free_all(hl);
    return (int)code;
}

struct Progress { const std::function<void(int)>* cb; int last = -1; };
static int curlProgress(void* p, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    auto* pr = (Progress*)p;
    int pct = total > 0 ? (int)(now * 100 / total) : 0;
    if (pct != pr->last) { pr->last = pct; (*pr->cb)(pct); }
    return 0;
}

bool plat::download(const std::string& url, const fs::path& to, const std::function<void(int)>& progress) {
    fs::path part = to; part += ".part";
    FILE* f = fopen(part.c_str(), "wb");
    CURL* c = f ? curlFor(url) : nullptr;
    if (!c) { if (f) fclose(f); return false; }
    Progress pr{&progress};
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, fwrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, curlProgress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &pr);
    bool ok = curl_easy_perform(c) == CURLE_OK;
    curl_easy_cleanup(c);
    fclose(f);
    std::error_code ec;
    if (ok) fs::rename(part, to, ec); else fs::remove(part, ec);
    return ok && !ec;
}

// ---------- processus ----------
static std::mutex g_pidMx;
static std::set<pid_t> g_pids;  // arrêtés quand Glass se ferme

fs::path plat::findTool(const char* name) {
    for (fs::path d : {g_bin, g_dir / "bin", fs::path("/opt/homebrew/bin"), fs::path("/usr/local/bin")}) {
        fs::path p = d / name;
        if (access(p.c_str(), X_OK) == 0) return p;
    }
    return {};
}

static pid_t spawn(const std::vector<std::string>& args, int in, int out, bool track = true) {
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    int devnull = open("/dev/null", O_RDWR);
    posix_spawn_file_actions_adddup2(&fa, in >= 0 ? in : devnull, 0);
    posix_spawn_file_actions_adddup2(&fa, out >= 0 ? out : devnull, 1);
    posix_spawn_file_actions_adddup2(&fa, out >= 0 ? out : devnull, 2);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT);  // l'enfant ne garde que 0, 1, 2 (sinon les tubes du moteur ne se ferment jamais)
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back((char*)a.c_str());
    argv.push_back(nullptr);
    pid_t pid = -1;
    if (posix_spawnp(&pid, argv[0], &fa, &at, argv.data(), environ) != 0) pid = -1;
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    ::close(devnull);
    if (pid > 0 && track) { setpriority(PRIO_PROCESS, pid, 10); std::lock_guard lk(g_pidMx); g_pids.insert(pid); }
    return pid;
}

static void reaped(pid_t pid) { std::lock_guard lk(g_pidMx); g_pids.erase(pid); }

bool plat::toWav(const fs::path& in, const fs::path& out) {
    return plat::run({"/usr/bin/afconvert", "-f", "WAVE", "-d", "LEI16@16000", "-c", "1", in.string(), out.string()}, 120000);
}

bool plat::run(const std::vector<std::string>& args, int timeoutMs, std::string* out) {
    int fd[2] = {-1, -1};
    if (out && pipe(fd)) fd[0] = fd[1] = -1;
    pid_t pid = spawn(args, -1, fd[1]);
    if (fd[1] >= 0) { ::close(fd[1]); fcntl(fd[0], F_SETFL, O_NONBLOCK); }
    struct Read {  // à la sortie : seulement ce qui est déjà écrit, jamais d'attente
        int fd; std::string* out;
        ~Read() { if (fd < 0) return; char c[4096]; ssize_t n; while ((n = read(fd, c, sizeof c)) > 0) out->append(c, n); ::close(fd); }
    } readEnd{fd[0], out};
    if (pid <= 0) { if (out) *out = "ERROR: can't start"; return false; }
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int status = 0;
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) { reaped(pid); return WIFEXITED(status) && WEXITSTATUS(status) == 0; }
        if (r < 0) { reaped(pid); return false; }
        if (std::chrono::steady_clock::now() > end) { kill(pid, SIGKILL); waitpid(pid, &status, 0); reaped(pid); return false; }
        usleep(50000);
    }
}

static int g_engIn = -1;
static pid_t g_engPid = 0;

bool plat::engineStart(const fs::path& exe, std::function<void(const std::string&)> onLine, std::function<void()> onExit) {
    int in[2], out[2];
    if (pipe(in)) return false;
    if (pipe(out)) { ::close(in[0]); ::close(in[1]); return false; }
    setenv("GLASS_DATA", g_dir.c_str(), 1);  // l'app est en lecture seule : le moteur range ses données ici
    pid_t pid = spawn({exe.string()}, in[0], out[1]);
    ::close(in[0]); ::close(out[1]);
    if (pid <= 0) { ::close(in[1]); ::close(out[0]); return false; }
    g_engIn = in[1]; g_engPid = pid;
    std::thread([fd = out[0], pid, onLine, onExit] {
        std::string buf; char c[8192]; ssize_t n;
        while ((n = read(fd, c, sizeof c)) > 0) {
            buf.append(c, n);
            for (size_t p; (p = buf.find('\n')) != std::string::npos; buf.erase(0, p + 1)) onLine(buf.substr(0, p));
            plat::wake();
        }
        ::close(fd);
        waitpid(pid, nullptr, 0);
        reaped(pid);
        onExit();
        plat::wake();
    }).detach();
    return true;
}

void plat::engineSend(const std::string& s) {
    for (size_t off = 0; g_engIn >= 0 && off < s.size();) {
        ssize_t w = write(g_engIn, s.data() + off, s.size() - off);
        if (w <= 0) break;
        off += w;
    }
}

void plat::engineStop() {  // stdin fermé = le moteur s'arrête
    if (g_engIn >= 0) { ::close(g_engIn); g_engIn = -1; }
    for (int i = 0; i < 60 && g_engPid > 0 && kill(g_engPid, 0) == 0; i++) usleep(50000);
}

size_t plat::memMB(bool engine) {
    if (engine) {
        rusage_info_v2 ri;
        return g_engPid > 0 && proc_pid_rusage(g_engPid, RUSAGE_INFO_V2, (rusage_info_t*)&ri) == 0 ? (size_t)(ri.ri_phys_footprint >> 20) : 0;
    }
    task_vm_info_data_t vm; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &n) == KERN_SUCCESS ? (size_t)(vm.phys_footprint >> 20) : 0;
}

// ---------- son : AVPlayer (appelé parfois depuis d'autres threads : on passe par le thread principal) ----------
static AVPlayer *g_player, *g_tail;  // g_tail : le titre précédent qui s'éteint (fondu enchaîné)
static id g_endObs, g_failObs;
static std::atomic<bool> g_ended{false}, g_failed{false};
static float g_rate = 1, g_vol = 1;
static int g_fadeGen = 0;  // thread principal

// Égaliseur : un « tap » audio sur chaque titre (AVPlayer nous passe le son décodé, on le modifie sur place).
struct TapCtx { eq::Filter f; int rate = 44100, ch = 2; bool planar = true, ok = false; };
static void tapInit(MTAudioProcessingTapRef, void*, void** storage) { *storage = new TapCtx; }
static void tapFinalize(MTAudioProcessingTapRef tap) { delete (TapCtx*)MTAudioProcessingTapGetStorage(tap); }
static void tapPrepare(MTAudioProcessingTapRef tap, CMItemCount, const AudioStreamBasicDescription* fmt) {
    TapCtx* c = (TapCtx*)MTAudioProcessingTapGetStorage(tap);
    c->rate = (int)fmt->mSampleRate; c->ch = (int)fmt->mChannelsPerFrame;
    c->planar = fmt->mFormatFlags & kAudioFormatFlagIsNonInterleaved;
    c->ok = (fmt->mFormatFlags & kAudioFormatFlagIsFloat) && fmt->mBitsPerChannel == 32;  // sinon on laisse le son tel quel
}
static void tapUnprepare(MTAudioProcessingTapRef) {}
static void tapProcess(MTAudioProcessingTapRef tap, CMItemCount frames, MTAudioProcessingTapFlags, AudioBufferList* buf, CMItemCount* outFrames, MTAudioProcessingTapFlags* outFlags) {
    if (MTAudioProcessingTapGetSourceAudio(tap, frames, buf, outFlags, nullptr, outFrames) != noErr) return;
    TapCtx* c = (TapCtx*)MTAudioProcessingTapGetStorage(tap);
    if (!c->ok) return;
    if (c->planar) {
        float* ptrs[16];
        int n = std::min((int)buf->mNumberBuffers, 16);
        for (int i = 0; i < n; i++) ptrs[i] = (float*)buf->mBuffers[i].mData;
        c->f.processPlanar(ptrs, (size_t)*outFrames, c->rate, n);
    } else if (buf->mNumberBuffers > 0) c->f.process((float*)buf->mBuffers[0].mData, (size_t)*outFrames, c->rate, c->ch);
}
static void attachEq(AVPlayerItem* it) {
    AVAssetTrack* tr = [[it.asset tracksWithMediaType:AVMediaTypeAudio] firstObject];  // fichier local : pistes connues tout de suite
    if (!tr) return;
    // rempli champ par champ : la structure est « packée » à 4 octets, initialisée d'un coup elle devient une constante
    // aux pointeurs mal alignés que l'éditeur de liens refuse (« pointer not aligned »)
    MTAudioProcessingTapCallbacks cb;
    cb.version = kMTAudioProcessingTapCallbacksVersion_0;
    cb.clientInfo = nullptr;
    cb.init = tapInit; cb.finalize = tapFinalize; cb.prepare = tapPrepare; cb.unprepare = tapUnprepare; cb.process = tapProcess;
    MTAudioProcessingTapRef tap = nullptr;
    if (MTAudioProcessingTapCreate(kCFAllocatorDefault, &cb, kMTAudioProcessingTapCreationFlag_PostEffects, &tap) != noErr || !tap) return;
    AVMutableAudioMixInputParameters* p = [AVMutableAudioMixInputParameters audioMixInputParametersWithTrack:tr];
    p.audioTapProcessor = tap;
    CFRelease(tap);
    AVMutableAudioMix* mix = [AVMutableAudioMix audioMix];
    mix.inputParameters = @[p];
    it.audioMix = mix;
}
void plat::setEq(const float* gains, bool on) { eq::set(gains, on); }

void plat::audioPlay(const std::string& p) {
    onMain(^{
        if (!g_player) { g_player = [AVPlayer new]; g_player.volume = g_vol; }
        AVPlayerItem* it = [AVPlayerItem playerItemWithURL:[NSURL fileURLWithPath:ns(p)]];
        attachEq(it);
        NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
        if (g_endObs) [nc removeObserver:g_endObs];
        if (g_failObs) [nc removeObserver:g_failObs];
        g_endObs = [nc addObserverForName:AVPlayerItemDidPlayToEndTimeNotification object:it queue:nil usingBlock:^(NSNotification*) { g_ended = true; plat::wake(); }];
        g_failObs = [nc addObserverForName:AVPlayerItemFailedToPlayToEndTimeNotification object:it queue:nil usingBlock:^(NSNotification*) { g_failed = true; plat::wake(); }];
        g_ended = g_failed = false;
        [g_player replaceCurrentItemWithPlayerItem:it];
        g_player.rate = g_rate;  // lance la lecture
    });
}
void plat::audioPause() { g_ended = false; onMain(^{ [g_player pause]; }); }
void plat::audioResume() { onMain(^{ g_player.rate = g_rate; }); }
bool plat::audioPaused() { return !g_player || g_player.rate == 0; }
bool plat::audioEnded() { return g_ended; }
bool plat::audioFailed() { return g_failed || (g_player.currentItem && g_player.currentItem.status == AVPlayerItemStatusFailed); }
double plat::audioPos() { double s = g_player ? CMTimeGetSeconds(g_player.currentTime) : 0; return std::isfinite(s) ? s : 0; }
double plat::audioDur() { double s = g_player.currentItem ? CMTimeGetSeconds(g_player.currentItem.duration) : 0; return std::isfinite(s) && s > 0 ? s : 0; }
void plat::audioSeek(double s) { g_ended = false; onMain(^{ [g_player seekToTime:CMTimeMakeWithSeconds(s, 1000) toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero]; }); }
void plat::audioVolume(float v) { g_vol = v; onMain(^{ g_player.volume = v; }); }
void plat::audioRate(float r) { g_rate = r; onMain(^{ if (g_player.rate != 0) g_player.rate = r; }); }
static void fadeStep(AVPlayer* out, AVPlayer* in, int gen, double t0, double secs) {  // thread principal, toutes les 30 ms
    if (gen != g_fadeGen) return;  // un autre fondu a commencé
    double k = std::min(1.0, (CFAbsoluteTimeGetCurrent() - t0) / secs);
    out.volume = g_vol * cos(k * 1.5708);  // puissance constante : pas de creux au milieu
    in.volume = g_vol * sin(k * 1.5708);
    if (k >= 1) { [out pause]; return; }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ fadeStep(out, in, gen, t0, secs); });
}
void plat::audioFade(double secs) {
    onMain(^{
        NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
        if (g_endObs) [nc removeObserver:g_endObs];  // la fin du titre qui s'éteint ne compte plus
        if (g_failObs) [nc removeObserver:g_failObs];
        g_endObs = g_failObs = nil;
        g_ended = false;
        std::swap(g_player, g_tail);
        if (!g_player) g_player = [AVPlayer new];
        g_player.volume = 0;
        fadeStep(g_tail, g_player, ++g_fadeGen, CFAbsoluteTimeGetCurrent(), secs);
    });
}

// ---------- Discord : sockets locaux, un par Discord ouvert ----------
static int g_ipc[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
bool plat::ipcOpen(int i) {
    const char* tmp = getenv("TMPDIR");
    std::string dir = tmp ? tmp : "/tmp/";
    if (dir.back() != '/') dir += '/';
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%sdiscord-ipc-%d", dir.c_str(), i);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);  // Discord fermé : erreur, pas d'arrêt de Glass
    if (connect(fd, (sockaddr*)&a, sizeof a) == 0) g_ipc[i] = fd; else ::close(fd);
    return g_ipc[i] >= 0;
}
bool plat::ipcWrite(int i, const void* p, size_t n) {
    for (ssize_t w; n; n -= w, p = (const char*)p + w)
        if ((w = send(g_ipc[i], p, n, 0)) <= 0) return false;
    return true;
}
bool plat::ipcRead(int i, void* p, size_t n) {
    for (ssize_t r; n; n -= r, p = (char*)p + r)
        if ((r = recv(g_ipc[i], p, n, 0)) <= 0) return false;
    return true;
}
void plat::ipcClose(int i) { if (g_ipc[i] >= 0) ::close(g_ipc[i]); g_ipc[i] = -1; }

// ---------- lecteurs officiels (Spotify, Apple Music) : pages web dans des WKWebView ----------
// shortcut: dépend du DRM du WKWebView ; s'il refuse, le lecteur signale une erreur et Glass joue via YouTube (mode Auto).
@interface GlassWeb : NSObject <WKScriptMessageHandler, WKUIDelegate, NSWindowDelegate>
@property int webId;
@property(strong) NSMutableArray<NSWindow*>* popups;  // fenêtres ouvertes par la page (connexion au compte Apple)
@end

static void hideWeb(NSWindow* w);

@implementation GlassWeb
- (void)userContentController:(WKUserContentController*)c didReceiveScriptMessage:(WKScriptMessage*)m {
    if ([m.body isKindOfClass:[NSString class]]) { app::onWeb(self.webId, [(NSString*)m.body UTF8String]); plat::wake(); }
}
- (WKWebView*)webView:(WKWebView*)wv createWebViewWithConfiguration:(WKWebViewConfiguration*)cfg forNavigationAction:(WKNavigationAction*)a windowFeatures:(WKWindowFeatures*)f {
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 520, 680) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                                backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed = NO;
    WKWebView* pop = [[WKWebView alloc] initWithFrame:w.contentView.bounds configuration:cfg];
    pop.customUserAgent = wv.customUserAgent;
    pop.UIDelegate = self;
    w.contentView = pop;
    [w center];
    [w makeKeyAndOrderFront:nil];
    if (!self.popups) self.popups = [NSMutableArray new];
    [self.popups addObject:w];
    return pop;
}
- (void)webViewDidClose:(WKWebView*)wv {  // la page de connexion se ferme d'elle-même
    for (NSWindow* w in [self.popups copy]) if (w.contentView == wv) { [w orderOut:nil]; [self.popups removeObject:w]; }
}
- (BOOL)windowShouldClose:(NSWindow*)w {  // fermer = recacher (le lecteur continue)
    hideWeb(w);
    app::onWeb(self.webId, "{\"t\":\"hidden\"}");
    plat::wake();
    return NO;
}
@end

struct Web { WKWebView* view; NSWindow* win; GlassWeb* handler; };
static Web g_webs[4];  // 0 Spotify, 1 Apple Music, 2 connexion SoundCloud, 3 lecteur web Spotify (Free)

static void hideWeb(NSWindow* w) {  // minuscule et quasi transparente : la page se croit affichée, on ne la voit pas
    w.styleMask = NSWindowStyleMaskBorderless;
    w.ignoresMouseEvents = YES;
    w.alphaValue = 0.01;
    [w setFrame:NSMakeRect(0, 0, 2, 2) display:NO];
    [w orderBack:nil];
}

void plat::webShow(int id, bool show) {
    NSWindow* w = g_webs[id].win;
    if (!w) return;
    if (!show) { hideWeb(w); return; }
    w.styleMask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable;
    w.title = id == 2 ? @"SoundCloud - Glass" : id == 1 ? @"Apple Music - Glass" : @"Spotify - Glass";
    w.ignoresMouseEvents = NO;
    w.alphaValue = 1;
    [w setFrame:NSMakeRect(0, 0, 1000, 760) display:YES];
    [w center];
    [NSApp activateIgnoringOtherApps:YES];  // l'utilisateur vient de cliquer « Connecter »
    [w makeKeyAndOrderFront:nil];
}

void plat::webStart(int id, const std::string& html, const std::string& url, const std::string& inject, float vol) {
    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    GlassWeb* h = [GlassWeb new];
    h.webId = id;
    [cfg.userContentController addScriptMessageHandler:h name:@"glass"];
    if (!inject.empty())
        [cfg.userContentController addUserScript:[[WKUserScript alloc] initWithSource:ns(inject) injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
    cfg.mediaTypesRequiringUserActionForPlayback = WKAudiovisualMediaTypeNone;
    // Sans elle, le site d'Apple ne donne que des extraits de 30 s ; réglages internes (non publics) : appelés seulement s'ils existent.
    for (const char* sel : {"_setEncryptedMediaAPIEnabled:", "_setLegacyEncryptedMediaAPIEnabled:", "_setMediaSourceEnabled:"}) {
        SEL s = sel_registerName(sel);
        if ([cfg.preferences respondsToSelector:s]) ((void (*)(NSObject*, SEL, BOOL))objc_msgSend)(cfg.preferences, s, YES);
    }
    cfg.websiteDataStore = [WKWebsiteDataStore defaultDataStore];  // garde la connexion d'un lancement à l'autre
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 2, 2) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed = NO;
    w.excludedFromWindowsMenu = YES;
    w.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorIgnoresCycle;
    w.delegate = h;
    WKWebView* v = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 2, 2) configuration:cfg];
    v.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    v.UIDelegate = h;
    // les sites (music.apple.com) n'acceptent que les vrais navigateurs : on se présente comme Safari
    v.customUserAgent = @"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.6 Safari/605.1.15";
    w.contentView = v;
    hideWeb(w);
    g_webs[id] = {v, w, h};
    if (!html.empty()) {
        NSString* base = [NSString stringWithFormat:@"https://glass.player/player.html?v=%f", vol];  // volume dès le départ (lu par la page)
        [v loadHTMLString:ns(html) baseURL:[NSURL URLWithString:base]];
    } else [v loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:ns(url)]]];
}

void plat::webStop(int id) {
    Web& w = g_webs[id];
    [w.view.configuration.userContentController removeScriptMessageHandlerForName:@"glass"];
    w.win.delegate = nil;
    [w.win close];
    w = Web{nil, nil, nil};
}

void plat::webPost(int id, const std::string& json) {
    [g_webs[id].view evaluateJavaScript:ns("window.glassIn && glassIn(" + json + ")") completionHandler:nil];
}

// ---------- images : ImageIO ----------
static NSData* artworkOf(const std::string& audio) {  // pochette intégrée à un fichier audio
    AVURLAsset* a = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:ns(audio)] options:nil];
    for (AVMetadataItem* m in [AVMetadataItem metadataItemsFromArray:a.commonMetadata withKey:AVMetadataCommonKeyArtwork keySpace:AVMetadataKeySpaceCommon])
        if (m.dataValue) return m.dataValue;
    return nil;
}

bool plat::decodeImage(const std::string& s, int size, std::vector<uint8_t>& px, int& w, int& h) {
    @autoreleasepool {
        CGImageSourceRef src = nullptr;
        if (s.rfind("http", 0) == 0) {
            std::string bytes = plat::httpGet(s);
            if (!bytes.empty()) src = CGImageSourceCreateWithData((__bridge CFDataRef)[NSData dataWithBytes:bytes.data() length:bytes.size()], nullptr);
        } else if (s == "icon:") {
            NSString* p = [[NSBundle mainBundle] pathForResource:@"glass-256" ofType:@"png"];
            if (p) src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:p], nullptr);
        } else if (s.rfind("thumb:", 0) == 0) {
            if (NSData* d = artworkOf(s.substr(6))) src = CGImageSourceCreateWithData((__bridge CFDataRef)d, nullptr);
        } else {
            src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:ns(s)], nullptr);
        }
        if (!src) return false;
        NSDictionary* opts = @{(id)kCGImageSourceCreateThumbnailFromImageAlways: @YES, (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
                               (id)kCGImageSourceThumbnailMaxPixelSize: @(size)};
        CGImageRef img = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
        CFRelease(src);
        if (!img) return false;
        w = (int)CGImageGetWidth(img); h = (int)CGImageGetHeight(img);
        px.assign((size_t)w * h * 4, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(cs);
        if (ctx) { CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img); CGContextRelease(ctx); }
        CGImageRelease(img);
        if (!ctx) return false;
        for (size_t i = 0; i < px.size(); i += 4)  // couleurs non prémultipliées, comme sur Windows
            if (uint8_t a = px[i + 3]; a && a < 255) for (int k = 0; k < 3; k++) px[i + k] = (uint8_t)std::min(255, px[i + k] * 255 / a);
        return true;
    }
}

void plat::freeTexture(ImTextureID id) { GLuint t = (GLuint)(intptr_t)id; if (t) glDeleteTextures(1, &t); }
ImTextureID plat::makeTexture(const uint8_t* px, int w, int h) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return (ImTextureID)(intptr_t)t;
}

// Polices lues directement depuis le fichier (mappé en mémoire) : rien n'est copié.
static ImFont* addFont(const std::string& path, bool merge = false) {
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return nullptr;
    struct stat st;
    void* data = fstat(fd, &st) == 0 ? mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    ::close(fd);
    if (data == MAP_FAILED) return nullptr;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.MergeMode = merge;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, (int)st.st_size, 16, &cfg);
}

static void addFallbacks() {  // cyrillique déjà dans Inter ; chinois, japonais, coréen, symboles
    for (const char* fb : {"/System/Library/Fonts/Supplemental/Arial Unicode.ttf", "/System/Library/Fonts/Hiragino Sans GB.ttc", "/System/Library/Fonts/AppleSDGothicNeo.ttc"})
        addFont(fb, true);
}

ImFont* plat::loadFont(const std::string& path) {  // police choisie dans les réglages, avec les mêmes secours
    ImFont* f = addFont(path);
    if (f) addFallbacks();
    return f;
}

void plat::loadFonts(ImFont** regular, ImFont** bold, ImFont** icons) {
    std::string res = [NSBundle mainBundle].resourcePath.UTF8String;
    auto font = [&](const char* file) {
        ImFont* f = addFont(res + "/" + file);
        if (!f) f = ImGui::GetIO().Fonts->AddFontDefault();
        addFallbacks();
        return f;
    };
    *regular = font("Inter-Regular.ttf");
    *bold = font("Inter-Bold.ttf");
    *icons = addFont(res + "/MaterialIcons-Regular.ttf");
    if (!*icons) *icons = *regular;
}

// ---------- fichiers locaux ----------
void plat::readTags(const fs::path& file, std::string& title, std::string& artist, std::string& album, int& ms) {
    @autoreleasepool {
        AVURLAsset* a = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:ns(file.string())] options:nil];
        auto get = [&](AVMetadataKey k) {
            for (AVMetadataItem* m in [AVMetadataItem metadataItemsFromArray:a.commonMetadata withKey:k keySpace:AVMetadataKeySpaceCommon])
                if (m.stringValue.length) return std::string(m.stringValue.UTF8String);
            return std::string();
        };
        if (auto t = get(AVMetadataCommonKeyTitle); !t.empty()) title = t;
        artist = get(AVMetadataCommonKeyArtist);
        album = get(AVMetadataCommonKeyAlbumName);
        double d = CMTimeGetSeconds(a.duration);
        if (std::isfinite(d) && d > 0) ms = (int)(d * 1000);
    }
}

std::vector<fs::path> plat::pick(int kind) {
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.canChooseFiles = kind != 2;
    p.canChooseDirectories = kind == 2;
    p.allowsMultipleSelection = kind == 1;
    if (kind == 1) p.allowedContentTypes = @[UTTypeAudio];
    if (kind >= 3 && kind != 6 && kind != 10) p.allowedContentTypes = @[UTTypeImage];  // 6 : thème Glass (.glasstheme), sans filtre
    std::vector<fs::path> out;
    if ([p runModal] == NSModalResponseOK)
        for (NSURL* u in p.URLs) out.push_back(u.path.UTF8String);
    return out;
}

// ---------- fenêtre ----------
static int g_nx, g_ny, g_nw, g_nh;
static bool g_wasMax = false;

static void trafficLights(bool show) {  // boutons ronds du Mac : cachés dans le mini-lecteur
    for (NSWindowButton b : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) [g_ns standardWindowButton:b].hidden = !show;
}

bool plat::maximized() { return glfwGetWindowAttrib(g_win, GLFW_MAXIMIZED); }
void plat::minimize() { glfwIconifyWindow(g_win); }
void plat::toggleMaximize() { if (maximized()) glfwRestoreWindow(g_win); else glfwMaximizeWindow(g_win); }
void plat::setFullscreen(bool on) {  // plein écran du Mac (son propre Space), comme Apple Music
    if (((g_ns.styleMask & NSWindowStyleMaskFullScreen) != 0) != on) [g_ns toggleFullScreen:nil];
}
void plat::close() { glfwSetWindowShouldClose(g_win, GLFW_TRUE); }
void plat::setTopmost(bool on) { glfwSetWindowAttrib(g_win, GLFW_FLOATING, on); }

void plat::enterMini(int w, int h) {
    g_wasMax = maximized();
    if (g_wasMax) glfwRestoreWindow(g_win);
    glfwGetWindowPos(g_win, &g_nx, &g_ny);
    glfwGetWindowSize(g_win, &g_nw, &g_nh);
    int mx, my, mw, mh;
    glfwGetMonitorWorkarea(glfwGetPrimaryMonitor(), &mx, &my, &mw, &mh);
    glfwSetWindowSizeLimits(g_win, 380, 140, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowSize(g_win, w, h);
    glfwSetWindowPos(g_win, mx + mw - w - 20, my + mh - h - 20);
    trafficLights(false);
}

void plat::leaveMini() {
    glfwSetWindowSizeLimits(g_win, 960, 620, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowSize(g_win, g_nw, g_nh);
    glfwSetWindowPos(g_win, g_nx, g_ny);
    if (g_wasMax) glfwMaximizeWindow(g_win);
    trafficLights(true);
}

void plat::setMiniHeight(int h) {
    int x, y, w, oh;
    glfwGetWindowPos(g_win, &x, &y);
    glfwGetWindowSize(g_win, &w, &oh);
    glfwSetWindowSize(g_win, w, h);
    glfwSetWindowPos(g_win, x, y + oh - h);
}

bool plat::wallpaperUV(ImVec2& uv0, ImVec2& uv1) {  // shortcut: écran principal seulement
    NSSize sc = [NSScreen screens].firstObject.frame.size;
    int x, y, w, h;
    glfwGetWindowPos(g_win, &x, &y);
    glfwGetWindowSize(g_win, &w, &h);
    uv0 = {x / (float)sc.width, y / (float)sc.height};
    uv1 = {(x + w) / (float)sc.width, (y + h) / (float)sc.height};
    return true;
}

// ---------- système ----------
void plat::openUrl(const std::string& s) {
    NSString* str = ns(s);
    [[NSWorkspace sharedWorkspace] openURL:[str hasPrefix:@"http"] ? [NSURL URLWithString:str] : [NSURL fileURLWithPath:str]];
}

void plat::setAppIcon(const uint8_t* px, int w, int h) {
    if (!px) { NSApp.applicationIconImage = nil; return; }  // nil = icône de Glass.app
    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES
                                                                      isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                                   bytesPerRow:w * 4 bitsPerPixel:32];
    memcpy(rep.bitmapData, px, (size_t)w * h * 4);
    NSImage* img = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
    [img addRepresentation:rep];
    NSApp.applicationIconImage = img;
}

void plat::restart() {
    std::string app = [NSBundle mainBundle].bundlePath.UTF8String;
    spawn({"/bin/sh", "-c", "sleep 1.5; /usr/bin/open \"$0\"", app}, -1, -1, false);  // relance quand celle-ci est fermée
    glfwSetWindowShouldClose(g_win, GLFW_TRUE);
    plat::wake();
}

// Mise à jour : nouvelle Glass.app à côté de l'ancienne, « xattr -cr » fait pour toi (sinon le Mac la bloque), échange, relance.
std::string plat::installUpdate(const fs::path& zip) {
    fs::path app = [NSBundle mainBundle].bundlePath.UTF8String, tmp = app.parent_path() / "Glass-update";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    if (!plat::run({"/usr/bin/ditto", "-x", "-k", zip.string(), tmp.string()}, 120000)) return "couldn't write to " + app.parent_path().string();
    fs::path fresh = tmp / "Glass.app", old = app;
    old += ".old";
    if (!fs::exists(fresh)) return "invalid archive";
    plat::run({"/usr/bin/xattr", "-cr", fresh.string()}, 60000);
    fs::remove_all(old, ec);
    fs::rename(app, old, ec);
    if (ec) return "couldn't replace the app: " + ec.message();
    fs::rename(fresh, app, ec);
    if (ec) { std::error_code e2; fs::rename(old, app, e2); return "couldn't replace the app: " + ec.message(); }
    fs::remove_all(old, ec);
    fs::remove_all(tmp, ec);
    fs::remove(zip, ec);
    restart();
    return "";
}

void plat::setMediaKeys(bool on) {  // touches du clavier, AirPods, Centre de contrôle
    MPRemoteCommandCenter* c = [MPRemoteCommandCenter sharedCommandCenter];
    MPRemoteCommand* cmds[] = {c.togglePlayPauseCommand, c.playCommand, c.pauseCommand, c.nextTrackCommand, c.previousTrackCommand};
    int codes[] = {1, 1, 1, 2, 3};  // shortcut: lecture et pause basculent toutes les deux
    for (int i = 0; i < 5; i++) {
        [cmds[i] removeTarget:nil];
        if (!on) continue;
        int code = codes[i];
        [cmds[i] addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) { app::media(code); plat::wake(); return MPRemoteCommandHandlerStatusSuccess; }];
    }
}

void plat::setStartup(bool on) {
    if (@available(macOS 13.0, *)) {
        NSError* e = nil;
        if (on) [[SMAppService mainAppService] registerAndReturnError:&e];
        else [[SMAppService mainAppService] unregisterAndReturnError:&e];
    }
}

// Notification « nouveau titre » : seulement quand Glass n'est pas devant ; remplace la précédente (même identifiant).
void plat::notify(const std::string& title, const std::string& text, const std::string& album, const std::string& image, bool release) {
    if (!release && [NSApp isActive]) return;  // tu regardes déjà Glass
    UNUserNotificationCenter* c = [UNUserNotificationCenter currentNotificationCenter];
    static dispatch_once_t asked;
    dispatch_once(&asked, ^{ [c requestAuthorizationWithOptions:UNAuthorizationOptionAlert completionHandler:^(BOOL, NSError*) {}]; });
    NSString *t = ns(title), *b = ns(text), *al = ns(album), *img = ns(image);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        UNMutableNotificationContent* m = [UNMutableNotificationContent new];
        m.title = t; m.body = b; m.subtitle = al;  // sans son
        if ([img hasPrefix:@"http"]) {  // la pochette doit être un fichier : macOS la range lui-même ensuite
            NSData* d = [NSData dataWithContentsOfURL:[NSURL URLWithString:img]];
            NSURL* f = [[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:[[NSUUID UUID].UUIDString stringByAppendingString:@".jpg"]];
            if (d && [d writeToURL:f atomically:YES])
                if (UNNotificationAttachment* a = [UNNotificationAttachment attachmentWithIdentifier:@"cover" URL:f options:nil error:nil]) m.attachments = @[a];
        }
        [c addNotificationRequest:[UNNotificationRequest requestWithIdentifier:(release ? @"glass.release" : @"glass.track") content:m trigger:nil] withCompletionHandler:nil];
    });
}

void plat::nowPlaying(const std::string& title, const std::string& artist, const std::string&, bool playing) {
    static std::string last;
    static bool lastPlaying = false;
    if (title + "\n" + artist == last && playing == lastPlaying) return;
    last = title + "\n" + artist; lastPlaying = playing;
    MPNowPlayingInfoCenter* c = [MPNowPlayingInfoCenter defaultCenter];
    c.nowPlayingInfo = @{MPMediaItemPropertyTitle: ns(title), MPMediaItemPropertyArtist: ns(artist)};
    c.playbackState = playing ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;
}

static void markInput() { g_lastInput = glfwGetTime(); }

int main(int, char**) {
    @autoreleasepool {
        signal(SIGPIPE, SIG_IGN);  // écrire au moteur arrêté ne doit pas tuer Glass
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_bin = fs::path([NSBundle mainBundle].executablePath.UTF8String).parent_path();
        g_dir = fs::path(NSHomeDirectory().UTF8String) / "Library" / "Application Support" / "Glass";
        std::error_code ec;
        fs::create_directories(g_dir / "bin", ec);
        if (!glfwInit()) return 1;
        app::init();

        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        glfwWindowHint(GLFW_COCOA_RETINA_FRAMEBUFFER, GLFW_TRUE);
        g_win = glfwCreateWindow(1320, 840, "Glass", nullptr, nullptr);
        if (!g_win) return 1;
        glfwSetWindowSizeLimits(g_win, 960, 620, GLFW_DONT_CARE, GLFW_DONT_CARE);
        glfwMakeContextCurrent(g_win);
        glfwSwapInterval(1);
        // Barre de titre transparente : l'interface de Glass va jusqu'en haut, les boutons ronds du Mac restent à gauche.
        g_ns = glfwGetCocoaWindow(g_win);
        g_ns.styleMask |= NSWindowStyleMaskFullSizeContentView;
        g_ns.titlebarAppearsTransparent = YES;
        g_ns.titleVisibility = NSWindowTitleHidden;
        g_ns.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        g_ns.backgroundColor = NSColor.blackColor;

        // Notre fonction d'abord, puis celle d'ImGui (qui enchaîne sur la nôtre) : on sait quand l'utilisateur bouge.
        glfwSetCursorPosCallback(g_win, [](GLFWwindow*, double, double) { markInput(); });
        glfwSetMouseButtonCallback(g_win, [](GLFWwindow*, int, int, int) { markInput(); });
        glfwSetScrollCallback(g_win, [](GLFWwindow*, double, double) { markInput(); });
        glfwSetKeyCallback(g_win, [](GLFWwindow*, int, int, int, int) { markInput(); });
        glfwSetDropCallback(g_win, [](GLFWwindow*, int n, const char** paths) { app::dropped(std::vector<fs::path>(paths, paths + n)); });

        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui_ImplGlfw_InitForOpenGL(g_win, true);
        ImGui_ImplOpenGL3_Init("#version 150");
        app::initUI();

        // Déplacer la fenêtre : un clic sur la barre de titre (ou la pochette du mini-lecteur) la fait glisser comme une fenêtre Mac.
        [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown handler:^NSEvent*(NSEvent* e) {
            if (e.window != g_ns) return e;
            NSSize sz = g_ns.contentView.bounds.size;
            NSPoint p = e.locationInWindow;
            if (!app::caption(p.x, sz.height - p.y, sz.width, sz.height)) return e;
            if (e.clickCount == 2 && !app::mini()) [g_ns zoom:nil];
            else [g_ns performWindowDragWithEvent:e];
            return nil;
        }];

        // Boucle à la demande : on ne redessine que s'il se passe quelque chose (0 % CPU au repos).
        while (!glfwWindowShouldClose(g_win)) { @autoreleasepool {  // libère à chaque tour les objets temporaires du système
            bool visible = !glfwGetWindowAttrib(g_win, GLFW_ICONIFIED) && (g_ns.occlusionState & NSWindowOcclusionStateVisible);
            int t = app::timeoutMs(visible, glfwGetWindowAttrib(g_win, GLFW_FOCUSED));
            if (visible && glfwGetTime() - g_lastInput < 1.0) t = t < 0 ? 15 : std::min(t, 15);
            if (t < 0) glfwWaitEvents(); else glfwWaitEventsTimeout(t / 1000.0);
            if (app::tick()) continue;
            if (glfwGetWindowAttrib(g_win, GLFW_ICONIFIED) || !(g_ns.occlusionState & NSWindowOcclusionStateVisible)) continue;
            ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
            app::frame();
            ImGui::Render();
            int fw, fh;
            glfwGetFramebufferSize(g_win, &fw, &fh);
            glViewport(0, 0, fw, fh);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(g_win);
        } }

        app::quit();
        if (g_engIn >= 0) ::close(g_engIn);  // le moteur s'arrête seul
        { std::lock_guard lk(g_pidMx); for (pid_t p : g_pids) kill(p, SIGTERM); }
        ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
        glfwTerminate();
    }
    return 0;
}

// ---------- carte à partager : AppKit (dégradé, pochette arrondie), presse-papiers et ~/Pictures/Glass ----------
static NSFont* cardFont(const std::string& file, CGFloat size, bool bold) {
    if (!file.empty()) {
        CFArrayRef ds = CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)[NSURL fileURLWithPath:ns(file)]);
        if (ds && CFArrayGetCount(ds) > 0) {
            NSFont* f = (__bridge_transfer NSFont*)CTFontCreateWithFontDescriptor((CTFontDescriptorRef)CFArrayGetValueAtIndex(ds, 0), size, nullptr);
            CFRelease(ds);
            if (f) return f;
        }
        if (ds) CFRelease(ds);
    }
    return bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size];
}
static void cardText(NSString* s, NSFont* f, CGFloat cx, CGFloat top, CGFloat maxW, NSColor* c, CGFloat H) {  // centré, rétréci pour tenir
    NSDictionary* a = @{NSFontAttributeName: f, NSForegroundColorAttributeName: c};
    NSSize z = [s sizeWithAttributes:a];
    while (z.width > maxW && f.pointSize > 14) { f = [NSFont fontWithDescriptor:f.fontDescriptor size:f.pointSize * 0.92]; a = @{NSFontAttributeName: f, NSForegroundColorAttributeName: c}; z = [s sizeWithAttributes:a]; }
    [s drawAtPoint:NSMakePoint(cx - z.width / 2, H - top - z.height) withAttributes:a];  // repère AppKit : y vers le haut
}
bool plat::shareCard(const ShareCard& c, std::string& savedTo) {
    const CGFloat W = 1080, H = 1350;
    NSImage* cover = nil;
    if (c.image.rfind("http", 0) == 0) { if (NSData* d = [NSData dataWithContentsOfURL:[NSURL URLWithString:ns(c.image)]]) cover = [[NSImage alloc] initWithData:d]; }
    else if (!c.image.empty()) cover = [[NSImage alloc] initWithContentsOfFile:ns(c.image)];
    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:(NSInteger)W pixelsHigh:(NSInteger)H bitsPerSample:8 samplesPerPixel:4
                                                                     hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    auto C = [](const float* v, float k, float a) { return [NSColor colorWithDeviceRed:std::min(1.f, v[0] * k) green:std::min(1.f, v[1] * k) blue:std::min(1.f, v[2] * k) alpha:a]; };
    [[[NSGradient alloc] initWithStartingColor:C(c.c1, 1, 1) endingColor:C(c.c2, 1, 1)] drawInRect:NSMakeRect(0, 0, W, H) angle:-50];
    [[[NSGradient alloc] initWithStartingColor:C(c.c1, 1.6f, 0.45f) endingColor:[NSColor clearColor]] drawInBezierPath:[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(-300, H - 900, 1200, 1100)] relativeCenterPosition:NSZeroPoint];
    NSFont *reg = cardFont(c.fontReg, 40, false), *bold = cardFont(c.fontBold, 72, true);
    bool rows = !c.rows.empty();
    CGFloat y = 90;
    cardText(ns(c.kicker), [NSFont fontWithDescriptor:bold.fontDescriptor size:34], W / 2, y, 960, [NSColor colorWithWhite:1 alpha:0.78], H);
    CGFloat cs = rows ? 460 : 720, cx = (W - cs) / 2, cy = y + 90;
    NSRect box = NSMakeRect(cx, H - cy - cs, cs, cs);
    NSBezierPath* clip = c.round ? [NSBezierPath bezierPathWithOvalInRect:box] : [NSBezierPath bezierPathWithRoundedRect:box xRadius:40 yRadius:40];
    NSShadow* sh = [NSShadow new]; sh.shadowColor = [NSColor colorWithWhite:0 alpha:0.45]; sh.shadowBlurRadius = 40; sh.shadowOffset = NSMakeSize(0, -18);
    [NSGraphicsContext saveGraphicsState]; [sh set]; [[NSColor colorWithWhite:0.1 alpha:1] setFill]; [clip fill]; [NSGraphicsContext restoreGraphicsState];
    if (cover) {
        [NSGraphicsContext saveGraphicsState]; [clip addClip];
        NSSize is = cover.size; CGFloat s = std::min(is.width, is.height);
        [cover drawInRect:box fromRect:NSMakeRect((is.width - s) / 2, (is.height - s) / 2, s, s) operation:NSCompositingOperationSourceOver fraction:1];
        [NSGraphicsContext restoreGraphicsState];
    }
    y = cy + cs + 56;
    cardText(ns(c.title), [NSFont fontWithDescriptor:bold.fontDescriptor size:rows ? 66 : 72], W / 2, y, 960, NSColor.whiteColor, H);
    y += rows ? 100 : 110;
    if (!c.sub.empty()) { cardText(ns(c.sub), reg, W / 2, y, 960, [NSColor colorWithWhite:1 alpha:0.75], H); y += 80; }
    if (rows) {
        CGFloat bw = 450, bh = 132, gx = 24, x0 = (W - bw * 2 - gx) / 2;
        NSMutableParagraphStyle* ps = [NSMutableParagraphStyle new]; ps.lineBreakMode = NSLineBreakByTruncatingTail;
        for (size_t i = 0; i < c.rows.size() && i < 4; i++) {
            CGFloat bx = x0 + (bw + gx) * (i % 2), by = y + (bh + 20) * (i / 2);
            [[NSColor colorWithWhite:1 alpha:0.13] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(bx, H - by - bh, bw, bh) xRadius:26 yRadius:26] fill];
            [ns(c.rows[i].first) drawInRect:NSMakeRect(bx + 26, H - by - 18 - 40, bw - 52, 40) withAttributes:@{NSFontAttributeName: [NSFont fontWithDescriptor:reg.fontDescriptor size:26], NSForegroundColorAttributeName: [NSColor colorWithWhite:1 alpha:0.67], NSParagraphStyleAttributeName: ps}];
            [ns(c.rows[i].second) drawInRect:NSMakeRect(bx + 26, H - by - 58 - 60, bw - 52, 60) withAttributes:@{NSFontAttributeName: [NSFont fontWithDescriptor:bold.fontDescriptor size:42], NSForegroundColorAttributeName: NSColor.whiteColor, NSParagraphStyleAttributeName: ps}];
        }
    }
    {   // signature : icône de l'app + « Glass »
        NSDictionary* a = @{NSFontAttributeName: [NSFont fontWithDescriptor:bold.fontDescriptor size:30], NSForegroundColorAttributeName: [NSColor colorWithWhite:1 alpha:0.86]};
        NSSize z = [@"Glass" sizeWithAttributes:a];
        CGFloat total = 48 + 14 + z.width, x = (W - total) / 2, ly = 96 - 48;
        [NSApp.applicationIconImage drawInRect:NSMakeRect(x, ly, 48, 48)];
        [@"Glass" drawAtPoint:NSMakePoint(x + 62, ly + 24 - z.height / 2) withAttributes:a];
    }
    [NSGraphicsContext restoreGraphicsState];
    NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    if (!png) return false;
    NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/Glass"];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* file = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"glass-%lld.png", (long long)([NSDate date].timeIntervalSince1970 * 1000)]];
    if ([png writeToFile:file atomically:YES]) savedTo = file.UTF8String;
    dispatch_sync(dispatch_get_main_queue(), ^{  // le presse-papiers depuis le thread principal
        NSPasteboard* pb = NSPasteboard.generalPasteboard; [pb clearContents];
        [pb setData:png forType:NSPasteboardTypePNG];
    });
    return true;
}

std::string plat::httpPost(const std::string& url, const std::string& body, const std::string& headers) {
    std::string out;
    CURL* c = curlFor(url);
    if (!c) return out;
    curl_slist* hl = curlHeaders(headers);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curlAppend);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    if (curl_easy_perform(c) != CURLE_OK) out.clear();
    curl_easy_cleanup(c);
    curl_slist_free_all(hl);
    return out;
}

void plat::httpStream(const std::string& url, const std::function<bool(const std::string&)>& onLine) {
    struct StreamState { std::string buf; const std::function<bool(const std::string&)>* f; } st{"", &onLine};
    CURL* c = curlFor(url);
    if (!c) return;
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char* p, size_t s, size_t n, void* u) -> size_t {
        auto* st = (StreamState*)u;
        st->buf.append(p, s * n);
        for (size_t e; (e = st->buf.find('\n')) != std::string::npos;) {
            std::string line = st->buf.substr(0, e);
            st->buf.erase(0, e + 1);
            if (!(*st->f)(line)) return 0;  // arrête le flux
        }
        return s * n;
    });
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &st);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 120L);  // signe de vie du relais toutes les 45 s
    curl_easy_perform(c);
    curl_easy_cleanup(c);
}

int plat::setHotkeys(const int*, int) { return 0; }  // raccourcis globaux : Windows seulement
void plat::setDesktopBg(bool, bool) {}                      // fond d'écran animé : Windows seulement

bool plat::audioSpectrum(float* bands, int n) {  // pas de capture du son du système sur Mac : animation simulée
    for (int i = 0; i < n; i++) bands[i] = 0;
    return false;
}
