// Glass — lecteur de musique léger : ta bibliothèque Spotify (via glass-engine), Apple Music (liens) + tes fichiers.
// Son : lecteur web officiel Spotify (page invisible), YouTube (yt-dlp) ou fichiers locaux.
// UI : Dear ImGui, effet verre dépoli, rendu uniquement quand quelque chose change.
// Ce fichier est commun à Windows et macOS ; le reste est dans win.cpp / mac.mm (voir platform.h).
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <thread>
#include <nlohmann/json.hpp>
#define IMGUI_DEFINE_MATH_OPERATORS
#include "platform.h"
#include "obs.h"
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#include <strings.h>
#define _stricmp strcasecmp
#endif

using json = nlohmann::json;

#ifndef GLASS_VERSION
#define GLASS_VERSION 0  // compilé sur ce PC : pas de mise à jour automatique (les versions de GitHub ont un numéro)
#endif
static const char* kRepo = "lanaryy-hash/glass";  // versions publiées par GitHub (.github/workflows/build.yml)

// ---------- données ----------
struct Track { std::string uri, title, artist, album, image; int ms = 0; bool local = false; };
// custom : playlist Spotify ajoutée par lien ; own : playlist créée dans Glass (uri "glass:...")
struct List { std::string uri, name, image; std::vector<Track> tracks; bool requested = false, loaded = false, custom = false, own = false, hidden = false, editable = false; };  // editable : ta playlist Spotify
struct LyricLine { int t; std::string w; };

struct Settings {
    int bg = 0, prefetch = 2, lyricsSize = 30, source = 0, density = 1;  // source : 0 auto, 1 Spotify uniquement, 2 YouTube uniquement
    // bg : 0 pochette floutée, 1 fond d'écran flouté, 2 uni, 3 dégradé de la pochette (Apple Music), 4 néon, 5 aurore animée, 6 nuit d'Halloween, 7 Evangelion, 8 Code Geass, 9 Bleach
    float neon = 0;                     // intensité des lueurs néon (0 = aucune)
    int particles = 0;                  // 0 aucune, 1 pétales de sakura, 2 neige, 3 lucioles, 4 Halloween (braises, chauves-souris), 5 champ AT (Evangelion), 6 sigle Geass, 7 échecs (Code Geass), 8 Getsuga Tenshō, 9 Jigokuchō (Bleach)
    int halloween = 0;                  // année où le thème Halloween a été mis tout seul
    float accent[3] = {0.12f, 0.84f, 0.38f}, tint[3] = {0.05f, 0.07f, 0.12f};
    float glass = 0.07f, dim = 0.45f, tintAmt = 0.15f, rounding = 20, textScale = 1, speed = 1, vol = 0.8f;
    bool mediaKeys = true, startup = false, animations = true, showAlbum = true, tray = false, topmost = false, lyricsCenter = false, stopAtEnd = false;
    bool accentAuto = false, autoLyrics = true;  // couleur prise sur la pochette ; paroles générées si introuvables
    int fade = 0;                                // fondu enchaîné entre les titres (secondes, 0 = aucun)
    bool discordBtn = true, discordLyrics = false;  // statut Discord : bouton « Get Glass », phrase chantée en direct
    bool discordSp = false;                      // statut Discord aussi quand le son vient de Spotify
    bool discord = true;                         // statut « Écoute » sur Discord
    bool vinyl = false;                          // plein écran : la pochette en disque qui tourne
    bool dayNight = false;                       // un thème le jour, un autre la nuit (heures : dayAt, nightAt)
    int dayAt = 8, nightAt = 20, themeSlot = -1; // themeSlot : thème déjà mis (0 nuit, 1 jour, -1 à mettre)
    std::string dayTheme = "Glass", nightTheme = "Midnight";
    bool notifyRel = true;                       // notification quand un de tes artistes sort quelque chose
    bool notify = true;                          // notification au changement de titre, quand Glass n'est pas devant
    bool radio = true;                           // à la fin d'une liste : des titres proches
    bool alignLyrics = true;                     // l'IA écoute le titre une fois pour caler les paroles trouvées sur le son
    bool spWeb = false;                          // Spotify : lecteur web caché même avec Premium (comme un compte Free)
    std::string lyricsTr;                        // traduction des paroles : code de langue ("" = aucune)
    bool deskStats = false;                      // carte de stats du jour sur le bureau Windows
    bool deskLyrics = false;                     // paroles en direct sur le bureau Windows
    int deskLyrMode = 0;                         // 0 la phrase chantée, 1 la pochette et toutes les paroles (comme le lecteur plein écran)
    int deskLyrPos = 0, deskLyrSize = 100, deskLyrColor = 0;  // position (bas, milieu, haut), %, couleurs (blanc, accent, album)
    bool obs = false;                            // la chanson et les paroles dans OBS (page animée, dossier obs)
    int obsShow = 0, obsColor = 0;               // 0 tout, 1 la chanson, 2 les paroles ; couleurs (blanc, accent, album)
    bool gamePause = true;                       // bureau figé pendant un jeu en plein écran
    int overlay = 0, ovPos = 0, ovSize = 100;    // titre et phrase par-dessus les jeux : 0 non, 1 plein écran, 2 toujours ; coin ; %
    bool deskBg = false;                         // le fond de Glass, animé, sur le bureau Windows
    std::vector<int> hk = std::vector<int>(10, 0);  // raccourcis globaux : (modificateurs, touche ImGui) pour lecture, suivant, précédent, like, mini
    int shuffle = 0;                             // 0 non, 1 aléatoire, 2 smart shuffle ; gardé d'une fois sur l'autre
    int lyricsStyle = 0;                         // ligne chantée, partout (fenêtre, mini-lecteur, bureau, OBS) : 0 classique, 1 machine à écrire, 2 vague, 3 glitch, 4 néon, 5 montée
    bool asciiReact = true;                      // fonds ASCII : réagissent au son qui sort du PC
    int asciiChars = 0, asciiColor = 0;          // fonds ASCII : caractères (0 ASCII, 1 katakana, 2 binaire, 3 blocs) ; couleur (0 accent, 1 de l'effet, 2 blanc, 3 perso, 4 les deux couleurs de la pochette)
    float asciiSize = 1, asciiSpeed = 1, asciiAlpha = 1, asciiCustom[3] = {1, 1, 1};
    int seenVersion = 0;                         // dernière version dont les nouveautés ont été montrées
    bool apple = false;                          // compte Apple Music connecté (page music.apple.com lancée au démarrage)
    std::string logo;                            // image choisie comme logo de Glass ("" = logo d'origine)
    std::string font;                            // police de l'interface ("" = celle du système), voir kUIFonts
    float eq[10] = {};                           // égaliseur : gain de chaque bande (dB, -12..+12), voir kEqPresets
    bool eqOn = false;
    int eqPreset = 0;                            // préréglage choisi (-1 = réglé à la main)
    std::string wall;                            // fond Evangelion : "wh:<chemin Wallhaven>" de la galerie, ou ton image ("" = la 1re de la galerie)
    std::vector<std::string> pinned = {"glass:favoris", "spotify:collection", "local", "glass:recent"};  // en haut de la bibliothèque
    std::vector<std::string> searchHist;         // recherches récentes, la plus récente d'abord
};
static Settings g_set;

struct Theme { const char* name; float acc[3], tint[3]; int bg; float glass, dim, tintAmt, rounding, neon = 0; bool accentAuto = false; int particles = -1; };  // particles : -1 = on garde
static const Theme kThemes[] = {
    {"Glass", {0.12f, 0.84f, 0.38f}, {0.05f, 0.07f, 0.12f}, 0, 0.07f, 0.45f, 0.15f, 20},
    {"Midnight", {0.30f, 0.55f, 1.00f}, {0.03f, 0.05f, 0.22f}, 1, 0.06f, 0.55f, 0.45f, 20},
    {"Aurora", {0.68f, 0.48f, 1.00f}, {0.22f, 0.06f, 0.32f}, 0, 0.10f, 0.40f, 0.35f, 22},
    {"Sakura", {1.00f, 0.48f, 0.72f}, {0.32f, 0.08f, 0.20f}, 0, 0.12f, 0.40f, 0.30f, 24},
    {"Sunset", {1.00f, 0.60f, 0.22f}, {0.32f, 0.10f, 0.04f}, 0, 0.08f, 0.45f, 0.35f, 20},
    {"Frost", {0.40f, 0.90f, 1.00f}, {0.05f, 0.16f, 0.22f}, 1, 0.18f, 0.30f, 0.25f, 26},
    {"Forest", {0.55f, 0.85f, 0.35f}, {0.04f, 0.14f, 0.06f}, 0, 0.08f, 0.50f, 0.35f, 18},
    {"OLED", {0.12f, 0.84f, 0.38f}, {0.00f, 0.00f, 0.00f}, 2, 0.04f, 0.00f, 0.00f, 12},
    {"Retro", {1.00f, 0.82f, 0.25f}, {0.14f, 0.09f, 0.04f}, 2, 0.06f, 0.20f, 0.00f, 4},
    {"Apple Music", {0.98f, 0.18f, 0.28f}, {0.10f, 0.06f, 0.08f}, 3, 0.10f, 0.35f, 0.00f, 14, 0, true},
    {"Apple Clear", {0.04f, 0.52f, 1.00f}, {0.08f, 0.10f, 0.14f}, 1, 0.16f, 0.22f, 0.05f, 22},
    {"Neon Glass", {1.00f, 0.17f, 0.84f}, {0.10f, 0.04f, 0.16f}, 3, 0.09f, 0.40f, 0.10f, 22, 0.8f, true},
    {"Neon Tokyo", {1.00f, 0.17f, 0.84f}, {0.06f, 0.02f, 0.12f}, 4, 0.07f, 0.15f, 0.20f, 18, 1.0f},
    {"Cyber", {0.00f, 0.95f, 1.00f}, {0.02f, 0.05f, 0.10f}, 4, 0.06f, 0.15f, 0.20f, 10, 1.0f},
    {"Northern Lights", {0.30f, 1.00f, 0.70f}, {0.02f, 0.08f, 0.10f}, 5, 0.08f, 0.20f, 0.15f, 22, 0.5f},
    {"Evangelion", {0.62f, 1.00f, 0.24f}, {0.20f, 0.07f, 0.30f}, 7, 0.08f, 0.30f, 0.15f, 6, 0.5f, false, 5},  // EVA-01 : vert néon, violet ; champ AT orange
    {"Code Geass", {1.00f, 0.16f, 0.33f}, {0.16f, 0.04f, 0.20f}, 8, 0.07f, 0.35f, 0.15f, 8, 0.4f, false, 6},  // Zero : rouge Geass, violet-noir
    {"Bleach", {1.00f, 0.48f, 0.10f}, {0.08f, 0.10f, 0.17f}, 9, 0.07f, 0.35f, 0.20f, 10, 0.3f, false, 8},  // Ichigo : orange, bleu nuit du shihakushō ; Getsuga Tenshō
    {"Halloween", {1.00f, 0.55f, 0.12f}, {0.10f, 0.03f, 0.14f}, 6, 0.07f, 0.10f, 0.00f, 20, 0.3f, false, 4},
};

std::mutex g_mx;
float S = 1;
fs::path g_dir, g_bin;
static std::vector<List> g_lists;
static List g_search{"search", "Search"};
static std::map<std::string, std::pair<std::string, std::string>> g_over;  // personnalisation : uri -> (nom, image)
static std::string g_status, g_user, g_view, g_wall;
static bool g_engineOk = false, g_spReady = false;
static bool g_anim = false;             // une animation demande l'image suivante
static bool g_animBg = false;
static bool g_animSlow = false;  // fond flou qui dérive lentement : 12 images/s suffisent
static bool g_onDesk = false;    // en train de dessiner le bureau (pas la fenêtre)
static int g_deskFps = 30;       // images par seconde utiles pour le fond du bureau : 30 animé, 12 dérive lente, 1 fixe

// lecture : Glass gère la file d'attente pour toutes les sources
static std::string g_plUri;             // liste d'où vient la lecture
static int g_tr = -1, g_pos = 0;        // titre de la liste (-1 = vient de la file d'attente) / position dans g_order
static std::vector<int> g_order;
static std::deque<Track> g_queue;       // « lire ensuite » / « ajouter à la file »
static Track g_cur;
static bool g_smart = false;                // smart shuffle : des suggestions mêlées à l'aléatoire
static bool g_has = false, g_shuffle = false, g_repeat = false, g_loading = false, g_failed = false;
static fs::path g_ready;                // fichier YouTube prêt à jouer
static std::atomic<int> g_gen{0};       // invalide les téléchargements périmés
static std::set<std::string> g_inflight;
static double g_sleepAt = 0;            // minuterie
static bool g_sleepEnd = false;
static float g_volMul = 1;              // minuterie : le son baisse doucement à la fin         // minuterie « à la fin du titre »
// lecteurs officiels dans des pages web invisibles : Spotify (Web Playback SDK) et Apple Music (music.apple.com)
static void stopWebView();
static const char* kSpFree = "Spotify Free: sign in once in Settings > Accounts for the real Spotify sound (YouTube meanwhile)";
static bool g_spPremium = false;  // sûr : Spotify l'a dit
static bool g_spFree = false;  // compte Spotify Free : bibliothèque de Spotify, son de YouTube (le lecteur officiel demande Premium)
static bool g_spAsk = false;  // la page de connexion Spotify attend dans le navigateur
static bool g_spKnown = false, g_spEdit = true;  // Client ID Spotify déjà enregistré / droit de modifier playlists et likes
static bool g_webOk = false, g_sp = false, g_wvStarted = false, g_sdkReady = false, g_spPaused = true, g_spEnded = false;
static bool g_spWeb = false, g_swStarted = false, g_swAuth = false, g_swLogin = false, g_swHint = false;  // Spotify Free : lecteur web caché (lancé, connecté, fenêtre de connexion)
static bool g_spApple = false;                                                      // le lecteur officiel en cours est celui d'Apple
static bool g_amStarted = false, g_amReady = false, g_amAuth = false, g_amLogin = false;  // Apple Music : page lancée, prête, connectée, fenêtre de connexion
static std::string g_scToken, g_scUser;  // session de ton compte SoundCloud (vide = pas connecté), nom affiché
static long long g_scId = 0;              // ton identifiant SoundCloud (0 tant que la session n'est pas vérifiée)
static bool g_scLogin = false, g_scStarted = false, g_scStop = false;  // fenêtre de connexion : à ouvrir, ouverte, à fermer
// La session du site SoundCloud ne dure qu'environ une heure : soundcloud.com, ouvert en invisible, la renouvelle tout seul,
// au démarrage puis toutes les 45 min ; Glass reprend la nouvelle et referme la page.
static bool g_scRefresh = false;           // renouvellement demandé
static double g_scStartT = 0, g_scNextRefresh = 0;
static int g_scFails = 0;                  // sessions refusées de suite (3 : vraiment déconnecté)
static std::set<std::string> g_scLists;   // listes ajoutées par ton compte (retirées à la déconnexion)
static bool g_amPreview = false;  // Apple n'a donné qu'un extrait de 30 s (pas d'abonnement actif) : titres suivants via YouTube
static std::string g_amDiag;  // ce que le lecteur d'Apple peut faire ici (titres entiers ou extraits)
static std::string g_sdkDevice;
static double g_spPos = 0, g_spT = 0, g_spDur = 0;
static std::vector<std::pair<int, std::string>> g_wvOut;  // messages JSON pour les pages (postés depuis le thread de la fenêtre)

// interface
static std::string g_goSection;         // Settings : partie à montrer à l'ouverture (menu « ... » du lecteur, recherche rapide)
static int g_pick = 0;                  // boîtes de dialogue (hors du verrou) : 1 fichiers, 2 dossier, 3 image de pochette, 4 logo, 5 fond Evangelion, 6 importer un thème, 7 exporter un thème, 8 pochette d'un titre
static std::string g_pickUri;           // liste dont on choisit la pochette
static bool g_full = false;             // lecteur plein écran (façon Apple Music)
static bool g_lyricsOpen = false, g_mini = false, g_openPerso = false, g_openNew = false, g_focusSearch = false;
static std::string g_editUri;           // liste en cours de personnalisation
static std::vector<Track> g_pendingAdd; // titres à mettre dans la nouvelle playlist
static Track g_dragTrack;               // glisser-déposer de titres
static std::string g_dragFrom;
static int g_dragIdx = -1;
static char g_searchBuf[128];
static std::string g_searchSent;
static double g_searchT = 0;

// paroles
static std::string g_lyrKey, g_lyrSrc;
static std::vector<LyricLine> g_lyr;
static bool g_lyrSynced = false;
static int g_lyrState = 0;              // 0 rien, 1 chargement, 2 trouvées, 3 introuvables
static bool g_lyrAlign = false;         // les paroles affichées viennent d'Internet, pas encore calées sur le son

static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void wake() { plat::wake(); }
static fs::path upath(const std::string& s) { return fs::u8path(s); }  // chemins en UTF-8 dans tout Glass
static std::string ustr(const fs::path& p) { return p.u8string(); }
static bool fileExists(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }  // ASCII seulement
static long long nowId() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// Les champs JSON peuvent être null (titres indisponibles...) : valeurs par défaut sans exception.
static std::string jstr(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : ""; }
static double jnum(const json& j, const char* k, double d = 0) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; }
static json trackJson(const Track& t) { return {{"uri", t.uri}, {"title", t.title}, {"artist", t.artist}, {"album", t.album}, {"image", t.image}, {"ms", t.ms}, {"local", t.local}}; }
static Track trackFrom(const json& j) {
    Track t{jstr(j, "uri"), jstr(j, "title"), jstr(j, "artist"), jstr(j, "album"), jstr(j, "image"), (int)jnum(j, "ms")};
    t.local = j.contains("local") && j["local"].is_boolean() && j["local"].get<bool>();
    return t;
}

static List g_smartList{"glass:smart", "Smart shuffle"};  // suggestions du smart shuffle : à part, car ajouter une liste à g_lists déplacerait les autres pendant l'affichage
static List* findList(const std::string& uri) {
    if (uri == g_smartList.uri) return &g_smartList;
    if (uri == "search") return &g_search;
    for (auto& l : g_lists) if (l.uri == uri) return &l;
    return nullptr;
}
static Track* current() { return g_has ? &g_cur : nullptr; }
static bool isCurrent(const List& l, int i) { return g_has && g_plUri == l.uri && g_tr == i; }

// Lien Spotify -> "spotify:playlist:<id>" ; lien Apple Music -> l'adresse de sa page (sans paramètres).
static std::string toUri(const std::string& s) {
    std::smatch m;
    if (s.find("youtu") != std::string::npos) {  // YouTube / YouTube Music : playlist (list=) sinon vidéo (v=, youtu.be/, shorts/)
        if (std::regex_search(s, m, std::regex(R"([?&]list=([A-Za-z0-9_-]+))"))) return "https://www.youtube.com/playlist?list=" + m[1].str();
        if (std::regex_search(s, m, std::regex(R"((youtu\.be/|[?&]v=|/shorts/)([A-Za-z0-9_-]{11}))"))) return "https://www.youtube.com/watch?v=" + m[2].str();
        // chaîne (@nom, channel/, c/) : ses vidéos ; album ou artiste de YouTube Music (browse/) : tel quel, yt-dlp sait le lire
        if (std::regex_search(s, m, std::regex(R"(music\.youtube\.com/browse/[^/?#\s"]+)"))) return "https://" + m[0].str();
        if (std::regex_search(s, m, std::regex(R"(youtube\.com/((@|channel/|c/)[^/?#\s"]+))"))) return "https://www.youtube.com/" + m[1].str() + "/videos";
    }
    if (std::regex_search(s, m, std::regex(R"(music\.apple\.com/[a-z]{2}/(playlist|album)/[^?#\s"]+)"))) return "https://" + m[0].str();
    if (std::regex_search(s, m, std::regex(R"((playlist|album)[/:]([A-Za-z0-9]{22}))"))) return "spotify:" + m[1].str() + ":" + m[2].str();
    if (std::regex_search(s, m, std::regex(R"((on\.)?soundcloud\.com/[^?#\s"]*[^?#\s"/])"))) return "https://" + m[0].str();  // m.soundcloud.com -> soundcloud.com
    return "";
}
// SoundCloud : lien public (titre, playlist, profil, likes) ; titres "soundcloud:track:<id>"
static bool isSoundcloud(const std::string& uri) { return uri.rfind("https://soundcloud.com/", 0) == 0 || uri.rfind("https://on.soundcloud.com/", 0) == 0 || uri == "soundcloud:likes"; }
// Apple Music : lien public (https://music.apple.com/...) ou playlist de ton compte ("am:<id>")
// YouTube : lien de playlist ou de vidéo ; titres "youtube:video:<id>"
static bool isYoutube(const std::string& uri) { return uri.rfind("https://www.youtube.com/", 0) == 0 || uri.rfind("https://music.youtube.com/", 0) == 0; }
static bool isApple(const std::string& uri) { return uri.rfind("https://music.apple.com/", 0) == 0 || uri.rfind("am:", 0) == 0; }
static bool isAlbum(const std::string& uri) { return uri.rfind("spotify:album", 0) == 0 || uri.rfind("deezer:album:", 0) == 0 || (isApple(uri) && uri.find("/album/") != std::string::npos); }

// ---------- persistance ----------
static void writeFile(const fs::path& p, const std::string& s) {  // à côté puis renommé : coupure de courant ou Glass arrêté au milieu = l'ancien fichier reste entier
    fs::path tmp = p; tmp += ".tmp";
    { std::ofstream f(tmp, std::ios::binary); f << s; if (!f.flush()) return; }
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) std::ofstream(p, std::ios::binary) << s;  // remplacement refusé (antivirus...) : comme avant
}
static void saveSettings() {
    auto& s = g_set;
    json j = {{"asciiChars", s.asciiChars}, {"asciiColor", s.asciiColor}, {"asciiSize", s.asciiSize}, {"asciiSpeed", s.asciiSpeed}, {"asciiAlpha", s.asciiAlpha},
              {"asciiCustom", {s.asciiCustom[0], s.asciiCustom[1], s.asciiCustom[2]}}, {"bg", s.bg}, {"prefetch", s.prefetch}, {"lyricsSize", s.lyricsSize}, {"source2", s.source}, {"density", s.density},
              {"accentRGB", {s.accent[0], s.accent[1], s.accent[2]}}, {"tint", {s.tint[0], s.tint[1], s.tint[2]}},
              {"glass", s.glass}, {"dim", s.dim}, {"tintAmt", s.tintAmt}, {"rounding", s.rounding}, {"textScale", s.textScale}, {"speed", s.speed}, {"vol", s.vol},
              {"mediaKeys", s.mediaKeys}, {"startup", s.startup}, {"animations", s.animations}, {"showAlbum", s.showAlbum}, {"tray", s.tray},
              {"topmost", s.topmost}, {"lyricsCenter", s.lyricsCenter}, {"lyricsStyle", s.lyricsStyle}, {"spWeb", s.spWeb}, {"lyricsTr", s.lyricsTr}, {"deskBg", s.deskBg}, {"deskStats", s.deskStats}, {"deskLyrics", s.deskLyrics}, {"deskLyrMode", s.deskLyrMode}, {"deskLyrPos", s.deskLyrPos}, {"deskLyrSize", s.deskLyrSize}, {"deskLyrColor", s.deskLyrColor}, {"obs", s.obs}, {"obsShow", s.obsShow}, {"obsColor", s.obsColor},
              {"shuffle", s.shuffle}, {"gamePause", s.gamePause}, {"overlay", s.overlay}, {"ovPos", s.ovPos}, {"ovSize", s.ovSize}, {"hk", s.hk}, {"asciiReact", s.asciiReact}, {"stopAtEnd", s.stopAtEnd},
              {"neon", s.neon}, {"accentAuto", s.accentAuto}, {"autoLyrics", s.autoLyrics}, {"particles", s.particles}, {"pinned", s.pinned}, {"searchHist", s.searchHist}, {"apple", s.apple}, {"logo", s.logo}, {"alignLyrics", s.alignLyrics}, {"seenVersion", s.seenVersion}, {"halloween", s.halloween},
              {"fade", s.fade}, {"discord", s.discord}, {"discordSp", s.discordSp}, {"discordBtn", s.discordBtn}, {"discordLyrics", s.discordLyrics}, {"radio", s.radio}, {"wall", s.wall}, {"font", s.font},
              {"notify", s.notify}, {"notifyRel", s.notifyRel}, {"vinyl", s.vinyl}, {"dayNight", s.dayNight}, {"dayAt", s.dayAt}, {"nightAt", s.nightAt}, {"themeSlot", s.themeSlot}, {"dayTheme", s.dayTheme}, {"nightTheme", s.nightTheme},
              {"eq", std::vector<float>(s.eq, s.eq + 10)}, {"eqOn", s.eqOn}, {"eqPreset", s.eqPreset}};
    writeFile(g_dir / "settings.json", j.dump(1));
}
static void loadSettings() {
    std::ifstream f((g_dir / "settings.json"));
    json j = json::parse(f, nullptr, false);
    if (!j.is_object()) return;
    auto& s = g_set;
    auto get = [&](const char* k, auto& v) { if (j.contains(k) && !j[k].is_null()) try { v = j[k].get<std::decay_t<decltype(v)>>(); } catch (...) {} };
    get("asciiChars", s.asciiChars); get("asciiColor", s.asciiColor); get("asciiSize", s.asciiSize); get("asciiSpeed", s.asciiSpeed); get("asciiAlpha", s.asciiAlpha);
    if (j.contains("asciiCustom") && j["asciiCustom"].is_array() && j["asciiCustom"].size() == 3) for (int i = 0; i < 3; i++) s.asciiCustom[i] = j["asciiCustom"][i].get<float>();
    s.asciiChars = std::clamp(s.asciiChars, 0, 3); s.asciiColor = std::clamp(s.asciiColor, 0, 4);
    s.asciiSize = std::clamp(s.asciiSize, 0.5f, 2.f); s.asciiSpeed = std::clamp(s.asciiSpeed, 0.f, 3.f); s.asciiAlpha = std::clamp(s.asciiAlpha, 0.1f, 1.f);
    get("bg", s.bg); get("prefetch", s.prefetch); get("lyricsSize", s.lyricsSize); get("source2", s.source); get("density", s.density);
    get("glass", s.glass); get("dim", s.dim); get("tintAmt", s.tintAmt); get("rounding", s.rounding); get("textScale", s.textScale); get("speed", s.speed); get("vol", s.vol);
    get("mediaKeys", s.mediaKeys); get("startup", s.startup); get("animations", s.animations); get("showAlbum", s.showAlbum); get("tray", s.tray);
    get("topmost", s.topmost); get("lyricsCenter", s.lyricsCenter); get("lyricsStyle", s.lyricsStyle); get("spWeb", s.spWeb); get("lyricsTr", s.lyricsTr); get("deskBg", s.deskBg); get("deskStats", s.deskStats); get("deskLyrics", s.deskLyrics); get("deskLyrMode", s.deskLyrMode); get("deskLyrPos", s.deskLyrPos); get("deskLyrSize", s.deskLyrSize); get("deskLyrColor", s.deskLyrColor); get("obs", s.obs); get("obsShow", s.obsShow); get("obsColor", s.obsColor);
    if (!s.lyricsStyle) get("deskLyrStyle", s.lyricsStyle);  // avant la v73, le bureau avait son propre effet
    get("shuffle", s.shuffle); s.shuffle = std::clamp(s.shuffle, 0, 2); g_shuffle = s.shuffle > 0; g_smart = s.shuffle == 2;
    get("gamePause", s.gamePause); get("overlay", s.overlay); get("ovPos", s.ovPos); get("ovSize", s.ovSize); get("hk", s.hk); s.hk.resize(10, 0); get("asciiReact", s.asciiReact);
    s.lyricsStyle = std::clamp(s.lyricsStyle, 0, 5); get("stopAtEnd", s.stopAtEnd);
    get("neon", s.neon); get("accentAuto", s.accentAuto); get("autoLyrics", s.autoLyrics); get("particles", s.particles); get("pinned", s.pinned); get("searchHist", s.searchHist); get("apple", s.apple); get("logo", s.logo); get("alignLyrics", s.alignLyrics); get("seenVersion", s.seenVersion); get("halloween", s.halloween); get("fade", s.fade); get("discord", s.discord); get("radio", s.radio); get("wall", s.wall); get("font", s.font); get("eqOn", s.eqOn); get("eqPreset", s.eqPreset);
    get("notify", s.notify); get("notifyRel", s.notifyRel); get("discordSp", s.discordSp); get("discordBtn", s.discordBtn); get("discordLyrics", s.discordLyrics); get("vinyl", s.vinyl); get("dayNight", s.dayNight); get("dayAt", s.dayAt); get("nightAt", s.nightAt); get("themeSlot", s.themeSlot); get("dayTheme", s.dayTheme); get("nightTheme", s.nightTheme);
    s.dayAt = std::clamp(s.dayAt, 0, 23); s.nightAt = std::clamp(s.nightAt, 0, 23);
    if (j.contains("eq") && j["eq"].is_array() && j["eq"].size() == 10)
        for (int i = 0; i < 10; i++) if (j["eq"][i].is_number()) s.eq[i] = std::clamp(j["eq"][i].get<float>(), -12.f, 12.f);
    for (int i = 0; i < 3; i++) {
        if (j.contains("accentRGB") && j["accentRGB"].size() == 3) s.accent[i] = j["accentRGB"][i].get<float>();
        if (j.contains("tint") && j["tint"].size() == 3) s.tint[i] = j["tint"][i].get<float>();
    }
}
// Radio perso : "radio:<titre>\t<artiste>\t<style>" (chacun peut être vide), gardée dans playlists.txt comme les liens.
static std::vector<std::string> radioParts(const std::string& uri) {
    std::vector<std::string> p;
    std::stringstream ss(uri.substr(6));
    for (std::string s; std::getline(ss, s, '\t');) p.push_back(s);
    p.resize(3);
    return p;
}
static std::string radioName(const std::string& uri) {
    std::string n;
    for (auto& s : radioParts(uri)) if (!s.empty()) n += (n.empty() ? "" : " · ") + s;
    return n.empty() ? "Radio" : n;
}
static void saveLinks() {
    std::string f;
    for (auto& l : g_lists) if (l.custom) f += l.uri + "\n";
    writeFile(g_dir / "playlists.txt", f);
}
static void saveLocal() {
    std::ostringstream f;
    if (List* l = findList("local"))
        for (auto& t : l->tracks) f << t.uri << '\t' << t.title << '\t' << t.artist << '\t' << t.album << '\t' << t.ms << '\n';
    writeFile(g_dir / "local.txt", f.str());
}
static std::map<std::string, std::vector<Track>> g_extras;  // playlist Spotify -> sons ajoutés dans Glass seulement (extras.json)
static void saveExtras() {
    json j = json::object();
    for (auto& [uri, ts] : g_extras) if (!ts.empty()) { json a = json::array(); for (auto& t : ts) a.push_back(trackJson(t)); j[uri] = a; }
    writeFile(g_dir / "extras.json", j.dump());
}
static bool isExtra(const std::string& list, const std::string& uri) {
    auto it = g_extras.find(list);
    return it != g_extras.end() && std::any_of(it->second.begin(), it->second.end(), [&](const Track& x) { return x.uri == uri; });
}

static void saveMine() {  // playlists créées dans Glass (dont Favoris et Récents)
    json a = json::array();
    for (auto& l : g_lists) if (l.own) {
        json t = json::array();
        for (auto& x : l.tracks) t.push_back(trackJson(x));
        a.push_back({{"uri", l.uri}, {"name", l.name}, {"image", l.image}, {"tracks", t}});
    }
    writeFile(g_dir / "myplaylists.json", a.dump());
}
static void saveOverrides() {
    json j = json::object();
    for (auto& [k, v] : g_over) j[k] = {{"name", v.first}, {"image", v.second}};
    writeFile(g_dir / "overrides.json", j.dump(1));
}
static void applyOverride(List& l) {
    auto it = g_over.find(l.uri);
    if (it == g_over.end()) return;
    if (!it->second.first.empty()) l.name = it->second.first;
    if (!it->second.second.empty()) l.image = it->second.second;
}
static Track g_coverTrack;                // titre dont on change la pochette
static bool g_openCover = false;
static void applyExtras() {  // g_mx tenu
    static size_t sig = SIZE_MAX;
    size_t s = g_extras.size();
    for (auto& [uri, ts] : g_extras) if (List* l = findList(uri)) s = s * 31 + l->tracks.size() + l->loaded + ts.size();
    if (s == sig) return;
    sig = s;
    for (auto& [uri, ts] : g_extras)
        if (List* l = findList(uri); l && l->loaded)
            for (auto& t : ts)
                if (std::none_of(l->tracks.begin(), l->tracks.end(), [&](const Track& x) { return x.uri == t.uri; })) l->tracks.push_back(t);
}

static void applyTrackCovers(bool force = false) {  // g_mx tenu ; repasse seulement quand une liste change
    static size_t sig = SIZE_MAX;
    size_t s = g_over.size();
    for (auto& l : g_lists) s = s * 31 + l.tracks.size();
    if (s == sig && !force) return;
    sig = s;
    auto fix = [](Track& t) { if (auto it = g_over.find("cover:" + t.uri); it != g_over.end() && !it->second.second.empty()) t.image = it->second.second; };
    for (auto& l : g_lists) for (auto& t : l.tracks) fix(t);
    for (auto& t : g_queue) fix(t);
    if (g_has) fix(g_cur);
}
// COV (https://covers.musichoarders.xyz) : le site s'ouvre avec la recherche remplie, tu choisis toi-même (règle du site).
static std::string urlEnc(const std::string& s);
static std::string covUrl(const std::string& artist, const std::string& album) {
    return "https://covers.musichoarders.xyz/?theme=dark&artist=" + urlEnc(artist) + "&album=" + urlEnc(album);
}
static std::string pastedLink(const char* buf) {  // lien d'image collé : http(s) seulement, sans espaces autour
    std::string u = buf;
    while (!u.empty() && isspace((unsigned char)u.back())) u.pop_back();
    while (!u.empty() && isspace((unsigned char)u.front())) u.erase(0, 1);
    return u.rfind("https://", 0) == 0 || u.rfind("http://", 0) == 0 ? u : "";
}

static void loadSaved() {
    List local{"local", "My Music"}; local.loaded = true;
    std::ifstream f((g_dir / "local.txt"));
    for (std::string line; std::getline(f, line);) {
        std::stringstream ss(line); Track t; std::string ms;
        std::getline(ss, t.uri, '\t'); std::getline(ss, t.title, '\t'); std::getline(ss, t.artist, '\t'); std::getline(ss, t.album, '\t'); std::getline(ss, ms, '\t');
        if (t.uri.empty()) continue;
        t.ms = atoi(ms.c_str()); t.local = true; t.image = "thumb:" + t.uri;
        local.tracks.push_back(t);
    }
    g_lists.push_back(local);

    std::ifstream o((g_dir / "overrides.json"));
    json ov = json::parse(o, nullptr, false);
    if (ov.is_object()) for (auto& [k, v] : ov.items()) g_over[k] = {jstr(v, "name"), jstr(v, "image")};

    std::ifstream x((g_dir / "extras.json"));
    json ex = json::parse(x, nullptr, false);
    if (ex.is_object()) for (auto& [uri, a] : ex.items()) if (a.is_array()) for (auto& t : a) if (Track tr = trackFrom(t); !tr.uri.empty() && !isExtra(uri, tr.uri)) g_extras[uri].push_back(tr);

    std::ifstream m((g_dir / "myplaylists.json"));
    json mine = json::parse(m, nullptr, false);
    if (mine.is_array()) for (auto& p : mine) {
        List l{jstr(p, "uri"), jstr(p, "name"), jstr(p, "image")};
        l.own = l.loaded = true;
        for (auto& t : p["tracks"]) l.tracks.push_back(trackFrom(t));
        g_lists.push_back(l);
    }
    for (auto& l : g_lists) {  // anciennes versions en français : noms d'origine traduits (un nom choisi par l'utilisateur reste)
        if (l.uri == "glass:favoris" && l.name == "Favoris") l.name = "Favorites";
        if (l.uri == "glass:recent" && l.name == "Écoutés récemment") l.name = "Recently Played";
    }
    if (!findList("glass:favoris")) { List l{"glass:favoris", "Favorites"}; l.own = l.loaded = true; g_lists.push_back(l); }
    if (!findList("glass:recent")) { List l{"glass:recent", "Recently Played"}; l.own = l.loaded = true; g_lists.push_back(l); }

    std::ifstream p((g_dir / "playlists.txt"));
    for (std::string line; std::getline(p, line);) {
        if (line.rfind("radio:", 0) == 0) { if (!findList(line)) { List l{line, radioName(line)}; l.custom = true; g_lists.push_back(l); } continue; }
        if (auto u = toUri(line); !u.empty() && !findList(u)) { List l{u, "Loading..."}; l.custom = true; g_lists.push_back(l); }
    }
    for (auto& l : g_lists) applyOverride(l);
}

static void send(const json& j);
// Modifie ton compte Spotify (Web API du lecteur officiel) ; la réponse revient dans onEngine (ev "api").
// done : message si ça marche ; list : liste à recharger depuis Spotify si ça échoue.
static void spWrite(const char* method, const std::string& path, const json& body, const std::string& done, const std::string& list) {
    send({{"cmd", "api"}, {"id", {{"done", done}, {"list", list}}}, {"method", method}, {"path", path}, {"body", body}});
}
static bool isSpotifyTrack(const Track& t) { return t.uri.rfind("spotify:track:", 0) == 0; }
// ---------- copier une liste vers ton compte Spotify : titres retrouvés un par un, playlist créée, titres ajoutés par 100 ----------
struct CopyJob { std::string name; std::vector<std::string> uris; int pending = 0; bool busy = false; };
static CopyJob g_copy;
static std::string firstArtist(const std::string& a);
static void copyCreate() {  // g_mx tenu : tous les titres ont une réponse
    std::vector<std::string> u;
    for (auto& x : g_copy.uris) if (!x.empty() && std::find(u.begin(), u.end(), x) == u.end()) u.push_back(x);
    if (u.empty()) { g_copy.busy = false; g_status = "Copy to Spotify: no song found on Spotify"; return; }
    g_copy.uris = u;
    g_status = "Copy to Spotify: creating the playlist...";
    send({{"cmd", "api"}, {"id", {{"copy", "create"}}}, {"method", "POST"}, {"path", "/v1/me/playlists"},
          {"body", {{"name", g_copy.name}, {"description", "Copied from Glass"}, {"public", false}}}});
}
static void copyToSpotify(const List& l) {  // g_mx tenu
    if (!g_webOk) { g_status = "Connect your Spotify account first (Settings)"; return; }
    if (g_copy.busy) { g_status = "Copy to Spotify: already copying a playlist"; return; }
    g_copy = {l.name, std::vector<std::string>(l.tracks.size()), 0, true};
    for (size_t i = 0; i < l.tracks.size(); i++) {
        const Track& t = l.tracks[i];
        if (isSpotifyTrack(t)) { g_copy.uris[i] = t.uri; continue; }
        g_copy.pending++;  // pas un titre Spotify : on le cherche (même artiste exigé, comme pour les radios)
        send({{"cmd", "get"}, {"slow", true}, {"id", "copy:" + std::to_string(i) + "\n" + firstArtist(t.artist)},
              {"path", "/v1/search?type=track&limit=1&q=" + urlEnc("track:" + t.title + " artist:" + firstArtist(t.artist))}});
    }
    g_status = "Copy to Spotify: finding " + std::to_string(g_copy.pending) + " songs...";
    if (!g_copy.pending) copyCreate();
}
static bool inList(const char* list, const std::string& uri) {
    List* l = findList(list);
    return l && std::any_of(l->tracks.begin(), l->tracks.end(), [&](const Track& t) { return t.uri == uri; });
}

static bool isFav(const std::string& uri) { return inList("glass:favoris", uri) || inList("spotify:collection", uri) || inList("soundcloud:likes", uri); }  // ou liké sur Spotify / SoundCloud
static void scLike(const Track& t, bool on);
// ---------- annuler (Ctrl+Z) : les 30 dernières suppressions, chacune sait se défaire ----------
struct Undo { std::string what; std::function<void()> back; };
static std::vector<Undo> g_undo;
static std::string g_undoMsg;  // message affiché en haut, enlevé au bout de quelques secondes
static double g_undoT = 0;
static void undoSay(const std::string& s) { g_status = g_undoMsg = s; g_undoT = now(); }
static void pushUndo(const std::string& what, std::function<void()> back) {  // g_mx tenu
    g_undo.push_back({what, std::move(back)});
    if (g_undo.size() > 30) g_undo.erase(g_undo.begin());
    undoSay(what + " (Ctrl+Z to undo)");
}
static void undoLast() {
    if (g_undo.empty()) { undoSay("Nothing to undo"); return; }
    Undo u = std::move(g_undo.back());
    g_undo.pop_back();
    u.back();
    undoSay("Undone: " + u.what);
}
static void listChanged(List& l) {  // titres ajoutés ou retirés : on retrouve le titre en cours, on enregistre
    if (g_plUri == l.uri) {
        auto it = std::find_if(l.tracks.begin(), l.tracks.end(), [](const Track& x) { return x.uri == g_cur.uri; });
        g_tr = it == l.tracks.end() ? -1 : (int)(it - l.tracks.begin());
        g_order.resize(l.tracks.size());
        for (int k = 0; k < (int)g_order.size(); k++) g_order[k] = k;
        g_pos = std::max(0, g_tr);
    }
    if (l.uri == "local") saveLocal(); else saveMine();
}
static void eraseList(int index) {  // retire une playlist de Glass (annulable)
    List l = g_lists[index];
    g_lists.erase(g_lists.begin() + index);
    if (l.own) saveMine(); else saveLinks();
    pushUndo("Deleted \"" + l.name + "\"", [l, index] {
        if (findList(l.uri)) return;
        g_lists.insert(g_lists.begin() + std::min(index, (int)g_lists.size()), l);
        if (l.own) saveMine(); else saveLinks();
        g_view = l.uri; g_lyricsOpen = false;
    });
}

static void toggleFav(const Track& t0) {
    const Track t = t0;  // copie : t0 peut être dans la liste qu'on modifie
    bool on = !isFav(t.uri);
    if (!on) pushUndo("Removed \"" + t.title + "\" from favorites", [t] { if (!isFav(t.uri)) toggleFav(t); });
    List *f = findList("glass:favoris"), *liked = findList("spotify:collection"), *sc = findList("soundcloud:likes");
    for (List* l : {f, liked, sc})
        if (l) l->tracks.erase(std::remove_if(l->tracks.begin(), l->tracks.end(), [&](const Track& x) { return x.uri == t.uri; }), l->tracks.end());
    if (on) f->tracks.insert(f->tracks.begin(), t);
    if (isSpotifyTrack(t) && g_webOk) {  // aussi dans tes titres likés Spotify
        spWrite(on ? "PUT" : "DELETE", "/v1/me/library?uris=" + urlEnc(t.uri), {{"uris", {t.uri}}},
                on ? "Added to your Liked Songs (Spotify)" : "Removed from your Liked Songs (Spotify)", "spotify:collection");
        if (on && liked && liked->loaded) liked->tracks.insert(liked->tracks.begin(), t);
    }
    if (t.uri.rfind("soundcloud:track:", 0) == 0 && g_scId) {  // aussi dans tes likes SoundCloud
        scLike(t, on);
        if (on && sc && sc->loaded) sc->tracks.insert(sc->tracks.begin(), t);
    }
    saveMine();
}

// ---------- historique d'écoute (page Stats) : chaque titre écouté au moins 30 s, dans history.jsonl ----------
struct Play { long long t; std::string uri, title, artist, image; int ms; };  // quand (secondes), quoi, combien de temps écouté
static std::vector<Play> g_history;
static double g_listenMs = 0;  // temps réellement écouté du titre en cours
static void logListen() {  // g_mx tenu : au changement de titre
    if (g_has && g_listenMs >= 30000) {
        Play p{nowId() / 1000, g_cur.uri, g_cur.title, g_cur.artist, g_cur.image, (int)g_listenMs};
        g_history.push_back(p);
        std::ofstream(g_dir / "history.jsonl", std::ios::app) << json{{"t", p.t}, {"uri", p.uri}, {"title", p.title}, {"artist", p.artist}, {"image", p.image}, {"ms", p.ms}}.dump() << "\n";
    }
    g_listenMs = 0;
}
static void loadHistory() {
    std::ifstream f(g_dir / "history.jsonl");
    for (std::string line; std::getline(f, line);)
        if (json j = json::parse(line, nullptr, false); j.is_object() && !jstr(j, "uri").empty())
            g_history.push_back({(long long)jnum(j, "t"), jstr(j, "uri"), jstr(j, "title"), jstr(j, "artist"), jstr(j, "image"), (int)jnum(j, "ms")});
}

static void addRecent(const Track& t) {
    List* r = findList("glass:recent");
    if (!r || g_plUri == r->uri) return;  // on ne réordonne pas la liste qu'on est en train d'écouter
    r->tracks.erase(std::remove_if(r->tracks.begin(), r->tracks.end(), [&](const Track& x) { return x.uri == t.uri; }), r->tracks.end());
    r->tracks.insert(r->tracks.begin(), t);
    if (r->tracks.size() > 100) r->tracks.resize(100);
    saveMine();
}
// Tes playlists Glass, ou tes playlists Spotify (titres Spotify seulement, via le lecteur officiel connecté).
static bool onSpotify(const List& l, const Track& t) { return l.editable && g_webOk && isSpotifyTrack(t); }  // ajout visible dans l'app Spotify
static bool canAdd(const List& l, const Track& t) {
    return (l.own && l.uri != "glass:recent") || onSpotify(l, t) || l.uri.rfind("spotify:playlist:", 0) == 0;  // sinon : dans Glass seulement
}
static void addToList(List& l, const Track& t) {
    bool has = std::any_of(l.tracks.begin(), l.tracks.end(), [&](const Track& x) { return x.uri == t.uri; });
    if (!l.own && !onSpotify(l, t)) {  // Spotify ne peut pas garder ce son : Glass le garde pour cette playlist
        if (has || isExtra(l.uri, t.uri)) { g_status = "Already in \"" + l.name + "\""; return; }  // aussi avant d'être remis dans la liste rechargée
        g_extras[l.uri].push_back(t);
        if (l.loaded) l.tracks.push_back(t);
        saveExtras();
        g_status = "Added to \"" + l.name + "\" (in Glass only)";
        return;
    }
    if (l.editable) {  // sur ton compte Spotify : visible aussi dans l'app Spotify
        if (has) { g_status = "Already in \"" + l.name + "\""; return; }
        spWrite("POST", "/v1/playlists/" + l.uri.substr(17) + "/items", {{"uris", {t.uri}}}, "Added to \"" + l.name + "\" (Spotify)", l.uri);
        if (l.loaded) l.tracks.push_back(t);
        g_status = "Adding to \"" + l.name + "\"...";
        return;
    }
    if (!has) l.tracks.push_back(t);
    if (l.image.empty()) l.image = t.image;
    g_status = "Added to \"" + l.name + "\"";
    saveMine();
}

// ---------- fichiers locaux ----------
static bool isAudio(const fs::path& p) {
    std::string e = ustr(p.extension());
    e = lower(e);
    for (auto x : {".mp3", ".m4a", ".aac", ".flac", ".wav", ".wma", ".ogg", ".opus"}) if (e == x) return true;
    return false;
}

static Track readLocal(const fs::path& path) {
    Track t; t.local = true; t.uri = ustr(path); t.image = "thumb:" + t.uri;
    t.title = ustr(path.stem());
    plat::readTags(path, t.title, t.artist, t.album, t.ms);
    for (auto* s : {&t.title, &t.artist, &t.album}) std::replace_if(s->begin(), s->end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
    return t;
}

static void addLocal(std::vector<fs::path> paths) {  // fichiers et/ou dossiers (récursif)
    std::thread([paths] {
        std::vector<Track> found;
        for (auto& p : paths) {
            try {
                if (fs::is_directory(p)) {
                    for (auto& e : fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied))
                        if (e.is_regular_file() && isAudio(e.path())) found.push_back(readLocal(e.path()));
                } else if (isAudio(p)) found.push_back(readLocal(p));
            } catch (...) {}
        }
        {
            std::lock_guard lk(g_mx);
            List* l = findList("local");
            int added = 0;
            for (auto& t : found)
                if (std::none_of(l->tracks.begin(), l->tracks.end(), [&](const Track& x) { return x.uri == t.uri; })) { l->tracks.push_back(t); added++; }
            g_status = added ? std::to_string(added) + " song(s) added" : "No audio files found";
            saveLocal();
        }
        wake();
    }).detach();
}

// ---------- Apple Music : la page publique d'une playlist ou d'un album contient ses titres (pas de compte) ----------
// shortcut: seulement les titres présents dans la page, à compléter si de longues playlists arrivent tronquées.
static const json& jget(const json& j, const char* k) { static const json none; return j.is_object() && j.contains(k) ? j[k] : none; }

static std::string appleArt(const json& item) {  // modèle ".../{w}x{h}bb.{f}" -> 300x300 jpg
    std::string u = jstr(jget(jget(item, "artwork"), "dictionary"), "url");
    static const std::pair<const char*, const char*> subs[] = {{"{w}", "300"}, {"{h}", "300"}, {"{c}", ""}, {"{f}", "jpg"}};
    for (auto [a, b] : subs)
        if (size_t p = u.find(a); p != std::string::npos) u.replace(p, strlen(a), b);
    return u;
}

// Remplit une liste ajoutée par lien (Apple Music, SoundCloud) avec ce qu'on a lu.
static void fillList(const std::string& url, const std::string& name, const std::string& image, std::vector<Track>& tracks, const char* error) {
    {
        std::lock_guard lk(g_mx);
        if (List* l = findList(url)) {
            l->loaded = true;
            if (tracks.empty()) { l->name = "Not found"; g_status = error; }
            else {
                for (auto& t : tracks) { if (t.image.empty()) t.image = image; if (t.album.empty()) t.album = name; }  // albums : pochette et nom de l'album
                if (!name.empty()) l->name = name;
                if (l->image.empty()) l->image = image;
                l->tracks = std::move(tracks);
            }
            applyOverride(*l);
        }
    }
    wake();
}

static void loadApple(const std::string& url) {
    std::thread([url] {
        std::string html = plat::httpGet(url), name, image;
        std::vector<Track> tracks;
        size_t a = html.find("id=\"serialized-server-data\"");
        if (a != std::string::npos) a = html.find('>', a);
        size_t b = a == std::string::npos ? a : html.find("</script>", a);
        json d = b == std::string::npos ? json() : json::parse(html.substr(a + 1, b - a - 1), nullptr, false);
        json page = d.is_object() && d["data"].is_array() && !d["data"].empty() ? d["data"][0]["data"] : json();
        for (auto& sec : jget(page, "sections")) {
            std::string kind = jstr(sec, "itemKind");
            if (kind == "containerDetailHeaderLockup") for (auto& it : jget(sec, "items")) { name = jstr(it, "title"); image = appleArt(it); }
            if (kind != "trackLockup") continue;
            for (auto& it : jget(sec, "items")) {
                Track t;
                std::string id = jstr(jget(jget(it, "contentDescriptor"), "identifiers"), "storeAdamID");
                t.uri = "apple:song:" + id; t.title = jstr(it, "title"); t.artist = jstr(it, "artistName");
                t.ms = (int)jnum(it, "duration"); t.image = appleArt(it);
                const json& links = jget(it, "tertiaryLinks");
                if (links.is_array() && !links.empty()) t.album = jstr(links[0], "title");
                if (!id.empty() && !t.title.empty()) tracks.push_back(t);
            }
        }
        fillList(url, name, image, tracks, "Apple Music: couldn't read this page");
    }).detach();
}

// ---------- SoundCloud : liens publics lus via l'API du site web (comme yt-dlp) ----------
static std::string scClientId() {  // clé publique du site SoundCloud, écrite dans un de ses scripts
    static std::mutex mx;
    static std::string id;
    std::lock_guard lk(mx);
    if (!id.empty()) return id;
    std::string html = plat::httpGet("https://soundcloud.com/");
    std::vector<std::string> scripts;
    const std::string tag = "src=\"https://a-v2.sndcdn.com/assets/";
    for (size_t p = html.find(tag); p != std::string::npos; p = html.find(tag, p + 1)) scripts.push_back(html.substr(p + 5, html.find('"', p + 5) - p - 5));
    for (auto s = scripts.rbegin(); s != scripts.rend() && id.empty(); ++s) {  // elle est dans les derniers
        std::string js = plat::httpGet(*s);
        if (size_t p = js.find("client_id:\""); p != std::string::npos && p + 43 <= js.size()) id = js.substr(p + 11, 32);
    }
    return id;
}

static std::string scArt(const json& j) {  // pochette (sinon photo du compte) en 300 px
    std::string u = jstr(j, "artwork_url");
    if (u.empty()) u = jstr(jget(j, "user"), "avatar_url");
    if (u.empty()) u = jstr(j, "avatar_url");
    if (size_t p = u.find("-large."); p != std::string::npos) u.replace(p, 6, "-t300x300");
    return u;
}

static Track scTrack(const json& t, const std::string& album) {
    std::string title = jstr(t, "title"), artist = jstr(jget(t, "publisher_metadata"), "artist");
    if (size_t d = title.find(" - "); artist.empty() && d != std::string::npos) { artist = title.substr(0, d); title = title.substr(d + 3); }  // « Artiste - Titre »
    if (artist.empty()) artist = jstr(jget(t, "user"), "username");
    return Track{"soundcloud:track:" + std::to_string((long long)jnum(t, "id")), title, artist, album, scArt(t), (int)jnum(t, "duration")};
}

static std::string scAuth() { return g_scToken.empty() ? "" : "Authorization: OAuth " + g_scToken + "\r\n"; }  // g_mx tenu

static void loadSoundcloud(const std::string& url) {  // g_mx tenu
    std::thread([url, auth = scAuth()] {
        std::string cid = scClientId(), page = url, name, image;
        std::vector<Track> tracks;
        auto api = [&](std::string path) {
            if (path.rfind("https://", 0) != 0) path = "https://api-v2.soundcloud.com/" + path;
            return json::parse(plat::httpGet(path + (path.find('?') == std::string::npos ? "?" : "&") + "client_id=" + cid, auth), nullptr, false);
        };
        if (page.rfind("https://on.soundcloud.com/", 0) == 0) {  // lien court de l'appli : la page d'arrivée donne le vrai lien
            std::string html = plat::httpGet(page);
            if (size_t p = html.find("rel=\"canonical\" href=\""); p != std::string::npos) { p += 22; page = html.substr(p, html.find('"', p) - p); }
        }
        bool likes = page.size() > 6 && page.compare(page.size() - 6, 6, "/likes") == 0;
        json r = cid.empty() ? json() : api("resolve?url=" + urlEnc(likes ? page.substr(0, page.size() - 6) : page));
        std::string kind = jstr(r, "kind"), id = std::to_string((long long)jnum(r, "id"));
        image = scArt(r);
        if (kind == "track") { name = jstr(r, "title"); tracks.push_back(scTrack(r, "")); }
        else if (kind == "playlist") {  // seuls les premiers titres sont complets : le reste par paquets de 50
            name = jstr(r, "title");
            std::vector<long long> ids, missing;
            std::map<long long, json> full;
            for (auto& t : jget(r, "tracks")) {
                long long tid = (long long)jnum(t, "id");
                ids.push_back(tid);
                if (t.contains("title")) full[tid] = t; else missing.push_back(tid);
            }
            for (size_t i = 0; i < missing.size(); i += 50) {
                std::string q;
                for (size_t k = i; k < std::min(missing.size(), i + 50); k++) q += (q.empty() ? "" : ",") + std::to_string(missing[k]);
                for (auto& t : api("tracks?ids=" + q)) if (t.is_object()) full[(long long)jnum(t, "id")] = t;
            }
            for (long long tid : ids) if (full.count(tid)) tracks.push_back(scTrack(full[tid], name));
        } else if (kind == "user") {  // profil : ses titres, ou ses likes ; pages de 200, 1000 titres max
            name = jstr(r, "username") + (likes ? " - Likes" : "");
            for (std::string path = "users/" + id + (likes ? "/likes" : "/tracks") + "?limit=200"; !path.empty() && tracks.size() < 1000;) {
                json c = api(path);
                for (auto& it : jget(c, "collection")) if (const json& t = likes ? jget(it, "track") : it; t.is_object()) tracks.push_back(scTrack(t, name));
                path = jstr(c, "next_href");
            }
        }
        if (image.empty() && !tracks.empty()) image = tracks[0].image;
        fillList(url, name, image, tracks, "SoundCloud: couldn't read this link (private?)");
    }).detach();
}

// ---------- ton compte SoundCloud ----------
// Comme Apple Music : la vraie page soundcloud.com s'ouvre dans une fenêtre de Glass, tu t'y connectes,
// ce script lit la session du site (cookie oauth_token) et la donne à Glass ; la fenêtre se ferme ensuite.
static const char* kScJs = R"JS((() => {
  if (window.top !== window || window.__glass) return;
  window.__glass = true;
  const post = m => window.chrome && chrome.webview ? chrome.webview.postMessage(m) : webkit.messageHandlers.glass.postMessage(JSON.stringify(m));
  // la page remplace sa session expirée quelques secondes après son chargement : on attend qu'elle ne bouge plus
  const start = Date.now();
  let last = '', since = 0;
  const look = () => {
    const m = document.cookie.match(/(?:^|;\s*)oauth_token=([^;]+)/), v = m ? decodeURIComponent(m[1]) : '';
    if (v !== last) { last = v; since = Date.now(); }
    if (v && Date.now() - start > 6000 && Date.now() - since > 3000) post({t: 'token', v}); else setTimeout(look, 1000);
  };
  look();
})();)JS";
static fs::path scTokenFile() { return g_dir / "soundcloud-session.txt"; }
static void requestTracks(List& l);

static void loadScLikes() {  // g_mx tenu : tes titres likés, même privés (2000 max)
    std::thread([auth = scAuth(), id = g_scId] {
        std::string cid = scClientId();
        std::vector<Track> tracks;
        for (std::string path = "https://api-v2.soundcloud.com/users/" + std::to_string(id) + "/track_likes?limit=200&linked_partitioning=1"; !path.empty() && tracks.size() < 2000;) {
            json c = json::parse(plat::httpGet(path + "&client_id=" + cid, auth), nullptr, false);
            for (auto& it : jget(c, "collection")) if (const json& t = jget(it, "track"); t.is_object()) tracks.push_back(scTrack(t, ""));
            path = jstr(c, "next_href");
        }
        fillList("soundcloud:likes", "", "", tracks, "SoundCloud: couldn't load your likes (connect again in Settings)");
    }).detach();
}

static void scConnect(bool announce) {  // g_mx tenu : vérifie la session, puis tes likes et tes playlists dans la bibliothèque
    std::thread([auth = scAuth(), announce] {
        std::string cid = scClientId(), body = plat::httpGet("https://api-v2.soundcloud.com/me?client_id=" + cid, auth);
        json me = json::parse(body, nullptr, false);
        long long id = (long long)jnum(me, "id");
        std::vector<json> pl;  // tes playlists : créées, likées, puis ta bibliothèque (privées comprises) ; toutes les pages, 500 max
        std::string api = "https://api-v2.soundcloud.com/", user = api + "users/" + std::to_string(id) + "/";
        for (const std::string& first : {user + "playlists?limit=200", user + "playlist_likes?limit=200", api + "me/library/all?limit=50"})
            for (std::string path = id ? first + "&linked_partitioning=1" : ""; !path.empty() && pl.size() < 500;) {
                json c = json::parse(plat::httpGet(path + "&client_id=" + cid, auth), nullptr, false);
                for (auto& it : jget(c, "collection")) if (const json& p = it.contains("playlist") ? jget(it, "playlist") : it; p.is_object()) pl.push_back(p);
                path = jstr(c, "next_href");
            }
        std::lock_guard lk(g_mx);
        if (!id) {
            if (me.is_object() && ++g_scFails >= 3) {  // session refusée plusieurs fois de suite : vraiment déconnecté du site
                g_scToken.clear(); g_scFails = 0;
                std::error_code ec;
                fs::remove(scTokenFile(), ec);
                g_status = "SoundCloud: session expired, connect again in Settings";
            } else if (me.is_object()) g_scNextRefresh = now() + 60;  // refusée : la page la renouvelle, on réessaie dans une minute
            else if (announce) g_status = "SoundCloud: no answer, check your internet";  // pas de réseau : on garde la session
            wake();
            return;
        }
        g_scId = id; g_scUser = jstr(me, "username"); g_scFails = 0;
        if (!findList("soundcloud:likes")) { List l{"soundcloud:likes", "SoundCloud Likes", scArt(me)}; g_lists.push_back(l); }
        g_scLists.insert("soundcloud:likes");
        for (auto& p : pl) {
            std::string uri = jstr(p, "permalink_url");
            if (uri.rfind("https://soundcloud.com/", 0) != 0) continue;
            if (!findList(uri)) { List l{uri, jstr(p, "title"), scArt(p)}; g_lists.push_back(l); }
            g_scLists.insert(uri);
        }
        for (auto& l : g_lists)  // listes vides (chargées avec une session expirée) : rechargées avec la nouvelle
            if (g_scLists.count(l.uri) && l.tracks.empty()) { l.requested = l.loaded = false; if (l.name == "Not found") l.name = "SoundCloud"; }
        if (List* l = findList("soundcloud:likes")) requestTracks(*l);
        if (announce) g_status = "SoundCloud: connected as " + g_scUser;
        wake();
    }).detach();
}

static void scDisconnect() {  // g_mx tenu
    g_scToken.clear(); g_scUser.clear(); g_scId = 0;
    g_scRefresh = false; g_scNextRefresh = 0; g_scFails = 0;
    std::error_code ec;
    fs::remove(scTokenFile(), ec);
    g_lists.erase(std::remove_if(g_lists.begin(), g_lists.end(), [](const List& l) { return g_scLists.count(l.uri) && !l.custom; }), g_lists.end());
    g_scLists.clear();
    if (!findList(g_view) && g_view != "settings") g_view = "home";
    g_status = "SoundCloud: disconnected";
}

static void scLike(const Track& t, bool on) {  // g_mx tenu : le cœur de Glass like aussi sur SoundCloud
    std::thread([auth = scAuth(), id = g_scId, tid = t.uri.substr(17), on] {
        int code = plat::httpSend(on ? "PUT" : "DELETE", "https://api-v2.soundcloud.com/users/" + std::to_string(id) + "/track_likes/" + tid + "?client_id=" + scClientId(), auth);
        std::lock_guard lk(g_mx);
        g_status = code >= 200 && code < 300 ? (on ? "Liked on SoundCloud" : "Removed from your SoundCloud likes")
                 : code == 401 ? "SoundCloud: session renewed, try the heart again"
                               : "SoundCloud: couldn't change the like (" + std::to_string(code) + ")";
        if (code == 401) g_scRefresh = true;
        wake();
    }).detach();
}

static void onSoundcloud(const json& j) {  // messages de la fenêtre de connexion (g_mx tenu)
    std::string t = jstr(j, "t");
    if (t == "token" && !jstr(j, "v").empty()) {
        bool changed = g_scToken != jstr(j, "v");
        g_scToken = jstr(j, "v");
        if (changed) std::ofstream(scTokenFile(), std::ios::binary) << g_scToken;
        g_scStop = true;  // fermée à la prochaine image, pas depuis son propre message
        g_scNextRefresh = now() + 45 * 60;
        if (changed || !g_scId) scConnect(g_scLogin);  // message « connecté » seulement après une vraie connexion
    } else if (t == "hidden") g_scStop = true;
}

// ---------- catalogue : artistes, leurs titres et albums ----------
// Spotify (Web API, si le lecteur officiel est connecté), sinon le catalogue public d'Apple / iTunes (sans compte ;
// mêmes titres qu'Apple Music, donc lus par le lecteur Apple si connecté, sinon via YouTube).
struct Card { std::string uri, name, image; };          // artiste ou album à afficher
static std::vector<Card> g_artists;                       // artistes trouvés par la recherche
static std::map<std::string, std::vector<Card>> g_albums; // albums d'un artiste (clé : uri de l'artiste)

static std::string itArt(const json& j) {  // pochette iTunes en 300 px
    std::string u = jstr(j, "artworkUrl100");
    if (size_t p = u.find("100x100"); p != std::string::npos) u.replace(p, 7, "300x300");
    return u;
}
static Track itTrack(const json& r) {
    Track t{"apple:song:" + std::to_string((long long)jnum(r, "trackId")), jstr(r, "trackName"), jstr(r, "artistName"), jstr(r, "collectionName"), itArt(r), (int)jnum(r, "trackTimeMillis")};
    return t;
}
static json itunes(const std::string& q) {  // catalogue français (comme les comptes Apple Music d'ici)
    json r = json::parse(plat::httpGet("https://itunes.apple.com/" + q + "&country=FR"), nullptr, false);
    return r.is_object() && r["results"].is_array() ? r["results"] : json::array();
}
static std::string spImage(const json& imgs) {  // la plus petite image d'au moins 160 px
    std::string best;
    int bw = 1 << 30;
    if (imgs.is_array()) for (auto& i : imgs) { int w = (int)jnum(i, "width"); if (w >= 160 && w < bw) { bw = w; best = jstr(i, "url"); } }
    return best.empty() && imgs.is_array() && !imgs.empty() ? jstr(imgs[0], "url") : best;
}
static Track spTrack(json t) {  // copie : champs absents = null
    std::string artists;
    if (t["artists"].is_array()) for (auto& a : t["artists"]) artists += (artists.empty() ? "" : ", ") + jstr(a, "name");
    return Track{jstr(t, "uri"), jstr(t, "name"), artists, jstr(t["album"], "name"), spImage(t["album"]["images"]), (int)jnum(t, "duration_ms")};
}

// Titres Deezer (radios, mix) retrouvés sur Spotify : joués par le lecteur officiel au lieu de YouTube. g_mx tenu.
static void amPost(const json& j);
static void spMatch(const std::string& listUri) {
    if (g_set.source == 2) return;  // « YouTube uniquement »
    bool apple = !g_webOk && g_amAuth && !g_amPreview;  // Spotify d'abord, sinon ton Apple Music
    if (!g_webOk && !apple) return;
    if (List* l = findList(listUri))
        for (auto& t : l->tracks) {
            if (t.uri.rfind("deezer:", 0) != 0) continue;
            std::string key = t.uri + "\n" + listUri;
            if (apple) amPost({{"cmd", "match"}, {"key", key}, {"term", t.title + " " + t.artist}});
            else send({{"cmd", "get"}, {"slow", true}, {"id", "match:" + key},
                       {"path", "/v1/search?type=track&limit=1&q=" + urlEnc("track:" + t.title + " artist:" + t.artist)}});
        }
}
// Réponse de Spotify ou d'Apple Music pour un titre Deezer (key = "<uri deezer>\n<liste>") : remplacé si c'est le même artiste.
static void applyMatch(const std::string& key, const Track& found) {
    size_t sep = key.find('\n');
    List* l = sep == std::string::npos ? nullptr : findList(key.substr(sep + 1));
    if (!l || found.uri.empty()) return;
    for (auto& t : l->tracks)
        if (t.uri == key.substr(0, sep)) {
            std::string want = lower(firstArtist(t.artist)), got = lower(found.artist);  // sinon c'est une reprise ou autre chose
            if (!want.empty() && got.find(want) != std::string::npos) t = found;
        }
}

static bool byArtist(const json& item, const std::string& artistId) {  // titre ou album dont l'artiste fait partie
    const json& a = jget(item, "artists");
    return a.is_array() && std::any_of(a.begin(), a.end(), [&](const json& x) { return jstr(x, "id") == artistId; });
}

static void openCard(const Card& c) {  // g_mx tenu : page d'artiste ou album
    if (!findList(c.uri)) { List l{c.uri, c.name, c.image}; l.hidden = true; g_lists.push_back(l); }
    g_view = c.uri; g_lyricsOpen = false;
}


static void loadYoutube(const std::string& url, const std::string& list = "", const std::string& query = "");
static std::vector<Track> deezerRadio(const std::string& artist);
static std::vector<Track> customRadio(const std::string& song, const std::string& artist, const std::string& style);
// SoundCloud et YouTube Music : résultats dans les onglets de la recherche (listes cachées "search:sc", "search:yt")
static void searchMore(const std::string& q) {  // g_mx tenu
    for (const char* u : {"search:sc", "search:yt"}) {
        if (!findList(u)) { List l{u, ""}; l.hidden = true; g_lists.push_back(l); }
        if (List* l = findList(u)) { l->tracks.clear(); l->loaded = false; l->requested = true; }
    }
    std::thread([q, auth = scAuth()] {
        json r = json::parse(plat::httpGet("https://api-v2.soundcloud.com/search/tracks?q=" + urlEnc(q) + "&limit=30&client_id=" + scClientId(), auth), nullptr, false);
        std::vector<Track> tracks;
        for (auto& t : jget(r, "collection")) if (t.is_object()) tracks.push_back(scTrack(t, ""));
        std::lock_guard lk(g_mx);
        if (q == g_searchSent) if (List* l = findList("search:sc")) { l->tracks = std::move(tracks); l->loaded = true; }
        wake();
    }).detach();
    loadYoutube("ytsearch25:" + q, "search:yt", q);  // YouTube classique : chaîne et durée connues (YouTube Music ne donne que le titre)
}

static void searchCatalog(const std::string& q) {  // g_mx tenu
    searchMore(q);
    g_artists.clear();
    if (g_webOk) {
        send({{"cmd", "search"}, {"q", q}});
        send({{"cmd", "get"}, {"id", "artists:" + q}, {"path", "/v1/search?type=artist&limit=8&q=" + urlEnc(q)}});
        return;
    }
    std::thread([q] {
        std::vector<Card> artists;
        for (auto& a : itunes("search?entity=musicArtist&limit=8&term=" + urlEnc(q))) {
            std::string id = std::to_string((long long)jnum(a, "artistId"));
            json alb = itunes("lookup?entity=album&limit=1&id=" + id);  // photo : la pochette de son dernier album
            artists.push_back({"artist:it:" + id, jstr(a, "artistName"), alb.size() > 1 ? itArt(alb[1]) : ""});
        }
        std::vector<Track> songs;
        for (auto& r : itunes("search?entity=song&limit=30&term=" + urlEnc(q))) songs.push_back(itTrack(r));
        std::lock_guard lk(g_mx);
        if (q != g_searchSent) return;
        g_artists = std::move(artists);
        for (auto& t : songs)
            if (std::none_of(g_search.tracks.begin(), g_search.tracks.end(), [&](const Track& y) { return y.uri == t.uri; })) g_search.tracks.push_back(t);
        wake();
    }).detach();
}

static void loadCatalogList(List& l) {  // g_mx tenu : titres d'une page d'artiste ou d'un album iTunes
    if (l.uri.rfind("artist:sp:", 0) == 0) {
        // les apps Spotify « développeur » n'ont plus droit aux titres populaires d'un artiste : on passe par la recherche
        // (10 résultats max par page), en gardant ce qui est vraiment de lui
        std::string q = urlEnc("artist:\"" + l.name + "\"");
        g_albums[l.uri].clear();
        for (int off = 0; off < 50; off += 10)
            send({{"cmd", "get"}, {"id", "top:" + l.uri}, {"path", "/v1/search?type=track&limit=10&offset=" + std::to_string(off) + "&q=" + q}});
        for (int off = 0; off < 30; off += 10)
            send({{"cmd", "get"}, {"id", "albums:" + l.uri}, {"path", "/v1/search?type=album&limit=10&offset=" + std::to_string(off) + "&q=" + q}});
        return;
    }
    std::thread([uri = l.uri] {
        bool artist = uri.rfind("artist:it:", 0) == 0;
        std::string id = uri.substr(artist ? 10 : 13);
        std::vector<Track> tracks;
        std::vector<Card> albums;
        for (auto& r : itunes("lookup?entity=song&limit=100&id=" + id)) if (jstr(r, "wrapperType") == "track") tracks.push_back(itTrack(r));
        if (artist)
            for (auto& r : itunes("lookup?entity=album&limit=50&id=" + id))
                if (jstr(r, "wrapperType") == "collection") albums.push_back({"itunes:album:" + std::to_string((long long)jnum(r, "collectionId")), jstr(r, "collectionName"), itArt(r)});
        std::lock_guard lk(g_mx);
        if (List* l = findList(uri)) {
            l->tracks = std::move(tracks); l->loaded = true;
            if (l->image.empty() && !l->tracks.empty()) l->image = l->tracks[0].image;
        }
        if (artist) g_albums[uri] = std::move(albums);
        wake();
    }).detach();
}

// ---------- moteur Spotify (glass-engine : bibliothèque, paroles, Web API) ----------
static void send(const json& j) { plat::engineSend(j.dump() + "\n"); }

static bool deezerTrack(const json& x, Track& t);
static void requestTracks(List& l) {
    if (l.requested || l.own || l.uri == "local" || l.uri == "search") return;
    if (l.uri.rfind("artist:", 0) == 0 || l.uri.rfind("itunes:album:", 0) == 0) { l.requested = true; loadCatalogList(l); return; }
    if (l.uri.rfind("deezer:album:", 0) == 0) {  // nouvelle sortie
        l.requested = true;
        std::thread([uri = l.uri] {
            json r = json::parse(plat::httpGet("https://api.deezer.com/album/" + uri.substr(13) + "/tracks?limit=200"), nullptr, false);
            std::vector<Track> tracks;
            for (auto& x : jget(r, "data")) if (Track t; deezerTrack(x, t)) tracks.push_back(t);
            std::string name, image;
            { std::lock_guard lk(g_mx); if (List* a = findList(uri)) { name = a->name; image = a->image; } }
            fillList(uri, name, image, tracks, "Couldn't load this release");
            std::lock_guard lk(g_mx);
            spMatch(uri);  // versions Spotify ou Apple Music si tu y es connecté
        }).detach();
        return;
    }
    if (l.uri.rfind("am:", 0) == 0) { if (g_amAuth) { l.requested = true; amPost({{"cmd", "list"}, {"id", l.uri.substr(3)}}); } return; }
    if (isApple(l.uri)) { l.requested = true; loadApple(l.uri); return; }
    if (l.uri.rfind("foryou:", 0) == 0) {  // pour toi (du jour) : la radio de tes 3 artistes du mois, sans ce que tu as déjà écouté
        l.requested = true;
        auto key = [](const std::string& title, const std::string& artist) {
            std::string k = title + "|" + firstArtist(artist);
            for (char& c : k) c = (char)tolower((unsigned char)c);
            return k;
        };
        std::map<std::string, double> ms;
        std::map<std::string, int> heard;
        long long since = nowId() / 1000 - 30 * 86400;
        for (auto& p : g_history) { heard[key(p.title, p.artist)] = 1; if (p.t >= since) ms[firstArtist(p.artist)] += p.ms; }
        std::vector<std::pair<double, std::string>> top;
        for (auto& [a, v] : ms) top.push_back({v, a});
        std::sort(top.rbegin(), top.rend());
        std::vector<std::string> arts;
        for (size_t i = 0; i < std::min<size_t>(3, top.size()); i++) arts.push_back(top[i].second);
        std::thread([uri = l.uri, arts, heard, key] {
            std::vector<Track> out;
            std::map<std::string, int> seen;
            for (auto& a : arts) for (auto& t : deezerRadio(a)) {
                std::string k = key(t.title, t.artist);
                if (heard.count(k) || seen[k]++) continue;
                out.push_back(t);
            }
            std::mt19937 rng((unsigned)std::hash<std::string>{}(uri));  // même ordre toute la journée
            std::shuffle(out.begin(), out.end(), rng);
            if (out.size() > 50) out.resize(50);
            fillList(uri, "For you", out.empty() ? "" : out[0].image, out, "For you: listen to a few songs first, then come back");
            std::lock_guard lk(g_mx);
            spMatch(uri);
        }).detach();
        return;
    }
    if (l.uri.rfind("mix:", 0) == 0) {  // mix d'un artiste : sa radio Deezer
        l.requested = true;
        std::thread([uri = l.uri] { std::vector<Track> t = deezerRadio(uri.substr(4)); fillList(uri, "", "", t, "Mix: nothing found for this artist"); std::lock_guard lk(g_mx); spMatch(uri); }).detach();
        return;
    }
    if (l.uri.rfind("radio:", 0) == 0) {  // radio perso : un nouveau tirage à chaque lancement de Glass
        l.requested = true;
        std::thread([uri = l.uri] {
            auto p = radioParts(uri);
            std::vector<Track> t = customRadio(p[0], p[1], p[2]);
            fillList(uri, radioName(uri), t.empty() ? "" : t[0].image, t, "Radio: nothing found for this song, artist or style");
            std::lock_guard lk(g_mx);
            spMatch(uri);  // retrouvés sur Spotify si tu y es connecté
        }).detach();
        return;
    }
    if (l.uri == "soundcloud:likes") { if (g_scId) { l.requested = true; loadScLikes(); } return; }  // une fois la session vérifiée
    if (isSoundcloud(l.uri)) { l.requested = true; loadSoundcloud(l.uri); return; }
    if (isYoutube(l.uri)) { l.requested = true; loadYoutube(l.uri); return; }
    if (!g_spReady) return;
    l.requested = true;
    send({{"cmd", "tracks"}, {"uri", l.uri}});
}

static void ytPlay(const Track& t);
static void moreLyrics(const Track& t, bool haveText);
// « Paroles fausses » : sources refusées pour un titre (pendant la session) : spotify, lrclib, netease, ovh, ai
static std::map<std::string, std::set<std::string>> g_badLyr;
static std::string lyrFamily(const std::string& src) {
    if (src.rfind("LRCLIB", 0) == 0) return "lrclib";
    if (src.rfind("NetEase", 0) == 0) return "netease";
    if (src.rfind("lyrics.ovh", 0) == 0) return "ovh";
    if (src.find("AI") != std::string::npos) return "ai";  // écrites ou calées par l'IA (ce PC ou la base Glass)
    return "spotify";
}
static void wvPost(const json& j);

static void onEngine(const std::string& line) try {
    json j = json::parse(line, nullptr, false);
    std::lock_guard lk(g_mx);
    if (j.is_discarded() || !j.is_object()) {
        if (line.find("panicked") != std::string::npos) g_status = "Engine error: " + line.substr(0, 160);
        return;
    }
    std::string ev = jstr(j, "ev");
    if (ev == "status" || ev == "error") { g_status = jstr(j, "msg"); g_spAsk = j.value("login", false); }
    else if (ev == "ready") {
        g_spReady = true; g_user = jstr(j, "user"); g_status.clear();
        for (auto& l : g_lists) if (l.custom) requestTracks(l);  // pour afficher leurs noms
    } else if (ev == "library") {
        std::vector<List> next;
        for (auto& it : j["items"]) {
            List l{jstr(it, "uri"), jstr(it, "name"), jstr(it, "image")};
            l.editable = it.value("edit", false);
            if (List* old = findList(l.uri)) { l.tracks = std::move(old->tracks); l.loaded = old->loaded; l.requested = old->requested; }
            applyOverride(l);
            next.push_back(std::move(l));
        }
        for (auto& l : g_lists)
            if ((l.custom || l.own || l.hidden || l.uri == "local" || isApple(l.uri) || g_scLists.count(l.uri)) && std::none_of(next.begin(), next.end(), [&](const List& x) { return x.uri == l.uri; })) next.push_back(std::move(l));
        g_lists = std::move(next);
    } else if (ev == "tracks") {
        if (List* l = findList(jstr(j, "uri"))) {
            l->loaded = true; l->tracks.clear();
            if (auto n = jstr(j, "name"); !n.empty()) l->name = n;
            for (auto& t : j["items"]) if (Track x = trackFrom(t); !x.uri.empty()) l->tracks.push_back(x);
            if (l->image.empty() && !l->tracks.empty()) l->image = l->tracks[0].image;
            if (j.contains("error")) { g_status = "Couldn't load: " + jstr(j, "error"); if (l->custom) l->name = "Not found"; }
            applyOverride(*l);
        }
    } else if (ev == "lyrics" && jstr(j, "key") == g_lyrKey) {
        g_lyr.clear();
        for (auto& l : j["lines"]) g_lyr.push_back({(int)jnum(l, "t"), jstr(l, "w")});
        g_lyrSynced = j.value("synced", false);
        g_lyrSrc = jstr(j, "src");
        if (g_badLyr[g_lyrKey].count(lyrFamily(g_lyrSrc))) { g_lyr.clear(); g_lyrSynced = false; }  // source refusée (« Wrong lyrics »)
        g_lyrState = g_lyr.empty() ? 3 : 2;
        g_lyrAlign = !g_lyr.empty() && g_lyrSrc.rfind("LRCLIB", 0) == 0;  // les paroles de Spotify sont déjà calées
        if (!g_lyrSynced && g_has && g_cur.uri == g_lyrKey) {  // rien de synchronisé : d'autres sites (NetEase, lyrics.ovh)
            if (g_lyr.empty()) g_lyrState = 1;  // « chargement » plutôt que « pas de paroles » pendant la recherche
            moreLyrics(g_cur, !g_lyr.empty());
        }
    } else if (ev == "get") {
        std::string id = jstr(j, "id");
        json d = j.contains("data") ? j["data"] : json();  // copie : les champs absents deviennent null au lieu de planter
        if (id == "me:product") {
            std::string prod = d.is_object() ? jstr(d, "product") : "";
            bool was = g_spFree;
            g_spPremium = prod == "premium";
            g_spFree = !prod.empty() && !g_spPremium;
            if (g_spFree && !was) {
                g_status = kSpFree;
                if (g_wvStarted) stopWebView();  // le lecteur officiel ne marche qu'avec Premium : on libère sa mémoire
            }
        } else if (id == "artists:" + g_searchSent && d.is_object()) {
            g_artists.clear();
            for (auto& a : d["artists"]["items"]) g_artists.push_back({"artist:sp:" + jstr(a, "id"), jstr(a, "name"), spImage(a["images"])});
        } else if (id.rfind("top:", 0) == 0) {  // une page de la recherche « artist:nom »
            if (List* l = findList(id.substr(4))) {
                l->loaded = true;
                for (auto& t : d["tracks"]["items"])
                    if (byArtist(t, l->uri.substr(10)) && std::none_of(l->tracks.begin(), l->tracks.end(), [&](const Track& y) { return y.uri == jstr(t, "uri"); }))
                        l->tracks.push_back(spTrack(t));
            }
        } else if (id.rfind("copy:", 0) == 0 && g_copy.busy) {  // un titre de la liste à copier, cherché sur Spotify
            size_t nl = id.find('\n'), i = std::stoul(id.substr(5, nl - 5));
            std::string want = lower(id.substr(nl + 1));
            const json& items = d["tracks"]["items"];
            if (items.is_array() && !items.empty() && i < g_copy.uris.size()) {
                std::string got;
                for (auto& a : items[0]["artists"]) got += lower(jstr(a, "name")) + ", ";
                if (want.empty() || got.find(want) != std::string::npos) g_copy.uris[i] = jstr(items[0], "uri");
            }
            if (--g_copy.pending <= 0) copyCreate();
        } else if (id.rfind("match:", 0) == 0) {  // un titre Deezer trouvé sur Spotify (spMatch)
            const json& items = d["tracks"]["items"];
            if (items.is_array() && !items.empty()) applyMatch(id.substr(6), spTrack(items[0]));
        } else if (id.rfind("albums:", 0) == 0) {
            auto& v = g_albums[id.substr(7)];
            for (auto& a : d["albums"]["items"])
                if (byArtist(a, id.substr(17)) && std::none_of(v.begin(), v.end(), [&](const Card& c) { return c.uri == jstr(a, "uri"); }))
                    v.push_back({jstr(a, "uri"), jstr(a, "name"), spImage(a["images"])});
        }
    } else if (ev == "search" && jstr(j, "q") == g_searchSent) {
        // résultats du catalogue ajoutés après ceux de ta bibliothèque
        for (auto& t : j["items"]) if (Track x = trackFrom(t); !x.uri.empty() &&
            std::none_of(g_search.tracks.begin(), g_search.tracks.end(), [&](const Track& y) { return y.uri == x.uri; })) g_search.tracks.push_back(x);
    } else if (ev == "web") {
        g_webOk = j.value("ok", false);
        g_spKnown = j.value("known", g_spKnown); g_spEdit = j.value("edit", g_spEdit);
        if (g_webOk) send({{"cmd", "get"}, {"id", "me:product"}, {"path", "/v1/me"}});  // Premium ou Free ?
        for (auto& l : g_lists)  // radios et mix chargés avant la connexion : on les retrouve sur Spotify maintenant
            if (l.loaded && (l.uri.rfind("radio:", 0) == 0 || l.uri.rfind("mix:", 0) == 0)) spMatch(l.uri);
        if (j.contains("msg")) g_status = jstr(j, "msg");
        else if (g_webOk && g_status.rfind("Approve", 0) == 0) g_status = "Official Spotify connected";
    } else if (ev == "token") {
        wvPost({{"token", jstr(j, "token")}});
    } else if (ev == "api" && j["id"].is_object() && j["id"].contains("copy")) {  // copie vers Spotify : playlist créée, puis titres ajoutés
        int st = (int)jnum(j, "status");
        std::string step = jstr(j["id"], "copy");
        if (st < 200 || st >= 300) {
            g_copy.busy = false;
            std::string why = jstr(j, "msg").empty() ? "error " + std::to_string(st) : jstr(j, "msg");
            if (st == 401 || st == 403) g_spEdit = false;  // fait apparaître « Allow changes »
            g_status = st == 401 || st == 403 ? "Spotify refused the copy (" + why + "): Settings > Accounts > \"Allow changes\"" : "Copy to Spotify: " + why;
        } else if (step == "create") {
            std::string pid = j.contains("data") ? jstr(j["data"], "id") : "";
            if (pid.empty()) { g_copy.busy = false; g_status = "Copy to Spotify: no playlist id returned"; return; }
            for (size_t k = 0; k < g_copy.uris.size(); k += 100) {  // 100 titres maximum par appel
                json batch(std::vector<std::string>(g_copy.uris.begin() + k, g_copy.uris.begin() + std::min(k + 100, g_copy.uris.size())));
                send({{"cmd", "api"}, {"id", {{"copy", k + 100 >= g_copy.uris.size() ? "last" : "add"}}}, {"method", "POST"},
                      {"path", "/v1/playlists/" + pid + "/tracks"}, {"body", {{"uris", batch}}}});
            }
        } else if (step == "last") {
            g_copy.busy = false;
            g_status = "Copied to Spotify: \"" + g_copy.name + "\", " + std::to_string(g_copy.uris.size()) + " songs";
            send({{"cmd", "library"}});  // la nouvelle playlist apparaît dans la barre de gauche
        }
    } else if (ev == "api" && j["id"].is_object()) {  // modification de ton compte Spotify (spWrite)
        const json& id = j["id"];
        int st = (int)jnum(j, "status");
        if (st >= 200 && st < 300) { g_status = jstr(id, "done"); return; }
        if (List* l = findList(jstr(id, "list"))) { l->requested = false; requestTracks(*l); }  // on reprend la vraie liste
        std::string why = jstr(j, "msg").empty() ? "error " + std::to_string(st) : jstr(j, "msg");
        if (st == 401 || st == 403) g_spEdit = false;  // fait apparaître « Allow changes »
        g_status = st == 401 || st == 403 ? "Spotify refused (" + why + "): Settings > Accounts > \"Allow changes\"" : "Spotify: " + why;
    } else if (ev == "api") {
        int st = (int)jnum(j, "status");
        if (st < 200 || st >= 300) {
            g_status = st == 429 ? "Spotify asked Glass to slow down: YouTube plays this one" : "Spotify: " + (jstr(j, "msg").empty() ? "error " + std::to_string(st) : jstr(j, "msg"));
            if (jstr(j, "id") == "play:" + std::to_string(g_gen.load()) && g_sp) {  // le lecteur officiel refuse ce titre (pas une réponse en retard d'un ancien)
                wvPost({{"cmd", "stop"}});  // il ne doit pas démarrer plus tard par-dessus YouTube (limite de requêtes)
                g_sp = false; g_loading = false;
                if (g_set.source == 0 && g_has) ytPlay(g_cur);
                else g_failed = true;
            }
        }
    }
} catch (...) {}  // une ligne inattendue ne doit pas tuer le lecteur

static int g_engGen = 0;  // l'arrêt d'un ancien moteur ne doit pas marquer le nouveau comme arrêté

static void startEngine() {
#ifdef _WIN32
    fs::path exe = g_bin / "glass-engine.exe";
#else
    fs::path exe = g_bin / "glass-engine";
#endif
    if (!fs::exists(exe)) { g_status = ustr(exe.filename()) + " is missing: unzip the whole Glass folder again (or check your antivirus)"; return; }
    int gen = ++g_engGen;
    g_engineOk = plat::engineStart(exe, onEngine, [gen] { std::lock_guard lk(g_mx); if (gen == g_engGen) g_engineOk = g_spReady = false; });
    if (!g_engineOk) g_status = "Couldn't start " + ustr(exe.filename()) + " (blocked by an antivirus?)";
}

static void logout() {  // oublie le compte Spotify et redemande la connexion
    plat::engineStop();
    std::error_code ec;
    fs::remove(g_dir / "spotify-cache" / "credentials.json", ec);
    fs::path web = g_dir / "spotify-cache" / "webapi.json";  // on ne garde que le Client ID : pas à recoller à la prochaine connexion
    std::string cid;
    { std::ifstream f(web); json j = json::parse(f, nullptr, false); if (j.is_object()) cid = jstr(j, "client_id"); }
    if (cid.empty()) fs::remove(web, ec); else std::ofstream(web) << json{{"client_id", cid}}.dump();
    g_lists.erase(std::remove_if(g_lists.begin(), g_lists.end(), [](const List& l) { return !l.custom && !l.own && l.uri != "local" && !isApple(l.uri) && !g_scLists.count(l.uri); }), g_lists.end());
    for (auto& l : g_lists) l.requested = false;
    g_spReady = g_webOk = false; g_user.clear();
    startEngine();
}

// ---------- YouTube : l'audio des titres Spotify / Apple Music (mode Auto ou YouTube) ----------
static const char* kNoYtdlp = "Installing yt-dlp (for YouTube sound), one moment...";
static std::atomic<bool> g_ytBusy{false};  // installation en cours
static void startTrack(const Track& t);

// yt-dlp : Glass installe sa propre copie « décompressée » (démarre ~4x plus vite que la version en un seul fichier)
// et la renouvelle chaque semaine (YouTube change souvent). La nouvelle copie remplace l'ancienne au lancement suivant.
#ifdef _WIN32
static const char *kYtZip = "yt-dlp_win.zip", *kYtExe = "yt-dlp.exe";
#else
static const char *kYtZip = "yt-dlp_macos.zip", *kYtExe = "yt-dlp_macos";
#endif

static fs::path ytdlpPath() {
    fs::path own = g_dir / "bin" / "yt-dlp" / kYtExe;
    return fileExists(own) ? own : plat::findTool("yt-dlp");
}

static void updateYtdlp() {  // au démarrage, et à la 1re chanson s'il manque encore
    if (g_ytBusy.exchange(true)) return;
    fs::path bin = g_dir / "bin", dir = bin / "yt-dlp", fresh = bin / "yt-dlp.new";
    std::error_code ec;
    if (fileExists(fresh / kYtExe)) { fs::remove_all(dir, ec); fs::rename(fresh, dir, ec); }  // rien ne l'utilise encore
    auto age = fs::file_time_type::clock::now() - fs::last_write_time(dir / kYtExe, ec);
    if (!ec && age < std::chrono::hours(24 * 7)) { g_ytBusy = false; return; }
    std::thread([bin, dir, fresh] {
        std::error_code ec;
        struct Done {  // quelle que soit l'issue : la chanson qui attendait démarre, ou on dit pourquoi
            ~Done() {
                g_ytBusy = false;
                std::lock_guard lk(g_mx);
                if (g_status == kNoYtdlp) {
                    if (ytdlpPath().empty()) g_status = "Couldn't install yt-dlp (needed for YouTube sound): check the connection or the antivirus, then play a song again";
                    else if (g_has && g_failed) { Track t = g_cur; startTrack(t); }
                    else g_status.clear();
                }
                wake();
            }
        } done;
        fs::path zip = bin / "yt-dlp.zip";
        fs::remove_all(fresh, ec);
        fs::create_directories(fresh, ec);
        if (!plat::download(std::string("https://github.com/yt-dlp/yt-dlp/releases/latest/download/") + kYtZip, zip, [](int) {})) return;
#ifdef _WIN32
        bool ok = plat::run({"tar.exe", "-xf", ustr(zip), "-C", ustr(fresh)}, 180000);
#else
        bool ok = plat::run({"/usr/bin/ditto", "-x", "-k", ustr(zip), ustr(fresh)}, 180000);
#endif
        fs::remove(zip, ec);
        if (!ok || !fileExists(fresh / kYtExe)) { fs::remove_all(fresh, ec); return; }
        fs::last_write_time(fresh / kYtExe, fs::file_time_type::clock::now(), ec);  // date de l'installation, pas de la compilation
        if (!fileExists(dir / kYtExe)) { fs::remove_all(dir, ec); fs::rename(fresh, dir, ec); }  // 1re installation : tout de suite
    }).detach();
}

static fs::path cachePath(const Track& t) { return g_dir / "cache" / upath(t.uri.substr(t.uri.rfind(':') + 1) + ".m4a"); }

// Télécharge l'audio d'un titre dans cache ; renvoie le chemin ou "" si introuvable (why : la raison, si on la connaît).
static fs::path ytDownload(const Track& t, std::string* why = nullptr) {
    fs::path path = cachePath(t), base = path, ytdlp = ytdlpPath();
    base.replace_extension();
    for (;;) {  // un seul yt-dlp par titre à la fois (lecture + préchargement)
        { std::lock_guard lk(g_mx); if (!g_inflight.count(t.uri)) { g_inflight.insert(t.uri); break; } }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    std::string bare = std::regex_replace(t.title, std::regex(R"(\s*[\(\[][^\)\]]*[\)\]])"), "");
    std::string artist1 = t.artist.substr(0, t.artist.find(','));
    int sec = t.ms / 1000, tol = std::max(10, sec / 10);
    std::string filter = "duration>=" + std::to_string(sec - tol) + " & duration<=" + std::to_string(sec + tol);
    // la bonne durée ne suffit pas (autre morceau de même longueur) : le titre doit contenir son premier mot
    std::string word = bare.substr(0, bare.find(' '));
    word.erase(std::remove_if(word.begin(), word.end(), [](unsigned char c) { return c < 0x80 && !isalnum(c); }), word.end());
    if (word.size() >= 2) filter += " & title~='(?i)" + word + "'";
    auto ytm = [](const std::string& q) {  // recherche « titres » de YouTube Music : les versions officielles, comme sur Spotify
        std::string u = "https://music.youtube.com/search?q=";
        for (unsigned char c : q) { char h[4]; if (isalnum(c)) u += (char)c; else { snprintf(h, sizeof h, "%%%02X", c); u += h; } }
        return u + "#songs";
    };
    // D'abord la bonne durée (évite clips, live, versions longues), puis sans filtre.
    // YouTube classique filtre certains mots (aucun résultat) : YouTube Music passe en premier.
    struct Try { std::string target; bool filtered; };
    std::string full = t.artist + " " + t.title;
    std::vector<Try> tries = t.uri.rfind("soundcloud:track:", 0) == 0 ? std::vector<Try>{{"https://api.soundcloud.com/tracks/" + t.uri.substr(17), false}} :
                            t.uri.rfind("youtube:video:", 0) == 0    ? std::vector<Try>{{"https://www.youtube.com/watch?v=" + t.uri.substr(14), false}} : std::vector<Try>{{ytm(full), true}, {"ytsearch5:" + t.artist + " - " + t.title + " audio", true},
                              {"ytsearch5:" + artist1 + " " + bare, true}, {ytm(full), false}, {"ytsearch1:" + t.artist + " - " + t.title, false}};
    for (auto& [target, filtered] : tries) {
        if (ytdlp.empty() || fileExists(path)) break;
        if (filtered && !sec) continue;
        std::string q = target;
        q.erase(std::remove_if(q.begin(), q.end(), [](char c) { return c == '"' || c == '\\'; }), q.end());
#ifdef _WIN32
        std::vector<std::string> args = {ustr(ytdlp), "-f", "bestaudio[ext=m4a]/bestaudio", "-x", "--audio-format", "m4a"};
#else
        std::vector<std::string> args = {ustr(ytdlp), "-f", "bestaudio[ext=m4a]"};  // sans ffmpeg : directement en m4a, lu par AVFoundation
#endif
        // -N : morceaux en parallèle (SoundCloud : 28 s -> 2 s) ; --no-continue : sinon, après un refus en route, la vidéo suivante est collée au début de la précédente
        args.insert(args.end(), {"-q", "--no-warnings", "--no-continue", "-N", "8", "-o", ustr(base) + ".%(ext)s"});
        if (filtered) args.insert(args.end(), {"--playlist-items", "1:5", "--match-filter", filter, "--max-downloads", "1"});
        else args.insert(args.end(), {"--playlist-items", "1"});
        args.push_back(q);
        std::string out;
        auto has = [&](const char* s) { return out.find(s) != std::string::npos; };
        for (int i = 0; i < 3 && !fileExists(path); i++) {  // YouTube refuse au hasard (« 403 ») : redemander suffit
            out.clear();
            plat::run(args, 120000, &out);
            if (!has("403")) break;
        }
        if (fileExists(path)) break;
        const char* r = has("can't start") ? "yt-dlp can't start on this PC (blocked by the antivirus?)"
                      : has("not a bot") ? "YouTube is blocking this connection for now (VPN, or too many songs): try again later"
                      : has("getaddrinfo") || has("timed out") || has("Unable to connect") || has("CERTIFICATE") ? "Can't reach YouTube (connection, VPN or antivirus?)" : nullptr;
        if (why) *why = r ? r : has("403") ? "YouTube refused this song, try again" : "";
        if (r) break;  // les autres recherches échoueraient pareil
    }
    std::lock_guard lk(g_mx);
    g_inflight.erase(t.uri);
    return fileExists(path) ? path : fs::path();
}

// ---------- paroles générées par IA (whisper.cpp, sur l'ordinateur) quand aucune n'existe ----------
// shortcut: échoue sur les voix noyées (versions très accélérées) ; la séparation voix/musique serait trop lourde.
static bool g_genRunning = false;

static fs::path lyricsFile(const Track& t, const char* ext) {
    std::string id = t.local ? std::to_string(std::hash<std::string>{}(t.uri)) : t.uri.substr(t.uri.rfind(':') + 1);
    return g_dir / "lyrics" / upath(id + ext);
}

// Téléchargement avec avancement dans la barre d'état.
static bool httpDownload(const std::string& url, const fs::path& path, const std::string& what) {
    return plat::download(url, path, [&](int pct) { { std::lock_guard lk(g_mx); g_status = what + ": " + std::to_string(pct) + "%"; } wake(); });
}

// Lit des paroles .lrc ; junk : retire les inventions typiques de Whisper (sous-titres, « musique »...). Recale les temps (scale).
static std::vector<LyricLine> parseLrc(const std::string& text, double scale, bool junkFilter = true) {
    std::vector<LyricLine> out;
    std::istringstream f(text);
    static const char* junk[] = {"subtitle", "sous-titr", "amara", "thanks for watching", "merci d'avoir", "music", "musique", "musik",
                                 "субтитр", "редактор", "корректор", "продолжение следует", "музык", "by:whisper", "♪"};
    for (std::string l; std::getline(f, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.size() < 10 || l[0] != '[' || !isdigit((unsigned char)l[1])) continue;
        int mm = atoi(l.c_str() + 1); double ss = atof(l.c_str() + 4);
        std::string w = l.substr(l.find(']') + 1);
        w.erase(0, w.find_first_not_of(' '));
        std::string low = w;
        low = lower(low);
        if (junkFilter && (w.empty() || w[0] == '[' || w[0] == '(' || std::any_of(std::begin(junk), std::end(junk), [&](const char* j) { return low.find(j) != std::string::npos; }))) continue;
        if (junkFilter && out.size() >= 2 && out.back().w == w && out[out.size() - 2].w == w) continue;  // boucle d'hallucination
        out.push_back({(int)((mm * 60 + ss) * 1000 * scale), w});
    }
    return out;
}

static std::string readFile(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

// ---------- YouTube / YouTube Music : liens publics lus par yt-dlp (titres seulement, sans rien télécharger) ----------
// list : liste à remplir (par défaut celle du lien) ; query : recherche (résultats ignorés si on cherche déjà autre chose)
static void loadYoutube(const std::string& url, const std::string& list, const std::string& query) {
    std::thread([url, list = list.empty() ? url : list, query] {
        std::string tag = std::to_string(nowId()), name;
        fs::path items = g_dir / "cache" / upath("yt" + tag + ".jsonl"), title = g_dir / "cache" / upath("yt" + tag + ".txt"), y = ytdlpPath();
        std::vector<Track> tracks;
        if (!y.empty()) {
            std::error_code ec;
            fs::create_directories(items.parent_path(), ec);
            for (int attempt = 0; attempt < 2 && !fileExists(items); attempt++)  // YouTube refuse parfois la 1re demande : on réessaie une fois
                plat::run({ustr(y), "-q", "--no-warnings", "--flat-playlist", "--skip-download", "--print-to-file", "%()j", ustr(items),
                           "--print-to-file", "playlist:%(title)s", ustr(title), "--playlist-items", query.empty() ? "1:5000" : "1:25", url}, 120000);  // recherche : les 25 premiers
            std::istringstream in(readFile(items));
            for (std::string line; std::getline(in, line);) {
                json v = json::parse(line, nullptr, false);
                std::string id = jstr(v, "id"), name1 = jstr(v, "title"), artist = jstr(v, "channel");
                if (id.empty() || (name1.rfind("[", 0) == 0 && !jnum(v, "duration"))) continue;  // [Private video], [Deleted video]
                if (artist.empty()) artist = jstr(v, "uploader");
                if (artist.size() > 8 && artist.compare(artist.size() - 8, 8, " - Topic") == 0) artist.resize(artist.size() - 8);  // chaînes auto de YouTube Music
                if (!query.empty()) {  // recherche : « Artiste - Titre (official audio) » -> « Titre »
                    std::string low = name1, la = artist;
                    for (std::string* x : {&low, &la}) *x = lower(*x);
                    if (!la.empty() && low.rfind(la + " - ", 0) == 0) { name1.erase(0, la.size() + 3); low.erase(0, la.size() + 3); }
                    for (const char* junk : {" (official audio)", " (official video)", " (official music video)", " (official lyric video)", " (lyric video)", " (lyrics)", " (audio)", " (visualizer)", " [official audio]", " [official video]", " [official music video]"})
                        if (size_t p = low.find(junk); p != std::string::npos) { name1.erase(p, strlen(junk)); low.erase(p, strlen(junk)); }
                }
                tracks.push_back(Track{"youtube:video:" + id, name1, artist, "", "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg", (int)jnum(v, "duration") * 1000});
            }
            name = readFile(title);
            while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
            fs::remove(items, ec); fs::remove(title, ec);
        }
        if (name.empty() && tracks.size() == 1) name = tracks[0].title;
        if (!query.empty()) {  // recherche : pas de message « introuvable », juste la liste
            std::lock_guard lk(g_mx);
            if (query == g_searchSent) if (List* l = findList(list)) { l->tracks = std::move(tracks); l->loaded = true; }
            wake();
            return;
        }
        fillList(list, name, tracks.empty() ? "" : tracks[0].image, tracks, y.empty() ? kNoYtdlp : url.size() > 7 && url.compare(url.size() - 7, 7, "/videos") == 0 ? "YouTube: this channel has no videos, paste an album or playlist link"
                                                                                           : "YouTube: couldn't read this link (private?)");
    }).detach();
}
static std::vector<LyricLine> cleanLrc(const fs::path& path, double scale) { return parseLrc(readFile(path), scale); }

static int lrcLength(const std::string& text) {  // balise [length: mm:ss.xx] (durée de la version transcrite), 0 si absente
    size_t p = text.find("[length:");
    if (p == std::string::npos) return 0;
    int mm = atoi(text.c_str() + p + 8);
    size_t c = text.find(':', p + 8);
    return c == std::string::npos ? 0 : (int)((mm * 60 + atof(text.c_str() + c + 1)) * 1000);
}

static void loadLrcInto(const fs::path& path, double scale, const char* src = "generated by AI (Whisper)") {  // g_mx tenu
    g_lyr = cleanLrc(path, scale);
    g_lyrSynced = true; g_lyrSrc = src;
    g_lyrState = g_lyr.size() >= 2 ? 2 : 3;
}

// ---------- paroles sur Internet (LRCLIB), sans le moteur Spotify : Apple Music, fichiers, Spotify non connecté ----------
static std::string urlEnc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) { if (isalnum(c) || strchr("-_.~", c)) o += (char)c; else { char h[4]; snprintf(h, sizeof h, "%%%02X", c); o += h; } }
    return o;
}
static std::string firstArtist(const std::string& a) {
    std::string r = a.substr(0, std::min(a.find(','), a.find(" & ")));
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r;
}
static std::string baseTitle(const std::string& t) {  // sans « - Slowed », « (sped up) »... : les paroles de l'original servent aussi
    std::string out;
    int depth = 0;
    for (char c : t.substr(0, t.find(" - "))) { if (c == '(' || c == '[') depth++; else if (c == ')' || c == ']') depth--; else if (depth <= 0) out += c; }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// LRCLIB : paroles (synchronisées si possible) ; false si rien.
static bool lrclib(const Track& t, std::vector<LyricLine>& lines, bool& synced, std::string& src) {
    auto get = [](const std::string& q) { return json::parse(plat::httpGet("https://lrclib.net/api/" + q), nullptr, false); };
    std::string artist = firstArtist(t.artist), base = baseTitle(t.title);
    json found = json::array();
    json exact = get("get?artist_name=" + urlEnc(artist) + "&track_name=" + urlEnc(t.title) + "&duration=" + std::to_string(t.ms / 1000));
    if (exact.is_object() && (exact["syncedLyrics"].is_string() || exact["plainLyrics"].is_string())) found.push_back(exact);
    else for (const std::string& q : {"search?track_name=" + urlEnc(base) + "&artist_name=" + urlEnc(artist), "search?q=" + urlEnc(artist + " " + base)}) {
        json r = get(q);
        if (r.is_array() && !r.empty()) { found = r; break; }
    }
    // des paroles synchronisées d'abord ; version accélérée / ralentie : temps étirés selon la durée
    const json* pick = nullptr;
    for (auto& d : found) if (d.is_object() && !jstr(d, "syncedLyrics").empty()) { pick = &d; break; }
    if (!pick) for (auto& d : found) if (d.is_object() && !jstr(d, "plainLyrics").empty()) { pick = &d; break; }
    lines.clear(); synced = false; src = "LRCLIB";
    if (!pick) return false;
    double dur = jnum(*pick, "duration") * 1000, scale = dur > 0 && t.ms > 0 && std::fabs(t.ms / dur - 1) > 0.04 ? t.ms / dur : 1;
    if (scale != 1) { char b[64]; snprintf(b, sizeof b, "LRCLIB (original version, tempo adjusted x%.2f)", scale); src = b; }
    if (synced = !jstr(*pick, "syncedLyrics").empty(); synced) lines = parseLrc(jstr(*pick, "syncedLyrics"), scale, false);
    else { std::istringstream ps(jstr(*pick, "plainLyrics")); for (std::string l; std::getline(ps, l);) if (!l.empty() && l != "\r") lines.push_back({0, l}); }
    return !lines.empty();
}

// NetEase Cloud Music : beaucoup de paroles synchronisées, même pour des titres peu connus (API du site, sans compte).
// On ne garde qu'un résultat du même artiste, d'une durée proche (versions accélérées / ralenties : temps étirés).
static bool netease(const Track& t, std::vector<LyricLine>& lines, bool& synced, std::string& src) {
    lines.clear(); synced = false; src = "NetEase";
    std::string artist = firstArtist(t.artist), base = baseTitle(t.title), la = artist;
    la = lower(la);
    json r = json::parse(plat::httpGet("https://music.163.com/api/search/get?s=" + urlEnc(artist + " " + base) + "&type=1&limit=10"), nullptr, false);
    const json* best = nullptr;
    double bestGap = 1e9;
    for (auto& s : jget(jget(r, "result"), "songs")) {
        bool same = false;
        for (auto& a : jget(s, "artists")) {
            std::string n = jstr(a, "name");
            n = lower(n);
            same = same || (!n.empty() && (n.find(la) != std::string::npos || la.find(n) != std::string::npos));
        }
        double d = jnum(s, "duration"), gap = t.ms > 0 && d > 0 ? std::fabs(t.ms / d - 1) : 0.5;
        if (same && gap < 0.45 && gap < bestGap) { best = &s; bestGap = gap; }  // < 0.45 : même titre, au plus accéléré / ralenti
    }
    if (!best) return false;
    json l = json::parse(plat::httpGet("https://music.163.com/api/song/lyric?id=" + std::to_string((long long)jnum(*best, "id")) + "&lv=1&tv=-1"), nullptr, false);
    std::string lrc = jstr(jget(l, "lrc"), "lyric"), clean;
    std::istringstream in(lrc);
    for (std::string line; std::getline(in, line);) {  // sans les crédits en chinois (« 作词 : ... », « 作曲 : ... »)
        size_t c = line.find("] "), colon = std::min(line.find(':', c == std::string::npos ? 0 : c), line.find("\xEF\xBC\x9A"));
        bool credit = c != std::string::npos && colon != std::string::npos &&
                      std::any_of(line.begin() + c, line.begin() + colon, [](char ch) { return (unsigned char)ch >= 0xE3 && (unsigned char)ch <= 0xE9; });
        if (!credit) clean += line + "\n";
    }
    double d = jnum(*best, "duration"), scale = d > 0 && t.ms > 0 && std::fabs(t.ms / d - 1) > 0.04 ? t.ms / d : 1;
    lines = parseLrc(clean, scale, false);
    if (lines.size() >= 2) { synced = true; if (scale != 1) { char b[64]; snprintf(b, sizeof b, "NetEase (original version, tempo adjusted x%.2f)", scale); src = b; } return true; }
    lines.clear();
    return false;
}

// lyrics.ovh : paroles sans minutage (l'IA de Glass peut ensuite les caler sur le son).
static bool lyricsOvh(const Track& t, std::vector<LyricLine>& lines) {
    lines.clear();
    json r = json::parse(plat::httpGet("https://api.lyrics.ovh/v1/" + urlEnc(firstArtist(t.artist)) + "/" + urlEnc(baseTitle(t.title))), nullptr, false);
    std::istringstream ps(jstr(r, "lyrics"));
    for (std::string l; std::getline(ps, l);) { if (!l.empty() && l.back() == '\r') l.pop_back(); if (!l.empty()) lines.push_back({0, l}); }
    return lines.size() >= 2;
}

// Autres sites quand les premières sources n'ont rien de synchronisé : NetEase, puis lyrics.ovh si on n'a encore rien.
static bool moreLyricsNow(const Track& t, bool haveText, std::vector<LyricLine>& lines, bool& synced, std::string& src, const std::set<std::string>& bad) {
    if (!bad.count("netease") && netease(t, lines, synced, src)) return true;
    if (!haveText && !bad.count("ovh") && lyricsOvh(t, lines)) { synced = false; src = "lyrics.ovh"; return true; }
    return false;
}
static void moreLyrics(const Track& t, bool haveText) {  // g_mx tenu : cherche en arrière-plan, remplace si mieux
    bool tryLrc = !g_lyrSrc.empty() && lyrFamily(g_lyrSrc) == "spotify" && !g_badLyr[t.uri].count("lrclib");  // Spotify les a sans minutage : LRCLIB les a souvent minutées
    std::thread([t, haveText, tryLrc, bad = g_badLyr[t.uri]] {
        std::vector<LyricLine> lines;
        bool synced = false;
        std::string src;
        bool found = (tryLrc && lrclib(t, lines, synced, src) && synced) || moreLyricsNow(t, haveText, lines, synced, src, bad);
        std::lock_guard lk(g_mx);
        if (g_lyrKey != t.uri) return;  // on écoute autre chose
        if (!found) { if (g_lyr.empty()) g_lyrState = 3; wake(); return; }
        if (g_lyrSynced && !g_lyr.empty()) return;  // des paroles synchronisées sont arrivées entre-temps
        g_lyr = std::move(lines); g_lyrSynced = synced; g_lyrSrc = src;
        g_lyrState = 2;
        g_lyrAlign = true;  // l'IA cale le minutage sur le vrai son (réglable dans Settings)
        wake();
    }).detach();
}

// ---------- base de paroles partagée (GitHub) : les paroles de l'IA (écrites ou calées sur le son) servent à tout le monde ----------
// Lecture publique ; envoi seulement depuis un ordinateur où l'outil « gh » est connecté au compte du dépôt.
static const char* kLyricsRepo = "lanaryy-hash/glass-lyrics";

static std::string sharedKey(const Track& t) {  // même titre = même clé, qu'il vienne de Spotify, d'Apple Music ou d'un fichier
    std::string k;
    for (unsigned char c : firstArtist(t.artist) + "|" + t.title) if (isalnum(c) || c >= 0x80 || c == '|') k += (char)tolower(c);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : k) { h ^= c; h *= 1099511628211ull; }
    char b[24]; snprintf(b, sizeof b, "%016llx", (unsigned long long)h);
    return b;
}

static std::string base64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t n = (uint8_t)in[i] << 16 | (i + 1 < in.size() ? (uint8_t)in[i + 1] << 8 : 0) | (i + 2 < in.size() ? (uint8_t)in[i + 2] : 0);
        o += t[n >> 18 & 63]; o += t[n >> 12 & 63];
        o += i + 1 < in.size() ? t[n >> 6 & 63] : '='; o += i + 2 < in.size() ? t[n & 63] : '=';
    }
    return o;
}

static std::string unbase64(const std::string& in) {  // ignore ce qui n'est pas du base64 (retours à la ligne, '=')
    std::string o;
    uint32_t n = 0;
    int bits = 0;
    for (unsigned char c : in) {
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        n = n << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; o += (char)(n >> bits & 0xFF); }
    }
    return o;
}

static std::set<std::string> g_shared;  // déjà envoyées pendant cette session

static void shareLyrics(const Track& t, const std::string& lrc, bool replace = false) {  // g_mx tenu
    fs::path gh = plat::findTool("gh");
    if (gh.empty() || (!g_shared.insert(t.uri).second && !replace)) return;
    std::thread([gh, t, lrc, replace] {  // sans droits ou sans gh : rien ne se passe
        std::string path = std::string("repos/") + kLyricsRepo + "/contents/" + sharedKey(t) + ".lrc";
        std::vector<std::string> args = {ustr(gh), "api", "-X", "PUT", path, "-f", "message=Paroles : " + t.artist + " - " + t.title, "-f", "content=" + base64(lrc)};
        if (replace) {  // remplacer une version moins bonne : GitHub demande l'empreinte du fichier actuel
            json cur = json::parse(plat::httpGet(std::string("https://api.github.com/") + path), nullptr, false);
            if (cur.is_object() && !jstr(cur, "sha").empty()) args.insert(args.end(), {"-f", "sha=" + jstr(cur, "sha")});
        }
        plat::run(args, 30000);
    }).detach();
}

static std::string lrcHeader(const Track& t, const char* by = "Glass (IA Whisper)") {
    char len[32]; snprintf(len, sizeof len, "%02d:%05.2f", t.ms / 60000, (t.ms % 60000) / 1000.0);
    return "[ar: " + t.artist + "]\n[ti: " + t.title + "]\n[length: " + len + "]\n[by: " + by + "]\n";
}
static std::string lrcText(const Track& t, const std::vector<LyricLine>& lines, const char* by) {
    std::string text = lrcHeader(t, by);
    for (auto& l : lines) { char ts[16]; snprintf(ts, sizeof ts, "[%02d:%05.2f]", l.t / 60000, (l.t % 60000) / 1000.0); text += std::string(ts) + " " + l.w + "\n"; }
    return text;
}
static const char* lrcSource(const std::string& text) {
    return text.find("IA calée") != std::string::npos ? "found online, synced to the audio by AI" : "written by AI (Whisper)";
}

static std::string fetchShared(const Track& t) {  // "" si le titre n'est pas dans la base
    std::string s = plat::httpGet(std::string("https://raw.githubusercontent.com/") + kLyricsRepo + "/main/" + sharedKey(t) + ".lrc");
    return parseLrc(s, 1).size() >= 2 ? s : "";
}

static double lrcScale(const Track& t, const std::string& text) {  // paroles d'une autre version (durée différente) : temps étirés
    int len = lrcLength(text);
    return len > 0 && t.ms > 0 && std::fabs((double)t.ms / len - 1) > 0.04 ? (double)t.ms / len : 1;
}


static std::set<std::string> g_listened;  // titres déjà écoutés par l'IA pendant la session

static bool useShared(const Track& t) {  // base partagée : true si trouvées (g_mx NON tenu)
    std::string shared = fetchShared(t);
    if (shared.empty()) return false;
    std::ofstream(lyricsFile(t, ".lrc"), std::ios::binary) << shared;
    std::lock_guard lk(g_mx);
    g_shared.insert(t.uri);
    if (g_lyrKey == t.uri) { loadLrcInto(lyricsFile(t, ".lrc"), lrcScale(t, shared), lrcSource(shared)); g_lyrAlign = false; }
    wake();
    return true;
}

// Paroles sur Internet sans le moteur Spotify (Apple Music, fichiers, Spotify non connecté) : base Glass, puis LRCLIB.
static void findLyrics(const Track& t) {  // g_mx tenu
    std::thread([t, bad = g_badLyr[t.uri]] {
        if (!bad.count("ai") && useShared(t)) return;
        std::vector<LyricLine> lines;
        bool synced = false;
        std::string src;
        if (!bad.count("lrclib")) lrclib(t, lines, synced, src);
        if (!synced) {  // pas de minutage : d'autres sites (NetEase, lyrics.ovh)
            std::vector<LyricLine> more;
            bool s2 = false;
            std::string src2;
            if (moreLyricsNow(t, !lines.empty(), more, s2, src2, bad)) { lines = std::move(more); synced = s2; src = src2; }
        }
        std::lock_guard lk(g_mx);
        if (g_lyrKey != t.uri) return;
        g_lyr = std::move(lines); g_lyrSynced = synced; g_lyrSrc = src;
        g_lyrState = g_lyr.empty() ? 3 : 2;
        g_lyrAlign = !g_lyr.empty();
        wake();
    }).detach();
}

// ---------- l'IA écoute le titre en entier (whisper.cpp) ----------
struct Word { std::string w; int t; };  // mot entendu et moment où il est chanté (ms)

static std::string normWord(const std::string& s) {  // minuscules, sans accents ni ponctuation (latin, cyrillique...)
    std::string o;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        uint32_t cp; int n;
        if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6) { cp = c & 31; n = 2; } else if ((c >> 4) == 14) { cp = c & 15; n = 3; } else { cp = c & 7; n = 4; }
        for (int k = 1; k < n && i + k < s.size(); k++) cp = cp << 6 | (s[i + k] & 63);
        i += n;
        if (cp < 0x80) { if (isalnum((int)cp)) o += (char)tolower((int)cp); continue; }
        if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) {  // lettres accentuées -> sans accent
            static const char* m = "aaaaaaaceeeeiiiidnooooo/ouuuuyts" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
            char r = m[cp - 0xC0];
            if (r != '/') o += r;
            continue;
        }
        if (cp >= 0x410 && cp <= 0x42F) cp += 0x20; else if (cp >= 0x400 && cp <= 0x40F) cp += 0x50;  // cyrillique en minuscules
        if (cp == 0x2019 || cp == 0x2018 || cp == 0x2026 || cp == 0xAB || cp == 0xBB || (cp >= 0x2010 && cp <= 0x2015)) continue;  // ponctuation
        if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63)); }
        else { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | (cp >> 6 & 63)); o += (char)(0x80 | (cp & 63)); }
    }
    return o;
}

static bool sameWord(const std::string& a, const std::string& b) {  // égaux, ou presque pour les mots longs (fautes de l'IA)
    if (a == b) return true;
    size_t n = std::min(a.size(), b.size());
    if (n < 4 || std::max(a.size(), b.size()) - n > 2) return false;
    std::vector<int> d(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) d[j] = (int)j;
    for (size_t i = 1; i <= a.size(); i++) {
        int prev = d[0]; d[0] = (int)i;
        for (size_t j = 1; j <= b.size(); j++) { int cur = d[j]; d[j] = std::min({d[j] + 1, d[j - 1] + 1, prev + (a[i - 1] != b[j - 1])}); prev = cur; }
    }
    return d[b.size()] <= (n >= 8 ? 2 : 1);
}

// Cale chaque ligne des paroles sur le moment où l'IA a entendu ses mots ; ratio = part des mots retrouvés.
static std::vector<LyricLine> alignLines(std::vector<LyricLine> ref, const std::vector<Word>& heard, double& ratio, bool timed) {
    std::vector<std::pair<std::string, int>> rw;  // mot normalisé, ligne
    std::vector<int> firstWord(ref.size());
    for (size_t i = 0; i < ref.size(); i++) {
        firstWord[i] = (int)rw.size();
        std::istringstream ws(ref[i].w);
        for (std::string w; ws >> w;) if (auto n = normWord(w); !n.empty()) rw.push_back({n, (int)i});
    }
    size_t n = rw.size(), m = heard.size();
    ratio = 0;
    if (!n || !m) return {};
    std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1));  // plus longue suite de mots communs (en tolérant les fautes)
    for (size_t i = 1; i <= n; i++)
        for (size_t j = 1; j <= m; j++)
            dp[i][j] = std::max({dp[i - 1][j], dp[i][j - 1], sameWord(rw[i - 1].first, heard[j - 1].w) ? dp[i - 1][j - 1] + 1 : 0});
    std::vector<int> wordT(n, -1);
    for (size_t i = n, j = m; i && j;) {
        if (sameWord(rw[i - 1].first, heard[j - 1].w) && dp[i][j] == dp[i - 1][j - 1] + 1) { wordT[i - 1] = heard[j - 1].t; i--; j--; }
        else if (dp[i - 1][j] >= dp[i][j - 1]) i--; else j--;
    }
    ratio = (double)dp[n][m] / n;
    // début de chaque ligne : médiane de ce qu'indique chaque mot retrouvé (son moment, moins ~0,35 s par mot avant lui dans la ligne) ;
    // un mot isolé mal reconnu (ex. pendant l'intro) ne déplace pas la ligne
    std::vector<int> start(ref.size(), -1);
    std::vector<std::vector<int>> est(ref.size());
    for (size_t k = 0; k < n; k++)
        if (wordT[k] >= 0) est[rw[k].second].push_back(std::max(0, wordT[k] - (int)(k - firstWord[rw[k].second]) * 350));
    for (size_t i = 0; i < ref.size(); i++)
        if (!est[i].empty()) { std::nth_element(est[i].begin(), est[i].begin() + est[i].size() / 2, est[i].end()); start[i] = est[i][est[i].size() / 2]; }
    if (timed) {
        // Paroles déjà minutées : l'IA situe mal chaque mot chanté, mais très bien l'ensemble. On garde les écarts entre lignes
        // et on corrige seulement le décalage et la vitesse (autre version, intro plus longue...) : temps = a * temps + b.
        std::vector<std::pair<double, double>> pts;
        for (size_t i = 0; i < ref.size(); i++) if (est[i].size() >= 2) pts.push_back({(double)ref[i].t, (double)start[i]});
        if (pts.size() < 6) { ratio = std::min(ratio, 0.2); return {}; }  // trop peu de repères : paroles laissées telles quelles
        std::vector<double> slopes, offs;
        for (size_t i = 0; i < pts.size(); i++)
            for (size_t j = i + 1; j < pts.size(); j++)
                if (pts[j].first - pts[i].first > 5000) slopes.push_back((pts[j].second - pts[i].second) / (pts[j].first - pts[i].first));
        auto median = [](std::vector<double>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
        double a = slopes.empty() ? 1 : std::clamp(median(slopes), 0.8, 1.25);
        if (std::fabs(a - 1) < 0.02) a = 1;
        for (auto& [rt, ht] : pts) offs.push_back(ht - a * rt);
        double b = median(offs);
        if (a == 1 && std::fabs(b) < 1000) b = 0;  // moins d'une seconde : c'est l'imprécision de l'IA, les paroles sont déjà bien calées
        for (auto& l : ref) l.t = std::max(0, (int)(a * l.t + b));
        return ref;
    }
    // lignes sans mot retrouvé : entre leurs voisines, selon le nombre de mots
    for (size_t i = 0; i < ref.size(); i++) {
        if (start[i] >= 0) continue;
        int a = (int)i - 1, b = (int)i + 1;
        while (a >= 0 && start[a] < 0) a--;
        while (b < (int)ref.size() && start[b] < 0) b++;
        if (a >= 0 && b < (int)ref.size()) {
            double f = firstWord[b] > firstWord[a] ? double(firstWord[i] - firstWord[a]) / (firstWord[b] - firstWord[a]) : 0.5;
            start[i] = start[a] + (int)((start[b] - start[a]) * std::clamp(f, 0.05, 0.95));
        } else if (a >= 0) start[i] = start[a] + 2500 * ((int)i - a);
        else if (b < (int)ref.size()) start[i] = std::max(0, start[b] - 2500 * (b - (int)i));
        else start[i] = 0;
    }
    for (size_t i = 0; i < ref.size(); i++) ref[i].t = i ? std::max(start[i], ref[i - 1].t + 100) : start[i];
    return ref;
}

static std::vector<LyricLine> wordsToLines(const std::vector<Word>& heard, const std::vector<std::string>& raw) {  // paroles écrites par l'IA
    std::string lrc;
    for (size_t i = 0; i < heard.size();) {
        size_t j = i;
        std::string line;
        while (j < heard.size() && (j == i || (heard[j].t - heard[j - 1].t < 1200 && j - i < 9 && !strchr(".?!", raw[j - 1].back())))) line += (line.empty() ? "" : " ") + raw[j++];
        char ts[16]; snprintf(ts, sizeof ts, "[%02d:%05.2f]", heard[i].t / 60000, (heard[i].t % 60000) / 1000.0);
        lrc += std::string(ts) + " " + line + "\n";
        i = j;
    }
    return parseLrc(lrc, 1);  // + filtre des inventions de l'IA
}

// Écoute le titre une fois : cale les paroles trouvées (ref) sur le son, ou les écrit si ref est vide ou n'est pas ce titre.
static void listenLyrics(const Track& t, std::vector<LyricLine> ref, bool ai, bool fresh = false) {  // g_mx tenu ; fresh : réécouter même si la base Glass a déjà une version
    if (g_genRunning) return;
    g_genRunning = true;
    g_listened.insert(t.uri);
    bool shown = !ref.empty();  // des paroles sont déjà à l'écran : on travaille sans les cacher
    if (!shown && g_lyrKey == t.uri) g_lyrState = 4;
    bool timed = g_lyrSynced && std::any_of(ref.begin(), ref.end(), [](const LyricLine& l) { return l.t > 0; });  // paroles déjà minutées
    for (auto it = ref.begin(); it != ref.end();) if (it->w.empty() && !timed) it = ref.erase(it); else ++it;
    std::thread([t, ref, ai, shown, fresh, timed] {
        fs::path wdir = g_dir / "whisper", model = wdir / "ggml-small-q5_1.bin";
        std::error_code ec;
        fs::create_directories(wdir, ec);
        fs::create_directories(g_dir / "lyrics", ec);
        auto fail = [&](const std::string& msg, bool none) {
            std::lock_guard lk(g_mx);
            g_genRunning = false; g_status = msg;
            if (!shown && g_lyrKey == t.uri) g_lyrState = 5;
            if (none) std::ofstream{lyricsFile(t, ".none")};  // ne pas réessayer à chaque ouverture
            wake();
        };
        { std::lock_guard lk(g_mx); g_status = "Searching the Glass lyrics database..."; } wake();
        if (!fresh && useShared(t)) { std::lock_guard lk(g_mx); g_genRunning = false; g_status = "Lyrics found in the Glass database"; wake(); return; }
        if (!ai) { std::lock_guard lk(g_mx); g_genRunning = false; g_status.clear(); if (!shown && g_lyrKey == t.uri) g_lyrState = 3; wake(); return; }
#ifdef _WIN32
        if (const char* win = getenv("SystemRoot"); win && !fileExists(fs::path(win) / "System32" / "vcomp140.dll"))
            return fail("Lyrics AI needs Microsoft Visual C++: install it from aka.ms/vs/17/release/vc_redist.x64.exe", false);
        fs::path exe = wdir / "Release" / "whisper-cli.exe";
        if (!fileExists(exe)) {  // première fois : le programme (8 Mo) puis le modèle multilingue (190 Mo)
            fs::path zip = wdir / "whisper.zip";
            if (!httpDownload("https://github.com/ggml-org/whisper.cpp/releases/download/b5454/whisper-bin-x64.zip", zip, "Lyrics AI")) return fail("Couldn't download the lyrics AI", false);
            plat::run({"tar.exe", "-xf", ustr(zip), "-C", ustr(wdir)}, 60000);
            fs::remove(zip, ec);
            if (!fileExists(exe)) return fail("Lyrics AI: install failed", false);
        }
#else
        fs::path exe = plat::findTool("whisper-cli");  // fourni avec Glass.app
        if (exe.empty()) return fail("Lyrics AI missing from Glass.app", false);
#endif
        if (!fileExists(model) && !httpDownload("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-small-q5_1.bin", model, "Lyrics AI model (190 MB, one time only)"))
            return fail("Couldn't download the model", false);
        { std::lock_guard lk(g_mx); g_status = shown ? "AI is listening to the song to sync the lyrics..." : "AI is listening to the song to write the lyrics..."; } wake();
        fs::path audio = t.local ? upath(t.uri) : ytDownload(t);  // le son des lecteurs officiels est protégé : on prend la copie YouTube
        if (audio.empty()) return fail("Lyrics: audio not found", false);
        fs::path wav = g_dir / "lyrics" / "tmp.wav", out = lyricsFile(t, ""), js = lyricsFile(t, ".json"), lrc = lyricsFile(t, ".lrc");
        if (!plat::toWav(audio, wav)) { fs::remove(wav, ec); return fail("Lyrics: couldn't read this song's audio", false); }
        auto bytes = fs::file_size(wav, ec);
        double wavMs = ec || bytes < 44 ? 0 : (bytes - 44) / 32.0;  // 16 kHz, 16 bits, mono
        if (t.ms > 0 && wavMs > 0 && std::fabs(t.ms / wavMs - 1) > 0.25) {  // autre morceau (remix, version longue...) : rien de fiable
            fs::remove(wav, ec);
            return fail("Lyrics: the YouTube copy isn't the same version", !shown);
        }
        // mot par mot, avec les paroles trouvées comme indice (l'IA reconnaît bien mieux des mots qu'elle attend)
        int threads = std::max(2, (int)std::thread::hardware_concurrency() / 2);  // la moitié du processeur, priorité basse
        std::vector<std::string> args = {ustr(exe), "-m", ustr(model), "-f", ustr(wav), "-l", "auto", "-t", std::to_string(threads),
                                         "-oj", "-of", ustr(out), "-ml", "1", "-sow", "-np", "-sns"};
        std::string prompt;
        for (auto& l : ref) { if (prompt.size() > 600) break; prompt += l.w + " "; }
        if (!prompt.empty()) args.insert(args.end(), {"--prompt", prompt});
        bool ok = plat::run(args, 600000);
        fs::remove(wav, ec);
        json r = json::parse(readFile(js), nullptr, false);
        fs::remove(js, ec);
        if (!ok || !r.is_object() || !r["transcription"].is_array()) return fail("Lyrics: the AI couldn't listen to the song", false);
        double scale = t.ms > 0 && wavMs > 0 && std::fabs(t.ms / wavMs - 1) > 0.04 ? t.ms / wavMs : 1;  // copie YouTube d'une autre durée
        std::vector<Word> heard;
        std::vector<std::string> raw;
        for (auto& seg : r["transcription"]) {
            std::string text = jstr(seg, "text");
            int t0 = (int)(jnum(seg["offsets"], "from") * scale);
            std::istringstream ws(text);
            for (std::string w; ws >> w;) {
                if (w[0] == '[' || w[0] == '(' || w.find("♪") != std::string::npos) continue;
                if (auto n = normWord(w); !n.empty()) { heard.push_back({n, t0}); raw.push_back(w); }
            }
        }
        double ratio = 0;
        std::vector<LyricLine> lines = ref.empty() ? std::vector<LyricLine>() : alignLines(ref, heard, ratio, timed);
        const char* by = "Glass (IA calée sur le son)";
        std::string msg = "Lyrics synced to the audio by AI";
        if (!ref.empty() && ratio < 0.3) {
            if (ratio >= 0.12) return fail("AI didn't recognize enough words: lyrics left as is", false);
            lines.clear();  // presque rien en commun : les paroles trouvées ne sont pas celles de ce titre
            msg = "The lyrics found weren't for this song: written by AI";
        }
        if (lines.empty()) { lines = wordsToLines(heard, raw); by = "Glass (IA Whisper)"; if (ref.empty()) msg = "Lyrics written by AI"; }
        if (lines.size() < 2) return fail("Lyrics: vocals too buried in the music, nothing reliable", !shown);
        std::string text = lrcText(t, lines, by);
        std::ofstream(lrc, std::ios::binary) << text;
        std::lock_guard lk(g_mx);
        g_genRunning = false; g_status = msg;
        shareLyrics(t, text, true);
        if (g_lyrKey == t.uri) { loadLrcInto(lrc, 1, lrcSource(text)); g_lyrAlign = false; }
        wake();
    }).detach();
}

// ---------- lecture (appelé avec g_mx verrouillé) ----------
static void wvPost(const json& j) { g_wvOut.push_back({0, j.dump()}); wake(); }  // page Spotify
static void amPost(const json& j) { g_wvOut.push_back({1, j.dump()}); wake(); }  // page Apple Music
static bool spWebMode() { return g_spFree || g_set.spWeb; }  // Spotify joué par le lecteur web (Free, ou choisi)
static void swPost(const json& j) { g_wvOut.push_back({3, j.dump()}); wake(); }  // lecteur web de Spotify (Free)
static void webCmd(const json& j) { if (g_spWeb) swPost(j); else if (g_spApple) amPost(j); else wvPost(j); }  // lecteur officiel en cours

static void audioPlay(const std::string& src) {  // fichier (chemin UTF-8)
    plat::audioPlay(src);
    plat::audioRate(g_set.speed);
    g_loading = false;
}

static double posMs() {
    if (!g_has) return 0;
    if (g_sp) return std::min(g_spPos + (g_spPaused || g_loading ? 0 : (now() - g_spT) * 1000), std::max(g_spDur, (double)g_cur.ms));
    return plat::audioPos() * 1000;
}
static double durMs() {
    if (!g_has) return 0;
    if (g_sp) return g_spDur > 0 ? g_spDur : g_cur.ms;
    double d = g_loading ? 0 : plat::audioDur();
    return d > 0 ? d * 1000 : g_cur.ms;
}
static bool isPlaying() { return g_has && !g_loading && (g_sp ? !g_spPaused : !plat::audioPaused()); }

static double g_playAt = 0;      // > 0 : quand demander le titre en cours à Spotify (« suivant » appuyé plusieurs fois de suite)
static double g_playSent = -10;  // dernière demande
static const double kPlayGap = 0.7;
static void stopSp() {
    g_playAt = 0;
    if (!g_sp) return;
    webCmd({{"cmd", "stop"}});
    g_sp = false;
}

static void pausePlayback() {
    if (g_sp) { g_spPos = posMs(); g_spT = now(); g_spPaused = true; webCmd({{"cmd", "pause"}}); }
    else plat::audioPause();
}

// ---------- smart shuffle : toutes les 3 chansons de la liste, une du même style qui n'y est pas ; la playlist, elle, ne change pas ----------
static const int kSmartEvery = 3;
static int g_sinceSmart = 0;                // chansons de la liste jouées depuis la dernière suggestion
static std::string g_smartFor;              // la liste pour laquelle les suggestions ont été cherchées
static bool g_smartBusy = false;
static double g_smartT = -100;              // dernière recherche sans résultat
static int g_smartGen = 0;                  // change avec l'ordre des chansons : les recherches en cours ne servent plus
static std::set<std::string> g_smartSeen, g_smartArts;  // chansons et artistes déjà proposés pour cette liste
static std::string songKey(const Track& t) { return lower(baseTitle(t.title) + "\n" + firstArtist(t.artist)); }
static List* smartList() { return g_smart && g_smartFor == g_plUri ? &g_smartList : nullptr; }

static json deezerApi(const std::string& path) {  // g_mx NON tenu ; 8 demandes par seconde au plus : Deezer refuse tout au-delà de 50 en 5 s
    static std::mutex m;
    static double next = 0;
    {
        std::lock_guard lk(m);
        if (double w = next - now(); w > 0) std::this_thread::sleep_for(std::chrono::duration<double>(w));
        next = now() + 0.12;
    }
    json d = jget(json::parse(plat::httpGet("https://api.deezer.com/" + path), nullptr, false), "data");
    return d.is_array() ? d : json::array();
}
// Une chanson du même style que celles d'avant (seeds) : parmi les plus connues d'un artiste que Deezer rapproche des leurs,
// surtout s'il est proche de plusieurs ou déjà dans la liste (arts). used : artistes déjà proposés. g_mx NON tenu.
static Track similarTo(const std::vector<Track>& seeds, std::set<std::string>& have, const std::set<std::string>& arts, std::set<std::string>& used, std::mt19937& rng) {
    struct Cand { long long id; std::string name; float score; };
    std::vector<Cand> c;
    auto add = [&](const json& a, float score) {
        if (!jget(a, "id").is_number()) return;
        long long id = a["id"].get<long long>();
        auto it = std::find_if(c.begin(), c.end(), [&](const Cand& x) { return x.id == id; });
        if (it == c.end()) c.push_back({id, lower(jstr(a, "name")), score}); else it->score += score;
    };
    // par la chanson d'abord : le nom seul tombe souvent sur un homonyme, il ne sert que si aucune n'est connue de Deezer
    for (bool byName : {false, true}) for (auto& s : seeds) {
        if (byName && !c.empty() && &s == &seeds[0]) break;
        std::string name = firstArtist(s.artist), title = baseTitle(s.title);
        for (std::string* x : {&name, &title}) x->erase(std::remove(x->begin(), x->end(), '"'), x->end());
        if (name.empty()) continue;
        json a, d = deezerApi(byName ? "search/artist?limit=1&q=" + urlEnc(name) : "search?limit=1&q=" + urlEnc("artist:\"" + name + "\" track:\"" + title + "\""));
        bool sure = !byName && !d.empty();
        if (!byName && !sure) d = deezerApi("search?limit=1&q=" + urlEnc(name + " " + title));  // la recherche précise rate des titres : LiSA - Gurenge
        if (!d.empty()) a = byName ? d[0] : jget(d[0], "artist");
        if (!sure && lower(jstr(a, "name")) != lower(name)) continue;
        if (!jget(a, "id").is_number()) continue;
        add(a, 0.3f);  // une autre chanson du même artiste : possible, mais rarement
        json rel = deezerApi("artist/" + std::to_string(a["id"].get<long long>()) + "/related?limit=20");
        for (size_t i = 0; i < rel.size(); i++) add(rel[i], 1 - i * 0.04f);  // du plus proche au moins proche
    }
    for (auto& x : c) {
        if (arts.count(x.name)) x.score += 0.4f;
        if (used.count(x.name)) x.score *= 0.2f;
        x.score *= std::uniform_real_distribution<float>(0.85f, 1.15f)(rng);
    }
    std::sort(c.begin(), c.end(), [](const Cand& x, const Cand& y) { return x.score > y.score; });
    for (size_t i = 0; i < c.size() && i < 4; i++) {
        std::vector<Track> top;
        for (auto& x : deezerApi("artist/" + std::to_string(c[i].id) + "/top?limit=10")) if (Track t; top.size() < 5 && deezerTrack(x, t) && !have.count(songKey(t))) top.push_back(t);
        if (top.empty()) continue;
        Track t = top[rng() % top.size()];
        have.insert(songKey(t)); used.insert(c[i].name);
        return t;
    }
    return {};
}

static void smartReset() { g_smartList.tracks.clear(); g_smartGen++; }  // l'ordre a changé : les suggestions suivaient d'autres chansons
static void smartFill() {  // g_mx tenu ; garde 3 suggestions d'avance
    if (!g_smart) return;
    for (const char* p : {"radio:", "glass:radio", "mix:", "foryou:"}) if (g_plUri.rfind(p, 0) == 0) return;  // déjà des suggestions
    if (g_smartFor != g_plUri) { g_smartFor = g_plUri; g_smartSeen.clear(); g_smartArts.clear(); g_smartT = -100; smartReset(); }
    List* l = findList(g_plUri);
    const int n = (int)g_order.size();
    if (!l || l->tracks.empty() || !n || g_smartBusy || g_smartList.tracks.size() >= 3 || now() - g_smartT < 30) return;
    g_smartBusy = true;
    std::vector<std::vector<Track>> seeds;  // pour chaque suggestion qui manque : les 3 chansons qui passeront juste avant
    for (int k = (int)g_smartList.tracks.size(); k < 3; k++) {
        int end = g_pos + std::max(0, kSmartEvery - g_sinceSmart) + kSmartEvery * k;
        seeds.emplace_back();
        for (int i = std::max(0, end - kSmartEvery + 1); i <= end; i++) if (int x = g_order[i % n]; x < (int)l->tracks.size()) seeds.back().push_back(l->tracks[x]);
    }
    std::set<std::string> have = g_smartSeen, arts;
    for (auto& t : l->tracks) { have.insert(songKey(t)); arts.insert(lower(firstArtist(t.artist))); }
    std::thread([gen = g_smartGen, seeds = std::move(seeds), have = std::move(have), arts = std::move(arts), used = g_smartArts]() mutable {
        std::mt19937 rng{std::random_device{}()};
        bool found = false;
        for (auto& v : seeds) {
            Track t = similarTo(v, have, arts, used, rng);
            std::lock_guard lk(g_mx);
            if (gen != g_smartGen) break;
            if (t.uri.empty()) continue;
            found = true;
            g_smartSeen.insert(songKey(t)); g_smartArts.insert(lower(t.artist));
            g_smartList.tracks.push_back(t);
            wake();
        }
        std::lock_guard lk(g_mx);
        g_smartBusy = false;
        if (gen != g_smartGen) { smartFill(); return; }  // liste ou ordre changés entre-temps
        if (!found) g_smartT = now();
        spMatch(g_smartList.uri);
        wake();
    }).detach();
}

// La suite de la liste, suggestions comprises. pos : place dans g_order ; -1, -2... : 1re, 2e suggestion.
struct Next { int pos; Track t; };
static std::vector<Next> nextUp(int n) {
    std::vector<Next> out;
    List *l = findList(g_plUri), *s = smartList();
    int sug = 0, since = g_sinceSmart;
    for (int k = 1; l && (int)out.size() < n && k < (int)g_order.size(); k++) {
        if (s && since >= kSmartEvery && sug < (int)s->tracks.size()) {
            out.push_back({-1 - sug, s->tracks[sug]}); sug++; since = 0;
            if ((int)out.size() >= n) break;
        }
        int pos = (g_pos + k) % (int)g_order.size();
        if (g_order[pos] < (int)l->tracks.size()) { out.push_back({pos, l->tracks[g_order[pos]]}); since++; }
    }
    return out;
}
static void startTrack(const Track& t);
static void playSmart(int i) {  // la i-ème suggestion en attente ; celles d'avant sont passées
    List* s = smartList();
    if (!s || i >= (int)s->tracks.size()) return;
    Track t = s->tracks[i];
    s->tracks.erase(s->tracks.begin(), s->tracks.begin() + i + 1);
    g_sinceSmart = 0; g_tr = -1;
    startTrack(t);
    if (g_status.empty()) g_status = "Smart shuffle: a suggestion, not in your playlist";
}

// Les prochains titres : la file d'attente d'abord, puis la suite de la liste.
static std::vector<Track> upcoming(int n) {
    std::vector<Track> out(g_queue.begin(), g_queue.begin() + std::min<size_t>(n, g_queue.size()));
    for (auto& x : nextUp(n - (int)out.size())) out.push_back(std::move(x.t));
    return out;
}

static void ytPlay(const Track& t) {
    stopSp();
    plat::audioPause();
    g_loading = true;
    if (ytdlpPath().empty()) {
        g_loading = false; g_failed = true;
        g_status = kNoYtdlp;
        updateYtdlp();
        return;
    }
    if (!fileExists(cachePath(t)) && g_status.empty()) g_status = "Searching for \"" + t.title + "\"...";
    int gen = g_gen;
    static double asked = -10;
    bool quick = now() - asked < kPlayGap;  // « suivant » plusieurs fois de suite : on attend de savoir lequel
    asked = now();
    std::thread([gen, quick, cur = t, next = upcoming(g_set.prefetch)] {
        if (quick) {
            std::this_thread::sleep_for(std::chrono::duration<double>(kPlayGap));
            std::lock_guard lk(g_mx);
            if (gen != g_gen) return;
        }
        std::string why;
        fs::path path = ytDownload(cur, &why);
        {
            std::lock_guard lk(g_mx);
            if (gen != g_gen) return;
            if (path.empty()) { g_loading = false; g_failed = true; g_status = why.empty() ? "Not found on YouTube: " + cur.title : why; }
            else g_ready = path;
        }
        wake();
        for (auto& n : next) if (!n.local) ytDownload(n);  // préchargés pendant l'écoute
    }).detach();
}

// ---------- hors ligne : télécharge à l'avance les titres d'une playlist (audio YouTube, en cache) ----------
static std::deque<Track> g_dl;
static int g_dlDone = 0, g_dlTotal = 0;
static bool g_dlRunning = false;

static bool isCached(const Track& t) { return t.local || fileExists(cachePath(t)); }

static void downloadAll(const List& l) {
    if (ytdlpPath().empty()) { g_status = kNoYtdlp; return; }
    int n = 0;
    for (auto& t : l.tracks)
        if (!isCached(t) && std::none_of(g_dl.begin(), g_dl.end(), [&](const Track& x) { return x.uri == t.uri; })) { g_dl.push_back(t); n++; }
    g_dlTotal += n;
    g_status = n ? "Offline: " + std::to_string(n) + " songs to download..." : "\"" + l.name + "\" is already available offline";
    if (g_dlRunning || !n) return;
    g_dlRunning = true;
    std::thread([] {  // un titre à la fois, en arrière-plan
        for (;;) {
            Track t;
            {
                std::lock_guard lk(g_mx);
                if (g_dl.empty()) {
                    if (g_dlTotal) g_status = "Offline: " + std::to_string(g_dlDone) + " songs downloaded";
                    g_dlRunning = false; g_dlDone = g_dlTotal = 0;
                    break;
                }
                t = g_dl.front(); g_dl.pop_front();
            }
            ytDownload(t);
            {
                std::lock_guard lk(g_mx);
                g_dlDone++;
                if (g_dlTotal) g_status = "Offline: " + std::to_string(g_dlDone) + " / " + std::to_string(g_dlTotal);
            }
            wake();
        }
        wake();
    }).detach();
}

static std::vector<Track> g_back;  // titres joués avant celui en cours, le dernier à la fin : « précédent » en aléatoire
static bool g_backing = false;     // on y retourne : le titre quitté n'y entre pas
static void spPlay() {  // demande le titre en cours au lecteur Spotify
    g_playAt = 0; g_playSent = now();
    if (g_spWeb) { swPost({{"cmd", "play"}, {"id", g_cur.uri.substr(g_cur.uri.rfind(':') + 1)}, {"ms", g_cur.ms}}); return; }
    wvPost({{"cmd", "expect"}, {"uri", g_cur.uri}});
    send({{"cmd", "api"}, {"id", "play:" + std::to_string(g_gen.load())}, {"method", "PUT"}, {"path", "/v1/me/player/play?device_id=" + g_sdkDevice}, {"body", {{"uris", {g_cur.uri}}}}});
}
static void startTrack(const Track& t) {
    g_playAt = 0;
    if (g_has && !g_backing && g_cur.uri != t.uri) { g_back.push_back(g_cur); if (g_back.size() > 200) g_back.erase(g_back.begin()); }
    logListen();  // le titre d'avant compte dans les stats s'il a été écouté au moins 30 s
    g_cur = t; g_has = true;
    if (g_set.notify) plat::notify(t.title, t.artist, t.album, t.image);
    g_failed = g_spEnded = false; ++g_gen;
    g_status.clear();
    addRecent(t);
    if (t.local) { stopSp(); audioPlay(t.uri); return; }
    bool spotify = t.uri.rfind("spotify:", 0) == 0, apple = t.uri.rfind("apple:song:", 0) == 0;
    bool ready = spotify ? (spWebMode() ? g_swAuth : g_sdkReady) : apple && g_amReady && g_amAuth && !g_amPreview;
    if (spotify && spWebMode() && !g_swAuth && !g_swHint && g_set.source != 2) { g_swHint = true; g_status = kSpFree; }
    if ((spotify || apple) && g_set.source != 2 && ready) {  // lecteur officiel : la vraie version (abonnement)
        plat::audioPause();
        bool web = spotify && spWebMode();
        if (g_sp && (g_spApple != apple || g_spWeb != web)) stopSp();  // on change de lecteur
        g_sp = true; g_spApple = apple; g_spWeb = web; g_loading = true; g_spPaused = false;
        g_spPos = 0; g_spDur = t.ms; g_spT = now();
        if (apple) amPost({{"cmd", "play"}, {"id", t.uri.substr(11)}});
        else if (now() - g_playSent >= kPlayGap) spPlay();
        else { g_playAt = g_playSent + kPlayGap; webCmd({{"cmd", "stop"}}); }  // trop vite : seul le dernier titre choisi sera demandé (tick)
        return;
    }
    if ((spotify || apple) && g_set.source == 1) {  // officiel uniquement
        stopSp(); plat::audioPause(); g_failed = true;
        g_status = apple ? "Official only: connect Apple Music in Settings"
                 : g_spFree ? "Spotify Free can't play inside other apps: choose Auto in Settings > Sound"
                 : g_webOk ? "Spotify player not ready yet..." : "Official only: connect the Spotify player in Settings";
        return;
    }
    ytPlay(t);
}

static void playPos(int pos) {
    List* l = findList(g_plUri);
    if (!l || g_order.empty() || pos >= (int)g_order.size() || g_order[pos] >= (int)l->tracks.size()) return;
    g_pos = pos; g_tr = g_order[pos]; g_sinceSmart++;
    startTrack(l->tracks[g_tr]);
}

// Lance la liste à partir du titre tr ; view = ordre affiché (tri/filtre) si fourni.
static void play(const std::string& uri, int tr, const std::vector<int>* view = nullptr) {
    List* l = findList(uri);
    if (!l || l->tracks.empty()) return;
    g_plUri = uri;
    smartReset(); g_sinceSmart = 0;
    if (view && !view->empty()) g_order = *view;
    else { g_order.resize(l->tracks.size()); for (int i = 0; i < (int)g_order.size(); i++) g_order[i] = i; }
    auto it = std::find(g_order.begin(), g_order.end(), tr);
    if (it == g_order.end()) { g_order.insert(g_order.begin(), tr); it = g_order.begin(); }
    if (g_shuffle) {
        std::iter_swap(g_order.begin(), it);
        std::shuffle(g_order.begin() + 1, g_order.end(), std::mt19937{std::random_device{}()});
        playPos(0);
    } else playPos((int)(it - g_order.begin()));
    smartFill();
}

// Aléatoire pendant la lecture : mélange la suite (le titre en cours reste en tête) ou remet l'ordre de la liste.
static void spModes(bool shuffle) {  // le lecteur Spotify suit : Discord et l'appli Spotify montrent les mêmes boutons allumés que Glass
    if (!g_sp || g_spApple || g_spWeb || g_sdkDevice.empty()) return;
    std::string what = shuffle ? std::string("shuffle?state=") + (g_shuffle ? "true" : "false") : std::string("repeat?state=") + (g_repeat ? "track" : "off");
    send({{"cmd", "api"}, {"method", "PUT"}, {"path", "/v1/me/player/" + what + "&device_id=" + g_sdkDevice}});
}
static void toggleRepeat() { g_repeat = !g_repeat; spModes(false); }
static void setShuffle(int mode, bool tell = true) {  // 0 non, 1 aléatoire, 2 smart shuffle
    const bool was = g_shuffle;
    if (mode == 2 && !g_smart) g_sinceSmart = 1;  // la chanson en cours est la 1re des 3
    g_shuffle = mode > 0; g_smart = mode == 2;
    if (g_set.shuffle != mode) { g_set.shuffle = mode; saveSettings(); }
    if (g_shuffle == was) { smartFill(); return; }  // aléatoire <-> smart : l'ordre reste le même
    smartReset();
    if (tell) spModes(true);
    if (g_order.empty()) return;
    g_pos = std::min(g_pos, (int)g_order.size() - 1);
    int cur = g_order[g_pos];
    if (g_shuffle) {
        std::iter_swap(g_order.begin(), g_order.begin() + g_pos);
        std::shuffle(g_order.begin() + 1, g_order.end(), std::mt19937{std::random_device{}()});
        g_pos = 0;
    } else {
        std::sort(g_order.begin(), g_order.end());  // shortcut: oublie un tri de colonne choisi avant, rejoue la liste pour le retrouver
        g_pos = (int)(std::find(g_order.begin(), g_order.end(), cur) - g_order.begin());
    }
    smartFill();
}

static void toggleShuffle() { setShuffle((g_set.shuffle + 1) % 3); }

// ---------- radio : à la fin d'une liste, des titres proches (radio d'artiste de Deezer : publique, sans compte) ----------
static std::set<std::string> g_radioSeen;  // titres déjà proposés pendant la session
static bool g_radioBusy = false;

static bool deezerTrack(const json& x, Track& t) {  // un titre de l'API Deezer ; false si vide ou karaoké
    if (!x.is_object()) return false;
    t.uri = "deezer:track:" + std::to_string(x.value("id", 0LL));
    t.title = jstr(x, "title"); t.artist = jstr(jget(x, "artist"), "name");
    t.album = jstr(jget(x, "album"), "title"); t.image = jstr(jget(x, "album"), "cover_medium");
    t.ms = (int)jnum(x, "duration") * 1000;
    std::string low = t.title;
    low = lower(low);
    return !t.title.empty() && low.find("karaoke") == std::string::npos;  // sans les reprises karaoké
}

// Radio d'un artiste chez Deezer (publique, sans compte) : titres proches, joués via YouTube. g_mx NON tenu.
static std::vector<Track> deezerRadio(const std::string& artist) {
    json a = json::parse(plat::httpGet("https://api.deezer.com/search/artist?limit=1&q=" + urlEnc(artist)), nullptr, false);
    const json& found = jget(a, "data");
    json r = found.is_array() && !found.empty() && found[0].is_object() && found[0]["id"].is_number()
                 ? json::parse(plat::httpGet("https://api.deezer.com/artist/" + std::to_string(found[0]["id"].get<long long>()) + "/radio?limit=50&t=" + std::to_string(nowId())), nullptr, false)  // t : sinon Windows renvoie la même radio depuis son cache
                 : json();
    std::vector<Track> out;
    for (auto& x : jget(r, "data")) if (Track t; deezerTrack(x, t)) out.push_back(t);
    return out;
}

static bool hasI(const std::string& s, const char* q);
// Radio perso : un titre, un artiste, un style (n'importe quel mot : phonk, rage, lofi...), ou un mélange. Deezer, public. g_mx NON tenu.
static std::vector<Track> customRadio(const std::string& song, const std::string& artist, const std::string& style) {
    Track seed;
    std::vector<Track> near, styled;  // proches du titre ou de l'artiste (radio d'artiste) ; du style (playlists Deezer de ce style)
    if (!song.empty()) {
        std::string q = artist.empty() ? song : "track:\"" + song + "\" artist:\"" + artist + "\"";  // recherche avancée de Deezer
        json s = json::parse(plat::httpGet("https://api.deezer.com/search/track?limit=1&q=" + urlEnc(q)), nullptr, false);
        const json& d = jget(s, "data");
        if (d.is_array() && !d.empty() && deezerTrack(d[0], seed)) near = deezerRadio(seed.artist);
    }
    if (near.empty() && !artist.empty()) {  // « A + B + C » (radio d'une playlist) : les radios de chacun, mêlées
        std::vector<std::vector<Track>> each;
        for (size_t a = 0, b; a <= artist.size(); a = b + 3) {
            b = artist.find(" + ", a); if (b == std::string::npos) b = artist.size();
            if (b > a) each.push_back(deezerRadio(artist.substr(a, b - a)));
        }
        for (size_t i = 0; i < 50; i++) for (auto& e : each) if (i < e.size()) near.push_back(e[i]);
    }
    if (!style.empty()) {
        // Les playlists de n'importe qui sont souvent mal nommées (« Lofi » pleine de reggaeton) : on choisit, dans l'ordre,
        // celles qui mêlent l'artiste et le style, sinon celles des éditeurs Deezer, sinon les autres ; toujours avec le style dans le titre.
        std::vector<long long> ids;
        auto pick = [&](const std::string& q, bool editorsOnly) {
            json p = json::parse(plat::httpGet("https://api.deezer.com/search/playlist?limit=100&q=" + urlEnc(q)), nullptr, false);
            for (auto& pl : jget(p, "data"))
                if (ids.size() < 3 && pl.is_object() && pl["id"].is_number() && hasI(jstr(pl, "title"), style.c_str())
                    && (!editorsOnly || hasI(jstr(jget(pl, "user"), "name"), "deezer")))
                    ids.push_back(pl["id"].get<long long>());
        };
        std::string who = !artist.empty() ? artist : seed.artist;
        if (!who.empty()) pick(who + " " + style, false);
        if (ids.empty()) pick(style, true);
        if (ids.empty()) pick(style, false);
        for (long long id : ids) {
            json t = json::parse(plat::httpGet("https://api.deezer.com/playlist/" + std::to_string(id) + "/tracks?limit=100"), nullptr, false);
            for (auto& x : jget(t, "data")) if (Track tr; deezerTrack(x, tr)) styled.push_back(tr);
        }
    }
    std::mt19937 rng{std::random_device{}()};
    std::shuffle(near.begin(), near.end(), rng);
    std::shuffle(styled.begin(), styled.end(), rng);
    std::vector<Track> out;
    std::set<std::string> seen;  // même titre en double (autre version, autre playlist)
    auto add = [&](const Track& t) {
        std::string k = t.title + "\n" + t.artist;
        k = lower(k);
        if (out.size() < 50 && seen.insert(k).second) out.push_back(t);
    };
    if (!seed.title.empty()) add(seed);  // le titre choisi d'abord
    for (size_t i = 0; i < std::max(near.size(), styled.size()); i++) {  // les deux : un de chaque à tour de rôle
        if (i < styled.size()) add(styled[i]);
        if (i < near.size()) add(near[i]);
    }
    return out;
}

static void startRadio(const Track& seed) {  // g_mx tenu
    if (g_radioBusy) return;
    g_radioBusy = true;
    std::string artist = firstArtist(seed.artist);
    g_status = "Radio: songs similar to " + artist + "...";
    std::thread([artist, gen = g_gen.load()] {
        std::vector<Track> found = deezerRadio(artist);
        std::lock_guard lk(g_mx);
        g_radioBusy = false;
        List radio{"glass:radio", "Radio · " + artist};
        for (auto& t : found) if (radio.tracks.size() < 25 && g_radioSeen.insert(t.uri).second) radio.tracks.push_back(t);
        if (gen != g_gen) return;  // tu as lancé autre chose entre-temps
        if (radio.tracks.empty()) { g_status = "Radio: nothing found, starting the list over"; playPos(0); wake(); return; }
        radio.loaded = radio.requested = radio.hidden = true;
        if (List* old = findList(radio.uri)) *old = std::move(radio); else g_lists.push_back(std::move(radio));
        g_status.clear();
        play("glass:radio", 0);
        wake();
    }).detach();
}

// Radio perso sans fin : un nouveau tirage (mêmes réglages) est ajouté à la suite quelques titres avant la fin. g_mx tenu.
static bool g_radioMoreBusy = false, g_radioPlayAfter = false;
static void moreRadio(const std::string& uri) {
    if (g_radioMoreBusy) return;
    g_radioMoreBusy = true;
    std::thread([uri] {
        auto p = radioParts(uri);
        std::vector<Track> more = customRadio(p[0], p[1], p[2]);
        std::lock_guard lk(g_mx);
        g_radioMoreBusy = false;
        List* l = findList(uri);
        if (!l) return;
        auto key = [](const Track& t) {  // même titre du même artiste (Deezer ou Spotify)
            return lower(baseTitle(t.title) + "\n" + firstArtist(t.artist));
        };
        std::set<std::string> have;
        for (auto& t : l->tracks) have.insert(key(t));
        size_t before = l->tracks.size();
        for (auto& t : more) if (have.insert(key(t)).second) l->tracks.push_back(t);
        if (g_plUri == uri) for (size_t i = before; i < l->tracks.size(); i++) g_order.push_back((int)i);
        spMatch(uri);
        if (g_radioPlayAfter && g_plUri == uri) {  // on était déjà au bout
            g_radioPlayAfter = false;
            g_status.clear();
            playPos(l->tracks.size() > before ? g_pos + 1 : 0);  // rien de neuf : on reprend au début
        }
        wake();
    }).detach();
}

static void step(int d) {
    if (d == 0 && g_has) { Track t = g_cur; startTrack(t); return; }
    if (d > 0 && !g_queue.empty()) { Track t = g_queue.front(); g_queue.pop_front(); g_tr = -1; startTrack(t); return; }
    if (d > 0) {
        smartFill();
        if (List* s = smartList(); s && g_sinceSmart >= kSmartEvery && !s->tracks.empty()) { playSmart(0); return; }
    }
    List* l = findList(g_plUri);
    if (d < 0 && g_shuffle && g_has) {  // aléatoire : le titre vraiment joué avant, pas le voisin dans l'ordre mélangé ; « suivant » ramène ensuite à celui qu'on quitte
        if (g_back.empty()) { step(0); return; }
        Track t = g_back.back();
        g_back.pop_back();
        g_backing = true;
        int i = -1, p = g_tr >= 0 ? g_pos : g_pos + 1;  // p : la place de ce qui vient après t
        if (l) for (int k = 0; k < (int)g_order.size() && i < 0; k++) if (g_order[k] < (int)l->tracks.size() && l->tracks[g_order[k]].uri == t.uri) i = k;
        if (i < 0 || g_tr < 0) g_queue.push_front(g_cur);  // l'un des deux vient de la file ou d'une autre liste
        if (i >= 0) {
            int v = g_order[i];
            g_order.erase(g_order.begin() + i);
            if (i < p) p--;
            p = std::clamp(p, 0, (int)g_order.size());
            g_order.insert(g_order.begin() + p, v);
            playPos(p);
        } else { g_tr = -1; startTrack(t); }
        g_backing = false;
        return;
    }
    if (!l || g_order.empty()) return;
    int n = (int)g_order.size();
    if (d > 0 && g_plUri.rfind("radio:", 0) == 0) {
        if (g_pos + 4 >= n) moreRadio(g_plUri);  // en avance : la suite est prête, et retrouvée sur Spotify, avant la fin
        if (g_pos + 1 >= n) { g_radioPlayAfter = true; g_status = "Radio: more songs..."; return; }
    }
    if (d > 0 && g_pos + 1 >= n && g_set.stopAtEnd) { pausePlayback(); g_status = "End of list"; return; }
    if (d > 0 && g_pos + 1 >= n && g_set.radio && g_has && !g_cur.artist.empty()) { startRadio(g_cur); return; }
    playPos(((g_pos + d) % n + n) % n);
}

static void onTrackEnd() {
    static int unheard = 0;  // titres « finis » sans avoir été entendus, de suite : quelque chose ne va pas, on ne vide pas toute la liste
    unheard = g_listenMs < 3000 && durMs() > 15000 ? unheard + 1 : 0;
    if (unheard >= 3) { unheard = 0; pausePlayback(); g_failed = true; g_status = "3 songs in a row ended without playing: stopped (another source: Settings > Sound)"; return; }
    if (g_sleepEnd) { g_sleepEnd = false; pausePlayback(); g_status = "Sleep timer: playback stopped"; return; }
    step(g_repeat ? 0 : 1);
}

static void togglePlay() {
    if (g_playAt > 0) { g_spPaused = !g_spPaused; return; }  // pas encore demandé à Spotify
    if (!g_has || g_loading) return;
    if (g_sp) { g_spPos = posMs(); g_spT = now(); g_spPaused = !g_spPaused; webCmd({{"cmd", "toggle"}}); return; }
    if (plat::audioPaused()) plat::audioResume(); else plat::audioPause();
}

static void seekMs(double ms) {
    if (g_playAt > 0) return;
    if (g_sp) {
        g_spPos = ms; g_spT = now();
        if (g_spWeb) swPost({{"cmd", "seek"}, {"ms", ms}});
        else if (g_spApple) amPost({{"cmd", "seek"}, {"ms", ms}});
        else  // seek() du SDK Spotify est ignoré une fois la lecture lancée : on passe par la Web API
            send({{"cmd", "api"}, {"method", "PUT"}, {"path", "/v1/me/player/seek?position_ms=" + std::to_string((int)ms) + "&device_id=" + g_sdkDevice}});
    }
    else if (g_has) plat::audioSeek(ms / 1000);
}

static void webEq() {  // égaliseur des lecteurs officiels (Windows : kEqJs dans leurs pages)
    json m = {{"cmd", "eq"}, {"on", g_set.eqOn}, {"g", std::vector<float>(g_set.eq, g_set.eq + 10)}};
    if (g_wvStarted) wvPost(m);
    if (g_amStarted) amPost(m);
}

static void setVolume() {
    float vol = g_set.vol * g_set.vol * g_volMul;
    plat::audioVolume(vol);
    json v = {{"cmd", "volume"}, {"v", std::max(vol, 0.0001f)}};  // le SDK Spotify ignore 0
    if (g_wvStarted) wvPost(v);
    if (g_amStarted) amPost(v);
    if (g_swStarted) swPost(v);
}

// Fondu enchaîné : près de la fin d'un titre joué par Glass, le suivant démarre pendant que celui-ci s'éteint.
static void crossfade() {  // g_mx tenu
    double dur = plat::audioDur(), left = (dur - plat::audioPos()) / g_set.speed;
    if (g_set.fade <= 0 || g_sp || !isPlaying() || dur < 3 * g_set.fade || left > g_set.fade) return;
    plat::audioFade(std::max(left, 0.5));
    onTrackEnd();
}

// ---------- statut Discord « Écoute ... » (Rich Presence) ----------
// Lecteur Spotify officiel : seulement si demandé (discordSp), car Discord affiche déjà le statut Spotify du compte lié.
static const char* kDiscordApp = "1564833215842095114";  // identifiant de l'application « Glass » (portail développeurs Discord) ; vide = désactivé
static std::string g_rpcWant = "null";  // activité voulue (JSON), envoyée par discordLoop
static std::condition_variable g_rpcCv;

static std::string cut128(std::string s) {  // Discord : 2 à 128 caractères
    size_t n = 128;
    if (s.size() > n) { while (n && (s[n] & 0xC0) == 0x80) n--; s.resize(n); }  // sans couper un caractère en deux
    return s.size() < 2 ? s + "  " : s;
}

static std::map<std::string, int> g_lyrOff;  // décalage des paroles par titre (ms), gardé pendant la session
static void ensureLyrics(const Track& t, bool ai = true);
static bool syncedLyrics() { return g_has && g_lyrKey == g_cur.uri && g_lyrState == 2 && g_lyrSynced && !g_lyr.empty(); }  // paroles minutées du titre en cours
static int lyricAt(double lead, double& pos) {  // phrase chantée (-1 avant la première) ; lead : avance en ms
    auto off = g_lyrOff.find(g_cur.uri);
    pos = posMs() + (off == g_lyrOff.end() ? 0 : off->second) + lead;
    return (int)(std::upper_bound(g_lyr.begin(), g_lyr.end(), pos, [](double p, const LyricLine& l) { return p < l.t; }) - g_lyr.begin()) - 1;
}

// Phrase chantée et la suivante (vides = rien à montrer). Discord accepte 5 changements / 20 s : on en montre deux à la fois,
// et on change dès qu'elles sont chantées, avec 2 changements d'avance qui se rechargent toutes les 5 s.
static std::pair<std::string, std::string> discordLines() {
    static std::string key;
    static int first = -1;  // première des deux phrases montrées
    static double left = 2, last = 0;
    left = std::min(2., left + (now() - last) / 5); last = now();
    if (key != g_cur.uri) { key = g_cur.uri; first = -1; left -= 1; }  // le changement de titre compte aussi
    ensureLyrics(g_cur, false);
    if (!syncedLyrics()) return {};
    auto text = [](int i) -> std::string {
        return i >= 0 && i < (int)g_lyr.size() && g_lyr[i].w.find_first_not_of(u8" ♪") != std::string::npos ? g_lyr[i].w : "";
    };
    double pos;
    int cur = lyricAt(700, pos);  // un peu en avance : le temps d'arriver chez Discord
    if (cur > 0 && text(cur).empty() && cur + 1 < (int)g_lyr.size() && g_lyr[cur + 1].t - g_lyr[cur].t < 5000) cur--;  // petite pause : on garde la phrase
    bool seen = cur == first || (cur == first + 1 && !text(first).empty() && !text(cur).empty());
    if (!seen && left >= 1) { first = cur; left -= 1; }
    return {text(first), text(first + 1)};
}

static void updateDiscord() {  // g_mx tenu
    static long long start = 0;
    json a;  // null = rien
    if (g_set.discord && *kDiscordApp && isPlaying() && (g_set.discordSp || !g_sp || g_spApple)) {
        double rate = g_sp ? 1 : g_set.speed;
        long long s = nowId() - (long long)(posMs() / rate);
        if (std::abs(s - start) > 1500) start = s;  // ne change qu'après un saut dans le titre
        a = {{"type", 2}, {"details", cut128(g_cur.title)}, {"timestamps", {{"start", start}, {"end", start + (long long)(durMs() / rate)}}}};
        if (!g_cur.artist.empty()) a["state"] = cut128(g_cur.artist);
        auto [line, next] = g_set.discordLyrics ? discordLines() : std::pair<std::string, std::string>{};
        std::string third = g_cur.album.empty() ? g_cur.title : g_cur.album;
        if (!line.empty()) {  // titre et artiste sur la 1re ligne, les paroles sur les deux autres
            if (!g_cur.artist.empty()) a["details"] = cut128(g_cur.title + u8" · " + g_cur.artist);
            a["state"] = cut128(u8"♪ " + line);
            if (!next.empty()) third = u8"♪ " + next;
        }
        if (g_cur.image.rfind("https://", 0) == 0) a["assets"] = {{"large_image", g_cur.image}, {"large_text", cut128(third)}};
        else if (!line.empty() && !next.empty()) a["state"] = cut128(u8"♪ " + line + " / " + next);  // sans pochette, Discord n'a pas de 3e ligne
        if (g_set.discordBtn) a["buttons"] = json::array({json{{"label", "Get Glass"}, {"url", "https://github.com/lanaryy-hash/glass"}}});
    }
    std::string want = a.dump();
    if (want != g_rpcWant) { g_rpcWant = want; g_rpcCv.notify_all(); }
}

static void discordLoop(int id) {  // un thread par numéro de canal (chaque Discord ouvert a le sien) : garde la connexion et envoie l'activité voulue
    auto frame = [id](int op, const json& j) {  // envoie un message, lit la réponse
        std::string s = j.dump();
        uint32_t h[2] = {(uint32_t)op, (uint32_t)s.size()};
        if (!plat::ipcWrite(id, h, 8) || !plat::ipcWrite(id, s.data(), s.size()) || !plat::ipcRead(id, h, 8) || h[1] > 1 << 20) return false;
        std::string r(h[1], '\0');
        return plat::ipcRead(id, r.data(), r.size()) && h[0] == 1;  // 2 = Discord ferme (identifiant refusé...)
    };
    bool open = false;
    for (std::string sent = "null";;) {
        std::string want;
        {
            std::unique_lock lk(g_mx);
            g_rpcCv.wait(lk, [&] { return g_rpcWant != sent; });
            want = g_rpcWant;
        }
        if (!open) open = plat::ipcOpen(id) && frame(0, {{"v", 1}, {"client_id", kDiscordApp}});
        json act = json::parse(want);
        if (open && frame(1, {{"cmd", "SET_ACTIVITY"}, {"args", {{"pid", getpid()}, {"activity", act}}}, {"nonce", std::to_string(nowId())}})) sent = want;
        else { plat::ipcClose(id); open = false; std::this_thread::sleep_for(std::chrono::seconds(15)); }  // Discord pas lancé : on réessaie plus tard
        std::this_thread::sleep_for(std::chrono::seconds(1));  // Discord limite à 5 changements / 20 s
    }
}

// ---------- lecteur Spotify officiel : Web Playback SDK dans une page web invisible (WebView2 / WKWebView) ----------
static const char* kPlayerHtml = R"HTML(<!doctype html><meta charset="utf-8"><title>Glass</title>
<script>
// Windows : WebView2 (chrome.webview) ; Mac : WKWebView (webkit.messageHandlers, et glassIn() pour les messages de Glass)
const wv = window.chrome && chrome.webview ? chrome.webview : {
  postMessage: m => webkit.messageHandlers.glass.postMessage(JSON.stringify(m)),
  addEventListener: (_, f) => { window.glassIn = d => f({data: d}); }
};
let player = null, waiting = [], expect = '', modes = {};
const isExp = t => t && expect && (t.uri === expect || (t.linked_from && t.linked_from.uri === expect));
wv.addEventListener('message', e => {
  const m = e.data;
  if (m.token) { const w = waiting; waiting = []; w.forEach(cb => cb(m.token)); return; }
  if (m.cmd === 'expect') { expect = m.uri; modes = {}; return; }
  if (!player) return;
  if (m.cmd === 'toggle') player.togglePlay();
  else if (m.cmd === 'pause') player.pause();
  else if (m.cmd === 'stop') { expect = ''; player.pause(); }
  else if (m.cmd === 'seek') player.seek(m.ms);
  else if (m.cmd === 'volume') player.setVolume(m.v);
});
window.onSpotifyWebPlaybackSDKReady = () => {
  player = new Spotify.Player({ name: 'Glass', volume: Math.max(parseFloat(new URLSearchParams(location.search).get('v') ?? '0.5') || 0, 0.0001), getOAuthToken: cb => { waiting.push(cb); wv.postMessage({t: 'token'}); } });
  player.addListener('ready', ({device_id}) => wv.postMessage({t: 'ready', id: device_id}));
  player.addListener('not_ready', () => wv.postMessage({t: 'notready'}));
  const onState = s => {
    if (!s) return wv.postMessage({t: 'state', none: true});
    const c = s.track_window.current_track || {}, prev = s.track_window.previous_tracks || [];
    const rep = s.repeat_mode > 0, shuf = !!s.shuffle;  // changés pendant le titre depuis Discord, le téléphone... ; à chaque nouveau titre, Glass redonne les siens (first)
    if (isExp(c) && (rep !== modes.rep || shuf !== modes.shuf)) { wv.postMessage({t: 'modes', rep, shuf, first: modes.rep === undefined}); modes = {rep, shuf}; }
    // fin du titre attendu : il passe dans « précédents » (arrêt à 0 ou lecture auto d'autre chose)
    if (expect && prev.some(isExp) && (!isExp(c) || (s.paused && s.position === 0))) { expect = ''; wv.postMessage({t: 'ended'}); return; }
    wv.postMessage({t: 'state', paused: s.paused, pos: s.position, dur: s.duration});
  };
  player.addListener('player_state_changed', onState);
  // le SDK reste souvent « loading » et se tait une fois lancé : on relit la position chaque seconde pendant la lecture
  setInterval(async () => { if (expect) onState(await player.getCurrentState()); }, 1000);
  for (const ev of ['initialization_error', 'authentication_error', 'account_error', 'playback_error', 'autoplay_failed'])
    player.addListener(ev, e => wv.postMessage({t: 'error', msg: ev + ' ' + ((e && e.message) || '')}));
  player.connect();
};
</script>
<script src="https://sdk.scdn.co/spotify-player.js"></script>)HTML";

// Égaliseur des lecteurs officiels (WebView2, chaque cadre de la page) : Web Audio entre le <audio> et la sortie.
// Le son protégé (Widevine) passe bien par Web Audio dans WebView2 (vérifié). Mêmes filtres et baisse globale qu'eq.h.
// Le cadre principal reçoit {cmd:'eq'} de Glass et le relaie aux iframes (le lecteur du SDK Spotify est dans une iframe).
static const char* kEqJs = R"JS((() => {
  if (window.__glassEq) return;
  window.__glassEq = true;
  const F = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000], els = [];
  let cfg = null, ctx = null;
  const apply = n => {
    const g = cfg && cfg.on ? cfg.g : F.map(() => 0);
    n.pre.gain.value = Math.pow(10, -Math.max(0, ...g) / 20);
    n.bq.forEach((b, i) => { b.gain.value = g[i]; });
  };
  const hook = el => {  // une fois branché, un <audio> passe toujours par Web Audio : on attend que l'égaliseur soit allumé
    if (el.__glassEq || !cfg || !cfg.on) return;
    try {
      ctx = ctx || new AudioContext();
      const n = {src: ctx.createMediaElementSource(el), pre: ctx.createGain(), bq: F.map(f => {
        const b = ctx.createBiquadFilter(); b.type = 'peaking'; b.frequency.value = f; b.Q.value = 1.41; return b; })};
      n.src.connect(n.pre);
      n.bq.reduce((a, b) => (a.connect(b), b), n.pre).connect(ctx.destination);
      el.__glassEq = n; apply(n);
      if (ctx.state !== 'running') ctx.resume();
    } catch (e) {}
  };
  const set = c => { cfg = c; els.forEach(el => el.__glassEq ? apply(el.__glassEq) : hook(el)); };
  const play = HTMLMediaElement.prototype.play;
  HTMLMediaElement.prototype.play = function () {
    if (!els.includes(this)) els.push(this);
    hook(this);
    return play.apply(this, arguments);
  };
  const got = c => { set(c); for (let i = 0; i < frames.length; i++) frames[i].postMessage({glassEq: c}, '*'); };  // relayé aux iframes
  addEventListener('message', e => {
    const d = e.data;
    if (d && d.glassEq && e.source === parent && parent !== window) got(d.glassEq);
    else if (d && d.glassEqAsk && cfg && e.source) e.source.postMessage({glassEq: cfg}, '*');
  });
  if (window.top === window) {
    if (window.chrome && chrome.webview) chrome.webview.addEventListener('message', e => {
      if (e.data && e.data.cmd === 'eq') got({on: e.data.on, g: e.data.g});
    });
  } else parent.postMessage({glassEqAsk: 1}, '*');
})();)JS";
#ifdef _WIN32
static const char* kWebEq = kEqJs;
#else
static const char* kWebEq = "";  // WKWebView : son protégé muet dans Web Audio
#endif

// ---------- Apple Music officiel : le vrai site music.apple.com, invisible, piloté par ce script (MusicKit du site) ----------
// Même idée que Spotify : ton compte, ton abonnement, le lecteur d'Apple ; Glass ne fait qu'appuyer sur les boutons.
static const char* kAppleJs = R"JS((() => {
  if (window.top !== window || window.__glass) return;
  window.__glass = true;
  const wv = window.chrome && chrome.webview ? chrome.webview : {
    postMessage: m => webkit.messageHandlers.glass.postMessage(JSON.stringify(m)),
    addEventListener: (_, f) => { window.glassIn = d => f({data: d}); }
  };
  const post = m => wv.postMessage(m);
  let mk = null, expect = '', auth = null;
  const art = a => a && a.url ? a.url.replace('{w}', '300').replace('{h}', '300').replace('{c}', '').replace('{f}', 'jpg') : '';
  const track = s => {
    const a = s.attributes || {}, p = a.playParams || {};
    return {uri: 'apple:song:' + (p.catalogId || p.id || s.id), title: a.name || '', artist: a.artistName || '', album: a.albumName || '',
            ms: a.durationInMillis || 0, image: art(a.artwork)};
  };
  const all = async path => {  // toutes les pages d'une liste de l'API Apple Music
    let out = [];
    for (let off = 0; off < 5000; off += 100) {
      const r = await mk.api.music(path, {limit: 100, offset: off});
      const d = (r && r.data) || {};
      out = out.concat(d.data || []);
      if (!d.next) break;
    }
    return out;
  };
  wv.addEventListener('message', async e => {
    const m = e.data;
    if (!mk || !m) return;
    try {
      if (m.cmd === 'play') { expect = m.id; await mk.setQueue({song: m.id, startPlaying: true}); await mk.play(); }
      else if (m.cmd === 'toggle') { if (mk.isPlaying) mk.pause(); else mk.play(); }
      else if (m.cmd === 'pause') mk.pause();
      else if (m.cmd === 'stop') { expect = ''; mk.pause(); }
      else if (m.cmd === 'seek') mk.seekToTime(m.ms / 1000);
      else if (m.cmd === 'volume') mk.volume = m.v;
      else if (m.cmd === 'lib') {
        const pl = await all('/v1/me/library/playlists');
        post({t: 'lib', items: pl.map(p => ({id: p.id, name: (p.attributes || {}).name || 'Playlist', image: art((p.attributes || {}).artwork)}))});
      } else if (m.cmd === 'match') {  // un titre d'une radio retrouvé dans le catalogue Apple Music
        try {
          const r = await mk.api.music('/v1/catalog/' + mk.storefrontId + '/search', {term: m.term, types: 'songs', limit: 1});
          const s = ((((r && r.data) || {}).results || {}).songs || {}).data || [];
          if (s.length) post({t: 'match', key: m.key, item: track(s[0])});
        } catch (e) {}  // pas trouvé : le titre reste sur YouTube, sans message d'erreur
      } else if (m.cmd === 'list') {
        const tr = await all('/v1/me/library/playlists/' + m.id + '/tracks');
        post({t: 'tracks', id: m.id, items: tr.map(track)});
      }
    } catch (err) { post({t: 'error', cmd: m.cmd, msg: String((err && (err.message || err.errorCode || err.name)) || err)}); }
  });
  const tick = () => {
    if (mk.isAuthorized !== auth) { auth = mk.isAuthorized; post({t: 'auth', ok: !!auth}); if (window.__glassDiag) __glassDiag(); }
    if (expect) post({t: 'state', paused: !mk.isPlaying, pos: (mk.currentPlaybackTime || 0) * 1000, dur: (mk.currentPlaybackDuration || 0) * 1000});
  };
  const find = () => {
    try { mk = window.MusicKit && MusicKit.getInstance && MusicKit.getInstance(); } catch (e) { mk = null; }
    if (!mk) return setTimeout(find, 500);
    const PS = MusicKit.PlaybackStates || {ended: 5, completed: 10};
    mk.addEventListener('playbackStateDidChange', ev => {
      const s = ev && ev.state;
      if (expect && (s === PS.ended || s === PS.completed)) { expect = ''; post({t: 'ended'}); }
    });
    auth = !!mk.isAuthorized;
    post({t: 'ready', ok: auth});
    setInterval(tick, 1000);
    const diag = async () => {
      const ks = {fairplay: 'com.apple.fps', 'fairplay 1': 'com.apple.fps.1_0', widevine: 'com.widevine.alpha', playready: 'com.microsoft.playready'};
      const ok = [];
      for (const [n, k] of Object.entries(ks)) {
        try {
          await navigator.requestMediaKeySystemAccess(k, [{initDataTypes: ['cenc', 'sinf', 'skd'], audioCapabilities: [{contentType: 'audio/mp4; codecs="mp4a.40.2"'}]}]);
          ok.push(n);
        } catch (e) {}
      }
      if (window.WebKitMediaKeys) ok.push('webkit');
      post({t: 'diag', msg: 'signed in ' + (mk.isAuthorized ? 'yes' : 'no') + ' · previews only ' + (mk.previewOnly ? 'YES' : 'no') + ' · DRM ' + (ok.join(', ') || 'NONE')});
    };
    window.__glassDiag = diag;
    diag();
  };
  find();
})();)JS";

// Position, pause, durée envoyées chaque seconde par un lecteur officiel (Spotify ou Apple).
static void webState(const json& j) {
    if (g_playAt > 0) return;  // c'est encore l'ancien titre
    if (j.value("none", false)) { g_spPaused = true; return; }
    double pos = jnum(j, "pos"), dur = jnum(j, "dur");
    bool paused = j.value("paused", true);
    // filet de sécurité : arrêt à 0 juste après la fin du titre
    if (paused && pos == 0 && g_spDur > 0 && posMs() > g_spDur - 4000 && !g_loading) { g_spEnded = true; return; }
    g_spPaused = paused; g_spPos = pos; g_spT = now();
    if (dur > 0) g_spDur = dur;
    if ((!paused || pos > 0) && g_loading) { g_loading = false; setVolume(); }  // drapeau « loading » peu fiable ; volume réappliqué (ignoré avant la lecture)
}

static void onPlayer(const json& j) {  // messages de la page Spotify (g_mx tenu)
    std::string t = jstr(j, "t");
    bool mine = g_sp && !g_spApple && !g_spWeb;
    if (t == "token") send({{"cmd", "token"}});
    else if (t == "ready") { g_sdkDevice = jstr(j, "id"); g_sdkReady = true; setVolume(); webEq(); }
    else if (t == "notready") g_sdkReady = false;
    else if (t == "error") {
        g_status = "Spotify player: " + jstr(j, "msg");
        if (jstr(j, "msg").rfind("account_error", 0) == 0 && !g_spPremium) { g_spFree = true; g_status = kSpFree; }  // Spotify ne dit plus toujours le type de compte : son lecteur, lui, refuse les comptes Free
    }
    else if (t == "ended" && mine) { if (g_repeat && posMs() < g_spDur - 5000) step(1); else g_spEnded = true; }  // quitté bien avant la fin : « suivant » appuyé dans Discord
    else if (t == "modes" && mine) {
        bool rep = j.value("rep", false), shuf = j.value("shuf", false), first = j.value("first", false);
        if (rep != g_repeat) { if (first) spModes(false); else g_repeat = rep; }  // au début du titre, c'est Glass qui décide
        if (shuf != g_shuffle) { if (first) spModes(true); else setShuffle(shuf, false); }
    }
    else if (t == "state" && mine) webState(j);
    else if (t == "state" && !j.value("paused", true)) wvPost({{"cmd", "pause"}});  // démarré en retard : un seul son à la fois
}

static void onApple(const json& j) {  // messages de la page Apple Music (g_mx tenu)
    std::string t = jstr(j, "t");
    bool mine = g_sp && g_spApple;
    if (t == "ready" || t == "auth") {
        g_amReady = true;
        bool was = g_amAuth;
        g_amAuth = j.value("ok", false);
        if (t == "ready") { setVolume(); webEq(); }
        if (g_amAuth && !was) {  // connecté : on cache la fenêtre et on charge ses playlists
            g_amPreview = false;
            if (g_amLogin) { plat::webShow(1, false); g_amLogin = false; g_status = "Apple Music connected"; }
            amPost({{"cmd", "lib"}});
            for (auto& l : g_lists)  // radios et mix chargés avant : retrouvés sur Apple Music (si Spotify n'est pas connecté)
                if (l.loaded && (l.uri.rfind("radio:", 0) == 0 || l.uri.rfind("mix:", 0) == 0)) spMatch(l.uri);
        }
    } else if (t == "hidden") g_amLogin = false;
    else if (t == "diag") g_amDiag = jstr(j, "msg");
    else if (t == "lib") {
        for (auto& it : j["items"]) {
            std::string uri = "am:" + jstr(it, "id");
            List* l = findList(uri);
            if (!l) { g_lists.push_back(List{uri, jstr(it, "name"), jstr(it, "image")}); l = &g_lists.back(); }
            else { l->name = jstr(it, "name"); if (l->image.empty()) l->image = jstr(it, "image"); }
            applyOverride(*l);
        }
    } else if (t == "match") {
        if (j.contains("item") && j["item"].is_object()) applyMatch(jstr(j, "key"), trackFrom(j["item"]));
    } else if (t == "tracks") {
        if (List* l = findList("am:" + jstr(j, "id"))) {
            l->loaded = true; l->tracks.clear();
            for (auto& it : j["items"]) if (Track x = trackFrom(it); !x.uri.empty()) l->tracks.push_back(x);
            if (l->image.empty() && !l->tracks.empty()) l->image = l->tracks[0].image;
            applyOverride(*l);
        }
    } else if (t == "error") {
        g_status = "Apple Music: " + jstr(j, "msg");
        if (jstr(j, "cmd") == "play" && mine) {  // le lecteur officiel refuse ce titre
            g_sp = false; g_loading = false;
            if (g_set.source == 0 && g_has) ytPlay(g_cur); else g_failed = true;
        }
    }
    else if (t == "ended" && mine) g_spEnded = true;
    else if (t == "state" && mine) {
        double dur = jnum(j, "dur");
        if (dur > 0 && dur < 35000 && g_cur.ms > 45000) {  // extrait de 30 s au lieu du titre entier
            g_amPreview = true; g_loading = false;
            g_status = "Apple Music only gives previews (connect an account with a subscription)";
            if (g_set.source == 0) ytPlay(g_cur); else { stopSp(); g_failed = true; }
        } else webState(j);
    }    else if (t == "state" && !j.value("paused", true)) amPost({{"cmd", "pause"}});  // démarré en retard : un seul son à la fois
}


// Spotify Free : le vrai lecteur web (open.spotify.com), caché, piloté comme si on cliquait. Les pubs de Spotify passent normalement.
// Fragile par nature : si Spotify change son site, les sélecteurs ci-dessous sont à mettre à jour.
static const char* kSpWebJs = R"JS((() => {
  if (window.top !== window || window.__glass) return;
  window.__glass = true;
  const wv = window.chrome && chrome.webview ? chrome.webview : {
    postMessage: m => webkit.messageHandlers.glass.postMessage(JSON.stringify(m)),
    addEventListener: (_, f) => { window.glassIn = d => f({data: d}); }
  };
  const post = m => wv.postMessage(m);
  let media = null, vol = 1, expect = '', want = 0, started = false, from = 0, heard = 0, clicked = Infinity, odd = 0, auth = null, tries = 0;
  const op = HTMLMediaElement.prototype.play;  // l'élément audio de Spotify : position, durée, volume
  HTMLMediaElement.prototype.play = function () { media = this; try { this.volume = vol; } catch (e) {} return op.apply(this, arguments); };
  const $ = s => document.querySelector(s);
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const calm = () => {  // page cachée : pas d'animations ni de transitions (moins de processeur)
    if (document.getElementById('glass-calm') || !document.head) return;
    const st = document.createElement('style');
    st.id = 'glass-calm';
    st.textContent = '*,*::before,*::after{animation:none!important;transition:none!important;scroll-behavior:auto!important}';
    document.head.appendChild(st);
  };
  document.addEventListener('DOMContentLoaded', calm);
  const nowId = () => {
    const a = $('[data-testid="now-playing-widget"] a[href*="/track/"]') || $('[data-testid="context-item-info-title"] a[href*="/track/"]');
    const m = a && (a.getAttribute('href') || '').match(/track\/([A-Za-z0-9]+)/);
    return m ? m[1] : '';
  };
  const playing = () => media && !media.paused;
  const ppBtn = () => $('[data-testid="control-button-playpause"]');
  const play = async id => {
    expect = id; started = false; heard = odd = 0; clicked = Infinity;
    if (location.pathname !== '/track/' + id) { history.pushState({}, '', '/track/' + id); dispatchEvent(new PopStateEvent('popstate', {state: {}})); }
    let btn = null;
    for (let t = 0; t < 12000 && !btn; t += 200) { await sleep(200); if (location.pathname === '/track/' + id) btn = $('[data-testid="action-bar-row"] [data-testid="play-button"]'); }
    if (expect !== id) return;  // un autre titre a été demandé entre-temps
    if (!btn) return giveUp('the song page did not load');
    await sleep(500);
    if (expect !== id) return;
    clicked = performance.now();
    if (nowId() === id && playing()) return;
    btn.click();
  };
  const giveUp = msg => {  // cette chanson ne se lance pas ici : Glass la joue autrement, au lieu de passer à la suivante
    expect = ''; const b = ppBtn(); if (b && playing()) b.click();
    post({t: 'error', cmd: 'play', msg});
  };
  const seek = ms => {
    const inp = $('[data-testid="playback-progressbar"] input[type="range"]');
    if (inp && media && media.duration > 0) {
      const min = +inp.min || 0, max = +inp.max || 0;
      const set = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set;
      set.call(inp, String(min + (max - min) * Math.min(1, ms / 1000 / media.duration)));
      inp.dispatchEvent(new Event('input', {bubbles: true})); inp.dispatchEvent(new Event('change', {bubbles: true}));
    } else if (media) media.currentTime = ms / 1000;
  };
  wv.addEventListener('message', async e => {
    const m = e.data;
    if (!m) return;
    try {
      if (m.cmd === 'play') { tries = 0; want = (m.ms || 0) / 1000; await play(m.id); }
      else if (m.cmd === 'toggle') { const b = ppBtn(); if (b) b.click(); else if (media) media.paused ? media.play() : media.pause(); }
      else if (m.cmd === 'pause' || m.cmd === 'stop') { clicked = Infinity; if (m.cmd === 'stop') expect = ''; if (playing()) { const b = ppBtn(); if (b) b.click(); else media.pause(); } }
      else if (m.cmd === 'seek') seek(m.ms);
      else if (m.cmd === 'volume') { vol = m.v; if (media) media.volume = vol; }
    } catch (err) { post({t: 'error', cmd: m.cmd, msg: String((err && err.message) || err)}); }
  });
  setInterval(() => {
    calm();
    const out = !!$('[data-testid="login-button"]'), inside = !!($('[data-testid="now-playing-bar"]') || $('[data-testid="user-widget-link"]'));
    const ok = !out && inside;
    if ((out || inside) && ok !== auth) { auth = ok; post({t: 'auth', ok}); }
    if (media && Math.abs(media.volume - vol) > 0.01) try { media.volume = vol; } catch (e) {}
    if (!expect) return;
    const cur = nowId(), dur = media && isFinite(media.duration) ? media.duration : 0, pos = media ? media.currentTime : 0, since = performance.now() - clicked;
    // Le site affiche le nouveau titre AVANT de changer le son : l'ancien, resté sur sa fin, ferait croire que le nouveau est déjà fini (et tout serait sauté).
    // Une pub peut aussi passer sous le nom de la chanson : elle n'a pas sa durée.
    const ours = cur === expect && dur > 0 && (!want || Math.abs(dur - want) < 10);
    if (ours && !started && since > 0 && pos < dur - 2) { started = true; from = pos; }
    if (ours && started) {
      odd = 0; from = Math.min(from, pos); heard = pos - from;  // vraiment avancé : la position peut encore être celle de l'ancien son
      post({t: 'state', paused: media.paused, pos: pos * 1000, dur: dur * 1000});
      if (pos >= dur - 0.7) { expect = ''; post({t: 'ended'}); }
    } else if (playing() && (!cur || (cur === expect && !ours && ++odd > 3))) { if (since > 0) clicked = performance.now(); post({t: 'ad'}); }  // une pub joue : on attend
    else if (started && cur && cur !== expect) {  // Spotify est passé au titre suivant tout seul : le nôtre est fini
      if (heard < 5 && want > 15) return giveUp('Spotify played another song');
      expect = ''; const b = ppBtn(); if (b && playing()) b.click();
      post({t: 'ended'});
    } else if (!started && since > 4000 && cur && cur !== expect && playing()) {  // mauvais titre lancé : on réessaie
      if (tries++ < 2) play(expect); else giveUp('Spotify played another song');
    } else if (!started && since > 15000) giveUp('the song did not start');
  }, 500);
})();)JS";

static void stopWebView() { plat::webStop(0); g_wvStarted = g_sdkReady = false; if (!g_spApple && !g_spWeb) g_sp = false; }
static void onSpWeb(const json& j) {  // messages du lecteur web Spotify (Free, g_mx tenu)
    std::string t = jstr(j, "t");
    bool mine = g_sp && g_spWeb;
    if (t == "auth") {
        g_swAuth = j.value("ok", false);
        if (g_swAuth && g_swLogin) { plat::webShow(3, false); g_swLogin = false; g_status = "Spotify connected: real Spotify sound (with Spotify's ads)"; }
    } else if (t == "hidden") g_swLogin = false;
    else if (t == "ad" && mine) { g_status = "Spotify ad... your song comes right after"; g_spT = now(); }
    else if (t == "ended" && mine) g_spEnded = true;
    else if (t == "state" && mine) { if (g_status.rfind("Spotify ad", 0) == 0) g_status.clear(); webState(j); }
    else if (t == "state" && !j.value("paused", true)) swPost({{"cmd", "pause"}});  // démarré en retard : un seul son à la fois
    else if (t == "error" && mine && jstr(j, "cmd") == "play") {
        g_status = "Spotify web player: " + jstr(j, "msg");
        g_sp = g_spWeb = false; g_loading = false;
        if (g_set.source == 0 && g_has) ytPlay(g_cur); else g_failed = true;
    }
}
static void startWebView() { g_wvStarted = true; plat::webStart(0, kPlayerHtml, "", kWebEq, g_set.vol * g_set.vol); }  // thread de la fenêtre
static void stopApple() {
    plat::webStop(1);
    g_amStarted = g_amReady = g_amAuth = g_amLogin = false;
    if (g_spApple) g_sp = false;
    g_lists.erase(std::remove_if(g_lists.begin(), g_lists.end(), [](const List& l) { return l.uri.rfind("am:", 0) == 0; }), g_lists.end());
}
static void startApple() {
    g_amStarted = true;
    plat::webStart(1, "", "https://music.apple.com/", std::string(kAppleJs) + kWebEq, g_set.vol * g_set.vol);
    if (g_amLogin) plat::webShow(1, true);
}

// ---------- images (pochettes, fond flouté) ----------
// Couleurs d'une pochette (calculées sur sa version floutée) : 4 coins + la plus vive.
struct Palette { ImVec4 c[4], vivid, duo[2]; };  // duo : les deux teintes dominantes
struct TexJob { std::string key, src; int size; bool blur; };
struct TexReady { std::string key, src; std::vector<uint8_t> px; int w = 0, h = 0; bool blur = false, clear = false; Palette pal{}; };
static std::deque<TexJob> g_jobs;
static std::vector<TexReady> g_texReady;  // décodées par les threads, envoyées à la carte graphique par la fenêtre
static std::condition_variable g_jobCv;
struct Tex { ImTextureID id = 0; double used = 0, retry = 0; size_t bytes = 0; int fails = 0; };  // used : dernière image où elle a été demandée ; retry : heure du prochain essai après un échec
static std::map<std::string, Tex> g_tex;
static size_t g_texBytes = 0;  // mémoire graphique prise par les images
static double g_frameT = 0;    // heure de la dernière image de la fenêtre
static std::map<std::string, ImVec2> g_texDim;  // taille en pixels de chaque texture chargée
static std::set<std::string> g_texClear;        // images avec des coins transparents (logo arrondi) : pas d'ombre carrée dessous
static std::map<std::string, Palette> g_pal;

static void boxBlur(std::vector<uint8_t>& p, int w, int h, int r) {
    std::vector<uint8_t> t(p.size());
    for (int pass = 0; pass < 6; pass++, p.swap(t)) {  // 3 passes horizontales + 3 verticales ≈ flou gaussien
        bool hz = pass % 2 == 0;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 4; c++) {
            int s = 0;
            for (int k = -r; k <= r; k++) s += hz ? p[(y * w + std::clamp(x + k, 0, w - 1)) * 4 + c] : p[(std::clamp(y + k, 0, h - 1) * w + x) * 4 + c];
            t[(y * w + x) * 4 + c] = (uint8_t)(s / (2 * r + 1));
        }
    }
}

static Palette palette(const std::vector<uint8_t>& px, int tw, int th) {
    Palette pal{};
    float best = -1;
    for (int q = 0; q < 4; q++) {  // moyenne de chaque quart de l'image
        float r = 0, g = 0, b = 0; int n = 0;
        for (int y = (q / 2) * th / 2; y < (q / 2 + 1) * th / 2; y++) for (int x = (q % 2) * tw / 2; x < (q % 2 + 1) * tw / 2; x++, n++) {
            r += px[(y * tw + x) * 4]; g += px[(y * tw + x) * 4 + 1]; b += px[(y * tw + x) * 4 + 2];
        }
        n = std::max(n, 1);
        pal.c[q] = {r / n / 255, g / n / 255, b / n / 255, 1};
        float mx = std::max({pal.c[q].x, pal.c[q].y, pal.c[q].z}), mn = std::min({pal.c[q].x, pal.c[q].y, pal.c[q].z});
        if (mx - mn > best) { best = mx - mn; pal.vivid = pal.c[q]; }
    }
    // couleur d'accent lisible : on pousse la saturation et la luminosité
    ImVec4& v = pal.vivid;
    float mx = std::max({v.x, v.y, v.z, 0.01f}), mn = std::min({v.x, v.y, v.z});
    auto boost = [&](float c) { return std::clamp((c - mn) / std::max(mx - mn, 0.05f) * 0.75f + 0.25f, 0.f, 1.f); };
    v = {boost(v.x), boost(v.y), boost(v.z), 1};
    return pal;
}

// Les deux teintes qui dominent une pochette (avant le flou, qui les mélangerait) : rose et bleu, par exemple.
static void duoColors(const std::vector<uint8_t>& px, ImVec4 out[2]) {
    const int N = 24;
    float w[N] = {}, rgb[N][3] = {}, total = 0;
    for (size_t i = 0; i + 3 < px.size(); i += 4) {
        float r = px[i] / 255.f, g = px[i + 1] / 255.f, b = px[i + 2] / 255.f, h, s, v;
        ImGui::ColorConvertRGBtoHSV(r, g, b, h, s, v);
        if (s < 0.2f || v < 0.15f) continue;  // gris et noir : pas une teinte
        int k = std::min(N - 1, (int)(h * N));
        float q = s * v;
        w[k] += q; rgb[k][0] += r * q; rgb[k][1] += g * q; rgb[k][2] += b * q; total += q;
    }
    out[0] = {1, 1, 1, 1}; out[1] = {0.6f, 0.6f, 0.65f, 1};
    if (total < px.size() / 4 * 0.01f) return;  // pochette en noir et blanc
    auto sum = [&](int k) { return w[(k + N - 1) % N] + w[k] + w[(k + 1) % N]; };
    auto pick = [&](int k) {  // moyenne de la teinte et de ses voisines, assez vive pour se voir sur le noir
        float c[3] = {}, h, s, v, t = std::max(sum(k), 1e-6f);
        for (int d = -1; d <= 1; d++) for (int j = 0; j < 3; j++) c[j] += rgb[(k + d + N) % N][j] / t;
        ImGui::ColorConvertRGBtoHSV(c[0], c[1], c[2], h, s, v);
        ImVec4 o{0, 0, 0, 1};
        ImGui::ColorConvertHSVtoRGB(h, std::clamp(s * 1.1f, 0.35f, 0.95f), std::max(v, 0.9f), o.x, o.y, o.z);
        return o;
    };
    int a = 0, b = -1;
    for (int k = 1; k < N; k++) if (sum(k) > sum(a)) a = k;
    for (int k = 0; k < N; k++) {
        int d = std::abs(k - a);
        if (std::min(d, N - d) >= 3 && (b < 0 || sum(k) > sum(b))) b = k;  // au moins 45° d'écart
    }
    out[0] = pick(a);
    if (sum(b) > sum(a) * 0.06f) out[1] = pick(b);
    else out[1] = {out[0].x * 0.45f + 0.5f, out[0].y * 0.45f + 0.5f, out[0].z * 0.45f + 0.5f, 1};  // une seule teinte : sa version pâle
}

// Coupe le bord transparent d'une image (logo, icône PNG) : sinon le fond se voit autour, en second carré.
static bool cropClear(std::vector<uint8_t>& px, int& w, int& h) {  // true : il reste de la transparence (coins arrondis)
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        if (px[(y * w + x) * 4 + 3] > 8) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    if (x1 < 0) return false;  // tout transparent
    int nw = x1 - x0 + 1, nh = y1 - y0 + 1;
    std::vector<uint8_t> out((size_t)nw * nh * 4);
    for (int y = 0; y < nh; y++) memcpy(&out[(size_t)y * nw * 4], &px[((size_t)(y + y0) * w + x0) * 4], (size_t)nw * 4);
    px.swap(out); w = nw; h = nh;
    return px[3] < 250 || px[(size_t)(w - 1) * 4 + 3] < 250 || px[(size_t)(h - 1) * w * 4 + 3] < 250 || px.back() < 250;  // un coin transparent
}

static void texWorker() {
    for (;;) {
        TexJob j;
        {
            std::unique_lock lk(g_mx);
            g_jobCv.wait(lk, [] { return !g_jobs.empty(); });
            j = g_jobs.back(); g_jobs.pop_back();  // le plus récent d'abord = ce qui est à l'écran
            if (auto it = g_tex.find(j.key); it != g_tex.end() && !it->second.id && g_frameT - it->second.used > 3) { g_tex.erase(it); continue; }  // passée hors de l'écran avant d'être chargée : inutile
        }
        TexReady r{j.key, j.src};
        r.blur = j.blur;
        if (!plat::decodeImage(j.src, j.size, r.px, r.w, r.h)) r.px.clear();
        else if (!j.blur) r.clear = cropClear(r.px, r.w, r.h);
        else {
            ImVec4 duo[2];
            duoColors(r.px, duo);
            boxBlur(r.px, r.w, r.h, std::max(2, std::max(r.w, r.h) / 14));
            r.pal = palette(r.px, r.w, r.h);
            std::copy(duo, duo + 2, r.pal.duo);
        }
        { std::lock_guard lk(g_mx); g_texReady.push_back(std::move(r)); }
        wake();
    }
}

static void uploadTextures() {  // g_mx tenu, thread de la fenêtre
    for (auto& r : g_texReady) {
        Tex& t = g_tex[r.key];
        if (r.px.empty()) {  // échec (hors ligne...) : pochette par défaut, nouvel essai dans 30 s, 1 min, 2 min...
            if (r.src.rfind("http", 0) == 0 && t.fails < 6) t.retry = now() + (30 << t.fails++);
            continue;
        }
        plat::freeTexture(t.id);
        t.id = plat::makeTexture(r.px.data(), r.w, r.h);
        g_texBytes += r.px.size() - t.bytes;
        t.bytes = r.px.size(); t.fails = 0; t.retry = 0;
        g_texDim[r.key] = {(float)r.w, (float)r.h};
        if (r.clear) g_texClear.insert(r.key);
        if (r.blur) g_pal[r.src] = r.pal;
    }
    g_texReady.clear();
    static double last = 0;  // trop d'images gardées : on libère celles qui ne sont plus à l'écran, la plus ancienne d'abord
    if (g_texBytes < (96u << 20) || now() - last < 2) return;
    last = now();
    std::vector<std::pair<double, std::string>> old;
    for (auto& [k, t] : g_tex) if (t.id && g_frameT - t.used > 30) old.push_back({t.used, k});
    std::sort(old.begin(), old.end());
    for (auto& [u, k] : old) {
        if (g_texBytes < (64u << 20)) break;
        Tex& t = g_tex[k];
        plat::freeTexture(t.id);
        g_texBytes -= t.bytes;
        g_texDim.erase(k); g_tex.erase(k);
    }
}

static ImTextureID tex(const std::string& src, int size, bool blur = false) {  // g_mx tenu ; 0 tant que pas chargé
    if (src.empty()) return 0;
    std::string key = src + "|" + std::to_string(size) + (blur ? "b" : "");
    auto [it, fresh] = g_tex.try_emplace(std::move(key));
    Tex& t = it->second;
    t.used = now();
    if (fresh || (t.retry > 0 && t.used > t.retry)) {
        t.retry = 0;
        g_jobs.push_back({it->first, src, size, blur});
        g_jobCv.notify_one();
    }
    return t.id;
}

// ---------- UI ----------
static ImVec4 g_accLive{0.12f, 0.84f, 0.38f, 1};  // couleur d'accent affichée (glisse vers la cible)
static ImVec4 acc() { return g_accLive; }
static ImU32 accU() { return ImGui::GetColorU32(acc()); }
static ImFont *g_bold, *g_icons;
#ifdef _WIN32  // icônes Segoe MDL2 Assets
static const char *I_PLAY = u8"\uE768", *I_PAUSE = u8"\uE769", *I_PREV = u8"\uE892", *I_NEXT = u8"\uE893",
                  *I_SHUFFLE = u8"\uE8B1", *I_REPEAT1 = u8"\uE8ED", *I_VOL = u8"\uE767", *I_ADD = u8"\uE710",
                  *I_NOTE = u8"\uEC4F", *I_HEART = u8"\uEB52", *I_HEART_O = u8"\uEB51", *I_FOLDER = u8"\uE8D6", *I_MIN = u8"\uE921",
                  *I_MAX = u8"\uE922", *I_RESTORE = u8"\uE923", *I_CLOSE = u8"\uE8BB", *I_GEAR = u8"\uE713",
                  *I_LYRICS = u8"\uE720", *I_QUEUE = u8"\uE8FD", *I_MORE = u8"\uE712", *I_EDIT = u8"\uE70F",
                  *I_MINI = u8"\uE73F", *I_EXPAND = u8"\uE740", *I_SEARCH = u8"\uE721", *I_HISTORY = u8"\uE81C", *I_LIST = u8"\uE8A4", *I_DOWNLOAD = u8"\uE896", *I_HOME = u8"\uE80F", *I_STATS = u8"\uE9D2", *I_BACK = u8"\uE72B", *I_FWD = u8"\uE72A", *I_PERSON = u8"\uE77B";
#else  // icônes Material Icons (fournies avec Glass.app)
static const char *I_PLAY = u8"\uE037", *I_PAUSE = u8"\uE034", *I_PREV = u8"\uE045", *I_NEXT = u8"\uE044",
                  *I_SHUFFLE = u8"\uE043", *I_REPEAT1 = u8"\uE041", *I_VOL = u8"\uE050", *I_ADD = u8"\uE145",
                  *I_NOTE = u8"\uE405", *I_HEART = u8"\uE87D", *I_HEART_O = u8"\uE87E", *I_FOLDER = u8"\uE2C7", *I_MIN = u8"\uE931",
                  *I_MAX = u8"\uE3C6", *I_RESTORE = u8"\uE3E0", *I_CLOSE = u8"\uE5CD", *I_GEAR = u8"\uE8B8",
                  *I_LYRICS = u8"\uE029", *I_QUEUE = u8"\uE03D", *I_MORE = u8"\uE5D3", *I_EDIT = u8"\uE3C9",
                  *I_MINI = u8"\uE911", *I_EXPAND = u8"\uF1CE", *I_SEARCH = u8"\uE8B6", *I_HISTORY = u8"\uE889", *I_LIST = u8"\uE896", *I_DOWNLOAD = u8"\uF090", *I_HOME = u8"\uE88A", *I_STATS = u8"\uE24B", *I_BACK = u8"\uE5C4", *I_FWD = u8"\uE5C8", *I_PERSON = u8"\uE7FD";
#endif

static ImU32 col(float r, float g, float b, float a = 1) { return ImGui::GetColorU32(ImVec4{r, g, b, a}); }

static std::string fmtTime(double ms) {
    int s = ms > 0 ? (int)(ms / 1000) : 0;
    char b[16]; snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}

// Texte coupé avec "…" s'il dépasse maxW.
static void textAt(ImDrawList* dl, ImVec2 p, float maxW, ImU32 c, const std::string& s, ImFont* f = nullptr, float size = 0) {
    if (!f) f = ImGui::GetFont();
    size = size ? size * S * g_set.textScale : ImGui::GetFontSize();
    const char *b = s.c_str(), *e = b + s.size();
    if (f->CalcTextSizeA(size, FLT_MAX, 0, b, e).x <= maxW) { dl->AddText(f, size, p, c, b, e); return; }
    float ell = f->CalcTextSizeA(size, FLT_MAX, 0, "…").x;
    size_t lo = 0, hi = s.size();  // recherche par dichotomie de la plus longue partie qui tient (appelé à chaque image)
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (f->CalcTextSizeA(size, FLT_MAX, 0, b, b + mid).x + ell <= maxW) lo = mid; else hi = mid - 1;
    }
    while (lo > 0 && lo < s.size() && (s[lo] & 0xC0) == 0x80) lo--;  // pas au milieu d'un caractère UTF-8
    std::string t(b, b + lo); t += "…";
    dl->AddText(f, size, p, c, t.c_str());
}

static void iconAt(ImDrawList* dl, ImVec2 center, const char* icon, float size, ImU32 c) {
    ImVec2 ts = g_icons->CalcTextSizeA(size, FLT_MAX, 0, icon);
    dl->AddText(g_icons, size, center - ts * 0.5f, c, icon);
}

static void coverAt(ImDrawList* dl, const std::string& img, const std::string& uri, ImVec2 p, float sz, float round) {
    round = std::min(round, g_set.rounding * S * 0.7f);
    if (ImTextureID t = tex(img, sz > 120 * S ? 300 : 96)) { dl->AddImageRounded(t, p, p + ImVec2{sz, sz}, {0, 0}, {1, 1}, IM_COL32_WHITE, round); return; }
    bool liked = uri == "spotify:collection" || uri == "glass:favoris", local = uri == "local", recent = uri == "glass:recent", own = uri.rfind("glass:", 0) == 0;
    auto shade = [](float dh, float v) {  // teinte du thème, décalée pour distinguer les listes
        float h, s, b, r, g, bl;
        ImGui::ColorConvertRGBtoHSV(acc().x, acc().y, acc().z, h, s, b);
        ImGui::ColorConvertHSVtoRGB(fmodf(h + dh + 1, 1), s, v, r, g, bl);
        return col(r, g, bl);
    };
    ImU32 a = liked ? shade(0, 0.8f) : local ? shade(0.08f, 0.65f) : recent ? shade(-0.08f, 0.65f) : own ? shade(0, 0.5f) : col(1, 1, 1, 0.08f);
    dl->AddRectFilled(p, p + ImVec2{sz, sz}, a, round);
    iconAt(dl, p + ImVec2{sz, sz} * 0.5f, liked ? I_HEART : local ? I_FOLDER : recent ? I_HISTORY : own ? I_LIST : I_NOTE, sz * 0.4f, col(1, 1, 1, 0.9f));
}

// Valeur animée vers une cible, gardée par ImGui pour chaque élément ; demande des images tant qu'elle bouge.
static void glow(ImDrawList* dl, ImVec2 c, float r, ImVec4 col, float alpha);
static float animTo(ImGuiID id, float target, float speed = 14) {
    ImGuiStorage* st = ImGui::GetStateStorage();
    float v = st->GetFloat(id, target);
    if (!g_set.animations || std::fabs(target - v) < 0.01f) v = target;
    else { v += (target - v) * std::min(1.f, ImGui::GetIO().DeltaTime * speed); g_anim = true; }
    st->SetFloat(id, v);
    return v;
}

static bool iconBtn(const char* id, const char* icon, float size, bool active = false) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool r = ImGui::InvisibleButton("##b", {size, size});
    bool hov = ImGui::IsItemHovered();
    float hv = animTo(ImGui::GetID("##hv"), hov ? 1.f : 0.f), pr = animTo(ImGui::GetID("##pr"), ImGui::IsItemActive() ? 0.85f : 1.f, 20);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c = p + ImVec2{size, size} * 0.5f;
    if (hv > 0) dl->AddCircleFilled(c, size * 0.5f * (0.7f + 0.3f * hv), col(1, 1, 1, 0.09f * hv));
    if (active && g_set.neon > 0) glow(dl, c, size * 0.55f, acc(), 0.25f * g_set.neon);
    iconAt(dl, c, icon, size * 0.42f * pr, active ? accU() : col(1, 1, 1, 0.72f + 0.28f * hv));
    if (active) dl->AddCircleFilled(p + ImVec2{size * 0.5f, size - 2 * S}, 2 * S, accU());
    ImGui::PopID();
    return r;
}

static bool shuffleBtn(const char* id, float size) {  // une étoile en plus pour le smart shuffle
    ImVec2 c = ImGui::GetCursorScreenPos() + ImVec2{size * 0.8f, size * 0.24f};
    bool r = iconBtn(id, I_SHUFFLE, size, g_shuffle);
    ImGui::SetItemTooltip("%s", g_smart ? "Smart shuffle: every 3 songs, one in the same style that isn't in this playlist" : g_shuffle ? "Shuffle on (click again for smart shuffle)" : "Shuffle");
    if (g_smart) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float a = size * 0.15f, b = a * 0.28f;
        dl->AddQuadFilled(c - ImVec2{0, a}, c + ImVec2{b, 0}, c + ImVec2{0, a}, c - ImVec2{b, 0}, accU());
        dl->AddQuadFilled(c - ImVec2{a, 0}, c - ImVec2{0, b}, c + ImVec2{a, 0}, c + ImVec2{0, b}, accU());
    }
    return r;
}

static bool playBtn(const char* id, float size, bool playing, ImU32 bg, ImU32 fg) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos(), c = p + ImVec2{size, size} * 0.5f;
    bool r = ImGui::InvisibleButton("##p", {size, size});
    float k = animTo(ImGui::GetID("##k"), ImGui::IsItemActive() ? 0.92f : ImGui::IsItemHovered() ? 1.06f : 1.f, 18);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (g_set.neon > 0) glow(dl, c, size * 0.95f * k, acc(), 0.35f * g_set.neon);  // halo néon
    dl->AddCircleFilled(c, size * 0.5f * k, bg);
    iconAt(dl, c + ImVec2{playing ? 0 : size * 0.03f, 0}, playing ? I_PAUSE : I_PLAY, size * 0.38f, fg);
    ImGui::PopID();
    return r;
}

// Barre fine façon Spotify/Apple ; renvoie true quand on relâche.
static bool scrub(const char* id, float* v, float maxv, float w, float wheelStep = 0) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = 16 * S;
    ImGui::InvisibleButton(id, {w, h});
    bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (ImGui::IsItemActive()) *v = std::clamp((ImGui::GetIO().MousePos.x - p.x) / w, 0.f, 1.f) * maxv;
    float wheel = ImGui::IsItemHovered() ? ImGui::GetIO().MouseWheel : 0;
    if (wheelStep > 0 && wheel != 0) { *v = std::clamp(*v + wheel * wheelStep * maxv, 0.f, maxv); return true; }
    float f = maxv > 0 ? std::clamp(*v / maxv, 0.f, 1.f) : 0, y = p.y + h / 2, th = (hov ? 6 : 4) * S;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({p.x, y - th / 2}, {p.x + w, y + th / 2}, col(1, 1, 1, 0.18f), th);
    if (g_set.neon > 0 && f > 0) for (int i = 3; i >= 1; i--) dl->AddRectFilled({p.x, y - th / 2 - i * 2 * S}, {p.x + w * f, y + th / 2 + i * 2 * S}, ImGui::GetColorU32(ImVec4{acc().x, acc().y, acc().z, 0.08f * g_set.neon}), th + i * 2 * S);
    dl->AddRectFilled({p.x, y - th / 2}, {p.x + w * f, y + th / 2}, hov || g_set.neon > 0 ? accU() : col(1, 1, 1, 0.92f), th);
    if (hov) dl->AddCircleFilled({p.x + w * f, y}, 7 * S, IM_COL32_WHITE);
    return ImGui::IsItemDeactivated();
}

static ImVec4 scale(ImVec4 c, float k) { return {c.x * k, c.y * k, c.z * k, c.w}; }

// Halo doux : disques concentriques presque transparents (pas de shader, coût négligeable).
static ImTextureID g_glowTex;  // dégradé radial blanc → transparent, créé une fois : halos lisses en un seul rectangle

static void makeGlowTexture() {
    const int N = 128;
    std::vector<uint8_t> px(N * N * 4, 255);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        float d = std::min(1.f, std::hypot(x - N / 2 + 0.5f, y - N / 2 + 0.5f) / (N / 2));
        float a = (1 - d) * (1 - d) * (1 - d);  // décroissance douce, sans bord
        px[(y * N + x) * 4 + 3] = (uint8_t)(a * 255);
    }
    g_glowTex = plat::makeTexture(px.data(), N, N);
}

static void glow(ImDrawList* dl, ImVec2 c, float r, ImVec4 col, float alpha) {
    if (g_glowTex) dl->AddImage(g_glowTex, c - ImVec2{r, r}, c + ImVec2{r, r}, {0, 0}, {1, 1}, ImGui::GetColorU32(ImVec4{col.x, col.y, col.z, std::min(1.f, alpha)}));
}

// Contour néon : traits de plus en plus larges et transparents autour d'un rectangle arrondi.
static void neonRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float round, float amt) {
    if (amt <= 0) return;
    ImVec4 c = acc();
    for (int i = 6; i >= 1; i--) {
        float e = i * 2.2f * S;
        dl->AddRect(a - ImVec2{e, e}, b + ImVec2{e, e}, ImGui::GetColorU32(ImVec4{c.x, c.y, c.z, amt * 0.045f * (7 - i)}), round + e, 0, 2.5f * S);
    }
    dl->AddRect(a, b, ImGui::GetColorU32(ImVec4{c.x, c.y, c.z, 0.55f * amt + 0.15f}), round, 0, 1.2f * S);
}

// Couleur d'accent : celle des réglages, ou la plus vive de la pochette (glisse en douceur).
static void updateAccent() {
    ImVec4 target{g_set.accent[0], g_set.accent[1], g_set.accent[2], 1};
    if (g_set.accentAuto && g_has) {
        tex(g_cur.image, 64, true);
        if (auto it = g_pal.find(g_cur.image); it != g_pal.end()) target = it->second.vivid;
    }
    ImVec4& c = g_accLive;
    float k = g_set.animations ? std::min(1.f, ImGui::GetIO().DeltaTime * 5) : 1.f, d = std::fabs(c.x - target.x) + std::fabs(c.y - target.y) + std::fabs(c.z - target.z);
    if (d < 0.003f) c = target;
    else { c = {c.x + (target.x - c.x) * k, c.y + (target.y - c.y) * k, c.z + (target.z - c.z) * k, 1}; g_anim = true; }
    ImVec4* sc = ImGui::GetStyle().Colors;
    sc[ImGuiCol_SliderGrab] = sc[ImGuiCol_CheckMark] = sc[ImGuiCol_DragDropTarget] = c;
    sc[ImGuiCol_TextSelectedBg] = ImVec4{c.x, c.y, c.z, 0.35f};
}

static double bgTime() { static const double t0 = now(); return now() - t0; }  // horloge des fonds : celle d'ImGui s'arrête quand la fenêtre est cachée, pas le bureau
struct Particle { float x, y, speed, sway, phase, rot, spin, size; };

static void petal(ImDrawList* dl, ImVec2 c, float s, float rot, float flip, ImU32 col) {
    static const ImVec2 shape[] = {{0, 0.95f}, {0.5f, 0.25f}, {0.48f, -0.5f}, {0.18f, -0.85f}, {0, -0.62f}, {-0.18f, -0.85f}, {-0.48f, -0.5f}, {-0.5f, 0.25f}};
    ImVec2 pts[8];
    float cs = cosf(rot), sn = sinf(rot);
    for (int i = 0; i < 8; i++) {
        float x = shape[i].x * s * flip, y = shape[i].y * s;  // flip : le pétale tourne sur lui-même
        pts[i] = {c.x + x * cs - y * sn, c.y + x * sn + y * cs};
    }
    dl->AddConvexPolyFilled(pts, 8, col);
}

// Citrouille : 3 côtes, tige, visage ; lit = bougie allumée (visage lumineux et halo).
static void pumpkin(ImDrawList* dl, ImVec2 c, float r, float rot, bool lit = false) {
    float cs = cosf(rot), sn = sinf(rot);
    auto at = [&](float x, float y) { return ImVec2{c.x + (x * cs - y * sn) * r, c.y + (x * sn + y * cs) * r}; };
    if (lit) glow(dl, c, r * 3.4f, ImVec4{1.f, 0.45f, 0.08f, 1}, 0.5f);
    ImU32 side = col(0.80f, 0.33f, 0.04f), face = lit ? col(1.f, 0.84f, 0.38f) : col(0.22f, 0.07f, 0.f, 0.95f);
    dl->AddEllipseFilled(at(-0.38f, 0), {0.62f * r, 0.78f * r}, side, rot);
    dl->AddEllipseFilled(at(0.38f, 0), {0.62f * r, 0.78f * r}, side, rot);
    dl->AddEllipseFilled(at(0, 0), {0.58f * r, 0.84f * r}, col(0.98f, 0.5f, 0.08f), rot);
    dl->AddQuadFilled(at(-0.1f, -0.72f), at(0.1f, -0.72f), at(0.18f, -1.1f), at(-0.02f, -1.12f), col(0.28f, 0.42f, 0.14f));
    dl->AddTriangleFilled(at(-0.44f, -0.06f), at(-0.12f, -0.06f), at(-0.28f, -0.34f), face);
    dl->AddTriangleFilled(at(0.12f, -0.06f), at(0.44f, -0.06f), at(0.28f, -0.34f), face);
    dl->AddQuadFilled(at(-0.46f, 0.18f), at(0.46f, 0.18f), at(0.26f, 0.5f), at(-0.26f, 0.5f), face);
}

static void bat(ImDrawList* dl, ImVec2 c, float s, float flap, ImU32 k) {  // chauve-souris ; flap -1..1 = battement d'ailes
    float w = flap * 0.55f * s;
    dl->AddEllipseFilled(c, {0.2f * s, 0.3f * s}, k);
    for (float d : {-1.f, 1.f}) {
        dl->AddTriangleFilled(c + ImVec2{d * 0.16f * s, -0.2f * s}, c + ImVec2{d * 0.03f * s, -0.26f * s}, c + ImVec2{d * 0.15f * s, -0.46f * s}, k);
        ImVec2 wing[] = {c + ImVec2{d * 0.12f * s, -0.12f * s}, c + ImVec2{d * 0.62f * s, -0.28f * s + w}, c + ImVec2{d * 1.15f * s, -0.08f * s + w * 1.4f},
                         c + ImVec2{d * 0.92f * s, 0.1f * s + w}, c + ImVec2{d * 0.68f * s, 0.02f * s + w * 0.8f}, c + ImVec2{d * 0.42f * s, 0.18f * s + w * 0.5f}, c + ImVec2{d * 0.12f * s, 0.12f * s}};
        dl->AddConcavePolyFilled(wing, 7, k);
    }
}

static void deadBranch(ImDrawList* dl, ImVec2 p, float len, float ang, float w, int depth, std::mt19937& rng, ImU32 k) {
    ImVec2 q{p.x + cosf(ang) * len, p.y + sinf(ang) * len};
    dl->AddLine(p, q, k, w);
    if (!depth) return;
    std::uniform_real_distribution<float> d(-0.22f, 0.22f);
    deadBranch(dl, q, len * 0.74f, ang - 0.5f + d(rng), w * 0.66f, depth - 1, rng, k);
    deadBranch(dl, q, len * 0.66f, ang + 0.42f + d(rng), w * 0.66f, depth - 1, rng, k);
}

// Toile d'araignée posée dans un coin c ; d = vers l'intérieur de la fenêtre (±1, ±1).
static void cobweb(ImDrawList* dl, ImVec2 c, ImVec2 d, float R, ImU32 k) {
    const int spokes = 7, rings = 6;
    auto at = [&](int s, float r) { float t = s * 1.5708f / (spokes - 1); return ImVec2{c.x + d.x * cosf(t) * r, c.y + d.y * sinf(t) * r}; };
    for (int s = 0; s < spokes; s++) dl->AddLine(c, at(s, R), k, S);
    for (int i = 1; i <= rings; i++)
        for (int s = 0; s + 1 < spokes; s++) {
            float r = R * (i - 0.15f * (s % 2)) / rings;
            ImVec2 p = at(s, r), q = at(s + 1, r), m = (p + q) * 0.5f;
            dl->AddBezierQuadratic(p, m + (c - m) * 0.14f, q, k, S);  // le fil pend vers le coin
        }
}

static void spider(ImDrawList* dl, ImVec2 c, float s, ImU32 k) {
    dl->AddCircleFilled(c, s * 0.5f, k, 16);
    dl->AddCircleFilled(c + ImVec2{0, -s * 0.6f}, s * 0.3f, k, 12);
    for (float d : {-1.f, 1.f})
        for (int i = 0; i < 4; i++) {
            ImVec2 o = c + ImVec2{0, (i - 1.5f) * s * 0.22f}, kn = o + ImVec2{d * s * 0.8f, -s * 0.4f + i * s * 0.12f};
            dl->AddLine(o, kn, k, 1.5f * S);
            dl->AddLine(kn, kn + ImVec2{d * s * 0.3f, s * (0.5f + i * 0.1f)}, k, 1.5f * S);
        }
}

// Fond « Nuit d'Halloween » : ciel étoilé, lune, collines, arbre mort, citrouilles allumées. Fixe : rien à calculer au repos.
static void halloweenNight(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    float W = b.x - a.x, H = b.y - a.y, M = std::min(W, H);
    dl->AddRectFilledMultiColor(a, b, col(0.035f, 0.02f, 0.08f), col(0.05f, 0.02f, 0.10f), col(0.19f, 0.06f, 0.09f), col(0.15f, 0.05f, 0.11f));
    glow(dl, {a.x + W * 0.55f, b.y}, std::max(W, H) * 0.55f, ImVec4{1.f, 0.4f, 0.08f, 1}, 0.3f);  // lueur orange à l'horizon
    std::mt19937 rng{31};
    std::uniform_real_distribution<float> u(0, 1);
    for (int i = 0; i < 90; i++) {  // étoiles
        ImVec2 p{a.x + u(rng) * W, a.y + u(rng) * u(rng) * H * 0.75f};
        dl->AddCircleFilled(p, (0.5f + u(rng)) * S, col(1, 0.95f, 0.9f, 0.15f + 0.55f * u(rng)), 6);
    }
    ImVec2 m{a.x + W * 0.78f, a.y + H * 0.2f};
    float r = M * 0.075f;
    glow(dl, m, r * 7, ImVec4{1.f, 0.85f, 0.6f, 1}, 0.3f);
    glow(dl, m, r * 2.6f, ImVec4{1.f, 0.92f, 0.75f, 1}, 0.55f);
    dl->AddCircleFilled(m, r, col(1.f, 0.95f, 0.84f), 64);
    dl->AddCircleFilled(m + ImVec2{-0.32f * r, -0.22f * r}, 0.22f * r, col(0.9f, 0.84f, 0.72f, 0.55f), 24);
    dl->AddCircleFilled(m + ImVec2{0.28f * r, 0.3f * r}, 0.16f * r, col(0.9f, 0.84f, 0.72f, 0.5f), 24);
    dl->AddCircleFilled(m + ImVec2{0.36f * r, -0.36f * r}, 0.09f * r, col(0.9f, 0.84f, 0.72f, 0.45f), 16);
    ImU32 silk = col(0.88f, 0.86f, 0.96f, 0.3f);
    cobweb(dl, {b.x, a.y}, {-1, 1}, M * 0.3f, silk);
    cobweb(dl, a, {1, 1}, M * 0.22f, silk);
    ImVec2 sp = m + ImVec2{-0.25f * r, 0.3f * r};  // araignée suspendue devant la lune
    dl->AddLine({sp.x, a.y}, sp, silk, S);
    spider(dl, sp, r * 0.28f, col(0.04f, 0.015f, 0.06f));
    auto hill = [&](float base, float amp, float f1, float f2, ImU32 c) {
        std::vector<ImVec2> pts;
        for (int i = 0; i <= 48; i++) {
            float x = i / 48.f;
            pts.push_back({a.x + x * W, b.y - H * base - H * amp * (sinf(x * f1 + 1.3f) * 0.6f + sinf(x * f2) * 0.4f)});
        }
        pts.push_back(b); pts.push_back({a.x, b.y});
        dl->AddConcavePolyFilled(pts.data(), (int)pts.size(), c);
        return pts;
    };
    hill(0.27f, 0.05f, 5.f, 11.f, col(0.09f, 0.035f, 0.11f));  // au-dessus de la barre du lecteur
    ImU32 ink = col(0.025f, 0.01f, 0.04f);
    auto near = hill(0.18f, 0.035f, 3.f, 8.f, ink);
    auto ground = [&](float x) { return near[(int)(x * 48)].y; };
    deadBranch(dl, {a.x + W * 0.1f, ground(0.1f) + 4 * S}, H * 0.1f, -1.6f, 8 * S, 6, rng, ink);
    pumpkin(dl, {a.x + W * 0.6f, ground(0.6f) - 10 * S}, 14 * S, -0.08f, true);
    pumpkin(dl, {a.x + W * 0.66f, ground(0.66f) - 7 * S}, 9 * S, 0.12f, true);
    pumpkin(dl, {a.x + W * 0.88f, ground(0.88f) - 13 * S}, 18 * S, 0.05f, true);
}

static void atField(ImDrawList* dl, ImVec2 a, ImVec2 b);
static void geassField(ImDrawList* dl, ImVec2 a, ImVec2 b);
static void getsugaField(ImDrawList* dl, ImVec2 a, ImVec2 b);
static void jigokuchoField(ImDrawList* dl, ImVec2 a, ImVec2 b);
static void drawParticles(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_set.particles) return;
    if (g_set.particles == 5) { atField(dl, a, b); return; }
    if (g_set.particles == 8) { getsugaField(dl, a, b); return; }
    if (g_set.particles == 9) { jigokuchoField(dl, a, b); return; }
    if (g_set.particles == 6) geassField(dl, a, b);  // puis des plumes rouges (ci-dessous)
    static std::vector<Particle> ps;
    static std::mt19937 rng{7};
    static double last = bgTime();
    auto rnd = [](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    size_t want = g_set.particles >= 6 ? (g_mini ? 6 : 16) : g_mini ? 12 : 34;
    while (ps.size() < want) ps.push_back({rnd(0, 1), rnd(-0.1f, 1), rnd(0.035f, 0.08f), rnd(0.01f, 0.05f), rnd(0, 6.28f), rnd(0, 6.28f), rnd(-1.4f, 1.4f), rnd(5, 9.5f)});
    ps.resize(want);
    double t = bgTime();
    float dt = (float)std::min(0.1, t - last), W = b.x - a.x, H = b.y - a.y;
    last = t;
    for (auto& p : ps) {
        p.phase += dt; p.rot += p.spin * dt;
        if (g_set.particles == 4 && &p - ps.data() < 3) {  // Halloween : 3 chauves-souris traversent le ciel
            p.x += p.speed * 0.45f * dt;
            if (p.x > 1.1f) { p.x = -0.1f; p.y = rnd(0.08f, 0.45f); }
            ImVec2 c{a.x + p.x * W, a.y + (p.y + sinf(p.phase * 1.1f) * 0.025f) * H};
            bat(dl, c, (10 + p.size) * S * (g_mini ? 0.6f : 1.f), sinf(p.phase * 9), col(0.01f, 0.f, 0.02f, 0.9f));
            continue;
        }
        if (g_set.particles == 3 || g_set.particles == 4) p.y -= p.speed * 0.25f * dt;  // lucioles et braises montent doucement
        else p.y += p.speed * (g_set.particles >= 6 ? 0.5f : 1.f) * dt;                   // plumes et pièces d'échecs : chute lente
        if (p.y > 1.05f) { p.y = -0.05f; p.x = rnd(0, 1); }
        if (p.y < -0.05f) { p.y = 1.05f; p.x = rnd(0, 1); }
        ImVec2 c{a.x + (p.x + sinf(p.phase * 0.8f) * p.sway) * W, a.y + p.y * H};
        float sz = p.size * S * (g_mini ? 0.8f : 1.f);
        if (g_set.particles == 1) petal(dl, c, sz, p.rot, cosf(p.phase * 1.7f), col(1.f, 0.74f, 0.84f, 0.8f));
        else if (g_set.particles == 2) dl->AddCircleFilled(c, sz * 0.32f, col(1, 1, 1, 0.7f));
        else if (g_set.particles == 6) dl->AddEllipseFilled(c, {sz * 0.28f, sz * 0.9f}, col(1.f, 0.24f, 0.4f, 0.55f), p.rot * 0.3f + sinf(p.phase) * 0.6f);  // plume
        else if (g_set.particles == 7) {  // pièces d'échecs noires et blanches, halo rouge pour les noires
            static const char* pieces[] = {u8"\u265A", u8"\u265B", u8"\u265C", u8"\u265D", u8"\u265E", u8"\u265F", u8"\u2654", u8"\u2655", u8"\u2656", u8"\u2657", u8"\u2658", u8"\u2659"};
            int i = (int)(&p - ps.data()) % 12;
            float fs = sz * 6.f;
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, pieces[i]);
            if (i < 6) {  // noire : remplie de noir, contour rouge (la même pièce en version « vide » par-dessus)
                glow(dl, c, fs * 0.8f, ImVec4{1.f, 0.12f, 0.3f, 1}, 0.3f);
                dl->AddText(ImGui::GetFont(), fs, c - ts * 0.5f, col(0.03f, 0.02f, 0.05f, 0.95f), pieces[i]);
                dl->AddText(ImGui::GetFont(), fs, c - ts * 0.5f, col(1.f, 0.2f, 0.36f, 0.9f), pieces[i + 6]);
            } else dl->AddText(ImGui::GetFont(), fs, c - ts * 0.5f, col(1, 1, 1, 0.8f), pieces[i]);
        }
        else if (g_set.particles == 4) {  // braises
            float pulse = 0.5f + 0.5f * sinf(p.phase * 2.7f);
            glow(dl, c, sz * 1.8f, ImVec4{1.f, 0.45f, 0.08f, 1}, 0.5f * pulse);
            dl->AddCircleFilled(c, sz * 0.14f, col(1, 0.78f, 0.4f, 0.95f * pulse));
        }
        else {
            float pulse = 0.5f + 0.5f * sinf(p.phase * 2.3f);
            glow(dl, c, sz * 2.4f, acc(), 0.55f * pulse);
            dl->AddCircleFilled(c, sz * 0.18f, col(1, 1, 0.85f, 0.9f * pulse));
        }
    }
    g_animBg = true;
}

// ---------- thèmes Evangelion / Code Geass : vrai fond d'écran (galerie Wallhaven, ou ton image) + effets animés ----------
static const std::vector<std::string> kEvaWalls = {"w5/wallhaven-w5m62x.png", "8g/wallhaven-8gkx2k.jpg", "21/wallhaven-21ozq6.jpg", "3q/wallhaven-3qwqld.png",
                                                   "w5/wallhaven-w5x2yq.png", "ml/wallhaven-ml1d68.png", "d8/wallhaven-d8dmdj.png", "xe/wallhaven-xe9l7o.png"};
static const std::vector<std::string> kGeassWalls = {"gj/wallhaven-gjl98q.png", "lq/wallhaven-lq2qkr.png", "4d/wallhaven-4d2rvl.jpg", "x1/wallhaven-x12j8o.jpg",
                                                     "r2/wallhaven-r25rmm.png", "0j/wallhaven-0j2e7w.jpg", "4g/wallhaven-4g669d.jpg", "0w/wallhaven-0wm11q.jpg",
                                                     "47/wallhaven-47r99o.jpg", "43/wallhaven-43r333.jpg", "4x/wallhaven-4xoojo.jpg", "qd/wallhaven-qdkl5l.jpg",
                                                     "mp/wallhaven-mp59my.png", "j8/wallhaven-j8m3oy.png", "5d/wallhaven-5d8kw7.png", "od/wallhaven-odper9.jpg",
                                                     "n6/wallhaven-n66opq.jpg"};
static const std::vector<std::string> kBleachWalls = {"ml/wallhaven-mlye38.jpg", "6k/wallhaven-6kj8zx.png", "3l/wallhaven-3lgo36.png", "lq/wallhaven-lqjyw2.png",
                                                      "p9/wallhaven-p98go3.jpg", "z8/wallhaven-z8pqkg.png", "rq/wallhaven-rqdvwq.png", "0p/wallhaven-0pq27m.png",
                                                      "o5/wallhaven-o5pejm.png", "o5/wallhaven-o5o25m.png", "rr/wallhaven-rrxrl1.png", "5d/wallhaven-5dv6v9.jpg",
                                                      "6d/wallhaven-6dxvoq.jpg", "p9/wallhaven-p9zmd3.jpg", "po/wallhaven-pomzw9.png", "nr/wallhaven-nrw1mj.jpg",
                                                      "d8/wallhaven-d881rm.png", "m3/wallhaven-m3j731.png", "4l/wallhaven-4lyeey.jpg", "r2/wallhaven-r27ew1.jpg"};
static const std::vector<std::string>& themeWalls() { return g_set.bg == 9 ? kBleachWalls : g_set.bg == 8 ? kGeassWalls : kEvaWalls; }
static std::string curWall() {  // image choisie pour le fond actuel ; celle d'une autre galerie = la 1re de celle-ci
    const auto& ws = themeWalls();
    if (g_set.wall.empty() || (g_set.wall.rfind("wh:", 0) == 0 && std::find(ws.begin(), ws.end(), g_set.wall.substr(3)) == ws.end())) return "wh:" + ws[0];
    return g_set.wall;
}
static std::string evaThumb(const std::string& p) {  // "w5/wallhaven-w5m62x.png" -> miniature jpg
    size_t s = p.find("wallhaven-") + 10;
    return "https://th.wallhaven.cc/lg/" + p.substr(0, 3) + p.substr(s, p.rfind('.') - s) + ".jpg";
}

static std::string evaWall() {  // g_mx tenu ; chemin de l'image du fond, "" tant qu'elle se télécharge
    std::string w = curWall();
    if (w.rfind("wh:", 0) != 0) return w;  // ton image
    fs::path p = g_dir / "themes" / upath(w.substr(w.rfind('/') + 1));
    if (fileExists(p)) return ustr(p);
    static std::set<std::string> asked;  // une seule tentative par image et par lancement
    if (asked.insert(w).second) {
        g_status = "Downloading background...";
        std::thread([w, p] {
            std::string data = plat::httpGet("https://w.wallhaven.cc/full/" + w.substr(3));
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            fs::path part = p; part += ".part";
            bool img = data.rfind("\x89PNG", 0) == 0 || data.rfind("\xFF\xD8", 0) == 0;  // une vraie image (PNG/JPEG), pas une page d'erreur ; certaines font < 20 Ko
            if (img) { std::ofstream(part, std::ios::binary) << data; fs::rename(part, p, ec); }  // jamais d'image à moitié écrite
            std::lock_guard lk(g_mx);
            if (!fileExists(p)) g_status = "Background: download failed";
            else if (g_status == "Downloading background...") g_status.clear();
            wake();
        }).detach();
    }
    return "";
}

static void hexagon(ImDrawList* dl, ImVec2 c, float r, ImU32 fill, ImU32 line, float th) {  // pointe en haut
    ImVec2 pts[6];
    for (int i = 0; i < 6; i++) pts[i] = {c.x + r * cosf(1.0472f * i + 0.5236f), c.y + r * sinf(1.0472f * i + 0.5236f)};
    if (fill & IM_COL32_A_MASK) dl->AddConvexPolyFilled(pts, 6, fill);
    dl->AddPolyline(pts, 6, line, ImDrawFlags_Closed, th);
}

static bool fillImage(ImDrawList* dl, ImVec2 a, ImVec2 b, const std::string& src, int px, bool blur = false, ImU32 tc = IM_COL32_WHITE) {  // image recadrée pour remplir (comme un fond d'écran) ; false : pas encore chargée
    ImTextureID tx = tex(src, px, blur);
    if (!tx) return false;
    ImVec2 d = g_texDim[src + "|" + std::to_string(px) + (blur ? "b" : "")], uv0{0, 0}, uv1{1, 1};
    float k = d.x > 0 && d.y > 0 ? ((b.x - a.x) / (b.y - a.y)) / (d.x / d.y) : 1;  // > 1 : zone plus large que l'image
    if (k > 1) { uv0.y = (1 - 1 / k) / 2; uv1.y = 1 - uv0.y; } else { uv0.x = (1 - k) / 2; uv1.x = 1 - uv0.x; }
    dl->AddImage(tx, a, b, uv0, uv1, tc);
    return true;
}
static void evaWallpaper(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!fillImage(dl, a, b, evaWall(), g_set.deskBg ? 2560 : 1920)) dl->AddRectFilledMultiColor(a, b, col(0.12f, 0.04f, 0.18f), col(0.08f, 0.02f, 0.12f), col(0.02f, 0.01f, 0.03f), col(0.04f, 0.02f, 0.06f));
}

// Champ AT : toutes les 5 s, une onde d'hexagones orange part d'un point de la fenêtre et s'éteint en s'élargissant.
static void atField(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_set.animations) return;
    g_animBg = true;
    const float P = 5;
    float T = (float)bgTime(), t = fmodf(T, P) / P, W = b.x - a.x, H = b.y - a.y;
    std::mt19937 rng{(unsigned)(T / P)};  // même point de départ pendant toute l'onde
    std::uniform_real_distribution<float> u(0.15f, 0.85f);
    ImVec2 o{a.x + u(rng) * W, a.y + u(rng) * H * 0.7f};
    float R = t * std::hypot(W, H) * 0.8f, band = 70 * S, fade = (1 - t) * (1 - t);
    float hr = 24 * S, dx = 1.732f * hr, dy = 1.5f * hr;
    for (int row = 0; a.y + row * dy < b.y + hr; row++)
        for (int c = 0; a.x + c * dx < b.x + dx; c++) {
            ImVec2 p{a.x + c * dx + (row & 1) * dx / 2, a.y + row * dy};
            float x = (std::hypot(p.x - o.x, p.y - o.y) - R) / band, al = expf(-x * x) * fade;
            if (al < 0.03f) continue;
            hexagon(dl, p, hr * 0.92f, col(1.f, 0.42f, 0.1f, al * 0.12f), col(1.f, 0.5f, 0.15f, al * 0.75f), 1.5f * S);
        }
}

// Sigle Geass (l'oiseau rouge), centré sur c, largeur w. Moitié gauche décrite en [0,1]², l'autre en miroir.
// Dessiné dans une texture (le remplissage concave d'ImGui le rate) : forme lissée 4x4, lueur douce autour,
// une texture par taille (64 à 512 px de large) pour rester net en petit comme en grand.
static void geassSigil(ImDrawList* dl, ImVec2 c, float w, ImU32 k) {
    static std::map<int, ImTextureID> cache;
    int tw = 64;
    while (tw < 512 && tw < w * 1.6f) tw *= 2;
    ImTextureID& tx = cache[tw];
    if (!tx) {
        static const ImVec2 outer[] = {{0, 0}, {.06f, .125f}, {.12f, .23f}, {.18f, .32f}, {.24f, .405f}, {.29f, .475f}, {.32f, .53f}, {.335f, .59f}, {.34f, .66f}, {.343f, .79f}, {.5f, 1}};
        static const ImVec2 inner[] = {{.5f, .735f}, {.432f, .665f}, {.428f, .5f}, {.413f, .43f}, {.36f, .375f}, {.29f, .3f}, {.21f, .205f}, {.13f, .105f}, {.06f, .03f}, {0, 0}};
        const int no = (int)std::size(outer), ni = (int)std::size(inner);
        std::vector<ImVec2> uv;
        for (int i = 0; i < no; i++) uv.push_back(outer[i]);                          // aile gauche, dessous, jusqu'à la pointe du bas
        for (int i = no - 2; i >= 0; i--) uv.push_back({1 - outer[i].x, outer[i].y});  // remonte à droite
        for (int i = ni - 1; i >= 1; i--) uv.push_back({1 - inner[i].x, inner[i].y});  // dessus de l'aile droite, jusqu'au creux
        for (int i = 0; i < ni; i++) uv.push_back(inner[i]);                           // creux, puis dessus de l'aile gauche
        const int TW = tw, TH = (int)(tw * 0.8f), SS = 4;
        const float M = 0.15f;  // marge autour de la forme pour la lueur (fraction de la largeur)
        std::vector<uint8_t> cov((size_t)TW * TH * 4, 0);
        for (int y = 0; y < TH; y++)
            for (int x = 0; x < TW; x++) {
                int n = 0;
                for (int sy = 0; sy < SS; sy++)
                    for (int sx = 0; sx < SS; sx++) {
                        float u = ((x + (sx + 0.5f) / SS) / TW - M) / (1 - 2 * M);
                        float v = ((y + (sy + 0.5f) / SS) / TH - 0.5f) * (TH / (TW * (1 - 2 * M) * 0.63f)) + 0.5f;
                        bool in = false;
                        for (size_t i = 0, j = uv.size() - 1; i < uv.size(); j = i++)  // pair-impair
                            if ((uv[i].y > v) != (uv[j].y > v) && u < (uv[j].x - uv[i].x) * (v - uv[i].y) / (uv[j].y - uv[i].y) + uv[i].x) in = !in;
                        n += in;
                    }
                cov[((size_t)y * TW + x) * 4 + 3] = (uint8_t)(n * 255 / (SS * SS));
            }
        std::vector<uint8_t> halo = cov;
        boxBlur(halo, TW, TH, std::max(2, TW / 28));
        std::vector<uint8_t> px((size_t)TW * TH * 4);
        for (int y = 0; y < TH; y++)
            for (int x = 0; x < TW; x++) {
                size_t i = ((size_t)y * TW + x) * 4;
                float core = cov[i + 3] / 255.f, g = std::min(1.f, halo[i + 3] / 255.f * 1.6f) * 0.55f;
                float al = core + g * (1 - core);
                float lum = 1 - 0.22f * y / TH;  // un peu plus sombre vers le bas
                uint8_t c8 = (uint8_t)(255 * (al > 0 ? (core * lum + g * (1 - core)) / al : 1));
                px[i] = px[i + 1] = px[i + 2] = c8;
                px[i + 3] = (uint8_t)(al * 255);
            }
        tx = plat::makeTexture(px.data(), TW, TH);
    }
    float W = w / (1 - 2 * 0.15f), H = W * 0.8f;  // la texture déborde de la forme (lueur)
    dl->AddImage(tx, {c.x - W / 2, c.y - H / 2}, {c.x + W / 2, c.y + H / 2}, {0, 0}, {1, 1}, k);
}

// Geass : toutes les 6 s, le sigle apparaît quelque part, brille, et lâche 3 anneaux rouges (un ordre de Lelouch).
static void geassField(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_set.animations) return;
    g_animBg = true;
    const float P = 6;
    float T = (float)bgTime(), k = fmodf(T, P) / P, W = b.x - a.x, H = b.y - a.y;
    std::mt19937 rng{(unsigned)(T / P) + 99};  // même endroit pendant tout le cycle
    std::uniform_real_distribution<float> u(0.2f, 0.8f);
    ImVec2 o{a.x + u(rng) * W, a.y + u(rng) * H * 0.75f};
    float appear = std::min(1.f, k / 0.12f), fade = k < 0.55f ? 1.f : std::max(0.f, 1 - (k - 0.55f) / 0.3f), al = appear * fade;
    float w = (g_mini ? 60 : 130) * S * (0.8f + 0.2f * appear);
    if (al > 0) {
        glow(dl, o, w * 1.3f, ImVec4{1.f, 0.12f, 0.3f, 1}, 0.55f * al);
        geassSigil(dl, o, w, col(1.f, 0.13f, 0.3f, al));
    }
    for (int i = 0; i < 3; i++) {
        float kk = k - 0.12f - i * 0.08f;
        if (kk <= 0) continue;
        float R = kk * std::hypot(W, H) * 0.7f, ra = std::max(0.f, 1 - kk / 0.8f);
        dl->AddCircle(o, R, col(1.f, 0.17f, 0.33f, ra * 0.7f), 96, (2 + 3 * (1 - kk)) * S);
    }
}

// ---------- thème Bleach : Getsuga Tenshō et Jigokuchō (mêmes formes que l'aperçu validé) ----------
static ImU32 c8(float r, float g, float b, float a) { return col(r / 255, g / 255, b / 255, std::clamp(a, 0.f, 1.f)); }
static ImVec4 v8(float r, float g, float b) { return {r / 255, g / 255, b / 255, 1}; }
// Bande entre deux polylignes (n points chacune), dégradé du côté A au côté B. Pas d'anticrénelage : bords recouverts par un trait.
static void vStrip(ImDrawList* dl, const ImVec2* A, const ImVec2* B, int n, ImU32 cA, ImU32 cB) {
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 1) * 6, n * 2);
    ImDrawIdx k = (ImDrawIdx)dl->_VtxCurrentIdx;
    for (int i = 0; i < n; i++) { dl->PrimWriteVtx(A[i], uv, cA); dl->PrimWriteVtx(B[i], uv, cB); }
    for (int i = 0; i < n - 1; i++, k += 2) {
        dl->PrimWriteIdx(k); dl->PrimWriteIdx(k + 1); dl->PrimWriteIdx(k + 2);
        dl->PrimWriteIdx(k + 1); dl->PrimWriteIdx(k + 3); dl->PrimWriteIdx(k + 2);
    }
}
static void vFan(ImDrawList* dl, ImVec2 root, const ImVec2* P, int n, ImU32 cRoot, ImU32 cRim) {  // éventail depuis root (forme étoilée autour de root)
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 1) * 3, n + 1);
    ImDrawIdx k = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(root, uv, cRoot);
    for (int i = 0; i < n; i++) dl->PrimWriteVtx(P[i], uv, cRim);
    for (int i = 0; i < n - 1; i++) { dl->PrimWriteIdx(k); dl->PrimWriteIdx(k + 1 + i); dl->PrimWriteIdx(k + 2 + i); }
}

// Croissant (vol vers +x local) : arc extérieur qui ondule, arc intérieur à lobes de flamme, pointes effilées.
constexpr int kGN = 44;
constexpr float kGA = 1.22f;  // demi-ouverture
static void getsugaEdges(float R, float t, float seed, ImVec2* out, ImVec2* inn) {
    for (int i = 0; i <= kGN; i++) {
        float u = -1 + 2.f * i / kGN, a = u * kGA, env = 1 - u * u;
        float ro = R * (1 + env * (sinf(7 * a + 9 * t + seed) * .02f + sinf(13 * a - 14 * t + seed * 2) * .012f + sinf(3 * a + 5 * t) * .03f));
        float T = R * .34f * powf(env, .55f), lobe = powf(std::max(0.f, sinf(5 * a + 6 * t + seed)), 2) * .5f + sinf(11 * a - 9 * t) * .12f;
        float ri = ro - T * (1 + lobe * env);
        out[i] = {cosf(a) * ro, sinf(a) * ro};
        inn[i] = {cosf(a) * ri - T * .35f * env, sinf(a) * ri};
    }
}
static void getsuga(ImDrawList* dl, ImVec2 c, float ang, float R, float al, float t, float seed, bool detail) {
    ImVec2 out[kGN + 1], inn[kGN + 1], O[kGN + 1], I[kGN + 1], M[kGN + 1];
    getsugaEdges(R, t, seed, out, inn);
    float ca = cosf(ang), sa = sinf(ang);
    auto X = [&](ImVec2 p) { return ImVec2{c.x + p.x * ca - p.y * sa, c.y + p.x * sa + p.y * ca}; };
    for (int i = 0; i <= kGN; i++) { O[i] = X(out[i] * 1.1f); I[i] = X(inn[i]); M[i] = X(inn[i] + (out[i] - inn[i]) * .7f); }
    for (int i = 0; i <= kGN; i++) out[i] = X(out[i]);
    vStrip(dl, out, O, kGN + 1, c8(255, 30, 50, .4f * al), c8(255, 30, 50, 0));             // halo rouge
    vStrip(dl, I, out, kGN + 1, c8(4, 1, 3, .97f * al), c8(4, 1, 3, .97f * al));             // corps noir
    vStrip(dl, M, out, kGN + 1, c8(40, 0, 8, 0), c8(200, 12, 34, .9f * al));                 // braise sous le bord
    const float w[4] = {9, 4, 1.6f, .7f}, la[4] = {.18f, .45f, .95f, .6f};                   // bord brûlant : traits en couches
    const ImU32 lc[4] = {c8(255, 40, 60, la[0] * al), c8(255, 40, 60, la[1] * al), c8(255, 95, 95, la[2] * al), c8(255, 235, 230, la[3] * al)};
    for (int k = 0; k < 4; k++) dl->AddPolyline(out, kGN + 1, lc[k], 0, w[k] * S);
    dl->AddPolyline(I, kGN + 1, c8(210, 20, 40, .4f * al), 0, 1.4f * S);
    if (!detail) return;
    for (int i = 0; i < 9; i++) {  // volutes noires bordées de rouge qui se détachent du creux
        float cyc = t * 1.5f + i * .37f + seed, life = fmodf(cyc, 1.f);
        int k = 4 + ((i * 17 + (int)cyc) * 13) % (kGN - 7);
        float len = R * (.2f + .4f * life), amp = R * .05f * (.5f + life), curl = (k > kGN / 2 ? 1 : -1) * R * .1f, va = 4 * life * (1 - life);
        ImVec2 p[9];
        for (int j = 0; j <= 8; j++) { float s = j / 8.f; p[j] = X({inn[k].x - s * len, inn[k].y + sinf(s * 5 + t * 8 + i) * amp * s + s * s * curl}); }
        for (int j = 0; j < 8; j++) {
            float s = j / 8.f, ww = (1 - s) * R * .025f + .5f * S;
            dl->AddLine(p[j], p[j + 1], c8(255, 30, 50, va * .3f * (1 - s) * al), ww * 1.6f);
            dl->AddLine(p[j], p[j + 1], c8(5, 1, 4, va * .9f * (1 - s) * al), ww);
        }
    }
}

// Getsuga Tenshō, toutes les 6 s : le reiatsu se concentre, éclair de lame, flash et onde de choc, le croissant traverse, braises.
static void getsugaField(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_set.animations) return;
    g_animBg = true;
    struct Ember { ImVec2 p, v; float l; bool big, hot; };
    static std::vector<Ember> embers2[2];  // fenêtre, bureau : pas la même taille
    static std::mt19937 rng{11};
    static double last2[2] = {bgTime(), bgTime()};
    auto& embers = embers2[g_onDesk];
    double& last = last2[g_onDesk];
    auto rf = [](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    double T = bgTime();
    float dt = (float)std::min(0.05, T - last);
    last = T;
    const float P = 6;
    double cyc = floor(T / P);
    float tc = (float)fmod(T, P), t = (float)fmod(T, 600.0), seed = (float)fmod(cyc * 1.7, 1000.0);  // t replié : précision des sinus
    auto rnd = [cyc](int n) { double s = sin(cyc * 12.9898 + n * 78.233) * 43758.5453; return (float)(s - floor(s)); };
    float w = b.x - a.x, h = b.y - a.y, R = h * .5f, dir = rnd(3) < .5f ? 1.f : -1.f;
    ImVec2 p0{a.x + w * (dir > 0 ? .22f : .78f), a.y + h * (.32f + .36f * rnd(1))};
    ImVec2 p1{dir > 0 ? b.x + R * 1.5f : a.x - R * 1.5f, a.y + h * (.3f + .4f * rnd(2))};
    float ang = atan2f(p1.y - p0.y, p1.x - p0.x);
    auto pos = [&](float e) { return p0 + (p1 - p0) * e; };
    auto dirv = [](float an) { return ImVec2{cosf(an), sinf(an)}; };
    if (tc < 1) {  // 1. concentration du reiatsu : halo noir et rouge, particules aspirées
        float c = std::min(1.f, tc / .95f);
        glow(dl, p0, h * (.08f + .4f * c * c), v8(4, 0, 3), .8f * c);
        glow(dl, p0, h * (.1f + .3f * c), v8(255, 30, 50), .45f * c * c);
        glow(dl, p0, h * .08f * c, v8(255, 150, 150), .7f * c * c);
        dl->AddCircle(p0, h * .16f * c, c8(255, 40, 60, .35f * c * c * (.6f + .4f * sinf(tc * 18))), 0, 1.2f * S);
        for (int i = 0; i < 18; i++) {
            float ph = fmodf(c * 1.4f + i / 18.f, 1.f), an = rnd(10 + i) * 6.283f + tc * .6f * (i % 2 ? 1 : -1);
            ImVec2 q = p0 + dirv(an) * (h * .42f * (1 - ph * ph));
            dl->AddLine(q + dirv(an) * (12 * S * ph), q, c8(255, 60, 70, .6f * ph * c), 1.2f * S);
            dl->AddCircleFilled(q, 1.6f * S, c8(255, 120, 120, .9f * ph * c));
        }
    }
    if (tc > .86f && tc < 1.08f) {  // 2. éclair de lame : arc blanc qui balaie devant le point de départ
        float s = (tc - .86f) / .22f, a1 = ang - 1.5f + 3 * std::min(1.f, s * 1.4f), a0 = std::max(ang - 1.5f, a1 - 1.2f), al = 1 - std::max(0.f, (s - .5f) / .5f);
        ImVec2 pts[25];
        for (int i = 0; i <= 24; i++) pts[i] = p0 + dirv(a0 + (a1 - a0) * i / 24) * (R * .7f);
        dl->AddPolyline(pts, 25, c8(255, 40, 60, al * .35f), 0, 16 * S);
        dl->AddPolyline(pts, 25, c8(255, 40, 60, al * .7f), 0, 6 * S);
        dl->AddPolyline(pts, 25, c8(255, 255, 255, al), 0, 2.5f * S);
    }
    if (tc >= 1 && tc < 1.6f) {  // 3. flash (0,15 s, faible) + onde de choc au départ
        float f = (tc - 1) / .6f, e = 1 - (1 - f) * (1 - f);
        if (f < .25f) dl->AddRectFilled(a, b, c8(255, 20, 40, .16f * (1 - f / .25f)));
        dl->AddCircle(p0, h * (.04f + 1.1f * e), c8(255, 40, 60, (1 - f) * .5f), 0, (1 + 8 * (1 - f)) * S);
        dl->AddCircle(p0, h * (.04f + 1.1f * e) * .92f, c8(255, 235, 235, (1 - f) * .3f), 0, S);
    }
    float s = (tc - 1) / 1.6f;  // 4. vol : traînée de fumée, 2 images rémanentes, croissant, braises
    if (s >= 0) {
        float e = s < 1 ? 1 - powf(1 - s, 1.7f) : 1, tf = s < 1 ? 1 : std::max(0.f, 1 - (s - 1) / .6f);
        for (int i = 6; i >= 1 && tf > 0; i--) {
            float ee = e - i * .08f;
            if (ee < 0) continue;
            glow(dl, pos(ee), R * .6f, v8(110, 0, 16), .2f * (1 - i / 7.f) * tf);
            glow(dl, pos(ee), R * .3f, v8(4, 0, 3), .25f * (1 - i / 7.f) * tf);
        }
        if (s < 1) {
            float sc = .3f + .7f * std::min(1.f, s * 5);
            for (int i = 2; i >= 1; i--) getsuga(dl, pos(std::max(0.f, e - i * .04f)), ang, R * sc * (1 - .07f * i), .18f + .14f * (2 - i), t, seed + i, false);
            ImVec2 c = pos(e);
            getsuga(dl, c, ang, R * sc, 1, t, seed, true);
            float ca = cosf(ang), sa = sinf(ang);
            for (int i = 0; i < 3 && dt > 0 && embers.size() < 160; i++) {
                float u = rf(-.9f, .9f), an = u * kGA, r = R * sc * (1 - .3f * powf(1 - u * u, .55f)), lx = cosf(an) * r - R * sc * .1f, ly = sinf(an) * r;
                float back = -rf(60, 240) * S, side = rf(-60, 60) * S;
                embers.push_back({{c.x + ca * lx - sa * ly, c.y + sa * lx + ca * ly}, {ca * back - sa * side, sa * back + ca * side - 25 * S}, rf(.8f, 1.6f), rf(0, 1) < .15f, rf(0, 1) < .3f});
            }
        }
    }
    for (auto& p : embers) {  // 5. braises : freinées, montent un peu, les grosses ont un halo
        p.p += p.v * dt; p.v *= 1 - dt * 1.5f; p.l -= dt;
        float al = std::min(1.f, p.l);
        if (al <= 0) continue;
        if (p.big) glow(dl, p.p, 9 * S, v8(255, 40, 50), al * .35f);
        dl->AddCircleFilled(p.p, (.8f + 1.4f * al) * S, p.hot ? c8(255, 190, 150, al * .9f) : c8(255, 60, 60, al * .9f));
    }
    embers.erase(std::remove_if(embers.begin(), embers.end(), [](const Ember& p) { return p.l <= 0; }), embers.end());
}

// Jigokuchō (papillon de l'enfer) : aile droite, corps sur x=0, tête vers -y ; chaque aile est un éventail depuis sa racine.
static const ImVec2 kFRoot{0, -2}, kWF[9] = {{5, -12}, {12, -22}, {22, -30}, {34, -30}, {36, -26}, {31, -15}, {22, -6}, {12, -1}, {3, 0}};
static const ImVec2 kHRoot{0, 2}, kWH[12] = {{12, 3}, {21, 7}, {26, 13}, {24, 19}, {19, 23}, {15, 24}, {13, 27}, {12, 36}, {10, 38}, {7, 30}, {4, 21}, {2, 12}};
static void butterfly(ImDrawList* dl, ImVec2 c, float sc, float flap, float ang, float bank, float al, bool big) {
    float ca = cosf(ang) * sc, sa = sinf(ang) * sc, open = cosf(flap);
    auto X = [&](float x, float y) { return ImVec2{c.x + x * ca - y * sa, c.y + x * sa + y * ca}; };
    for (int side = -1; side <= 1; side += 2) {
        float sx = side * open * (1 + bank * side * .22f), sh = .5f + .5f * cosf(flap * 2.2f + side * .8f);  // inclinaison ; reflet irisé
        ImU32 c0 = c8(3, 2, 5, al), c1 = c8(8, 5, 14, al), c2 = c8(30 + 46 * sh, 12 + 10 * sh, 60 + 80 * sh, al), edge = c8(150, 105, 230, (.28f + .25f * sh) * al);
        auto wing = [&](ImVec2 root, const ImVec2* P, int n) {  // racine noire -> 70 % sombre -> bord violet
            ImVec2 r = X(root.x * sx, root.y), mid[12], rim[13];
            for (int i = 0; i < n; i++) { rim[i] = X(P[i].x * sx, P[i].y); mid[i] = r + (rim[i] - r) * .7f; }
            vFan(dl, r, mid, n, c0, c1);
            vStrip(dl, mid, rim, n, c1, c2);
            if (big) { rim[n] = r; dl->AddPolyline(rim, n + 1, edge, ImDrawFlags_Closed, .6f * sc); }
        };
        wing(kFRoot, kWF, 9);
        wing(kHRoot, kWH, 12);
        if (big) {
            for (ImVec2 p : {kWF[1], kWF[3], kWF[5], kWH[2], kWH[4]}) dl->AddLine(X(0, 0), X(p.x * sx, p.y), c8(140, 90, 210, .22f * al), .7f * sc);  // nervures
            for (ImVec2 p : {ImVec2{30, -25}, ImVec2{32, -18}, ImVec2{22, 16}}) dl->AddCircleFilled(X(p.x * sx, p.y), 1.4f * sc, c8(190, 150, 255, (.3f + .4f * sh) * al));  // ocelles
        }
    }
    dl->AddEllipseFilled(X(0, 3), {1.5f * sc, 9 * sc}, c8(3, 2, 5, al), ang);  // corps, tête, antennes
    dl->AddCircleFilled(X(0, -7), 1.7f * sc, c8(3, 2, 5, al));
    dl->AddBezierQuadratic(X(-.5f, -8), X(-4, -14), X(-7, -16), c8(5, 3, 8, .9f * al), .7f * sc);
    dl->AddBezierQuadratic(X(.5f, -8), X(4, -14), X(7, -16), c8(5, 3, 8, .9f * al), .7f * sc);
}

// 8 Jigokuchō : rafales de battements puis vol plané, virages inclinés, profondeur (2 proches, 6 lointains), poussière de reishi.
static void jigokuchoField(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_set.animations) return;
    g_animBg = true;
    struct Bf { float x, y, h, z, s, seed, ph, bank; };
    struct Dust { ImVec2 p, v; float l; bool g; };
    static std::mt19937 rng{23};
    auto rf = [](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    static std::vector<Bf> bfs2[2];  // fenêtre, bureau : pas la même taille
    auto& bfs = bfs2[g_onDesk];
    if (bfs.empty()) bfs = [&] {
        std::vector<Bf> v;
        for (int i = 0; i < 8; i++) {
            float z = i < 2 ? .8f + .2f * i : .1f + .5f * fmodf(i * .37f, 1.f);
            v.push_back({rf(.15f, .85f), rf(.15f, .8f), rf(0, 6.28f), z, .35f + .85f * z, rf(0, 100), rf(0, 6), 0});
        }
        std::sort(v.begin(), v.end(), [](const Bf& p, const Bf& q) { return p.z < q.z; });  // loin d'abord
        return v;
    }();
    static std::vector<Dust> dust2[2];
    static double last2[2] = {bgTime(), bgTime()};
    auto& dust = dust2[g_onDesk];
    double& last = last2[g_onDesk];
    double T = bgTime();
    float dt = (float)std::min(0.05, T - last), t = (float)fmod(T, 3600.0);
    last = T;
    float w = b.x - a.x, h = b.y - a.y, k = std::clamp(h / 420.f, .7f * S, 1.6f * S);
    for (auto& d : dust) {
        d.l -= dt * .6f; d.p += d.v * dt;
        float al = std::max(0.f, d.l);
        if (d.g) glow(dl, d.p, 7 * k, v8(170, 120, 255), al * .14f);
        dl->AddCircleFilled(d.p, (.8f + .6f * al) * k, c8(200, 170, 255, al * .55f));
    }
    dust.erase(std::remove_if(dust.begin(), dust.end(), [](const Dust& d) { return d.l <= 0; }), dust.end());
    for (auto& f : bfs) {
        float fl = std::clamp((sinf(t * (.7f + .3f * fmodf(f.seed, 1.f)) + f.seed) + .3f) * 3, 0.f, 1.f);  // 1 = vol battu, 0 = plané
        f.ph += dt * (1.5f + 15 * fl) * (1.15f - .3f * f.z);
        float flap = .3f * (1 - fl) + sinf(f.ph) * (.3f + .85f * fl);
        float turn = sinf(t * .45f + f.seed) * .5f + sinf(t * 1.3f + f.seed * 2.3f) * .3f;
        f.h += turn * dt; f.bank += (turn * 1.3f - f.bank) * std::min(1.f, dt * 3);
        float sp = (.02f + .025f * fl) * (.5f + .7f * f.z);
        f.x += cosf(f.h) * sp * dt * h / w; f.y += sinf(f.h) * sp * dt + (.012f * (1 - fl) - .008f * fl) * dt;  // plane : descend ; bat : remonte
        const float m = .06f;
        if (f.x < -m) f.x = 1 + m; if (f.x > 1 + m) f.x = -m; if (f.y < -m) f.y = 1 + m; if (f.y > 1 + m) f.y = -m;
        ImVec2 c{a.x + f.x * w, a.y + f.y * h + sinf(f.ph) * 1.5f * f.s * k * fl};
        bool big = f.z > .6f;
        if (dt > 0 && fl > .5f && rf(0, 1) < (big ? .3f : .08f) * dt * 60)
            dust.push_back({c - ImVec2{cosf(f.h), sinf(f.h)} * (12 * f.s * k) + ImVec2{rf(-3, 3), rf(-3, 3)} * k, ImVec2{rf(-4, 4), rf(-10, -3)} * k, rf(.7f, 1.2f), rf(0, 1) < .25f});
        butterfly(dl, c, f.s * k, flap, f.h + 1.5707963f, f.bank, .3f + .7f * f.z, big);
    }
}

// ---------- fonds en ASCII : nébuleuse, étoiles, pluie de caractères, plasma (grille de caractères, animée) ----------
static float hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777215.f;
}
static float fbm(float x, float y) {  // bruit de valeur lissé, 3 octaves ; les 4 coins sont gardés tant qu'on reste dans la même maille (cases voisines)
    static struct { int xi, yi; float a, b, c, d; bool ok; } last[3];
    auto noise = [](int o, float x, float y) {
        int xi = (int)x, yi = (int)y;
        if (x < xi) xi--;
        if (y < yi) yi--;
        auto& n = last[o];
        if (!n.ok || xi != n.xi || yi != n.yi) n = {xi, yi, hash2(xi, yi), hash2(xi + 1, yi), hash2(xi, yi + 1), hash2(xi + 1, yi + 1), true};
        float fx = x - xi, fy = y - yi, u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
        return n.a + (n.b - n.a) * u + (n.c - n.a) * v + (n.a - n.b - n.c + n.d) * u * v;
    };
    return noise(0, x, y) * 0.55f + noise(1, x * 2.1f, y * 2.1f) * 0.3f + noise(2, x * 4.3f, y * 4.3f) * 0.15f;
}
static ImVec4 hsv(float h, float s, float v) {  // comme ColorConvertHSVtoRGB, sans fmodf ni appel : une fois par caractère
    h += 10; h = (h - (int)h) * 6;
    int i = (int)h;
    float f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) { case 0: return {v, t, p, 1}; case 1: return {q, v, p, 1}; case 2: return {p, v, t, 1}; case 3: return {p, q, v, 1}; case 4: return {t, p, v, 1}; default: return {v, p, q, 1}; }
}
// Visualiseur : des formes qui dansent sur le son du PC (Windows) ; sinon un mouvement doux. kind : 0 cercles, 1 ondes, 2 particules
static void vizBg(ImDrawList* dl, ImVec2 a, ImVec2 b, int kind) {
    static float spec[16];
    static double tLast = 0, tAcc = 0;
    double tn = now();
    if (tn - tLast > 0.004) {
        float raw[16];
        bool live = plat::audioSpectrum(raw, 16);
        for (int i = 0; i < 16; i++) {
            float target = live ? raw[i] : 0.25f + 0.2f * sinf((float)tn * (0.7f + i * 0.13f) + i);
            spec[i] += (target - spec[i]) * 0.35f;
        }
        double dt = std::clamp(tn - tLast, 0.0, 0.1);
        tLast = tn;
        float e = 0;
        for (float v : spec) e += v / 16;
        tAcc += dt * (0.6 + e * 2);
    }
    if (g_set.animations) g_animBg = true;
    float t = (float)tAcc, bass = (spec[0] + spec[1] + spec[2] + spec[3]) / 4, energy = 0;
    for (float v : spec) energy += v / 16;
    ImVec4 ac = acc();
    float h0, s0, v0;
    ImGui::ColorConvertRGBtoHSV(ac.x, ac.y, ac.z, h0, s0, v0);
    float sa = std::min(s0, 0.85f);
    auto C = [&](float dh, float v, float al) { ImVec4 c = hsv(h0 + dh, sa, v); c.w = std::clamp(al, 0.f, 1.f); return ImGui::GetColorU32(c); };
    dl->AddRectFilledMultiColor(a, b, C(0, 0.09f, 1), C(0.05f, 0.07f, 1), C(0.1f, 0.03f, 1), C(-0.05f, 0.04f, 1));
    ImVec2 c = (a + b) * 0.5f;
    float R = std::min(b.x - a.x, b.y - a.y) * 0.5f, W = b.x - a.x, H = b.y - a.y;
    if (kind == 0) {  // cercles : un anneau par bande, qui s'écarte avec le son
        dl->AddCircleFilled(c, R * (0.08f + 0.12f * bass), C(0, 0.9f, 0.35f), 64);
        for (int i = 0; i < 16; i++) {
            float r = R * (0.15f + i * 0.045f) * (1 + spec[i] * 0.35f), ang = t * (i % 2 ? 0.6f : -0.5f) + i;
            dl->AddCircle(c, r, C(i * 0.02f, 0.6f + 0.4f * spec[i], 0.15f + 0.6f * spec[i]), 96, (1.5f + 5 * spec[i]) * S);
            dl->AddCircleFilled(c + ImVec2{cosf(ang), sinf(ang)} * r, (2 + 5 * spec[i]) * S, C(i * 0.02f, 1, 0.9f));
        }
    } else if (kind == 1) {  // ondes : les graves, les médiums et les aigus
        for (int L = 0; L < 3; L++) {
            float lv = L == 0 ? bass : L == 1 ? (spec[6] + spec[7] + spec[8]) / 3 : (spec[12] + spec[13] + spec[14]) / 3;
            float amp = H * (0.06f + 0.22f * lv), base = a.y + H * (0.5f + 0.1f * (L - 1));
            const int n = 96;
            ImVec2 pts[n + 1];
            for (int k = 0; k <= n; k++) {
                float x = k / (float)n;
                pts[k] = {a.x + W * x, base + sinf(x * (6 + L * 3) + t * (1.2f + L * 0.5f)) * amp * (0.6f + 0.4f * sinf(x * 3.1f + t))};
            }
            for (int k = 0; k < n; k++) dl->AddQuadFilled(pts[k], pts[k + 1], {pts[k + 1].x, b.y}, {pts[k].x, b.y}, C(L * 0.08f, 0.5f, 0.05f));
            dl->AddPolyline(pts, n + 1, C(L * 0.08f, 1, 0.75f), 0, (3 - L * 0.6f) * S);
        }
    } else {  // particules : elles jaillissent du centre, plus vite quand c'est fort
        struct P { float ang, d, sp, sz, hue; };
        static std::vector<P> ps;
        static double last = 0;
        if (ps.empty()) for (int i = 0; i < 400; i++) ps.push_back({hash2(i, 1) * 6.2832f, hash2(i, 2), 0.2f + hash2(i, 3), 1 + hash2(i, 4) * 2.5f, hash2(i, 5) * 0.15f});
        float dt = (float)std::clamp(tn - last, 0.0, 0.1);
        last = tn;
        for (auto& q : ps) {
            q.d += dt * q.sp * (0.08f + energy * 0.9f);
            q.ang += dt * 0.1f;
            if (q.d > 1) q.d = 0;
            ImVec2 pos = c + ImVec2{cosf(q.ang), sinf(q.ang)} * (q.d * R * 1.5f);
            dl->AddCircleFilled(pos, q.sz * S * (0.6f + q.d * 1.5f) * (1 + bass), C(q.hue, 1, std::min(1.f, q.d * 2) * 0.8f), 8);
        }
        dl->AddCircleFilled(c, R * (0.05f + 0.1f * bass), C(0, 1, 0.5f), 48);
    }
}
static const std::vector<ImVec4>* g_artScreens = nullptr;  // bureau : parties à dessiner (écrans visibles) ; ailleurs, rien n'est calculé
static void asciiBg(ImDrawList* dl, ImVec2 a, ImVec2 b, int kind, float px);
static void artBg(ImDrawList* dl, ImVec2 a, ImVec2 b, int bg, float px) {  // fond 10 à 30 : ASCII ; 40 à 42 : visualiseur
    if (bg >= 40) vizBg(dl, a, b, bg - 40); else asciiBg(dl, a, b, bg - 10, px);
}

static void asciiBg(ImDrawList* dl, ImVec2 a, ImVec2 b, int kind, float px) {  // px : taille des caractères (aperçus : plus petits)  // kind : 0 nébuleuse, 1 étoiles, 2 pluie, 3 plasma
    static const char ramp[] = " .`:-=+*#%@";
    const int nr = (int)sizeof ramp - 2;
    // le son du PC : une fois par image. Le temps avance plus vite quand la musique est forte, tout pulse sur les basses.
    static float spec[16];
    static bool live = false;
    static double tAcc = 0, tLast = 0;
    static ImVec4 duo[2] = {{1, 1, 1, 1}, {0.6f, 0.6f, 0.65f, 1}};  // couleurs de la pochette, qui glissent d'un titre à l'autre
    bool album = g_set.asciiColor == 4;
    if (now() - tLast > 0.004) {
        if (album) {
            ImVec4 to[2] = {acc(), {acc().x * 0.45f + 0.5f, acc().y * 0.45f + 0.5f, acc().z * 0.45f + 0.5f, 1}};  // rien en lecture : l'accent
            if (g_has) {
                tex(g_cur.image, 64, true);
                auto it = g_pal.find(g_cur.image);
                std::copy(it != g_pal.end() ? it->second.duo : duo, (it != g_pal.end() ? it->second.duo : duo) + 2, to);
            }
            float k = g_set.animations ? (float)std::clamp((now() - tLast) * 3, 0.0, 1.0) : 1.f;
            for (int i = 0; i < 2; i++) {
                float d = std::fabs(to[i].x - duo[i].x) + std::fabs(to[i].y - duo[i].y) + std::fabs(to[i].z - duo[i].z);
                if (d < 0.01f) duo[i] = to[i];
                else { duo[i] = {duo[i].x + (to[i].x - duo[i].x) * k, duo[i].y + (to[i].y - duo[i].y) * k, duo[i].z + (to[i].z - duo[i].z) * k, 1}; g_anim = true; }
            }
        }
        live = g_set.asciiReact && plat::audioSpectrum(spec, 16);
        if (!live) for (float& v : spec) v *= 0.9f;
        double tn = now(), dt = std::clamp(tn - tLast, 0.0, 0.1);
        tLast = tn;
        float energy = 0;
        for (float v : spec) energy += v / 16;
        tAcc += dt * g_set.asciiSpeed * (1 + energy * 1.5f);
    }
    float bass = (spec[0] + spec[1] + spec[2] + spec[3]) / 4;
    float t = g_set.animations ? (float)tAcc : 0;
    if (g_set.animations && (g_set.asciiSpeed > 0 || live)) g_animBg = true;
    ImFont* f = ImGui::GetFont();
    float sz = px * S, cw = std::max(4.f, f->CalcTextSizeA(sz, FLT_MAX, 0, "#").x), chh = sz * 1.1f;
    int cols = (int)((b.x - a.x) / cw) + 1, rows = (int)((b.y - a.y) / chh) + 1;
    float h0, s0, v0;
    ImVec4 ac = acc();
    ImGui::ColorConvertRGBtoHSV(ac.x, ac.y, ac.z, h0, s0, v0);
    float sa = std::min(s0, 0.8f);  // tout suit l'accent : sa teinte et sa saturation (accent gris -> fond gris)
    static const float effHue[] = {0.11f, 0.6f, 0.36f, 0.85f, 0.05f, 0.58f, 0.75f, 0.42f, 0.08f, 0.98f, 0.85f, 0.9f, 0.08f, 0.5f, 0.72f, 0.07f, 0.55f, 0.52f, 0.62f, 0.8f, 0.f};  // « couleurs de l'effet » : la couleur naturelle de chaque style
    if (g_set.asciiColor == 1) { h0 = effHue[kind % 21]; sa = 0.75f; }
    else if (g_set.asciiColor == 2) sa = 0;
    else if (g_set.asciiColor == 3) { ImGui::ColorConvertRGBtoHSV(g_set.asciiCustom[0], g_set.asciiCustom[1], g_set.asciiCustom[2], h0, s0, v0); sa = std::min(s0, 0.8f); }
    else if (album) { h0 = 0; sa = 0.8f; }  // la teinte est remplacée dans tint2
    if (album) dl->AddRectFilledMultiColor(a, b, ImGui::GetColorU32(scale(duo[0], 0.07f)), ImGui::GetColorU32(scale(duo[1], 0.07f)), ImGui::GetColorU32(scale(duo[0], 0.04f)), ImGui::GetColorU32(scale(duo[1], 0.04f)));
    else dl->AddRectFilledMultiColor(a, b, ImGui::GetColorU32(hsv(h0, sa, 0.08f)), ImGui::GetColorU32(hsv(h0, sa, 0.06f)),
                                ImGui::GetColorU32(hsv(h0, sa, 0.03f)), ImGui::GetColorU32(hsv(h0, sa, 0.04f)));
    // caractères lus une fois dans la police, puis écrits directement dans la liste de dessin (AddText par case : 3 à 5 fois plus lent)
    struct Gl { float x0, y0, x1, y1, u0, v0, u1, v1; bool on; };
    static Gl gl[188];  // ASCII, puis 56 katakana (128) et 4 blocs (184)
    ImFontBaked* fb = f->GetFontBaked(sz);
    auto cpOf = [](int i) { return (ImWchar)(i < 128 ? i : i < 184 ? 0xFF66 + i - 128 : i < 187 ? 0x2591 + i - 184 : 0x2588); };
    auto used = [&](int i) { return i < 128 ? i > 32 && i < 127 : i < 184 ? g_set.asciiChars == 1 || kind == 10 : g_set.asciiChars == 3; };
    for (int i = 0; i < 188; i++) if (used(i)) fb->FindGlyph(cpOf(i));  // d'abord tout charger : la texture de la police peut changer
    for (int i = 0; i < 188; i++) if (used(i)) {
        const ImFontGlyph* g = fb->FindGlyph(cpOf(i));
        float k = sz / fb->Size;
        gl[i] = {g->X0 * k, g->Y0 * k, g->X1 * k, g->Y1 * k, g->U0, g->V0, g->U1, g->V1, (bool)g->Visible};
    }
    int room = 0;  // place réservée d'avance dans la liste (rendue à la fin)
    const float sAlpha = ImGui::GetStyle().Alpha;
    const ImVec2 cl0 = dl->GetClipRectMin(), cl1 = dl->GetClipRectMax();
    auto quad = [&](int x, int y, const Gl& g, const ImVec4& c) {
        auto u8c = [](float v) { return (ImU32)(int)((v < 0 ? 0 : v > 1 ? 1 : v) * 255.f + 0.5f); };
        ImU32 k = u8c(c.x) << IM_COL32_R_SHIFT | u8c(c.y) << IM_COL32_G_SHIFT | u8c(c.z) << IM_COL32_B_SHIFT | u8c(c.w * sAlpha) << IM_COL32_A_SHIFT;
        if (!g.on || !(k & IM_COL32_A_MASK)) return;
        float X = (float)(int)(a.x + x * cw), Y = (float)(int)(a.y + y * chh);
        if (X + g.x1 < cl0.x || X + g.x0 > cl1.x || Y + g.y1 < cl0.y || Y + g.y0 > cl1.y) return;  // hors de la zone visible
        if (!room) { dl->PrimReserve(6 * 1024, 4 * 1024); room = 1024; }
        room--;
        dl->PrimRectUV({X + g.x0, Y + g.y0}, {X + g.x1, Y + g.y1}, {g.u0, g.v0}, {g.u1, g.v1}, k);
    };
    struct Run { int y, x0, x1; };
    static std::vector<Run> runs;  // cases à dessiner, ligne par ligne : tout le fond, ou (bureau) seulement ce qui tombe sur un écran visible
    runs.clear();
    for (int y = 0; y < rows; y++) {
        if (!g_artScreens) { runs.push_back({y, 0, cols}); continue; }
        size_t first = runs.size();
        for (auto& m : *g_artScreens) {  // une case de marge : certaines lettres débordent de la leur
            if (y < (int)((m.y - a.y) / chh) - 1 || y > (int)((m.y + m.w - a.y) / chh)) continue;
            int x0 = std::max((int)((m.x - a.x) / cw) - 2, 0), x1 = std::min((int)((m.x + m.z - a.x) / cw) + 1, cols);
            for (size_t i = first; i < runs.size();)  // écrans qui se touchent : un seul morceau, sinon la case commune serait dessinée deux fois
                if (x0 <= runs[i].x1 && x1 >= runs[i].x0) { x0 = std::min(x0, runs[i].x0); x1 = std::max(x1, runs[i].x1); runs[i] = runs.back(); runs.pop_back(); }
                else i++;
            if (x1 > x0) runs.push_back({y, x0, x1});
        }
    }
    static std::vector<float> rowS, colA, colB;  // sinus qui ne dépendent que de la ligne ou de la colonne
    if (album) { rowS.resize(rows); for (int y = 0; y < rows; y++) rowS[y] = sinf((float)y / rows * 4 + t * 0.2f); }
    float part = -1;  // couleurs de l'album : 0 la première, 1 la seconde, -1 de grandes nappes qui passent de l'une à l'autre
    auto tint2 = [&](int x, int y, ImVec4 c) {
        if (!album || kind == 20) return c;  // pochette : elle a déjà ses vraies couleurs
        float mx = std::max({c.x, c.y, c.z}), mn = std::min({c.x, c.y, c.z}), sat = mx > 0 ? std::min(1.f, (mx - mn) / mx * 1.4f) : 0, m = part;
        if (m < 0) m = std::clamp(0.5f + 1.3f * sinf((float)x / cols * 5 + 1.2f * rowS[y] + t * 0.12f), 0.f, 1.f);
        auto ch = [&](float p, float q) { return mx * (1 - sat + sat * (p + (q - p) * m)); };  // garde la lumière du dessin, change la teinte
        return ImVec4{ch(duo[0].x, duo[1].x), ch(duo[0].y, duo[1].y), ch(duo[0].z, duo[1].z), c.w};
    };
    auto put = [&](int x, int y, char c, ImVec4 col) {
        if (c == ' ' || col.w <= 0.02f || y < 0 || y >= rows) return;
        col = tint2(x, y, col);
        col.w = std::min(1.f, col.w * g_set.asciiAlpha * (0.85f + 0.4f * bass));
        int g = (unsigned char)c;
        if (g_set.asciiChars == 1) g = 128 + (int)((unsigned)(hash2(x * 3 + c, y * 7 + (int)(t * 1.5f)) * 56) % 56);  // katakana demi-largeur (façon Matrix)
        else if (g_set.asciiChars == 2) g = hash2(x + c, y + (int)(t * 2)) > 0.5f ? '1' : '0';
        else if (g_set.asciiChars == 3) g = col.w < 0.3f ? 184 : col.w < 0.55f ? 185 : col.w < 0.8f ? 186 : 187;  // ░ ▒ ▓ █
        quad(x, y, gl[g], col);
    };
    auto putU = [&](int x, int y, unsigned cp, ImVec4 col) {  // katakana (0xFF66 et suivants)
        if (y < 0 || y >= rows) return;
        col = tint2(x, y, col);
        col.w *= g_set.asciiAlpha;
        quad(x, y, gl[128 + std::min(cp - 0xFF66, 55u)], col);
    };
    auto meteors = [&](int n) {  // étoiles filantes : une traînée qui traverse le ciel de temps en temps
        for (int k = 0; k < n; k++) {
            float cyc = t * 0.22f + k * 0.37f, ph = cyc - floorf(cyc);
            if (ph > 0.18f) continue;
            int seed = (int)floorf(cyc) * 7 + k;
            float u = ph / 0.18f, x0 = cols * (0.2f + 0.7f * hash2(seed, 1)), y0 = rows * 0.3f * hash2(seed, 2), len = cols * 0.35f;
            for (int j = 0; j < 8; j++) {
                float q = u - j * 0.025f;
                if (q < 0) break;
                int x = (int)(x0 - q * len), y = (int)(y0 + q * len * 0.35f);
                ImVec4 c = hsv(h0, sa * 0.2f, 1); c.w = (1 - j / 8.f) * (1 - u * 0.5f);
                put(x, y, j == 0 ? '*' : j < 3 ? '-' : '.', c);
            }
        }
    };
    auto star = [&](int x, int y, float p) {  // étoile qui scintille (p : rareté)
        if (hash2(x * 7 + 3, y * 13 + 1) <= p) return false;
        float tw = 0.5f + 0.5f * sinf(t * 2.3f + hash2(x, y) * 40);
        ImVec4 c = hsv(h0, sa * 0.25f, 1); c.w = 0.25f + 0.5f * tw;
        put(x, y, tw > 0.75f ? '*' : '.', c);
        return true;
    };
    if (kind == 0) {  // Saturne : planète éclairée de côté, anneaux inclinés (derrière / devant), petite galaxie spirale au loin, étoiles
        float W = b.x - a.x, H = b.y - a.y, R = std::min(W, H) * 0.2f;
        ImVec2 pc{W * ((g_onDesk ? 0.5f : 0.6f) + 0.015f * sinf(t * 0.21f)), H * (0.5f + 0.025f * sinf(t * 0.33f))}, gc{W * 0.18f, H * 0.24f};
        float tilt = -0.38f + 0.05f * sinf(t * 0.17f), ct = cosf(tilt), st = sinf(tilt), flat = 0.26f, G = std::min(W, H) * 0.17f;
        const float lx = -0.56f, ly = -0.46f, lz = 0.69f;  // lumière : en haut à gauche, devant
        auto ringAt = [&](float rr, float ang) {  // densité des anneaux (C pâle, B brillant, division de Cassini, A, bord)
            float v = rr < 1.28f ? 0 : rr < 1.5f ? 0.35f : rr < 1.74f ? 1.f : rr < 1.82f ? 0.05f : rr < 2.14f ? 0.7f : rr < 2.24f ? 0.25f : 0;
            return v * (0.75f + 0.25f * hash2((int)(rr * 70), 3)) * (0.85f + 0.15f * sinf(ang * 9 + t * 1.6f + rr * 20));  // grain qui tourne
        };
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            part = -1;
            float dx = (x + 0.5f) * cw - pc.x, dy = (y + 0.5f) * chh - pc.y;
            float rx = dx * ct + dy * st, ry = -dx * st + dy * ct;  // repère des anneaux
            float rr = sqrtf(rx * rx + (ry / flat) * (ry / flat)) / R, d2 = (dx * dx + dy * dy) / (R * R);
            bool inPlanet = d2 < 1;
            float ring = rr < 1.28f || rr >= 2.24f ? 0 : ringAt(rr, atan2f(ry / flat, rx));
            if (ring > 0.02f && (ry > 0 || !inPlanet)) {  // anneau : la moitié du fond passe derrière la planète
                bool shade = ry < 0 && dx * lx + dy * ly < 0 && fabsf(dx * ly - dy * lx) / 0.725f < R;  // ombre de la planète, du côté opposé à la lumière
                float v = ring * (shade ? 0.3f : 1);
                ImVec4 c = hsv(h0, sa * 0.35f, 0.45f + 0.55f * v); c.w = 0.3f + 0.65f * v;
                if (album) { c = hsv(h0, sa, 0.45f + 0.55f * v); c.w = 0.3f + 0.65f * v; }
                part = 1;  // anneaux d'une couleur, planète de l'autre
                put(x, y, ramp[1 + (int)(v * (nr - 1))], c);
                continue;
            }
            if (inPlanet) {
                part = 0;  // sphère éclairée, bandes de nuages qui dérivent, ombre des anneaux
                float nx = dx / R, ny = dy / R, nz = sqrtf(1 - d2);
                float lum = std::max(0.f, nx * lx + ny * ly + nz * lz);
                float lat = ry / R, band = 0.78f + 0.22f * sinf(lat * 15 + 1.7f * fbm(rx / R * 1.5f + t * 0.15f, lat * 3));
                float v = std::min(1.f, lum * band * 1.15f);
                if (fabsf(ry / R - 0.06f) < 0.07f && lum > 0) v *= 0.45f;  // ombre fine des anneaux sur la planète
                if (v < 0.04f) continue;  // face cachée : noire, elle masque les étoiles
                ImVec4 c = hsv(h0 + lat * 0.02f, sa * (0.9f - 0.3f * v), 0.3f + 0.7f * v); c.w = 0.35f + 0.65f * v;
                put(x, y, ramp[1 + (int)(v * (nr - 1))], c);
                continue;
            }
            {   // galaxie spirale au loin : deux bras qui tournent lentement, bulbe brillant
                float gx = ((x + 0.5f) * cw - gc.x) / G, gy = ((y + 0.5f) * chh - gc.y) / (G * 0.55f);
                float r = sqrtf(gx * gx + gy * gy);
                if (r < 1.3f) {
                    float an = atan2f(gy, gx) + t * 0.04f;
                    float arm = powf(0.5f + 0.5f * cosf(2 * (an - logf(r + 0.05f) * 2.4f)), 3) * expf(-r * 2.2f) * 1.6f;
                    float v = std::min(1.f, arm + expf(-r * r * 30) * 1.2f) * (0.8f + 0.2f * hash2(x, y + 7));
                    if (v > 0.12f) {
                        ImVec4 c = hsv(h0, sa * 0.5f * (1 - v * 0.5f), 0.4f + 0.6f * v); c.w = 0.2f + 0.6f * v;
                        put(x, y, ramp[1 + (int)(v * (nr - 1))], c);
                        continue;
                    }
                }
            }
            if (hash2(x * 7 + 3, y * 13 + 1) > 0.992f) {  // étoile qui scintille
                float tw = 0.5f + 0.5f * sinf(t * 2.5f + hash2(x, y) * 40);
                ImVec4 c = hsv(h0, sa * 0.25f, 1); c.w = 0.3f + 0.55f * tw;
                put(x, y, tw > 0.75f ? '*' : tw > 0.4f ? '+' : '.', c);
                continue;
            }
            float n = fbm(x * 0.04f + t * 0.02f, y * 0.07f - t * 0.015f), d = std::clamp((n - 0.5f) * 2.2f, 0.f, 1.f);  // poussière d'étoiles, discrète
            if (d > 0) { ImVec4 c = hsv(h0, sa * 0.8f, 0.3f + 0.4f * d); c.w = 0.12f + 0.3f * d; put(x, y, ramp[1 + (int)(d * 3)], c); }
        }
        part = 1;
        {   // lune en orbite dans le plan des anneaux, cachée quand elle passe derrière la planète
            float om = t * 0.35f, mr = R * 0.16f;
            float ox = cosf(om) * R * 2.7f, oy = sinf(om) * R * 2.7f * flat;
            float mx = pc.x + ox * ct - oy * st, my = pc.y + ox * st + oy * ct;
            bool behind = sinf(om) < 0 && (mx - pc.x) * (mx - pc.x) + (my - pc.y) * (my - pc.y) < R * R;
            if (!behind)
                for (int y = (int)((my - mr) / chh); y <= (int)((my + mr) / chh); y++) for (int x = (int)((mx - mr) / cw); x <= (int)((mx + mr) / cw); x++) {
                    float dx = (x + 0.5f) * cw - mx, dy = (y + 0.5f) * chh - my;
                    if (dx * dx + dy * dy > mr * mr) continue;
                    float v = std::clamp(0.6f - (dx * lx + dy * ly) / mr * 0.5f, 0.2f, 1.f);
                    ImVec4 c = hsv(h0, sa * 0.2f, v); put(x, y, v > 0.7f ? '@' : '%', c);
                }
        }
        part = -1;
        meteors(2);
    } else if (kind == 1) {  // champ d'étoiles qui viennent vers toi
        float cx = cols / 2.f, cy = rows / 2.f;
        for (int i = 0; i < 420; i++) {
            float trav = t * 0.07f + 0.25f * sinf(t * 0.3f);  // la vitesse accélère et ralentit
            float sx = hash2(i, 1) * 2 - 1, sy = hash2(i, 2) * 2 - 1, z = fmodf(hash2(i, 3) - trav * (0.6f + hash2(i, 4)) + 10, 1.f);
            z = std::max(z, 0.02f);
            int x = (int)(cx + sx / z * cols * 0.18f), y = (int)(cy + sy / z * rows * 0.18f);
            if (x < 0 || y < 0 || x >= cols || y >= rows) continue;
            if (z < 0.35f) {  // traînée des étoiles proches
                float z2 = z + 0.05f;
                ImVec4 tc = hsv(h0, sa * 0.5f, 1); tc.w = 0.3f * (1 - z);
                put((int)(cx + sx / z2 * cols * 0.18f), (int)(cy + sy / z2 * rows * 0.18f), '.', tc);
            }
            float k = 1 - z;
            ImVec4 c = hsv(h0, sa * (i % 3 == 0 ? 0.8f : 0.3f), 1);
            c.w = 0.15f + 0.85f * k * k;
            put(x, y, z < 0.15f ? '@' : z < 0.3f ? '*' : z < 0.55f ? '+' : '.', c);
        }
    } else if (kind == 2) {  // pluie de caractères : une tête claire, une traînée qui s'éteint
        static const char glyphs[] = "01<>[]{}/\\|=+*#$%&?!abcdefxyz";
        const int ng = (int)sizeof glyphs - 1;
        for (int x = 0; x < cols; x += 1) {
            if (hash2(x, 99) < 0.35f) continue;  // colonnes vides : plus aéré
            float speed = 4 + 9 * hash2(x, 7), len = 6 + 18 * hash2(x, 8), span = rows + len + 10;
            float head = fmodf(t * speed + hash2(x, 9) * span, span);
            for (int k = 0; k < (int)len; k++) {
                int y = (int)head - k;
                if (y < 0 || y >= rows) continue;
                char c = glyphs[(int)(hash2(x * 31 + y, (int)(t * 6) + y) * ng) % ng];
                float f2 = 1 - k / len;
                ImVec4 col = k == 0 ? hsv(h0, sa * 0.25f, 1) : hsv(h0, sa, 0.5f + 0.5f * f2);
                if (!k) col.w = 0.95f;
                if (k) col.w = 0.6f * f2 * f2;
                put(x, y, c, col);
            }
        }
    } else if (kind == 3) {  // plasma : vagues de sinus
        colA.resize(cols); colB.resize(rows);
        for (int x = 0; x < cols; x++) colA[x] = sinf(x * 0.6f * 0.12f + t * 0.7f);
        for (int y = 0; y < rows; y++) colB[y] = sinf(y * 0.16f - t * 0.9f);
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float fx = x * 0.6f, fy = y;
            float v = colA[x] + colB[y] + sinf((fx + fy) * 0.07f + t * 0.5f)
                    + sinf(sqrtf((fx - cols * 0.3f) * (fx - cols * 0.3f) + (fy - rows * 0.5f) * (fy - rows * 0.5f)) * 0.14f - t * 0.8f);
            float d = (v + 4) / 8;  // 0..1
            float e = std::clamp((d - 0.3f) * 1.6f, 0.f, 1.f);
            if (e <= 0) continue;
            ImVec4 c = hsv(h0 + (d - 0.5f) * 0.06f, sa * (1.2f - 0.6f * e), 0.3f + 0.7f * e);
            c.w = 0.2f + 0.55f * e;
            put(x, y, ramp[1 + (int)(e * (nr - 1))], c);
        }
    } else if (kind == 4) {  // feu : flammes de bruit qui montent, cœur plus clair en bas
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float yy = (float)y / rows;
            if (yy < 0.32f) continue;  // trop haut : aucune flamme possible
            float f = std::clamp(fbm(x * 0.09f, y * 0.11f + t * 1.8f) * 1.35f * yy * yy * 1.7f - 0.22f, 0.f, 1.f);
            if (f <= 0.02f) continue;
            ImVec4 c = hsv(h0, sa * (1 - 0.65f * f), 0.35f + 0.65f * f); c.w = 0.25f + 0.7f * f;
            put(x, y, ramp[1 + (int)(f * (nr - 1))], c);
        }
    } else if (kind == 5) {  // océan de nuit : lune, étoiles, vagues en perspective, reflet de la lune
        float W = b.x - a.x, H = b.y - a.y, hz = rows * 0.42f, mr = std::min(W, H) * 0.09f;
        ImVec2 mc{W * (g_onDesk ? 0.5f : 0.72f), H * (g_onDesk ? 0.27f : 0.2f)};
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float px = (x + 0.5f) * cw, py = (y + 0.5f) * chh;
            if (y < hz) {
                float dx = px - mc.x, dy = py - mc.y, d = sqrtf(dx * dx + dy * dy) / mr;
                if (d < 1) {  // lune avec cratères
                    float v = std::clamp(0.75f + 0.25f * (-dx / mr) - 0.25f * (fbm(px * 0.05f, py * 0.05f) > 0.6f), 0.f, 1.f);
                    ImVec4 c = hsv(h0, sa * 0.2f, 0.6f + 0.4f * v); put(x, y, ramp[nr - 2 + (v > 0.7f)], c);
                } else if (d < 1.6f) { ImVec4 c = hsv(h0, sa * 0.4f, 1); c.w = 0.25f * (1.6f - d); put(x, y, '.', c); }
                else if (hash2(x * 5 + 1, y * 11) > 0.99f) { float tw = 0.5f + 0.5f * sinf(t * 2 + hash2(x, y) * 30); ImVec4 c = hsv(h0, sa * 0.25f, 1); c.w = 0.3f + 0.5f * tw; put(x, y, tw > 0.7f ? '*' : '.', c); }
                continue;
            }
            float z = (y - hz) / (rows - hz);  // 0 au loin, 1 tout près
            float w = sinf(x * (0.5f - 0.38f * z) + t * (0.8f + z) + z * 24 + sinf(x * 0.05f + t * 0.3f) * 2);
            float refl = std::max(0.f, 1 - fabsf(px - mc.x) / (mr * (0.6f + 2.5f * z))) * (0.5f + 0.5f * w);
            float v = std::clamp((0.5f + 0.5f * w) * (0.25f + 0.5f * z) + refl * 0.8f, 0.f, 1.f);
            if (v < 0.12f) continue;
            ImVec4 c = hsv(h0, sa * (1 - refl * 0.7f), 0.3f + 0.7f * v); c.w = 0.25f + 0.65f * v;
            put(x, y, w > 0.6f ? '~' : w > 0 ? '-' : w > -0.5f ? '_' : '.', c);
        }
        meteors(2);
    } else if (kind == 6) {  // tunnel sans fin : damier qui file vers toi
        float W = b.x - a.x, H = b.y - a.y, M = std::min(W, H);
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float dx = (x + 0.5f) * cw - W * (0.5f + 0.05f * sinf(t * 0.5f)), dy = (y + 0.5f) * chh - H * (0.5f + 0.05f * cosf(t * 0.4f));
            float r = sqrtf(dx * dx + dy * dy) / M + 0.001f;
            float u = 0.35f / r + t * 0.9f, v = atan2f(dy, dx) / 3.14159f * 6 + t * 0.15f;
            bool chk = (((int)floorf(u * 3) + (int)floorf(v)) & 1) != 0;
            float f = std::clamp(r * 1.6f, 0.f, 1.f);  // centre sombre (au loin)
            if (f < 0.08f) continue;
            ImVec4 c = hsv(h0, sa * (chk ? 0.5f : 1), (chk ? 0.9f : 0.45f) * f); c.w = 0.2f + 0.7f * f;
            put(x, y, chk ? (f > 0.6f ? '#' : '+') : (f > 0.6f ? ':' : '.'), c);
        }
    } else if (kind == 7) {  // aurore boréale : rideaux de lumière qui ondulent, rayons verticaux, étoiles
        colA.resize(cols); colB.resize(cols);
        for (int x = 0; x < cols; x++) {
            colA[x] = rows * (0.22f + 0.1f * sinf(x * 0.06f + t * 0.4f) + 0.05f * sinf(x * 0.17f - t * 0.7f));
            colB[x] = 0.55f + 0.45f * sinf(x * 0.35f + t * 1.5f + sinf(x * 0.05f) * 3);
        }
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float top = colA[x];
            float L = rows * 0.35f, f = 0;
            if (y >= top) f = y - top > L ? 0 : expf(-(y - top) / L * 3) * colB[x];  // plus bas : e^-3 < 0,08, invisible
            else f = std::max(0.f, 1 - (top - y) / 2.f) * 0.6f;
            if (f < 0.08f) {
                if (hash2(x * 3 + 7, y * 17) > 0.993f) { float tw = 0.5f + 0.5f * sinf(t * 2.2f + hash2(x, y) * 30); ImVec4 c = hsv(h0, sa * 0.25f, 1); c.w = 0.25f + 0.5f * tw; put(x, y, tw > 0.7f ? '*' : '.', c); }
                continue;
            }
            f = std::min(f, 1.f);
            ImVec4 c = hsv(h0 + (y - top) / rows * 0.04f, sa * (1.1f - 0.4f * f), 0.35f + 0.65f * f); c.w = 0.2f + 0.7f * f;
            put(x, y, f > 0.75f ? '|' : f > 0.5f ? '!' : f > 0.3f ? ':' : '.', c);
        }
    } else if (kind == 8) {  // donut : le tore ASCII qui tourne (éclairage par point)
        static std::vector<float> zb;
        static std::vector<char> cb;
        zb.assign((size_t)cols * rows, 0); cb.assign((size_t)cols * rows, 0);
        float W = b.x - a.x, H = b.y - a.y, A = t * 0.8f, B = t * 0.4f;
        float cA = cosf(A), sA = sinf(A), cB = cosf(B), sB = sinf(B);
        const float R1 = 1, R2 = 2, K2 = 5, K1 = std::min(W, H) * K2 * 0.33f / (R1 + R2);
        static const char lum[] = ".,-~:;=!*#$@";
        float st = std::clamp(cw / K1 * 6, 0.01f, 0.08f);  // pas : assez fin pour remplir chaque case
        for (float th = 0; th < 6.2832f; th += st * 3) {
            float ct = cosf(th), sth = sinf(th);
            for (float ph = 0; ph < 6.2832f; ph += st) {
                float cp = cosf(ph), sp = sinf(ph);
                float cx = R2 + R1 * ct, cy = R1 * sth;
                float X = cx * (cB * cp + sA * sB * sp) - cy * cA * sB, Y = cx * (sB * cp - sA * cB * sp) + cy * cA * cB;
                float Z = K2 + cA * cx * sp + cy * sA, ooz = 1 / Z;
                int xp = (int)((W / 2 + K1 * ooz * X) / cw), yp = (int)((H / 2 - K1 * ooz * Y) / chh);
                if (xp < 0 || yp < 0 || xp >= cols || yp >= rows) continue;
                float Lm = cp * ct * sB - cA * ct * sp - sA * sth + cB * (cA * sth - ct * sA * sp);
                size_t k = (size_t)yp * cols + xp;
                if (ooz > zb[k]) { zb[k] = ooz; cb[k] = (char)(1 + std::clamp((int)(std::max(Lm, 0.f) * 8), 0, 11)); }
            }
        }
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            int l = cb[(size_t)y * cols + x];
            if (!l) continue;
            float v = (l - 1) / 11.f;
            ImVec4 c = hsv(h0, sa * (1 - 0.6f * v), 0.35f + 0.65f * v); c.w = 0.35f + 0.6f * v;
            put(x, y, lum[l - 1], c);
        }
    } else if (kind == 9) {  // Fuji : soleil rouge, mont Fuji enneigé, lac qui le reflète, pétales de sakura qui tombent
        float W = b.x - a.x, H = b.y - a.y, hor = H * 0.72f, peak = H * 0.36f, sr = std::min(W, H) * 0.2f;
        ImVec2 sc{W * 0.5f, H * 0.36f};
        auto mtop = [&](float px) { float u = std::min(1.f, fabsf(px - W * 0.5f) / (W * 0.42f)); return u < 0.04f ? peak : peak + powf((u - 0.04f) / 0.96f, 0.75f) * (hor - peak); };
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float px = (x + 0.5f) * cw, py = (y + 0.5f) * chh;
            if (py > hor) {  // lac : vagues, reflet du soleil et de la montagne
                float z = (py - hor) / (H - hor), ry = hor - (py - hor);  // point reflété
                float w = sinf(x * (0.45f - 0.3f * z) + t * (0.7f + z) + z * 20);
                if (ry > mtop(px)) { if (w > 0.2f) { ImVec4 c = hsv(h0, sa * 0.6f, 0.35f); c.w = 0.45f; put(x, y, '~', c); } continue; }
                float dx = px - sc.x, dy = ry - sc.y;
                if (dx * dx + dy * dy < sr * sr && w > -0.3f) { ImVec4 c = hsv(h0, sa, 0.7f); c.w = 0.55f; put(x, y, w > 0.5f ? '=' : '-', c); continue; }
                if (w > 0.75f) { ImVec4 c = hsv(h0, sa * 0.4f, 0.5f); c.w = 0.3f; put(x, y, '-', c); }
                continue;
            }
            float mt = mtop(px);
            if (py >= mt) {  // montagne : neige au sommet (bord irrégulier), flanc gauche éclairé
                float snow = peak + (hor - peak) * (0.3f + 0.08f * sinf(px * 0.05f) + 0.06f * (hash2(x, 5) - 0.5f));
                bool lit = px < W * 0.5f;
                if (py < snow) { ImVec4 c = hsv(h0, sa * 0.1f, lit ? 1.f : 0.75f); put(x, y, lit ? '#' : '%', c); }
                else { ImVec4 c = hsv(h0, sa * 0.7f, lit ? 0.45f : 0.28f); put(x, y, lit ? '/' : ':', c); }
                continue;
            }
            float dx = px - sc.x, dy = py - sc.y;
            if (dx * dx + dy * dy < sr * sr) { ImVec4 c = hsv(h0, std::max(sa, 0.2f), 1); c.w = 0.85f; put(x, y, '@', c); continue; }
            if (fabsf(py - H * (0.2f + 0.05f * sinf(px * 0.01f + t * 0.1f))) < chh * 0.6f && fbm(px * 0.01f + t * 0.3f, 3) > 0.5f) { ImVec4 c = hsv(h0, sa * 0.2f, 0.8f); c.w = 0.35f; put(x, y, '~', c); continue; }  // nuage fin
            star(x, y, 0.994f);
        }
        for (int i = 0; i < 70; i++) {  // pétales de sakura
            float sp = 0.5f + hash2(i, 41);
            float px = fmodf(hash2(i, 42) * W + t * 28 * sp + sinf(t * 1.3f + i) * 18 + W * 10, W), py = fmodf(hash2(i, 43) * H + t * 36 * sp, H);
            ImVec4 c = hsv(h0 + 0.02f, sa * 0.45f, 1); c.w = 0.55f + 0.4f * hash2(i, 44);
            put((int)(px / cw), (int)(py / chh), i % 3 ? '*' : 'o', c);
        }
        for (int i = 0; i < 5; i++) {  // oiseaux qui traversent en battant des ailes
            float px = fmodf(hash2(i, 61) * W + t * (25 + 15 * hash2(i, 62)), W * 1.3f) - W * 0.15f, py = H * (0.12f + 0.12f * hash2(i, 63)) + sinf(t + i) * 6 * S;
            ImVec4 c = hsv(h0, sa * 0.3f, 0.25f); c.w = 0.8f;
            put((int)(px / cw), (int)(py / chh), fmodf(t * 3 + i, 1.f) < 0.5f ? 'v' : '-', c);
        }
        meteors(1);
    } else if (kind == 10) {  // Neo Tokyo : deux rangées d'immeubles, fenêtres qui s'allument, enseignes en katakana, pluie, voitures volantes
        float W = b.x - a.x, H = b.y - a.y;
        for (int layer = 0; layer < 2; layer++) {
            int x = 0, bi = 0;
            while (x < cols) {
                int bw = 4 + (int)(hash2(bi, 11 + layer * 50) * 9);
                float hh = rows * (layer ? 0.3f + 0.45f * hash2(bi, 12) : 0.45f + 0.35f * hash2(bi, 13 + layer));
                int top = rows - (int)hh;
                for (int yy = std::max(top, 0); yy < rows; yy++) for (int xx = x; xx < std::min(x + bw, cols); xx++) {
                    bool edge = xx == x || xx == x + bw - 1 || yy == top;
                    float on = hash2(xx * 3 + layer, yy * 5 + (int)(t * 0.15f + hash2(xx, yy) * 9));
                    if (edge) { ImVec4 c = hsv(h0, sa * 0.6f, layer ? 0.55f : 0.3f); c.w = layer ? 0.7f : 0.35f; put(xx, yy, yy == top ? '_' : '|', c); }
                    else if ((xx - x) % 2 == 1 && yy % 2 == 0 && on > 0.45f) { ImVec4 c = hsv(h0 + (on > 0.9f ? 0.1f : 0), sa * (on > 0.9f ? 1 : 0.35f), layer ? 0.95f : 0.5f); c.w = layer ? 0.8f : 0.35f; put(xx, yy, layer ? '#' : '=', c); }
                }
                if (layer && bw >= 6 && hash2(bi, 14) > 0.45f) {  // enseigne verticale en katakana, qui clignote
                    int sx = x + bw / 2, sy = top + 2;
                    bool blink = sinf(t * (1.5f + hash2(bi, 15) * 3) + bi) > -0.6f;
                    for (int k = 0; k < 5 && sy + k < rows; k++) { ImVec4 c = hsv(h0 + 0.5f * (bi % 2), std::max(sa, 0.5f), blink ? 1 : 0.4f); c.w = 0.95f; putU(sx, sy + k, 0xFF66 + (unsigned)(hash2(bi, k) * 56), c); }
                }
                x += bw + (int)(hash2(bi, 16) * 2); bi++;
            }
        }
        for (int i = 0; i < 6; i++) {  // voitures volantes
            float sp = (i % 2 ? 1 : -1) * (40 + 60 * hash2(i, 21));
            float px = fmodf(hash2(i, 22) * W + t * sp + W * 100, W + 60) - 30, py = H * (0.12f + 0.3f * hash2(i, 23));
            ImVec4 c = hsv(h0 + 0.5f, std::max(sa, 0.5f), 1);
            put((int)(px / cw), (int)(py / chh), sp > 0 ? '>' : '<', c); c.w = 0.4f; put((int)(px / cw) + (sp > 0 ? -1 : 1), (int)(py / chh), '-', c);
        }
        for (int i = 0; i < 160; i++) {  // pluie en biais
            float px = fmodf(hash2(i, 31) * W + t * 60, W), py = fmodf(hash2(i, 32) * H + t * 420 * (0.7f + 0.6f * hash2(i, 33)), H);
            ImVec4 c = hsv(h0, sa * 0.3f, 0.8f); c.w = 0.25f;
            put((int)(px / cw), (int)(py / chh), '/', c);
        }
    } else if (kind == 11) {  // synthwave : soleil rayé qui se couche, grille en perspective qui défile
        float W = b.x - a.x, H = b.y - a.y, hor = H * 0.58f, sr = std::min(W, H) * 0.24f;
        ImVec2 sc{W * 0.5f, hor - sr * 0.35f};
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float px = (x + 0.5f) * cw, py = (y + 0.5f) * chh;
            if (py < hor) {
                float dx = px - sc.x, dy = py - sc.y;
                if (dx * dx + dy * dy < sr * sr) {
                    float k = (py - (sc.y - sr)) / (2 * sr);  // 0 en haut, 1 en bas
                    if (k > 0.45f && sinf(py * 0.35f / S - t * 3) > 0.2f + (1 - k) * 0.6f) continue;  // rayures qui descendent
                    ImVec4 c = hsv(h0 - 0.08f * k, std::max(sa, 0.3f) * (0.6f + 0.4f * k), 1); c.w = 0.9f;
                    put(x, y, k < 0.5f ? '@' : '#', c); continue;
                }
                float m = hor - (sin(px * 0.01f) * 0.5f + 0.5f) * H * 0.06f - fbm(px * 0.02f, 1) * H * 0.05f;  // montagnes au loin
                if (py > m) { ImVec4 c = hsv(h0 + 0.5f, sa * 0.6f, 0.35f); put(x, y, '^', c); continue; }
                star(x, y, 0.993f);
                continue;
            }
            float z = (py - hor) / (H - hor) + 0.02f;
            float depth = 1 / z, gx = (px - W * 0.5f) / (W * z);
            bool hl = fmodf(depth * 0.6f + t * 1.2f, 1.f) < 0.12f * (0.4f + z);
            bool vl = fabsf(fmodf(gx * 6 + 100.5f, 1.f) - 0.5f) < 0.05f / (z * 3 + 0.2f) + 0.02f;
            if (!hl && !vl) continue;
            ImVec4 c = hsv(h0 + 0.5f * (hl && !vl), std::max(sa, 0.3f), 0.4f + 0.6f * z); c.w = 0.3f + 0.7f * z;
            put(x, y, hl ? (vl ? '+' : '-') : gx < -0.02f ? '/' : gx > 0.02f ? '\\' : '|', c);
        }
    } else if (kind == 12) {  // trou noir : disque d'accrétion qui tourbillonne, anneau de photons, disque arrière courbé par-dessus
        float W = b.x - a.x, H = b.y - a.y, M = std::min(W, H);
        const float pulse = 0.75f + 0.35f * sinf(t * 2.2f);
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float dx = ((x + 0.5f) * cw - W * 0.5f) / M, dy = ((y + 0.5f) * chh - H * 0.5f) / M;
            float r = sqrtf(dx * dx + dy * dy);
            if (r < 0.11f) continue;  // l'horizon : noir
            float tilt = 0.18f, rx = dx * 0.98f + dy * 0.2f, ry = -dx * 0.2f + dy * 0.98f;
            float rr = sqrtf(rx * rx + (ry / tilt) * (ry / tilt));
            auto disk = [&](float q, float ang) {
                if (q < 0.15f || q > 0.55f) return 0.f;
                float sw = fbm(q * 9 - t * 0.5f, ang * 2.5f + t * 3.f / (q + 0.1f));
                return std::clamp((sw - 0.25f) * 2.2f, 0.f, 1.f) * (1 - (q - 0.15f) / 0.4f) * (1.f - 0.45f * cosf(ang));  // côté qui vient vers nous plus clair
            };
            float v = 0;
            if (ry > 0 || r > 0.2f) if (rr >= 0.15f && rr <= 0.55f) v = disk(rr, atan2f(ry / tilt, rx));  // disque (devant, et derrière hors de l'ombre)
            if (ry < 0 && r < 0.3f) v = std::max(v, disk(0.15f + (r - 0.11f) * 2, atan2f(dy, dx)) * 0.9f);  // l'arrière du disque, courbé au-dessus
            float rk = (r - 0.125f) / 0.008f, ring = rk > 9 ? 0 : expf(-rk * rk) * pulse;  // anneau de photons, qui pulse
            v = std::min(1.f, v + ring);
            if (v < 0.06f) { star(x, y, 0.993f); continue; }
            ImVec4 c = hsv(h0, sa * (1 - 0.6f * v), 0.35f + 0.65f * v); c.w = 0.25f + 0.75f * v;
            put(x, y, ramp[1 + (int)(v * (nr - 1))], c);
        }
        for (int i = 0; i < 70; i++) {  // matière aspirée en spirale
            float life = fmodf(t * 0.12f * (0.6f + hash2(i, 71)) + hash2(i, 72), 1.f), q = 0.6f * (1 - life) + 0.12f;
            float ang = hash2(i, 73) * 6.283f + t * 0.8f + 0.25f / q;
            float rx = cosf(ang) * q, ry = sinf(ang) * q * 0.18f;
            float dx = rx * 0.98f - ry * 0.2f, dy = rx * 0.2f + ry * 0.98f;
            ImVec4 c = hsv(h0, sa * 0.4f, 1); c.w = 0.3f + 0.6f * life;
            put((int)((W * 0.5f + dx * M) / cw), (int)((H * 0.5f + dy * M) / chh), life > 0.7f ? '*' : '.', c);
        }
        meteors(1);
    } else if (kind == 13) {  // ADN : double hélice qui tourne, barreaux entre les brins, particules
        float W = b.x - a.x, H = b.y - a.y;
        for (int h = 0; h < 2; h++) {
            float cy = rows * (h ? 0.7f : 0.32f), A = rows * 0.13f, ph = h * 2.f;
            for (int x = 0; x < cols; x++) {
                float an = x * 0.18f + t * 1.2f + ph;
                float y1 = cy + A * sinf(an), y2 = cy - A * sinf(an), d = cosf(an);  // d > 0 : brin 1 devant
                if (x % 3 == 0) for (int y = (int)std::min(y1, y2) + 1; y < (int)std::max(y1, y2); y++) { ImVec4 c = hsv(h0 + 0.1f, sa * 0.5f, 0.55f); c.w = 0.4f; put(x, y, ':', c); }
                ImVec4 cf = hsv(h0, sa * 0.6f, 1), cb = hsv(h0 + 0.05f, sa, 0.45f);
                put(x, (int)y1, d > 0 ? '@' : 'o', d > 0 ? cf : cb);
                put(x, (int)y2, d > 0 ? 'o' : '@', d > 0 ? cb : cf);
            }
        }
        for (int i = 0; i < 80; i++) {
            float px = fmodf(hash2(i, 51) * W + t * 12 * (hash2(i, 52) - 0.5f) + W * 10, W), py = fmodf(hash2(i, 53) * H - t * 10 * hash2(i, 54) + H * 10, H);
            ImVec4 c = hsv(h0, sa * 0.4f, 0.9f); c.w = 0.2f + 0.3f * hash2(i, 55);
            put((int)(px / cw), (int)(py / chh), '.', c);
        }
    } else if (kind == 14) {  // galaxie : grande spirale inclinée qui tourne, bulbe brillant, poussière
        float W = b.x - a.x, H = b.y - a.y, M = std::min(W, H) * 0.48f;
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float gx = ((x + 0.5f) * cw - W * 0.5f) / M, gy = ((y + 0.5f) * chh - H * 0.5f) / (M * 0.62f);
            float r = sqrtf(gx * gx + gy * gy);
            if (r > 2) { star(x, y, 0.993f); continue; }  // trop loin du centre : les bras y sont invisibles (< 0,08)
            float an = atan2f(gy, gx) + t * 0.12f;
            float arm = powf(0.5f + 0.5f * cosf(2 * (an - logf(r + 0.03f) * 2.6f)), 2.5f) * expf(-r * 1.7f) * 1.9f;
            float v = std::min(1.f, arm * (0.7f + 0.5f * fbm(gx * 4 + t * 0.05f, gy * 4)) + expf(-r * r * 35) * 1.3f);
            if (v < 0.08f) { star(x, y, 0.993f); continue; }
            ImVec4 c = hsv(h0 + (r - 0.5f) * 0.05f, sa * (1.1f - 0.7f * v), 0.35f + 0.65f * v); c.w = 0.2f + 0.75f * v;
            put(x, y, ramp[1 + (int)(v * (nr - 1))], c);
        }
        meteors(2);
    } else if (kind == 15) {  // lanternes : lanternes en papier qui montent dans la nuit, au-dessus d'un lac et de collines
        float W = b.x - a.x, H = b.y - a.y;
        int hill = (int)(rows * 0.8f);
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float hy = rows * (0.74f + 0.06f * sinf(x * 0.05f) + 0.03f * sinf(x * 0.13f + 1));
            if (y >= hy && y < hill + 2) { ImVec4 c = hsv(h0, sa * 0.5f, 0.15f); put(x, y, '^', c); continue; }
            if (y >= hill + 2) { if (sinf(x * 0.4f + t * 1.5f + y) > 0.6f) { ImVec4 c = hsv(h0, sa * 0.6f, 0.4f); c.w = 0.4f; put(x, y, '~', c); } continue; }
            star(x, y, 0.995f);
        }
        for (int i = 0; i < 34; i++) {
            float depth = hash2(i, 81), sp = 0.4f + depth;
            float px = hash2(i, 82) * W + sinf(t * 0.6f + i) * 10 * S, py = H * 0.85f - fmodf(t * 14 * sp * S + hash2(i, 83) * H * 1.2f, H * 1.1f);
            int x = (int)(px / cw), y = (int)(py / chh);
            float fl = 0.8f + 0.2f * sinf(t * 7 + i * 3);  // la flamme vacille
            ImVec4 body = hsv(h0, std::max(sa, 0.4f), fl), glowc = hsv(h0, sa, 0.8f); glowc.w = 0.25f;
            if (depth > 0.6f) {  // proche : vraie lanterne
                put(x, y - 1, '_', body); put(x - 1, y, '[', body); put(x, y, '#', hsv(h0, sa * 0.4f, fl)); put(x + 1, y, ']', body);
                put(x - 1, y + 1, '[', body); put(x, y + 1, '#', hsv(h0, sa * 0.6f, fl * 0.9f)); put(x + 1, y + 1, ']', body); put(x, y + 2, '\'', glowc);
                put(x - 2, y, '.', glowc); put(x + 2, y + 1, '.', glowc);
            } else { body.w = 0.5f + depth; put(x, y, depth > 0.3f ? 'o' : '*', body); }
        }
    } else if (kind == 16) {  // hyperespace : traits de lumière qui jaillissent du centre
        float W = b.x - a.x, H = b.y - a.y, M = std::max(W, H) * 0.7f;
        for (int i = 0; i < 260; i++) {
            float an = hash2(i, 91) * 6.283f, sp = 0.5f + hash2(i, 92);
            float z = fmodf(hash2(i, 93) + t * 0.35f * sp, 1.f);  // 0 au centre, 1 au bord
            float r0 = z * z * M, r1 = std::min(1.f, z + 0.12f * sp) * std::min(1.f, z + 0.12f * sp) * M;
            char ch = fabsf(cosf(an)) > 0.92f ? '-' : fabsf(sinf(an)) > 0.92f ? '|' : (cosf(an) * sinf(an) > 0 ? '\\' : '/');
            for (float r = r0; r <= r1; r += std::min(cw, chh)) {
                ImVec4 c = hsv(h0 + (i % 4 == 0 ? 0.5f : 0), sa * (i % 3 ? 0.4f : 0.9f), 1); c.w = 0.15f + 0.8f * z * (r / std::max(r1, 1.f));
                put((int)((W * 0.5f + cosf(an) * r) / cw), (int)((H * 0.5f + sinf(an) * r) / chh), ch, c);
            }
        }
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {  // lueur au centre
            float dx = ((x + 0.5f) * cw - W * 0.5f) / (M * 0.12f), dy = ((y + 0.5f) * chh - H * 0.5f) / (M * 0.12f);
            if (dx * dx + dy * dy > 2.31f) continue;  // e^-2,31 < 0,1 : invisible
            float v = expf(-(dx * dx + dy * dy)) * (0.8f + 0.2f * sinf(t * 4));
            if (v > 0.1f) { ImVec4 c = hsv(h0, sa * 0.3f, 1); c.w = v; put(x, y, v > 0.6f ? '@' : v > 0.3f ? '*' : '.', c); }
        }
    } else if (kind == 17) {  // globe : planète en fil de fer qui tourne, continents, satellite en orbite
        float W = b.x - a.x, H = b.y - a.y, R = std::min(W, H) * 0.32f;
        ImVec2 gc{W * 0.5f, H * 0.5f};
        float rot = t * 0.4f, tl = 0.35f;
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float nx = ((x + 0.5f) * cw - gc.x) / R, ny = ((y + 0.5f) * chh - gc.y) / R, d2 = nx * nx + ny * ny;
            if (d2 > 1) {
                if (d2 < 1.12f) { ImVec4 c = hsv(h0, sa, 0.9f); c.w = 0.4f * (1.12f - d2) / 0.12f; put(x, y, '.', c); continue; }  // atmosphère
                star(x, y, 0.994f); continue;
            }
            float nz = sqrtf(1 - d2);
            float y2 = ny * cosf(tl) - nz * sinf(tl), z2 = ny * sinf(tl) + nz * cosf(tl);  // axe penché
            float lon = atan2f(nx, z2) + rot, lat = asinf(std::clamp(y2, -1.f, 1.f));
            float lu = lon / 6.283f * 16, la = lat / 1.5708f * 5;
            bool grid = fabsf(lu - roundf(lu)) < 0.07f || fabsf(la - roundf(la)) < 0.08f;
            float land = fbm(cosf(lon) * 1.5f + 5, sinf(lon) * 1.5f + lat * 1.8f);
            float lum = 0.35f + 0.65f * std::max(0.f, nx * -0.5f + ny * -0.4f + nz * 0.75f);
            if (land > 0.55f) { ImVec4 c = hsv(h0, sa * 0.8f, lum); put(x, y, land > 0.65f ? '#' : '%', c); }
            else if (grid) { ImVec4 c = hsv(h0, sa * 0.5f, lum); c.w = 0.75f; put(x, y, fabsf(la - roundf(la)) < 0.08f ? '-' : '|', c); }
            else if (hash2(x, y) > 0.7f) { ImVec4 c = hsv(h0, sa, lum * 0.5f); c.w = 0.35f; put(x, y, '.', c); }
        }
        for (int k = 0; k < 2; k++) {  // deux satellites
            float om = t * (0.7f + k * 0.4f) + k * 2, rr = R * (1.35f + k * 0.2f), inc = k ? 0.5f : -0.25f;
            float sx = cosf(om) * rr, sy = sinf(om) * rr * 0.3f + cosf(om) * rr * inc * 0.3f;
            if (sinf(om) < 0 && sx * sx + sy * sy < R * R) continue;  // derrière le globe
            ImVec4 c = hsv(h0 + 0.5f, std::max(sa, 0.4f), 1);
            put((int)((gc.x + sx) / cw), (int)((gc.y + sy) / chh), '+', c);
        }
    } else if (kind == 18) {  // orage : nuages lourds, éclairs qui illuminent tout, pluie battante
        float W = b.x - a.x, H = b.y - a.y;
        float cyc = t / 2.6f, ph = cyc - floorf(cyc);
        int seed = (int)floorf(cyc);
        bool bolt = hash2(seed, 5) > 0.3f && ph < 0.12f;
        float flash = bolt ? (ph < 0.04f || (ph > 0.07f && ph < 0.1f) ? 1.f : 0.4f) : 0;
        for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
            float yy = (float)y / rows, n = yy < 0.42f ? fbm(x * 0.05f + t * 0.15f, y * 0.12f + t * 0.05f) : 0;  // nuages : en haut seulement
            float cl = std::clamp((n - 0.3f) * 2.5f, 0.f, 1.f) * std::clamp((0.42f - yy) * 4, 0.f, 1.f);
            if (cl > 0.05f) { ImVec4 c = hsv(h0, sa * 0.4f, 0.2f + 0.3f * cl + 0.5f * flash); c.w = 0.4f + 0.5f * cl; put(x, y, ramp[1 + (int)(cl * (nr - 1))], c); continue; }
            if (y >= rows - 1) { ImVec4 c = hsv(h0, sa * 0.5f, 0.3f + 0.6f * flash); put(x, y, '_', c); }
        }
        if (bolt) {  // l'éclair : une marche au hasard vers le bas, avec une branche
            float bx = cols * (0.2f + 0.6f * hash2(seed, 6));
            for (int y = (int)(rows * 0.3f); y < rows - 1; y++) {
                float step = (hash2(seed * 31 + y, 7) - 0.5f) * 2.4f;
                bx += step;
                ImVec4 c = hsv(h0, sa * 0.15f, 1);
                put((int)bx, y, step > 0.5f ? '\\' : step < -0.5f ? '/' : '|', c);
                if (y == (int)(rows * 0.55f)) for (int k = 1; k < 8; k++) put((int)bx + k, y + k, '\\', ImVec4{c.x, c.y, c.z, 0.7f});
            }
        }
        for (int i = 0; i < 300; i++) {  // pluie battante, en biais
            float px = fmodf(hash2(i, 101) * W * 1.2f + t * 120, W * 1.2f) - W * 0.1f, py = fmodf(hash2(i, 102) * H + t * 520 * (0.7f + 0.5f * hash2(i, 103)), H);
            ImVec4 c = hsv(h0, sa * 0.3f, 0.6f + 0.4f * flash); c.w = 0.25f + 0.25f * flash;
            put((int)(px / cw), (int)(py / chh), '/', c);
        }
    } else if (kind == 19) {  // égaliseur : barres qui dansent (plus fort quand la musique joue), reflet en dessous
        int nb = std::max(8, cols / 2), base = (int)(rows * 0.68f);
        float energy = isPlaying() ? 1.f : 0.35f;
        for (int i = 0; i < nb; i++) {
            float u = (float)i / nb;
            float beat = powf(std::max(0.f, sinf(t * 7.8f)), 8) * (1 - u) * 0.5f;  // le « boum » des basses à gauche
            float hgt = std::clamp((0.15f + 0.7f * fbm(i * 0.18f, t * 1.8f) + beat) * energy * (1.1f - 0.35f * u), 0.04f, 1.f);
            if (live) {  // le vrai son : chaque barre suit sa bande de fréquences
                float bf = u * 15, fr = bf - floorf(bf);
                int b0 = (int)bf;
                hgt = std::clamp(0.04f + 0.96f * (spec[b0] * (1 - fr) + spec[std::min(b0 + 1, 15)] * fr), 0.04f, 1.f);
            }
            int top = base - (int)(hgt * base * 0.9f);
            for (int y = top; y < base; y++) {
                float k = (float)(base - y) / (base * 0.9f);
                ImVec4 c = hsv(h0 + k * 0.08f, sa * (1 - 0.3f * k), 0.5f + 0.5f * k);
                put(i * 2, y, y == top ? '=' : '#', c);
            }
            for (int y = base + 1; y < base + 1 + (base - top) / 2 && y < rows; y++) {  // reflet
                ImVec4 c = hsv(h0, sa, 0.5f); c.w = 0.25f * (1 - (float)(y - base) / ((base - top) / 2 + 1));
                put(i * 2, y, ':', c);
            }
        }
        for (int x = 0; x < cols; x++) { ImVec4 c = hsv(h0, sa * 0.5f, 0.6f); c.w = 0.5f; put(x, base, '-', c); }
    } else if (kind == 20) {  // pochette : la pochette du titre en cours redessinée en caractères, qui dérive et pulse
        struct Img { int w = 0, h = 0; std::vector<uint8_t> px; };
        static std::map<std::string, Img> cache;
        static std::set<std::string> busy;
        Track* tr = current();
        std::string src = tr ? tr->image : "";
        auto it = cache.find(src);
        if (!src.empty() && it == cache.end() && busy.insert(src).second)
            std::thread([src] {  // décodée une fois, petite (128 px), hors de l'interface
                Img im;
                plat::decodeImage(src, 128, im.px, im.w, im.h);
                std::lock_guard lk(g_mx);
                if (cache.size() > 12) cache.clear();
                cache[src] = std::move(im); busy.erase(src);
                wake();
            }).detach();
        if (it == cache.end() || it->second.px.empty()) {  // pas encore là : quelques étoiles
            for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) star(x, y, 0.99f);
        } else {
            const Img& im = it->second;
            float W = b.x - a.x, H = b.y - a.y, M = std::max(W, H);
            float z = 1.06f + 0.05f * sinf(t * 0.13f) + 0.04f * bass;  // zoom lent + pulse sur les basses
            float pu = 0.03f * sinf(t * 0.09f), pv = 0.03f * cosf(t * 0.07f);
            bool real = g_set.asciiColor <= 1 || album;  // accent, album ou « couleurs de l'effet » : les vraies couleurs de la pochette
            for (const Run& ln : runs) for (int y = ln.y, x = ln.x0; x < ln.x1; x++) {
                float u = 0.5f + pu + ((x + 0.5f) * cw - W * 0.5f) / (M * z), v = 0.5f + pv + ((y + 0.5f) * chh - H * 0.5f) / (M * z);
                if (u < 0 || v < 0 || u >= 1 || v >= 1) continue;
                const uint8_t* q = &im.px[((size_t)(v * im.h) * im.w + (size_t)(u * im.w)) * 4];
                float r = q[0] / 255.f, g = q[1] / 255.f, bl = q[2] / 255.f, lum = r * 0.3f + g * 0.59f + bl * 0.11f;
                int ri = (int)(lum * (nr - 1)) + 1;
                if (hash2(x + (int)(t * 3), y) > 0.985f) ri = std::clamp(ri + (hash2(x, y + (int)(t * 3)) > 0.5f ? 1 : -1), 1, nr);  // quelques caractères qui scintillent
                ImVec4 c = real ? ImVec4{std::min(1.f, r * 1.15f + 0.05f), std::min(1.f, g * 1.15f + 0.05f), std::min(1.f, bl * 1.15f + 0.05f), 1} : hsv(h0, sa, 0.25f + 0.75f * lum);
                c.w = 0.3f + 0.7f * lum;
                put(x, y, ramp[ri], c);
            }
        }
    }
    if (room) dl->PrimUnreserve(6 * room, 4 * room);
    dl->AddRectFilledMultiColor(a, b, col(0, 0, 0, 0.15f), col(0, 0, 0, 0.15f), col(0, 0, 0, 0.35f), col(0, 0, 0, 0.35f));  // texte de l'interface lisible
}

// Image qui s'efface vers la droite : pleine jusqu'à `from` (fraction de la largeur), puis transparente au bord (courbe douce).
static void imageFade(ImDrawList* dl, ImTextureID tx, ImVec2 a, ImVec2 b, float from, float alpha = 1, bool down = false, bool both = false) {  // down : vers le bas (écran vertical) ; both : des deux côtés, pleine au milieu
    const int N = 16;  // bandes : la transparence passe d'un sommet à l'autre
    auto al = [&](float u) { if (both) u = std::fabs(2 * u - 1); float t = u <= from ? 0 : (u - from) / (1 - from); return (ImU32)(255 * alpha * (1 - t * t * (3 - 2 * t))) << IM_COL32_A_SHIFT | 0x00FFFFFF; };
    dl->PushTexture(tx);
    dl->PrimReserve(6 * N, 4 * N);
    for (int k = 0; k < N; k++) {
        float u0 = both ? k / (float)N : k == 0 ? 0 : from + (1 - from) * (k - 1) / (N - 1), u1 = both ? (k + 1) / (float)N : from + (1 - from) * k / (N - 1);
        ImDrawIdx i = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteIdx(i); dl->PrimWriteIdx(i + 1); dl->PrimWriteIdx(i + 2); dl->PrimWriteIdx(i); dl->PrimWriteIdx(i + 2); dl->PrimWriteIdx(i + 3);
        if (down) {
            float y0 = a.y + (b.y - a.y) * u0, y1 = a.y + (b.y - a.y) * u1;
            dl->PrimWriteVtx({a.x, y0}, {0, u0}, al(u0)); dl->PrimWriteVtx({b.x, y0}, {1, u0}, al(u0));
            dl->PrimWriteVtx({b.x, y1}, {1, u1}, al(u1)); dl->PrimWriteVtx({a.x, y1}, {0, u1}, al(u1));
        } else {
            float x0 = a.x + (b.x - a.x) * u0, x1 = a.x + (b.x - a.x) * u1;
            dl->PrimWriteVtx({x0, a.y}, {u0, 0}, al(u0)); dl->PrimWriteVtx({x1, a.y}, {u1, 0}, al(u1));
            dl->PrimWriteVtx({x1, b.y}, {u1, 1}, al(u1)); dl->PrimWriteVtx({x0, b.y}, {u0, 1}, al(u0));
        }
    }
    dl->PopTexture();
}

// Pochette en grand : la plus haute définition que donne le service (les listes n'utilisent que la petite).
static std::string hiRes(std::string u) {
    auto swap = [&](const char* a, const char* b) { if (size_t p = u.find(a); p != std::string::npos) { u.replace(p, strlen(a), b); return true; } return false; };
    if (u.find("i.scdn.co/image/") != std::string::npos) swap("00001e02", "0000b273") || swap("00004851", "0000b273");  // Spotify : 300 / 64 -> 640 px
    else if (u.find("sndcdn.com") != std::string::npos) swap("-t300x300.", "-t500x500.") || swap("-large.", "-t500x500.");  // SoundCloud
    else if (u.find("mzstatic.com") != std::string::npos) swap("300x300", "1000x1000") || swap("100x100", "1000x1000");  // Apple / iTunes
    else if (u.find("dzcdn.net") != std::string::npos) swap("250x250", "1000x1000");  // Deezer
    return u;
}

// Pochette du titre en cours, en haute définition (la petite en attendant) ; la précédente tant que la nouvelle n'est pas chargée. alpha : elle apparaît en douceur.
static ImTextureID coverHD(float& alpha) {
    static std::string shown;
    static double t = -10;
    auto get = [](const std::string& u) { ImTextureID x = tex(hiRes(u), 1280); return x ? x : tex(u, 300); };
    if (g_cur.image != shown && (g_cur.image.empty() || get(g_cur.image))) { shown = g_cur.image; t = bgTime(); }
    alpha = g_set.animations ? (float)std::min(1.0, (bgTime() - t) / 0.6) : 1.f;
    if (alpha < 1) g_anim = true;
    return get(shown);
}

// La pochette floutée en grand, qui dérive lentement, avec deux taches de ses couleurs (comme Apple Music).
static void coverBackdrop(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    static std::string cur, prev;
    static double fadeT = 0;
    Track* t = current();
    std::string img = t ? t->image : "";
    if (img != cur && (img.empty() || tex(img, 64, true))) { prev = cur; cur = img; fadeT = bgTime(); }  // change quand la nouvelle est prête
    float k = g_set.animations ? (float)std::min(1.0, (bgTime() - fadeT) / 0.8) : 1.f;
    if (k < 1) g_anim = true;
    float tm = g_set.animations ? (float)bgTime() : 0, W = b.x - a.x, H = b.y - a.y, R = std::max(W, H) * 0.75f;
    if (g_set.animations) g_animSlow = true;
    ImVec2 c{a.x + W * (0.5f + 0.06f * sinf(tm * 0.07f)), a.y + H * (0.5f + 0.06f * cosf(tm * 0.05f))};
    float z = R * (1.0f + 0.08f * sinf(tm * 0.04f));
    dl->AddRectFilled(a, b, col(0.02f, 0.02f, 0.03f));
    if (k < 1 && !prev.empty()) fillImage(dl, c - ImVec2{z, z}, c + ImVec2{z, z}, prev, 64, true);
    if (!cur.empty()) fillImage(dl, c - ImVec2{z, z}, c + ImVec2{z, z}, cur, 64, true, col(1, 1, 1, k));
    if (auto it = g_pal.find(cur); it != g_pal.end())  // deux taches de couleur de la pochette qui tournent
        for (int i = 0; i < 2; i++) glow(dl, {a.x + W * (0.5f + 0.35f * cosf(tm * 0.09f + i * 3.1f)), a.y + H * (0.5f + 0.3f * sinf(tm * 0.11f + i * 3.1f))}, R * 0.7f, it->second.c[i], 0.35f);
}

// Le fond choisi dans les réglages : dans la fenêtre (screens vide), ou étalé sur le bureau (photos : une par écran, comme Windows ; rien d'assombri, il n'y a pas de texte à lire devant).
static void paintBg(ImDrawList* dl, ImVec2 a, ImVec2 b, const std::vector<ImVec4>& screens) {
    int bg = g_set.bg;
    ImVec4 tint{g_set.tint[0], g_set.tint[1], g_set.tint[2], 1};
    if (bg == 6) { halloweenNight(dl, a, b); drawParticles(dl, a, b); return; }
    if (bg >= 10) {  // ASCII et visualiseur ; sur le bureau, le centre de la scène est au milieu de l'écran principal
        ImVec2 p0 = a, p1 = b;
        if (!screens.empty()) {
            ImVec2 c{screens[0].x + screens[0].z / 2, screens[0].y + screens[0].w / 2}, h{std::max(c.x - a.x, b.x - c.x), std::max(c.y - a.y, b.y - c.y)};
            p0 = c - h; p1 = c + h;
        }
        artBg(dl, p0, p1, bg, 14 * g_set.asciiSize);
        drawParticles(dl, a, b);
        return;
    }
    if (bg == 2) {  // fond uni : dégradé de la teinte du thème
        ImU32 top = ImGui::GetColorU32(tint), bot = ImGui::GetColorU32(scale(tint, 0.4f));
        dl->AddRectFilledMultiColor(a, b, top, top, bot, bot);
        drawParticles(dl, a, b);
        return;
    }
    dl->AddRectFilled(a, b, ImGui::GetColorU32(tint));
    Track* t = current();
    if (bg >= 7) {  // 7 Evangelion, 8 Code Geass, 9 Bleach
        if (screens.empty()) evaWallpaper(dl, a, b);
        for (auto& m : screens) evaWallpaper(dl, {m.x, m.y}, {m.x + m.z, m.y + m.w});
    }
    else if (bg == 3 && t) {  // la pochette nette et entière au milieu (de la fenêtre ou de l'écran principal), ses bords se fondent dans son flou
        coverBackdrop(dl, a, b);
        ImVec4 m = screens.empty() ? ImVec4{a.x, a.y, b.x - a.x, b.y - a.y} : screens[0];
        ImVec2 h = ImVec2{1, 1} * (std::min(m.z, m.w) / 2), c{m.x + m.z / 2, m.y + m.w / 2};
        float k;
        if (ImTextureID tx = coverHD(k)) imageFade(dl, tx, c - h, c + h, 0.5f, k, m.w > m.z, true);
    }
    else if (bg >= 3) {  // 4 néon, 5 aurore animée (et 3 quand rien ne joue)
        float W = b.x - a.x, H = b.y - a.y, R = std::max(W, H);
        ImVec4 ac = acc(), c[4] = {ac, {0.10f, 0.85f, 1.00f, 1}, {0.55f, 0.25f, 1.00f, 1}, scale(ac, 0.7f)};  // accent + cyan + violet néon
        float tm = 0;
        if (bg == 5 && g_set.animations) {
            tm = (float)bgTime() * 3;
            g_animBg = true;
            for (auto& ci : c) {  // les couleurs tournent lentement sur le cercle chromatique
                float h, sat, v;
                ImGui::ColorConvertRGBtoHSV(ci.x, ci.y, ci.z, h, sat, v);
                ImGui::ColorConvertHSVtoRGB(fmodf(h + tm * 0.01f, 1.f), sat, v, ci.x, ci.y, ci.z);
            }
        }
        float amp = bg == 5 ? 1.9f : 1.f;
        ImVec2 p[4] = {
            {a.x + W * (0.15f + amp * 0.12f * sinf(tm * 0.21f)), a.y + H * (0.20f + amp * 0.12f * cosf(tm * 0.17f))},
            {a.x + W * (0.85f + amp * 0.10f * cosf(tm * 0.13f)), a.y + H * (0.15f + amp * 0.14f * sinf(tm * 0.19f))},
            {a.x + W * (0.20f + amp * 0.14f * cosf(tm * 0.11f)), a.y + H * (0.85f + amp * 0.10f * sinf(tm * 0.23f))},
            {a.x + W * (0.80f + amp * 0.12f * sinf(tm * 0.15f)), a.y + H * (0.80f + amp * 0.12f * cosf(tm * 0.12f))}};
        for (int i = 0; i < 4; i++) glow(dl, p[i], R * 0.42f, c[i], 0.6f);
    } else {
        static std::string cur, prev;
        static double fadeT = 0;
        std::string img = t && bg == 0 ? t->image : "";
        if (img != cur && (img.empty() || tex(img, 64, true))) { prev = cur; cur = img; fadeT = bgTime(); }  // change quand la nouvelle est prête
        float fade = g_set.animations ? (float)std::min(1.0, (bgTime() - fadeT) / 0.8) : 1.f;
        if (fade < 1) g_anim = true;
        auto draw = [&](const std::string& s, float alpha) {
            ImU32 tc = col(1, 1, 1, alpha);
            if (ImTextureID tx = s.empty() ? 0 : tex(s, 64, true)) {
                float W = b.x - a.x, H = b.y - a.y, u = W > H ? 0 : (1 - W / H) / 2, v = W > H ? (1 - H / W) / 2 : 0;
                dl->AddImage(tx, a, b, {u, v}, {1 - u, 1 - v}, tc);
            } else if (!screens.empty()) {
                for (auto& m : screens) fillImage(dl, {m.x, m.y}, {m.x + m.z, m.y + m.w}, g_wall, 160, true, tc);
            } else if (ImTextureID wt = tex(g_wall, 160, true)) {  // pas de pochette : fond d'écran flouté, aligné sur l'écran = verre dépoli
                ImVec2 uv0{0, 0}, uv1{1, 1};
                plat::wallpaperUV(uv0, uv1);
                dl->AddImage(wt, a, b, uv0, uv1, tc);
            }
        };
        draw(prev, 1);
        draw(cur, fade);
    }
    if (screens.empty()) {
        if (g_set.tintAmt > 0) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImVec4{tint.x, tint.y, tint.z, g_set.tintAmt}));  // teinte du thème
        float d = g_set.dim;
        dl->AddRectFilledMultiColor(a, b, col(0, 0, 0, d * 0.65f), col(0, 0, 0, d * 0.65f), col(0, 0, 0, std::min(1.f, d * 1.35f)), col(0, 0, 0, std::min(1.f, d * 1.35f)));
    }
    drawParticles(dl, a, b);
}

static void drawBackground(ImGuiViewport* vp) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec2 a = vp->Pos, b = vp->Pos + vp->Size;
    ImVec4 tint{g_set.tint[0], g_set.tint[1], g_set.tint[2], 1};
    int bg = g_set.bg;
    g_animBg = g_animSlow = false;
    if (g_full && bg >= 10) {  // plein écran avec un fond ASCII : il passe derrière les paroles, assombri pour les lire
        artBg(dl, a, b, bg, 16 * g_set.asciiSize);
        dl->AddRectFilled(a, b, col(0, 0, 0, 0.35f));
        return;
    }
    if (g_full) {  // plein écran : la pochette floutée en grand, qui dérive lentement (comme Apple Music)
        coverBackdrop(dl, a, b);
        dl->AddRectFilledMultiColor(a, b, col(0, 0, 0, 0.55f), col(0, 0, 0, 0.45f), col(0, 0, 0, 0.62f), col(0, 0, 0, 0.72f));  // pochettes claires : texte lisible
        return;
    }
    if (g_mini) {  // mini-lecteur : toujours la pochette floutée (comme le lecteur d'Apple), assombrie pour le texte
        Track* t = current();
        float v = std::max(0.f, (1 - (b.y - a.y) / (b.x - a.x)) * 0.5f);  // fenêtre large : on garde la bande du milieu
        if (ImTextureID tx = t ? tex(t->image, 64, true) : 0) dl->AddImage(tx, a, b, {0, v}, {1, 1 - v});
        else dl->AddRectFilledMultiColor(a, b, ImGui::GetColorU32(tint), ImGui::GetColorU32(tint), ImGui::GetColorU32(scale(tint, 0.4f)), ImGui::GetColorU32(scale(tint, 0.4f)));
        dl->AddRectFilledMultiColor(a, b, col(0, 0, 0, 0.55f), col(0, 0, 0, 0.45f), col(0, 0, 0, 0.62f), col(0, 0, 0, 0.72f));  // pochettes claires : le texte blanc reste lisible
        return;
    }
    paintBg(dl, a, b, {});
}
static void setTopmost() { plat::setTopmost(g_set.topmost || g_mini); }
static bool g_miniLyrics = false;
static int miniHeight() { return (int)((g_miniLyrics ? 272 : 156) * S); }

static void toggleFull();
static void toggleMini() {
    if (g_full) toggleFull();  // on quitte le plein écran d'abord (taille de fenêtre d'avant)
    g_mini = !g_mini;
    if (g_mini) plat::enterMini((int)(440 * S), miniHeight());  // en bas à droite de l'écran
    else plat::leaveMini();                                      // taille d'avant, même si la fenêtre était agrandie
    setTopmost();
}

static void toggleMiniLyrics() {  // agrandit le mini-lecteur vers le haut pour afficher les paroles
    g_miniLyrics = !g_miniLyrics;
    plat::setMiniHeight(miniHeight());
}

// ---------- police de l'interface (choisie dans les réglages) ----------
// Fichiers rangés dans assets/fonts du dépôt GitHub (licences OFL / UFL), téléchargés la 1re fois dans <données>/fonts.
struct UIFont { const char* id, *name, *reg, *bold; };
static const UIFont kUIFonts[] = {
    {"", "System (Segoe UI / Inter)", "", ""},
    {"poppins", "Poppins", "Poppins-Regular.ttf", "Poppins-Bold.ttf"},
    {"lato", "Lato", "Lato-Regular.ttf", "Lato-Bold.ttf"},
    {"ubuntu", "Ubuntu", "Ubuntu-Regular.ttf", "Ubuntu-Bold.ttf"},
    {"spacemono", "Space Mono", "SpaceMono-Regular.ttf", "SpaceMono-Bold.ttf"},
    {"monocraft", "Monocraft (Minecraft-style)", "Monocraft.ttf", "Monocraft-Bold.ttf"},
    {"pressstart", "Press Start 2P (pixel)", "PressStart2P-Regular.ttf", "PressStart2P-Regular.ttf"},
};
static ImFont *g_sysRegular, *g_sysBold;  // polices du système, chargées au démarrage
static bool g_fontDirty = false;           // police à (ré)appliquer avant la prochaine image

static const UIFont* uiFont() {
    for (auto& f : kUIFonts) if (g_set.font == f.id) return &f;
    return &kUIFonts[0];
}
static fs::path fontPath(const char* file) { return g_dir / "fonts" / file; }

static void applyFont() {  // g_mx tenu, avant ImGui::NewFrame (app::tick / initUI)
    static std::map<std::string, std::pair<ImFont*, ImFont*>> loaded;  // une seule fois par police
    const UIFont* f = uiFont();
    ImFont *r = g_sysRegular, *b = g_sysBold;
    if (*f->reg && fileExists(fontPath(f->reg)) && fileExists(fontPath(f->bold))) {
        auto& p = loaded[f->id];
        if (!p.first) p = {plat::loadFont(ustr(fontPath(f->reg))), plat::loadFont(ustr(fontPath(f->bold)))};
        if (p.first && p.second) { r = p.first; b = p.second; }
    }
    ImGui::GetIO().FontDefault = r;
    g_bold = b;
}

static void chooseFont(const std::string& id) {  // g_mx tenu : télécharge si besoin, puis applique
    g_set.font = id;
    saveSettings();
    const UIFont* f = uiFont();
    if (!*f->reg || (fileExists(fontPath(f->reg)) && fileExists(fontPath(f->bold)))) { g_fontDirty = true; return; }
    g_status = std::string("Downloading font ") + f->name + "...";
    std::thread([f] {
        bool ok = true;
        for (const char* file : {f->reg, f->bold}) {
            if (fileExists(fontPath(file))) continue;
            std::string ttf = plat::httpGet(std::string("https://raw.githubusercontent.com/") + kRepo + "/main/assets/fonts/" + file);
            bool valid = ttf.size() > 1000 && (ttf.rfind(std::string("\0\1\0\0", 4), 0) == 0 || ttf.rfind("OTTO", 0) == 0 || ttf.rfind("true", 0) == 0);  // vraie police, pas une page d'erreur
            std::error_code ec;
            fs::create_directories(fontPath(file).parent_path(), ec);
            if (valid) std::ofstream(fontPath(file), std::ios::binary) << ttf;
            ok = ok && valid;
        }
        std::lock_guard lk(g_mx);
        g_status = ok ? "" : "Font: download failed";
        g_fontDirty = true;
        wake();
    }).detach();
}

// ---------- logo (choisi dans les réglages) ----------
static bool g_logoDirty = false;  // un logo vient d'être téléchargé : à appliquer
static std::string logoSrc() { return g_set.logo.empty() ? std::string("icon:") : g_set.logo; }

static void applyLogo() {  // icône de la fenêtre / barre des tâches / Dock
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (g_set.logo.empty() || !plat::decodeImage(g_set.logo, 256, px, w, h)) { plat::setAppIcon(nullptr, 0, 0); return; }
    int n = std::min(w, h), x0 = (w - n) / 2, y0 = (h - n) / 2;  // carré, centré
    std::vector<uint8_t> sq((size_t)n * n * 4);
    for (int y = 0; y < n; y++) std::copy_n(&px[((size_t)(y + y0) * w + x0) * 4], n * 4, &sq[(size_t)y * n * 4]);
    plat::setAppIcon(sq.data(), n, n);
}

// ---------- mise à jour automatique (versions publiées sur GitHub) ----------
struct Update { int version = 0; std::string url, notes; bool busy = false; };
static std::string g_newsText;  // « Nouveautés » à afficher (fenêtre)
static int g_newsVersion = 0;
static bool g_openNews = false, g_openUpdate = false;

static std::string cleanNotes(const std::string& body) {  // texte de la version GitHub, sans les lignes techniques
    std::istringstream in(body);
    std::string out;
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.find("Co-Authored-By") != std::string::npos) continue;
        out += l + "\n";
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}

static void showNews(int version) {  // g_mx tenu : nouveautés d'une version publiée
    if (version <= 0) return;
    std::thread([version] {
        json r = json::parse(plat::httpGet(std::string("https://api.github.com/repos/") + kRepo + "/releases/tags/v" + std::to_string(version)), nullptr, false);
        std::string notes = r.is_object() ? cleanNotes(jstr(r, "body")) : "";
        std::lock_guard lk(g_mx);
        g_newsText = notes;
        g_newsVersion = version; g_openNews = true;
        wake();
    }).detach();
}
static Update g_update;
static ImVec4 g_updRect;      // bouton « Mise à jour disponible » (la barre de titre ne doit pas le prendre pour une poignée)
static double g_updT = -1e9;  // dernière vérification

static std::string g_updMsg;  // résultat de « Rechercher une mise à jour »

static void checkUpdate(bool manual = false) {  // g_mx tenu
    if (GLASS_VERSION <= 0) { if (manual) g_updMsg = "Version built on this PC: get Glass from the GitHub releases page to receive updates."; return; }
    if (manual) g_updMsg = "Checking...";
    std::thread([manual] {
        json r = json::parse(plat::httpGet(std::string("https://api.github.com/repos/") + kRepo + "/releases/latest"), nullptr, false);
        int v = atoi(jstr(r, "tag_name").c_str() + 1);  // "v12" -> 12
#ifdef _WIN32
        const char* want = "Glass-windows.zip";
#else
        const char* want = "Glass-mac.zip";
#endif
        std::lock_guard lk(g_mx);
        if (v > GLASS_VERSION && r.is_object() && r["assets"].is_array())
            for (auto& a : r["assets"]) if (jstr(a, "name") == want) { g_update.version = v; g_update.url = jstr(a, "browser_download_url"); g_update.notes = cleanNotes(jstr(r, "body")); }
        if (manual) {
            g_updMsg = v <= 0 ? "Couldn't check (no internet?)"
                     : g_update.version > GLASS_VERSION ? "Version " + std::to_string(g_update.version) + " available!"
                     : "You have the latest version (" + std::to_string(GLASS_VERSION) + ")";
            g_status = g_updMsg;
        }
        wake();
    }).detach();
}

static void installUpdate() {  // g_mx tenu
    if (g_update.busy || g_update.url.empty()) return;
    g_update.busy = true;
    std::thread([url = g_update.url] {
        fs::path zip = g_dir / "update.zip";
        std::string err = httpDownload(url, zip, "Update") ? plat::installUpdate(zip) : "download failed";
        std::lock_guard lk(g_mx);
        g_update.busy = false;
        g_status = err.empty() ? "Update installed: Glass is restarting..." : "Update: " + err;
        wake();
    }).detach();
}

static void titleBar(ImGuiViewport* vp, float tb) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
#ifdef __APPLE__
    ImVec2 o = vp->Pos + ImVec2{70 * S, 0};
    const int nb = 1;
    const float cy = 14 * S;  // à la hauteur des boutons ronds du Mac (barre de titre standard de 28 points)
#else
    ImVec2 o = vp->Pos;
    const int nb = 4;
    const float cy = tb * 0.5f;
#endif
    std::string ls = logoSrc();
    if (ImTextureID logo = tex(ls, 64)) {
        ImVec2 d = g_texDim[ls + "|64"], uv0{0, 0}, uv1{1, 1};  // image pas carrée : on garde le centre
        if (d.x > d.y && d.x > 0) { uv0.x = (1 - d.y / d.x) / 2; uv1.x = 1 - uv0.x; }
        if (d.y > d.x && d.y > 0) { uv0.y = (1 - d.x / d.y) / 2; uv1.y = 1 - uv0.y; }
        dl->AddImageRounded(logo, o + ImVec2{14 * S, cy - 10 * S}, o + ImVec2{34 * S, cy + 10 * S}, uv0, uv1, IM_COL32_WHITE, 5 * S);
    } else dl->AddCircleFilled(o + ImVec2{24 * S, cy}, 7 * S, accU());
    float th = g_bold->CalcTextSizeA(15 * S, FLT_MAX, 0, "Glass").y;  // centré quelle que soit la police (Segoe UI, Inter)
    dl->AddText(g_bold, 15 * S, o + ImVec2{40 * S, cy - th * 0.5f}, col(1, 1, 1, 0.95f), "Glass");
    o = vp->Pos;
    if (!g_status.empty()) {
        ImVec2 ts = ImGui::CalcTextSize(g_status.c_str());
        textAt(dl, o + ImVec2{std::max(120 * S, (vp->Size.x - ts.x) * 0.5f), cy - ImGui::GetFontSize() * 0.5f}, vp->Size.x * 0.5f, col(1, 1, 1, 0.6f), g_status);
    }
    float bw = 46 * S;
    g_updRect = {};
    if (g_update.version > GLASS_VERSION) {  // une nouvelle version est publiée : un clic l'installe
        const char* txt = g_update.busy ? "Updating..." : "Update available";
        float w = ImGui::CalcTextSize(txt).x + 28 * S, h = 26 * S;
        ImVec2 p = o + ImVec2{vp->Size.x - bw * nb - w - 12 * S, (tb - h) * 0.5f};
        ImGui::SetCursorScreenPos(p);
        if (ImGui::InvisibleButton("##upd", {w, h}) && !g_update.busy) g_openUpdate = true;
        bool hov = ImGui::IsItemHovered();
        ImGui::SetItemTooltip("Glass %d is out (you have %d) - click to see what's new", g_update.version, GLASS_VERSION);
        if (g_set.neon > 0) glow(dl, p + ImVec2{w, h} * 0.5f, w * 0.6f, acc(), 0.3f * g_set.neon);
        dl->AddRectFilled(p, p + ImVec2{w, h}, ImGui::GetColorU32(ImVec4{acc().x, acc().y, acc().z, hov ? 1.f : 0.8f}), h * 0.5f);
        dl->AddText(p + ImVec2{14 * S, (h - ImGui::GetFontSize()) * 0.5f}, col(0, 0, 0, 0.85f), txt);
        g_updRect = {p.x - o.x, p.y - o.y, w, h};
    }
    const char* icons[4] = {I_MINI, I_MIN, plat::maximized() ? I_RESTORE : I_MAX, I_CLOSE};
    for (int i = 0; i < nb; i++) {
        ImGui::SetCursorPos({vp->Size.x - bw * (nb - i), 0});
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool click = ImGui::InvisibleButton("##w", {bw, tb - 6 * S});
        if (ImGui::IsItemHovered()) dl->AddRectFilled(p, p + ImVec2{bw, tb - 6 * S}, i == 3 ? col(0.9f, 0.15f, 0.15f) : col(1, 1, 1, 0.08f));
        if (i == 0) ImGui::SetItemTooltip("Mini player");
        iconAt(dl, p + ImVec2{bw, tb - 6 * S} * 0.5f, icons[i], (i == 0 ? 13 : 10) * S, col(1, 1, 1, 0.9f));
        ImGui::PopID();
        if (click) {
            if (i == 0) toggleMini();
            else if (i == 1) plat::minimize();
            else if (i == 2) plat::toggleMaximize();
            else plat::close();
        }
    }
}

static bool hasI(const std::string& s, const char* q) {
    return std::search(s.begin(), s.end(), q, q + strlen(q), [](char a, char b) { return tolower((unsigned char)a) == tolower((unsigned char)b); }) != s.end();
}

// Recherche : ta bibliothèque tout de suite, le catalogue Spotify une demi-seconde après la frappe.
// Retient une recherche envoyée. On tape lettre par lettre : « trip » puis « trippie » ne garde que « trippie ».
static void rememberSearch(const std::string& q) {
    auto& h = g_set.searchHist;
    std::string lq = lower(q);
    if (!h.empty()) {
        std::string l0 = lower(h[0]);
        if (l0.rfind(lq, 0) == 0) return;            // on efface des lettres : la recherche plus longue reste
        if (lq.rfind(l0, 0) == 0) h.erase(h.begin());  // on continue de taper : elle remplace la précédente
    }
    h.erase(std::remove_if(h.begin(), h.end(), [&](const std::string& x) { return lower(x) == lq; }), h.end());
    h.insert(h.begin(), q);
    if (h.size() > 8) h.resize(8);
    saveSettings();
}
static void updateSearch() {
    g_search.tracks.clear();
    g_search.loaded = true;
    if (!g_searchBuf[0]) return;
    std::set<std::string> seen;
    for (auto& l : g_lists) for (auto& t : l.tracks)
        if (g_search.tracks.size() < 200 && (hasI(t.title, g_searchBuf) || hasI(t.artist, g_searchBuf) || hasI(t.album, g_searchBuf)) && seen.insert(t.uri).second)
            g_search.tracks.push_back(t);
    g_searchT = now();
}

// Fond d'une ligne de la colonne de gauche (dernier élément ImGui) : survol qui apparaît en douceur, sélection = pastille teintée + barre d'accent.
static void rowHighlight(ImDrawList* dl, ImVec2 p, ImVec2 sz, bool sel) {
    bool hov = ImGui::IsItemHovered();
    float hv = animTo(ImGui::GetItemID() + 1, hov ? 1.f : 0.f, 18), sv = animTo(ImGui::GetItemID() + 2, sel ? 1.f : 0.f, 14);
    float r = std::min(12.f, g_set.rounding * 0.6f + 4) * S;
    if (hv > 0) dl->AddRectFilled(p, p + sz, col(1, 1, 1, 0.06f * hv), r);
    if (sv > 0) {
        ImVec4 a = acc();
        dl->AddRectFilled(p, p + sz, ImGui::GetColorU32(ImVec4{a.x, a.y, a.z, 0.16f * sv}), r);
        float bh = sz.y * 0.4f * sv;
        dl->AddRectFilled({p.x + 1 * S, p.y + (sz.y - bh) * 0.5f}, {p.x + 4 * S, p.y + (sz.y + bh) * 0.5f}, accU(), 2 * S);
    }
    if (ImGui::IsItemActive()) dl->AddRectFilled(p, p + sz, col(1, 1, 1, 0.05f), r);  // appui : réponse immédiate
}

static void navItem(const char* id, const char* icon, const char* label, const char* view) {  // Accueil...
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = 40 * S, iw = ImGui::GetContentRegionAvail().x;
    bool sel = g_view == view && !g_lyricsOpen;
    if (ImGui::InvisibleButton(id, {iw, h})) { g_view = view; g_lyricsOpen = false; }
    rowHighlight(dl, p, {iw, h}, sel);
    iconAt(dl, p + ImVec2{24 * S, h * 0.5f}, icon, 17 * S, sel ? accU() : col(1, 1, 1, 0.85f));
    dl->AddText(g_bold, 15 * S, p + ImVec2{46 * S, h * 0.5f - 10 * S}, sel ? col(1, 1, 1) : col(1, 1, 1, 0.85f), label);
}

// Les 3 artistes qui reviennent le plus dans une liste, « A + B + C » (radio d'une playlist).
static std::string topArtists(const List& l) {
    std::map<std::string, int> n;
    for (auto& t : l.tracks) if (std::string a = firstArtist(t.artist); !a.empty()) n[a]++;
    std::vector<std::pair<int, std::string>> v;
    for (auto& [a, c] : n) v.push_back({-c, a});
    std::sort(v.begin(), v.end());
    std::string out;
    for (size_t i = 0; i < std::min<size_t>(3, v.size()); i++) out += (out.empty() ? "" : " + ") + v[i].second;
    return out;
}
static std::string g_pendingPlay;  // liste à lancer dès qu'elle est chargée
static Track g_radioFrom;           // « Start radio » sur ce titre, traité en fin d'image
static std::string g_radioArtists;  // « Start radio » sur une playlist : ses artistes principaux, « A + B + C »
static void sidebarItem(List& l, int index) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushID(l.uri.c_str());
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = (g_set.density == 0 ? 46 : 56) * S, iw = ImGui::GetContentRegionAvail().x, cs = h - 12 * S;
    if (ImGui::InvisibleButton("##it", {iw, h})) { g_view = l.uri; g_lyricsOpen = false; }
    rowHighlight(dl, p, {iw, h}, g_view == l.uri && !g_lyricsOpen);
    if (canAdd(l, g_dragTrack) && ImGui::BeginDragDropTarget()) {  // glisser un titre sur une de tes playlists
        if (ImGui::AcceptDragDropPayload("TRACK")) addToList(l, g_dragTrack);
        ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem()) {
        if (ImGui::MenuItem("Play")) { if (!l.tracks.empty()) play(l.uri, 0); }
        if (ImGui::MenuItem("Add to queue")) for (auto& t : l.tracks) g_queue.push_back(t);
        if (l.loaded && !l.tracks.empty() && l.uri.rfind("radio:", 0) != 0 && ImGui::MenuItem("Start radio")) g_radioArtists = topArtists(l);
        if (l.loaded && !l.tracks.empty() && !l.editable && l.uri != "spotify:collection" && ImGui::MenuItem("Copy to Spotify")) copyToSpotify(l);
        if (l.uri != "local" && ImGui::MenuItem("Download for offline listening")) downloadAll(l);
        auto& pins = g_set.pinned;
        auto pin = std::find(pins.begin(), pins.end(), l.uri);
        if (ImGui::MenuItem(pin == pins.end() ? "Pin to top" : "Unpin")) {
            if (pin == pins.end()) pins.push_back(l.uri); else pins.erase(pin);
            saveSettings();
        }
        if (ImGui::MenuItem("Customize (name, cover)...")) { g_editUri = l.uri; g_openPerso = true; }
        if (!l.own && ImGui::MenuItem("Duplicate to my playlists")) {
            List c{"glass:" + std::to_string(nowId()), l.name + " (copy)", l.image, l.tracks};
            c.own = c.loaded = true;
            g_lists.push_back(c); saveMine(); g_view = c.uri;
            ImGui::EndPopup(); ImGui::PopID(); return;  // g_lists a pu être réalloué : on ne touche plus à l
        }
        if (l.custom && ImGui::MenuItem("Remove from Glass")) { eraseList(index); ImGui::EndPopup(); ImGui::PopID(); return; }
        if (l.own && l.uri != "glass:favoris" && l.uri != "glass:recent" && ImGui::MenuItem("Delete playlist")) {
            eraseList(index); ImGui::EndPopup(); ImGui::PopID(); return;
        }
        ImGui::EndPopup();
    }
    coverAt(dl, l.image, l.uri, p + ImVec2{6 * S, 6 * S}, cs, 8 * S);
    bool playingHere = g_plUri == l.uri && current();
    textAt(dl, p + ImVec2{cs + 16 * S, h * 0.5f - 19 * S}, iw - cs - 22 * S, playingHere ? accU() : col(1, 1, 1, 0.95f), l.name);
    std::string sub = l.uri == "local" ? "Your files" : l.own ? "Glass playlist" : isAlbum(l.uri) ? "Album" : "Playlist";
    if (l.loaded) sub += " · " + std::to_string(l.tracks.size()) + " songs";
    textAt(dl, p + ImVec2{cs + 16 * S, h * 0.5f + 1 * S}, iw - cs - 22 * S, col(1, 1, 1, 0.5f), sub);
    ImGui::PopID();
}

// Crée (ou retire) une radio perso, l'ajoute à la section RADIO et l'ouvre. g_mx tenu.
static std::string makeRadio(const std::string& song, const std::string& artist, const std::string& style) {
    // tabulation entre les champs : on ne peut pas en taper une dans les cases
    std::string uri = "radio:" + song + "\t" + artist + "\t" + style;
    g_lists.erase(std::remove_if(g_lists.begin(), g_lists.end(), [&](const List& x) { return x.uri == uri; }), g_lists.end());  // la même : nouveau tirage
    List l{uri, radioName(uri)};
    l.custom = true;
    g_lists.push_back(l);
    saveLinks();
    requestTracks(g_lists.back());
    g_view = uri; g_lyricsOpen = false;
    return uri;
}

// Nouvelle radio : titre (avec suggestions pendant que tu tapes), artiste, style ; un seul suffit.
static bool g_openRadio = false;
static void radioPopup() {  // g_mx tenu
    static char song[128], artist[96], style[64];
    // suggestions pendant que tu tapes : [0] titres, [1] artistes (Deezer)
    static std::string sugFor[2];         // texte dont les suggestions sont demandées
    static std::vector<Track> sugs[2];    // remplies par le fil de recherche (g_mx)
    static double typedT[2];
    if (g_openRadio) { ImGui::OpenPopup("radio"); g_openRadio = false; }
    if (!ImGui::BeginPopup("radio")) return;
    float w = 360 * S;
    auto suggest = [&](int k, const char* text) {  // juste après la case k
        if (ImGui::IsItemEdited()) typedT[k] = now();
        if (!text[0]) { sugs[k].clear(); sugFor[k].clear(); return; }
        if (sugFor[k] == text) return;
        g_anim = true;  // garde l'interface éveillée jusqu'à la recherche
        if (now() - typedT[k] <= 0.35) return;
        sugFor[k] = text;
        std::thread([k, q = sugFor[k]] {
            json s = json::parse(plat::httpGet(std::string("https://api.deezer.com/search/") + (k ? "artist" : "track") + "?limit=6&q=" + urlEnc(q)), nullptr, false);
            std::vector<Track> out;
            for (auto& x : jget(s, "data")) {
                Track t;
                if (k == 0 ? deezerTrack(x, t) : !(t.artist = jstr(x, "name")).empty()) out.push_back(t);
            }
            std::lock_guard lk(g_mx);
            if (q == sugFor[k]) sugs[k] = std::move(out);
            plat::wake();
        }).detach();
    };
    auto pickFrom = [&](int k) -> const Track* {  // liste cliquable sous la case
        const Track* got = nullptr;
        for (size_t i = 0; i < sugs[k].size() && !got; i++) {
            ImGui::PushID(k * 100 + (int)i);
            const Track& t = sugs[k][i];
            if (ImGui::Selectable((k ? t.artist : t.title + "   " + t.artist).c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups, {w, 0})) got = &t;
            ImGui::PopID();
        }
        return got;
    };
    ImGui::PushFont(g_bold, 18); ImGui::TextUnformatted("New radio"); ImGui::PopFont();
    ImGui::TextDisabled("A song, an artist, a style, or any mix of them");
    ImGui::SetNextItemWidth(w);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool go = ImGui::InputTextWithHint("##rsong", "Song", song, sizeof song, ImGuiInputTextFlags_EnterReturnsTrue);
    suggest(0, song);
    if (const Track* t = pickFrom(0)) {  // un titre : remplit aussi l'artiste
        snprintf(song, sizeof song, "%s", t->title.c_str());
        snprintf(artist, sizeof artist, "%s", t->artist.c_str());
        sugFor[0] = song; sugFor[1] = artist; sugs[0].clear(); sugs[1].clear();
    }
    ImGui::SetNextItemWidth(w);
    go |= ImGui::InputTextWithHint("##rartist", "Artist", artist, sizeof artist, ImGuiInputTextFlags_EnterReturnsTrue);
    suggest(1, artist);
    if (const Track* t = pickFrom(1)) { snprintf(artist, sizeof artist, "%s", t->artist.c_str()); sugFor[1] = artist; sugs[1].clear(); }
    ImGui::SetNextItemWidth(w);
    go |= ImGui::InputTextWithHint("##rstyle", "Style (rage, phonk, lofi, rock...)", style, sizeof style, ImGuiInputTextFlags_EnterReturnsTrue);
    bool any = song[0] || artist[0] || style[0];
    ImGui::BeginDisabled(!any);
    if ((ImGui::Button("Create radio") || go) && any) {
        makeRadio(song, artist, style);
        song[0] = artist[0] = style[0] = 0;
        for (int k : {0, 1}) { sugs[k].clear(); sugFor[k].clear(); }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

static void sidebar() {
    static char url[512];
    float w = ImGui::GetContentRegionAvail().x;
    navItem("##home", I_HOME, "Home", "home");
    navItem("##stats", I_STATS, "Stats", "stats");
    ImGui::Dummy({0, 4 * S});
    ImGui::PushFont(g_bold, 20); ImGui::TextUnformatted("Library"); ImGui::PopFont();
    ImGui::SameLine(w - 58 * S);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3 * S);
    if (iconBtn("settings", I_GEAR, 30 * S, g_view == "settings")) { g_view = "settings"; g_lyricsOpen = false; }
    ImGui::SetItemTooltip("Settings");
    ImGui::SameLine(0, 2 * S);
    if (iconBtn("add", I_ADD, 30 * S)) ImGui::OpenPopup("add");
    ImGui::SetItemTooltip("New playlist / add a Spotify, Apple Music, SoundCloud or YouTube link");
    if (ImGui::BeginPopup("add")) {
        if (ImGui::MenuItem("New playlist...")) { g_pendingAdd.clear(); g_openNew = true; }
        if (ImGui::MenuItem("New radio...")) g_openRadio = true;
        ImGui::Separator();
        ImGui::TextUnformatted("Spotify, Apple Music, SoundCloud or YouTube link (playlist, album, song, profile, likes)");
        ImGui::SetNextItemWidth(360 * S);
        bool ok = ImGui::InputTextWithHint("##url", "open.spotify.com/..., music.apple.com/..., soundcloud.com/... or youtube.com/...", url, sizeof url, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ok || ImGui::Button("Add")) {
            std::string u = toUri(url);
            if (u.empty()) g_status = "Invalid Spotify, Apple Music, SoundCloud or YouTube link";
            else if (!findList(u)) { List l{u, "Loading..."}; l.custom = true; g_lists.push_back(l); saveLinks(); g_view = u; }
            else g_view = u;
            url[0] = 0; g_lyricsOpen = false; ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    radioPopup();
    // recherche globale
    ImGui::SetNextItemWidth(-1);
    if (g_focusSearch) { ImGui::SetKeyboardFocusHere(); g_focusSearch = false; }
    bool edited = ImGui::InputTextWithHint("##search", u8"Search  (Ctrl+F)", g_searchBuf, sizeof g_searchBuf);
    // Enter doesn't edit the text, so without this it can't reopen the search for the text already typed
    bool enter = ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    if (edited || (enter && g_searchBuf[0])) { g_view = "search"; g_lyricsOpen = false; updateSearch(); }
    if (g_view == "search" && g_searchBuf[0] && g_searchSent != g_searchBuf && now() - g_searchT > 0.5) {
        g_searchSent = g_searchBuf;
        searchCatalog(g_searchSent);
        rememberSearch(g_searchSent);
    }
    // sous la case : suggestions (artistes, titres) pendant qu'on tape ; recherches récentes quand elle est vide.
    // La liste reste affichée le temps du clic dessus (la case perd le focus au moment où on appuie).
    struct Sug { std::string label, sub, query, image; bool artist; };
    static std::vector<Sug> sugs;
    static std::string sugFor, sugAsked;
    static double typedT = 0;
    static bool histHover = false;
    bool active = ImGui::IsItemActive();
    std::string typed = g_searchBuf;
    if (edited) typedT = now();
    if (!typed.empty() && typed != sugAsked && now() - typedT > 0.3) {  // on attend une courte pause dans la frappe
        sugAsked = typed;
        std::thread([typed] {
            std::vector<Sug> out;
            json ar = json::parse(plat::httpGet("https://api.deezer.com/search/artist?limit=3&q=" + urlEnc(typed)), nullptr, false);
            for (auto& x : jget(ar, "data")) if (std::string n = jstr(x, "name"); !n.empty()) out.push_back({n, "Artist", n, jstr(x, "picture_medium"), true});
            json tr = json::parse(plat::httpGet("https://api.deezer.com/search/track?limit=5&q=" + urlEnc(typed)), nullptr, false);
            for (auto& x : jget(tr, "data")) {
                std::string t = jstr(x, "title"), a = jstr(jget(x, "artist"), "name");
                if (!t.empty()) out.push_back({t, a, t + " " + a, jstr(jget(x, "album"), "cover_medium"), false});
            }
            std::lock_guard lk(g_mx);
            if (typed == g_searchBuf) { sugs = std::move(out); sugFor = typed; }
            wake();
        }).detach();
    }
    if (!typed.empty() && typed != sugAsked) g_anim = true;  // garde l'interface éveillée jusqu'à la requête
    bool showSug = !typed.empty() && sugFor == typed && !sugs.empty(), showHist = typed.empty() && !g_set.searchHist.empty();
    if ((active || histHover) && (showSug || showHist)) {
        ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        ImGui::SetNextWindowPos({r0.x, r1.y + 4 * S});
        ImGui::SetNextWindowSizeConstraints({r1.x - r0.x, 0}, {r1.x - r0.x, FLT_MAX});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.08f, 0.08f, 0.1f, 0.97f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12 * S);
        ImGui::Begin("##searchhist", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
        std::string pick;
        bool clear = false;
        if (showSug) {
            for (int i = 0; i < (int)sugs.size(); i++) {
                const Sug& g = sugs[i];
                ImGui::PushID(i);
                ImVec2 q = ImGui::GetCursorScreenPos();
                float w = ImGui::GetContentRegionAvail().x, h = 38 * S;
                if (ImGui::Selectable("##sg", false, 0, {w, h})) pick = g.query;
                ImDrawList* d = ImGui::GetWindowDrawList();
                float ps = 32 * S;  // photo ronde pour un artiste, pochette pour un titre
                ImVec2 a = q + ImVec2{4 * S, (h - ps) / 2};
                if (ImTextureID tx = tex(g.image, 96)) d->AddImageRounded(tx, a, a + ImVec2{ps, ps}, {0, 0}, {1, 1}, IM_COL32_WHITE, g.artist ? ps / 2 : 6 * S);
                else {
                    d->AddRectFilled(a, a + ImVec2{ps, ps}, col(1, 1, 1, 0.08f), g.artist ? ps / 2 : 6 * S);
                    iconAt(d, a + ImVec2{ps / 2, ps / 2}, g.artist ? I_PERSON : I_NOTE, 14 * S, col(1, 1, 1, 0.5f));
                }
                textAt(d, q + ImVec2{ps + 14 * S, 3 * S}, w - ps - 20 * S, col(1, 1, 1, 0.95f), g.label, g_bold, 14);
                textAt(d, q + ImVec2{ps + 14 * S, 20 * S}, w - ps - 20 * S, col(1, 1, 1, 0.5f), g.sub);
                ImGui::PopID();
            }
        } else {
            ImGui::TextDisabled("Recent searches");
            ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize("Clear").x);
            clear = ImGui::SmallButton("Clear");
            for (auto& h : g_set.searchHist) if (ImGui::Selectable(h.c_str())) pick = h;
        }
        histHover = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        ImGui::End();
        ImGui::PopStyleVar(); ImGui::PopStyleColor();
        if (clear) { g_set.searchHist.clear(); saveSettings(); histHover = false; }
        if (!pick.empty()) {
            snprintf(g_searchBuf, sizeof g_searchBuf, "%s", pick.c_str());
            sugAsked = sugFor = g_searchBuf;  // pas de nouvelles suggestions pour le texte choisi
            g_view = "search"; g_lyricsOpen = false; updateSearch(); histHover = false;
        }
    } else histHover = false;
    if (!g_engineOk) ImGui::TextDisabled("Spotify: engine stopped");
    else if (!g_spReady) ImGui::TextDisabled("Spotify: connecting...");
    ImGui::Spacing();

    ImGui::BeginChild("items", {0, 0}, 0, ImGuiWindowFlags_NoBackground);
    auto header = [](const char* s) {  // petit titre de section, discret
        ImGui::Dummy({0, 10 * S});
        ImGui::GetWindowDrawList()->AddText(g_bold, 11.5f * S, ImGui::GetCursorScreenPos() + ImVec2{8 * S, 0}, col(1, 1, 1, 0.42f), s);
        ImGui::Dummy({0, 18 * S});
    };
    auto pinned = [](const List& l) { return std::find(g_set.pinned.begin(), g_set.pinned.end(), l.uri) != g_set.pinned.end(); };
    // copie : un clic droit peut modifier g_set.pinned pendant la boucle
    std::vector<std::string> pins = g_set.pinned;
    if (std::any_of(g_lists.begin(), g_lists.end(), pinned)) header("PINNED");
    for (auto& u : pins) for (int i = 0; i < (int)g_lists.size(); i++) if (g_lists[i].uri == u) { sidebarItem(g_lists[i], i); break; }
    auto mine = [&](const List& l) { return (l.uri == "local" || l.own) && !pinned(l); };
    auto isRadio = [](const List& l) { return l.uri.rfind("radio:", 0) == 0; };
    auto radio = [&](const List& l) { return isRadio(l) && !pinned(l); };
    auto spot = [&](const List& l) { return l.uri != "local" && !l.own && !l.hidden && !isRadio(l) && !isApple(l.uri) && !isSoundcloud(l.uri) && !isYoutube(l.uri) && !pinned(l); };
    auto apple = [&](const List& l) { return isApple(l.uri) && !l.hidden && !pinned(l); };
    auto sc = [&](const List& l) { return isSoundcloud(l.uri) && !pinned(l); };
    auto yt = [&](const List& l) { return isYoutube(l.uri) && !pinned(l); };
    if (std::any_of(g_lists.begin(), g_lists.end(), mine)) header("YOUR PLAYLISTS");
    for (int i = 0; i < (int)g_lists.size(); i++) if (mine(g_lists[i])) sidebarItem(g_lists[i], i);
    {  // RADIO : toujours là, avec un + à droite pour en créer une
        header("RADIO");
        ImVec2 back = ImGui::GetCursorPos();
        ImGui::SetCursorPos({back.x + ImGui::GetContentRegionAvail().x - 26 * S, back.y - 25 * S});
        if (iconBtn("newradio", I_ADD, 24 * S)) g_openRadio = true;
        ImGui::SetItemTooltip("New radio");
        ImGui::SetCursorPos(back);
        if (std::none_of(g_lists.begin(), g_lists.end(), radio)) ImGui::TextDisabled("  + : a song, an artist or a style");
    }
    for (int i = 0; i < (int)g_lists.size(); i++) if (radio(g_lists[i])) sidebarItem(g_lists[i], i);
    if (std::any_of(g_lists.begin(), g_lists.end(), spot)) header("SPOTIFY");
    for (int i = 0; i < (int)g_lists.size(); i++) if (spot(g_lists[i])) sidebarItem(g_lists[i], i);
    if (std::any_of(g_lists.begin(), g_lists.end(), apple)) header("APPLE MUSIC");
    for (int i = 0; i < (int)g_lists.size(); i++) if (apple(g_lists[i])) sidebarItem(g_lists[i], i);
    if (std::any_of(g_lists.begin(), g_lists.end(), sc)) header("SOUNDCLOUD");
    for (int i = 0; i < (int)g_lists.size(); i++) if (sc(g_lists[i])) sidebarItem(g_lists[i], i);
    if (std::any_of(g_lists.begin(), g_lists.end(), yt)) header("YOUTUBE");
    for (int i = 0; i < (int)g_lists.size(); i++) if (yt(g_lists[i])) sidebarItem(g_lists[i], i);
    ImGui::EndChild();
}

static void centerText(const char* s, ImFont* f, float size, ImU32 c) {
    float w = ImGui::GetContentRegionAvail().x;
    size *= S;
    ImVec2 ts = f->CalcTextSizeA(size, w, w, s);
    ImGui::GetWindowDrawList()->AddText(f, size, ImGui::GetCursorScreenPos() + ImVec2{std::max(0.f, (w - ts.x) * 0.5f), 0}, c, s, nullptr, w);
    ImGui::Dummy({w, ts.y + 8 * S});
}

static bool accentButton(const char* label, ImVec2 size);
static bool g_relogin = false;
static void loginPanel() {
    ImGui::SetCursorPos(ImGui::GetCursorPos() + ImVec2{0, ImGui::GetContentRegionAvail().y * 0.32f});
    centerText("Connect your Spotify account", g_bold, 30, col(1, 1, 1, 0.95f));
    if (g_engineOk && !g_spAsk) { centerText("Connecting to Spotify...", ImGui::GetFont(), 16, col(1, 1, 1, 0.6f)); return; }
    centerText(!g_engineOk ? "The Spotify engine isn't running (check Settings or restart Glass)."
                           : "A Spotify sign-in page opened in your browser. Sign in there, the rest follows by itself.", ImGui::GetFont(), 16, col(1, 1, 1, 0.6f));
    centerText("Meanwhile, your local music already works (\"My Music\").", ImGui::GetFont(), 16, col(1, 1, 1, 0.45f));
    float bw = 240 * S;
    ImGui::Dummy({0, 6 * S});
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (ImGui::GetContentRegionAvail().x - bw) * 0.5f));
    if (accentButton(g_engineOk ? "Open the sign-in page again" : "Try again", {bw, 0})) g_relogin = true;  // page fermée par erreur ou connexion refusée
}

static void ensureLyrics(const Track& t, bool ai) {  // ai : l'IA peut écouter le titre (lourd : seulement quand on regarde les paroles)
    if (g_lyrKey != t.uri) {
        g_lyrKey = t.uri; g_lyr.clear(); g_lyrState = 1;
        g_lyrAlign = false;
        if (fileExists(lyricsFile(t, ".lrc"))) {  // déjà écrites ou calées par l'IA : on les partage si ce n'est pas fait
            std::string text = readFile(lyricsFile(t, ".lrc"));
            loadLrcInto(lyricsFile(t, ".lrc"), 1, lrcSource(text));
            if (text.find("[ar:") == std::string::npos) text = lrcHeader(t) + text;  // anciennes paroles sans en-tête
            if (g_lyrState == 2) shareLyrics(t, text);
        }
        else if (t.uri.rfind("spotify:", 0) == 0 && g_spReady && !g_badLyr[t.uri].count("spotify"))  // Spotify d'abord, puis LRCLIB
            send({{"cmd", "lyrics"}, {"key", t.uri}, {"uri", t.uri}, {"title", t.title}, {"artist", t.artist}, {"ms", t.ms}});
        else findLyrics(t);  // Apple Music, fichiers, Spotify non connecté : base Glass puis LRCLIB
    }
    if (!ai || g_genRunning || g_listened.count(t.uri)) return;
    // trouvées sur Internet : l'IA écoute le titre une fois pour les caler sur le vrai son (base Glass d'abord)
    bool noAi = g_badLyr[t.uri].count("ai") > 0;  // l'IA s'est trompée sur ce titre : on ne lui redemande pas
    if (g_lyrState == 2 && g_lyrAlign && g_set.alignLyrics && !noAi) listenLyrics(t, g_lyr, true);
    // rien trouvé : base Glass, puis l'IA les écrit (si activé)
    else if (g_lyrState == 3 && !fileExists(lyricsFile(t, ".none")) && !noAi) listenLyrics(t, {}, g_set.autoLyrics);
}

static void wrongLyrics(const Track& t) {  // g_mx tenu : on oublie ces paroles et on cherche ailleurs
    g_badLyr[t.uri].insert(lyrFamily(g_lyrSrc));
    std::error_code ec;
    fs::remove(lyricsFile(t, ".lrc"), ec);  // version gardée sur ce PC (écrite ou calée par l'IA)
    g_listened.erase(t.uri);
    g_lyrKey.clear();  // nouvelle recherche au prochain affichage
    g_status = "Looking for other lyrics...";
}

// Paroles traduites (Google Traduction), une fois par paroles et par langue ; nullptr tant que rien n'est arrivé.
static std::map<std::string, std::vector<std::string>> g_trans;
static const std::vector<std::string>* lyricsTranslation() {
    if (g_set.lyricsTr.empty() || g_lyr.empty()) return nullptr;
    std::string key = g_lyrKey + "|" + std::to_string(g_lyr.size()) + "|" + g_set.lyricsTr;
    if (auto it = g_trans.find(key); it != g_trans.end()) return it->second.size() == g_lyr.size() ? &it->second : nullptr;
    g_trans[key] = {};
    std::string text;
    for (auto& l : g_lyr) text += l.w + "\n";
    std::thread([key, text, n = g_lyr.size(), lang = g_set.lyricsTr] {
        json r = json::parse(plat::httpPost("https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&dt=t&tl=" + lang, "q=" + urlEnc(text),
                                            "Content-Type: application/x-www-form-urlencoded\r\n"), nullptr, false);
        std::vector<std::string> out;
        if (r.is_array() && !r.empty() && r[0].is_array() && !(r.size() > 2 && r[2] == lang)) {  // déjà dans cette langue : rien à afficher
            std::string all;
            for (auto& seg : r[0]) if (seg.is_array() && !seg.empty() && seg[0].is_string()) all += seg[0].get<std::string>();
            for (size_t a = 0; out.size() < n && a <= all.size();) {
                size_t e = all.find('\n', a);
                std::string ln = all.substr(a, e == std::string::npos ? std::string::npos : e - a);
                while (!ln.empty() && ln.back() == ' ') ln.pop_back();
                out.push_back(ln);
                if (e == std::string::npos) break;
                a = e + 1;
            }
        }
        out.resize(n);
        std::lock_guard lk(g_mx);
        g_trans[key] = out;
        plat::wake();
    }).detach();
    return nullptr;
}

// Doublons : même titre (sans « remaster », « feat. »...) et même artiste principal.
static std::string g_dupList;  // liste affichée en « doublons seulement »
static std::string dupKey(const Track& t) {
    std::string k = baseTitle(t.title) + "|" + firstArtist(t.artist);
    for (char& c : k) c = (char)tolower((unsigned char)c);
    return k;
}

// Raccourcis clavier globaux personnalisés (Windows).
static const char* kHkNames[] = {"Play / pause", "Next song", "Previous song", "Like the song", "Mini player"};
static std::string hkText(int mods, int key) {
    if (!key) return "None";
    std::string t = std::string(mods & 1 ? "Ctrl+" : "") + (mods & 2 ? "Shift+" : "") + (mods & 4 ? "Alt+" : "") + (mods & 8 ? "Win+" : "");
    return t + ImGui::GetKeyName((ImGuiKey)key);
}
static bool deskOn() { return g_set.deskBg || g_set.deskStats || g_set.deskLyrics; }  // fond animé, carte de stats et/ou paroles sur le bureau
static void applyDesk() { plat::setDesktopBg(deskOn(), !g_set.deskBg && !(g_set.deskLyrics && g_set.deskLyrMode == 1)); }  // sans fond de Glass : posé sur celui de Windows
static void applyHotkeys() {
    if (plat::setHotkeys(g_set.hk.data(), 5)) g_status = "A shortcut is already used by another app: pick another one";
}

// Écouter à deux : l'hôte publie ce qu'il écoute sur ntfy.sh (relais public gratuit, sans compte) ; l'invité suit (même titre, même moment).
static int g_partyRole = 0;  // 0 non, 1 hôte, 2 invité
static std::string g_partyCode;
static std::atomic<int> g_partyGen{0};
static json g_partyIn;       // dernier état reçu (g_mx)
static std::string partyUrl() { return "https://ntfy.sh/glass-party-" + g_partyCode; }
static void partyPublish() {
    json j = {{"u", g_cur.local ? "party:" + g_cur.title + "|" + g_cur.artist : g_cur.uri}, {"ti", g_cur.title}, {"ar", g_cur.artist}, {"al", g_cur.album},
              {"im", g_cur.local ? "" : g_cur.image}, {"ms", g_cur.ms}, {"p", posMs()}, {"pl", isPlaying()}, {"ts", nowId()}};
    std::thread([url = partyUrl(), b = j.dump()] { plat::httpPost(url, b, ""); }).detach();
}
static void partyStart(bool host, const std::string& code) {
    int gen = ++g_partyGen;
    g_partyRole = host ? 1 : 2; g_partyCode = code; g_partyIn = nullptr;
    if (host) { g_status = "Listening together: give your friend the code " + code; return; }
    g_status = "Joining " + code + "...";
    std::thread([gen, url = partyUrl()] {
        while (gen == g_partyGen) {  // flux ntfy ; il se reconnecte s'il se coupe
            plat::httpStream(url + "/json?since=10m", [gen](const std::string& line) {
                json m = json::parse(line, nullptr, false);
                if (m.is_object() && jstr(m, "event") == "message") {
                    json st = json::parse(jstr(m, "message"), nullptr, false);
                    if (st.is_object()) { std::lock_guard lk(g_mx); if (gen == g_partyGen) g_partyIn = st; plat::wake(); }
                }
                return gen == g_partyGen;
            });
            for (int i = 0; i < 30 && gen == g_partyGen; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }).detach();
}
static void partyTick() {  // g_mx tenu
    static json st;
    static bool synced = true;
    static std::string asked;
    if (g_partyRole == 1) {  // hôte : publie à chaque changement (titre, pause, saut) et toutes les 20 s
        static std::string lastU;
        static bool lastPl = false;
        static double lastPos = 0, lastT = 0, lastPub = 0;
        if (!g_has || g_loading) return;
        double n = now(), p = posMs();
        bool pl = isPlaying(), jump = std::fabs(p - (lastPos + (lastPl ? (n - lastT) * 1000 : 0))) > 2500;
        if (g_cur.uri != lastU || pl != lastPl || jump || n - lastPub > 20) { partyPublish(); lastPub = n; lastU = g_cur.uri; }
        lastPl = pl; lastPos = p; lastT = n;
        return;
    }
    if (g_partyRole != 2) return;
    if (!g_partyIn.is_null()) { st = std::move(g_partyIn); g_partyIn = nullptr; synced = false; }
    if (synced || !st.is_object()) return;
    std::string u = jstr(st, "u");
    if (u.empty()) { synced = true; return; }
    if (!g_has || g_cur.uri != u) {
        if (asked == u && g_loading) return;
        asked = u;
        List* l = findList("glass:party");
        if (!l) { List nl; nl.uri = "glass:party"; nl.name = "Listening together"; nl.hidden = true; nl.loaded = true; g_lists.push_back(nl); l = &g_lists.back(); }
        Track t{u, jstr(st, "ti"), jstr(st, "ar"), jstr(st, "al"), jstr(st, "im"), st.value("ms", 0)};
        l->tracks = {t};
        play("glass:party", 0);
        g_status = "Listening together: " + t.title;
        return;
    }
    if (g_loading) return;
    bool pl = st.value("pl", false);
    double target = st.value("p", 0.0) + (pl ? (double)(nowId() - st.value("ts", 0LL)) : 0);
    if (pl != isPlaying()) togglePlay();
    if (std::fabs(posMs() - target) > 3000) seekMs(target);
    synced = true;
}

// Un morceau de la phrase chantée, animé (style 1 à 5) : fill = largeur déjà chantée, u = échelle, ink = couleur du texte, a4 = couleur des lueurs.
static void sungText(ImDrawList* dl, ImFont* f, float fs, ImVec2 tp, const char* sb, const char* se, float sw, float lh, float fill, int ls, float on, int idx, float u, ImVec4 a4, ImVec4 ink, bool first) {
    if (isPlaying()) g_animBg = true;  // ~30 images/s même devant un fond immobile : sinon les effets saccadent ou ne se voient pas
    float tt = (float)fmod(now(), 3600);
    auto tone = [&](float a) { return ImGui::GetColorU32(ImVec4{ink.x, ink.y, ink.z, a}); };
    ImU32 full = tone(on), dim = tone(ls == 1 ? 0.1f * on : 0.3f * on);
    if (ls == 1) {  // machine à écrire : seul le texte déjà chanté apparaît, curseur qui clignote
        dl->PushClipRect(tp, tp + ImVec2{fill, lh}, true); dl->AddText(f, fs, tp, full, sb, se); dl->PopClipRect();
        if (fill < sw) {
            dl->AddText(f, fs, tp, dim, sb, se);
            if (fill > 0 || first) if (fmodf(tt * 2, 1.f) < 0.6f) dl->AddRectFilled(tp + ImVec2{fill + 2 * u, fs * 0.12f}, tp + ImVec2{fill + 2 * u + fs * 0.09f, fs * 1.05f}, ImGui::GetColorU32(a4));
        }
    } else {
        float x = 0;
        int ci = 0;
        if (ls == 3 && hash2((int)(tt * 8), idx) > 0.82f) {  // glitch : décalage rouge / cyan par moments
            dl->AddText(f, fs, tp + ImVec2{3 * u, 0}, IM_COL32(255, 40, 90, 120), sb, se);
            dl->AddText(f, fs, tp + ImVec2{-3 * u, 0}, IM_COL32(40, 220, 255, 120), sb, se);
        }
        for (const char* c = sb; c < se;) {  // lettre par lettre
            unsigned char b0 = (unsigned char)*c;
            const char* cn = c + (b0 < 0x80 ? 1 : b0 < 0xE0 ? 2 : b0 < 0xF0 ? 3 : 4);
            if (cn > se) cn = se;
            float cwid = f->CalcTextSizeA(fs, FLT_MAX, 0, c, cn).x;
            bool sung = x + cwid * 0.5f <= fill;
            ImVec2 o{0, 0};
            ImU32 cc = sung ? full : dim;
            if (ls == 2) o.y = sinf(tt * 5 + (tp.x + x) * 0.02f / u) * fs * (sung ? 0.1f : 0.05f);  // vague
            else if (ls == 3) {  // glitch : des lettres sautent de côté
                int slot = (int)(tt * 12);
                if (hash2(slot, ci + idx * 131) > 0.94f) o.x = (hash2(slot, ci + 7) - 0.5f) * fs * 0.5f;
            } else if (ls == 4) {  // néon : lettres chantées teintées et lumineuses, halo qui pulse
                if (sung) {
                    float pulse = 0.6f + 0.4f * sinf(tt * 4);
                    for (ImVec2 g : {ImVec2{3 * u, 0}, ImVec2{-3 * u, 0}, ImVec2{0, 3 * u}, ImVec2{0, -3 * u}})
                        dl->AddText(f, fs, tp + ImVec2{x, 0} + g, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.3f * pulse * on}), c, cn);
                    cc = ImGui::GetColorU32(ImVec4{0.6f * ink.x + 0.4f * a4.x, 0.6f * ink.y + 0.4f * a4.y, 0.6f * ink.z + 0.4f * a4.z, on});
                }
            } else if (ls == 5) {  // montée : chaque lettre monte à sa place quand elle est chantée
                float v = std::clamp((fill - x) / (fs * 1.5f), 0.f, 1.f);
                o.y = (1 - v) * fs * 0.3f;
                cc = tone((0.18f + 0.82f * v) * std::max(on, 0.3f));
            }
            dl->AddText(f, fs, tp + ImVec2{x, 0} + o, cc, c, cn);
            x += cwid; c = cn; ci++;
        }
    }
}

static void lyricsView(bool header = true) {  // header = false : colonne des paroles du lecteur plein écran
    Track* t = current();
    if (!t) { ImGui::Dummy({0, 80 * S}); centerText("Play a song to see its lyrics.", g_bold, 22, col(1, 1, 1, 0.6f)); return; }
    ensureLyrics(*t);
    if (header) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        coverAt(dl, t->image, "", p, 64 * S, 8 * S);
        textAt(dl, p + ImVec2{80 * S, 8 * S}, ImGui::GetContentRegionAvail().x - 90 * S, col(1, 1, 1), t->title, g_bold, 22);
        textAt(dl, p + ImVec2{80 * S, 38 * S}, ImGui::GetContentRegionAvail().x - 90 * S, col(1, 1, 1, 0.6f), t->artist);
        ImGui::Dummy({0, 76 * S});
    }
    if (g_lyrState != 2) {
        ImGui::Dummy({0, 60 * S});
        const char* msg = g_lyrState == 1 ? "Loading lyrics..."
                        : g_lyrState == 4 ? "AI is listening to the song and writing the lyrics..."
                        : g_lyrState == 5 ? "Couldn't write reliable lyrics for this song." : "No published lyrics for this song.";
        centerText(msg, g_bold, 22, col(1, 1, 1, 0.6f));
        if (g_lyrState == 4) { centerText(g_status.c_str(), ImGui::GetFont(), 15, col(1, 1, 1, 0.45f)); g_anim = false; }
        if ((g_lyrState == 3 || g_lyrState == 5) && !g_genRunning) {
            float bw = 300 * S;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - bw) * 0.5f);
            if (ImGui::Button(g_lyrState == 5 ? "Retry with AI" : "Write lyrics with AI", {bw, 0})) {
                std::error_code ec;
                fs::remove(lyricsFile(*t, ".none"), ec);
                listenLyrics(*t, {}, true);
            }
            centerText("Runs on your PC, ~10 s per song. First time: ~200 MB download.", ImGui::GetFont(), 14, col(1, 1, 1, 0.4f));
        }
        return;
    }
    // Décalage réglable par titre (paroles en avance / en retard), gardé pendant la session.
    int& off = g_lyrOff[t->uri];
    double pos = posMs() + off;
    int curLine = -1;
    if (g_lyrSynced) for (int i = 0; i < (int)g_lyr.size(); i++) if (g_lyr[i].t <= pos + 120) curLine = i;
    if (g_lyrSynced && header) {  // petite barre : décalage
        ImGui::SetCursorPos({ImGui::GetWindowContentRegionMax().x - 440 * S, ImGui::GetCursorPosY() - 64 * S});
        ImGui::TextDisabled("Offset %+.1f s", off / 1000.0);
        ImGui::SameLine();
        if (ImGui::SmallButton(" - ")) off -= 250;
        ImGui::SetItemTooltip("Lyrics too early: delay them");
        ImGui::SameLine();
        if (ImGui::SmallButton(" + ")) off += 250;
        ImGui::SetItemTooltip("Lyrics too late: move them earlier");
        ImGui::SameLine();
        if (off && ImGui::SmallButton("0")) off = 0;
        ImGui::SameLine();
        if (g_genRunning) ImGui::TextDisabled("AI is listening...");
        else if (ImGui::SmallButton("Resync (AI)")) { g_listened.erase(t->uri); listenLyrics(*t, g_lyr, true, true); }
        ImGui::SetItemTooltip("AI listens to the whole song and syncs each line to when it's sung");
        ImGui::SameLine();
        if (ImGui::SmallButton("Wrong lyrics")) wrongLyrics(*t);
        ImGui::SetItemTooltip("Not the right lyrics? Glass forgets them and looks elsewhere (now from: %s)", g_lyrSrc.c_str());
        ImGui::Dummy({0, 34 * S});
    } else if (header && g_lyrState == 2) {  // paroles sans minutage : le bouton seul
        ImGui::SetCursorPos({ImGui::GetWindowContentRegionMax().x - 130 * S, ImGui::GetCursorPosY() - 64 * S});
        if (ImGui::SmallButton("Wrong lyrics")) wrongLyrics(*t);
        ImGui::SetItemTooltip("Not the right lyrics? Glass forgets them and looks elsewhere (now from: %s)", g_lyrSrc.c_str());
        ImGui::Dummy({0, 34 * S});
    }
    ImGui::BeginChild("lyr", {0, 0}, 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    static double userScrollT = -10;
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) userScrollT = ImGui::GetTime();  // on laisse la main 3 s
    float h = ImGui::GetWindowHeight(), w = ImGui::GetContentRegionAvail().x - 24 * S;
    ImGui::PushFont(g_bold, (float)g_set.lyricsSize);
    ImFont* f = ImGui::GetFont();
    float fs = ImGui::GetFontSize(), lh = fs * 1.22f, targetScroll = -1;
    ImDrawList* ldl = ImGui::GetWindowDrawList();
    ImVec4 a4 = acc();
    ImGui::Dummy({0, h * 0.36f});
    if (g_lyrSynced && curLine < 0 && !g_lyr.empty()) {  // intro : trois points qui se remplissent jusqu'à la 1re ligne
        float k = std::clamp((float)(pos / std::max(1, g_lyr[0].t)), 0.f, 1.f);
        ImVec2 c = ImGui::GetCursorScreenPos() + ImVec2{g_set.lyricsCenter ? w * 0.5f - 24 * S : 8 * S, lh * 0.5f};
        for (int d = 0; d < 3; d++) ldl->AddCircleFilled(c + ImVec2{d * 24 * S, 0}, 6 * S, col(1, 1, 1, 0.25f + 0.75f * std::clamp(k * 3 - d, 0.f, 1.f)));
        ImGui::Dummy({w, lh});
        targetScroll = 0;
    }
    // Découpe en lignes visuelles + largeurs : recalculée seulement si les paroles, la largeur ou la taille changent.
    struct Seg { std::string text; float w; };
    static std::vector<std::vector<Seg>> layout;
    static std::string layoutKey;
    std::string key = g_lyrKey + "|" + std::to_string(g_lyr.size()) + "|" + std::to_string((int)w) + "|" + std::to_string((int)fs);
    if (key != layoutKey) {
        layoutKey = key;
        layout.assign(g_lyr.size(), {});
        for (size_t i = 0; i < g_lyr.size(); i++) {
            std::string txt = g_lyr[i].w.empty() ? u8"♪" : g_lyr[i].w;
            for (const char *p = txt.c_str(), *e = p + txt.size(); p < e;) {
                const char* nx = f->CalcWordWrapPosition(fs, p, e, w);
                if (nx <= p) nx = p + 1;
                std::string part(p, nx);
                while (!part.empty() && part.back() == ' ') part.pop_back();
                layout[i].push_back({part, f->CalcTextSizeA(fs, FLT_MAX, 0, part.c_str()).x});
                p = nx;
                while (p < e && *p == ' ') p++;
            }
        }
    }
    const std::vector<std::string>* trl = lyricsTranslation();
    for (int i = 0; i < (int)g_lyr.size(); i++) {
        const auto& segs = layout[i];
        ImVec2 sp = ImGui::GetCursorScreenPos();
        const std::string* tl = trl && !(*trl)[i].empty() && (*trl)[i] != g_lyr[i].w ? &(*trl)[i] : nullptr;  // traduction sous la ligne
        float tfs = fs * 0.6f;
        float y0 = ImGui::GetCursorPosY(), blockH = segs.size() * lh + (tl ? tfs * 1.3f : 0);
        ImGui::PushID(i);
        bool clicked = ImGui::InvisibleButton("##l", {w, blockH});
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        float on = animTo(ImGui::GetID(i + 100000), i == curLine ? 1.f : 0.f, 8);  // passage en douceur d'une ligne à l'autre
        float base = !g_lyrSynced ? 0.85f : i < curLine ? 0.3f : 0.42f;
        float alpha = base + (0.95f - base) * on + (hov && g_lyrSynced ? 0.15f : 0);
        // progression karaoké dans la ligne chantée
        float prog = 0;
        if (i == curLine) {
            int end = i + 1 < (int)g_lyr.size() ? g_lyr[i + 1].t : g_lyr[i].t + 4000;
            prog = std::clamp((float)((pos - g_lyr[i].t) / std::max(1, std::min(end - g_lyr[i].t, 8000))), 0.f, 1.f);
        }
        float total = 0;
        for (auto& sg : segs) total += sg.w;
        float done = prog * total, acc0 = 0;
        bool visible = ImGui::IsRectVisible(sp, sp + ImVec2{w, blockH});  // hors écran : on ne dessine pas
        for (size_t k = 0; visible && k < segs.size(); k++) {
            const char *sb = segs[k].text.c_str(), *se = sb + segs[k].text.size();
            float sw = segs[k].w;
            ImVec2 tp{sp.x + (g_set.lyricsCenter ? (w - sw) * 0.5f : 0), sp.y + k * lh};
            if (on > 0.01f && g_set.neon > 0)  // lueur néon
                for (ImVec2 o : {ImVec2{2 * S, 0}, ImVec2{-2 * S, 0}, ImVec2{0, 2 * S}, ImVec2{0, -2 * S}})
                    ldl->AddText(f, fs, tp + o, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.28f * g_set.neon * on}), sb, se);
            if (i == curLine && g_set.lyricsStyle) {  // ligne chantée animée (réglage « Sung line animation »)
                sungText(ldl, f, fs, tp, sb, se, sw, lh, std::clamp(done - acc0, 0.f, sw), g_set.lyricsStyle, on, i, S, a4, {1, 1, 1, 1}, k == 0);
            } else {
            ldl->AddText(f, fs, tp, col(1, 1, 1, i == curLine ? 0.42f + 0.2f * (1 - on) : alpha), sb, se);
            if (i == curLine) {  // partie déjà chantée : blanc plein, se remplit de gauche à droite
                float fill = std::clamp(done - acc0, 0.f, sw);
                if (fill > 0) {
                    ldl->PushClipRect(tp, tp + ImVec2{fill, lh}, true);
                    ldl->AddText(f, fs, tp, col(1, 1, 1, on), sb, se);
                    ldl->PopClipRect();
                }
            }
            }
            acc0 += sw;
        }
        if (tl && visible) {
            float tw = f->CalcTextSizeA(tfs, FLT_MAX, 0, tl->c_str()).x;
            ImVec2 tp{sp.x + (g_set.lyricsCenter ? std::max(0.f, (w - tw) * 0.5f) : 0), sp.y + segs.size() * lh + 2 * S};
            ldl->AddText(f, tfs, tp, col(1, 1, 1, std::min(alpha, 0.95f) * 0.6f), tl->c_str());
        }
        if (g_lyrSynced && hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (g_lyrSynced && clicked) { seekMs(g_lyr[i].t - off); userScrollT = -10; }
        if (i == curLine) targetScroll = std::max(0.f, y0 + blockH * 0.5f - h * 0.4f);
        ImGui::Dummy({0, 14 * S});
    }
    ImGui::PopFont();
    ImGui::Dummy({0, h * 0.55f});
    if (!g_lyrSrc.empty()) ImGui::TextDisabled(g_lyrSynced ? "Lyrics: %s" : "Lyrics: %s (not synced for this song, so no karaoke or animation)", g_lyrSrc.c_str());
    if (g_lyrSynced && targetScroll >= 0 && ImGui::GetTime() - userScrollT > 3) {  // suit la ligne chantée
        float cur = ImGui::GetScrollY(), d = targetScroll - cur;
        if (std::fabs(d) > 0.5f) {
            float k = g_set.animations ? std::min(1.f, ImGui::GetIO().DeltaTime * 7) : 1.f;
            ImGui::SetScrollY(cur + d * k);
            g_anim = g_set.animations;
        }
    }
    ImGui::EndChild();
}

static long long dirSize(const fs::path& d) {
    long long s = 0;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(d, ec)) if (e.is_regular_file(ec)) s += (long long)e.file_size(ec);
    return s;
}

// Assistant : l'app développeur Spotify qui autorise Glass à utiliser le lecteur officiel (Premium).
static void webSetup() {
    static char cid[96];
    if (!ImGui::BeginPopup("websetup")) return;
    ImGui::PushTextWrapPos(470 * S);
    ImGui::PushFont(g_bold, 18); ImGui::TextUnformatted("Official Spotify audio"); ImGui::PopFont();
    ImGui::TextWrapped("Glass plays the real version of songs with Spotify's official web player, built in and hidden (no Spotify app needed). You need a Spotify \"developer app\", just once:");
    ImGui::Spacing();
    ImGui::TextUnformatted("1.");
    ImGui::SameLine();
    if (ImGui::Button("Open the Spotify dashboard")) plat::openUrl("https://developer.spotify.com/dashboard");
    ImGui::TextWrapped("2. Open your \"Glass\" app (or \"Create app\" if you don't have one: name and description Glass).");
    ImGui::TextUnformatted("3. Redirect URI:");
    ImGui::SameLine(); ImGui::TextColored(acc(), "http://127.0.0.1:5589/callback");
    ImGui::SameLine(); if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText("http://127.0.0.1:5589/callback");
    ImGui::TextWrapped("4. Under \"APIs used\", check \"Web API\" AND \"Web Playback SDK\", then \"Save\".");
    ImGui::TextWrapped("5. Copy the \"Client ID\": Glass fills it in here by itself.");
    static double clipT = 0;
    if (!cid[0] && now() - clipT > 0.5) {  // copié depuis la page Spotify : 32 chiffres hexadécimaux
        clipT = now();
        const char* c = ImGui::GetClipboardText();
        if (c && strlen(c) == 32 && strspn(c, "0123456789abcdef") == 32) snprintf(cid, sizeof cid, "%s", c);
    }
    ImGui::SetNextItemWidth(300 * S);
    ImGui::InputTextWithHint("##cid", "Client ID", cid, sizeof cid, ImGuiInputTextFlags_CharsNoBlank);
    ImGui::SameLine();
    if (ImGui::Button("Connect") && strlen(cid) >= 20) {
        send({{"cmd", "webauth"}, {"client_id", cid}});
        g_status = "Approve the sign-in in the page that opens...";
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndPopup();
}

// Choix d'une couleur : pastille arrondie ; clic = petite fenêtre avec des couleurs toutes prêtes, carré + barre de teinte et code hex.
// Reflet des panneaux de verre (haut plus clair, bord supérieur qui prend la lumière) sur la fenêtre en cours.
static void glassSheen(float r) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetWindowPos(), b = a + ImGui::GetWindowSize();
    dl->PushClipRect(a, b, false);
    float sh = std::min(90 * S, (b.y - a.y) * 0.5f);
    for (int i = 1; i <= 6; i++) dl->AddRectFilled(a, {b.x, a.y + sh * i / 6}, col(1, 1, 1, 0.01f), r, ImDrawFlags_RoundCornersTop);
    dl->PushClipRect(a - ImVec2{2, 2}, {b.x + 2, a.y + r + 14 * S}, true);
    dl->AddRect(a, b, col(1, 1, 1, 0.16f), r, 0, 1 * S);
    dl->PopClipRect();
    dl->PopClipRect();
}
// Bouton principal : couleur d'accent, texte sombre en gras (comme « Play »).
static bool accentButton(const char* label, ImVec2 size) {
    ImVec4 a = acc();
    ImGui::PushStyleColor(ImGuiCol_Button, a);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{std::min(1.f, a.x * 1.15f + 0.05f), std::min(1.f, a.y * 1.15f + 0.05f), std::min(1.f, a.z * 1.15f + 0.05f), 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, scale(a, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0, 0, 0, 0.88f});
    ImGui::PushFont(g_bold, 0);
    bool r = ImGui::Button(label, size);
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    return r;
}
// Pied de fenêtre : boutons alignés à droite, le principal à l'accent. 1 = principal, 2 = secondaire.
static int dialogButtons(const char* primary, const char* secondary) {
    float bw = 120 * S, gap = 10 * S, h = 36 * S;
    if (ImGui::GetCursorPosX() <= ImGui::GetStyle().WindowPadding.x + 1) ImGui::Dummy({0, 6 * S});  // sinon : sur la ligne d'un bouton à gauche
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - bw * (secondary ? 2 : 1) - (secondary ? gap : 0));
    int r = 0;
    if (secondary) { if (ImGui::Button(secondary, {bw, h})) r = 2; ImGui::SameLine(0, gap); }
    if (accentButton(primary, {bw, h})) r = 1;
    return r;
}

// Recolore les sommets dessinés depuis `start` selon un dégradé linéaire (garde l'alpha de l'anticrénelage) : dégradés à coins arrondis.
static void shadeVerts(ImDrawList* dl, int start, float from, float to, ImVec4 c0, ImVec4 c1, bool vertical) {
    for (int i = start; i < dl->VtxBuffer.Size; i++) {
        ImDrawVert& v = dl->VtxBuffer[i];
        float k = std::clamp(((vertical ? v.pos.y : v.pos.x) - from) / (to - from), 0.f, 1.f);
        float aa = ((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f;
        v.col = ImGui::GetColorU32(ImVec4{c0.x + (c1.x - c0.x) * k, c0.y + (c1.y - c0.y) * k, c0.z + (c1.z - c0.z) * k, (c0.w + (c1.w - c0.w) * k) * aa});
    }
}

// Choix d'une couleur, dessiné à la main : grand aperçu avec le code hex modifiable, carré arrondi, barre arc-en-ciel, pastilles.
static bool colorPick(const char* id, float* c) {
    ImGui::PushID(id);
    bool ch = false;
    float fh = ImGui::GetFrameHeight(), w0 = fh * 1.8f;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##sw", {w0, fh})) ImGui::OpenPopup("##pick");
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        bool hov = ImGui::IsItemHovered();
        dl->AddRectFilled(p0, p0 + ImVec2{w0, fh}, ImGui::GetColorU32(ImVec4{c[0], c[1], c[2], 1}), fh * 0.5f);
        dl->AddRect(p0 - ImVec2{3, 3} * S, p0 + ImVec2{w0, fh} + ImVec2{3, 3} * S, col(1, 1, 1, hov ? 0.5f : 0.15f), fh * 0.5f + 3 * S, 0, 1.5f * S);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {16 * S, 16 * S});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 22 * S);
    if (ImGui::BeginPopup("##pick")) {
        glassSheen(22 * S);
        static float H = 0, Sv = 0, V = 1;  // teinte gardée même sur du blanc / du noir
        auto fromRGB = [&] { float h; ImGui::ColorConvertRGBtoHSV(c[0], c[1], c[2], h, Sv, V); if (Sv > 0.001f && V > 0.001f) H = h; };
        auto toRGB = [&] { ImGui::ColorConvertHSVtoRGB(H, Sv, V, c[0], c[1], c[2]); ch = true; };
        if (ImGui::IsWindowAppearing()) fromRGB();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float W = 256 * S;
        ImVec4 cur{c[0], c[1], c[2], 1};
        bool light = c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f > 0.6f;

        // 1. aperçu : la couleur en grand, le code hex dessus (cliquable pour le taper)
        ImVec2 p = ImGui::GetCursorScreenPos();
        float ph = 52 * S;
        dl->AddRectFilled(p + ImVec2{0, 3 * S}, p + ImVec2{W, ph + 5 * S}, col(0, 0, 0, 0.25f), 16 * S);
        dl->AddRectFilled(p, p + ImVec2{W, ph}, ImGui::GetColorU32(cur), 16 * S);
        int start = dl->VtxBuffer.Size;  // reflet : plus clair en haut
        dl->AddRectFilled(p, p + ImVec2{W, ph}, IM_COL32_WHITE, 16 * S);
        shadeVerts(dl, start, p.y, p.y + ph, {1, 1, 1, 0.22f}, {1, 1, 1, 0}, true);
        ImVec4 tc = light ? ImVec4{0, 0, 0, 0.85f} : ImVec4{1, 1, 1, 0.95f};
        ImGui::PushFont(g_bold, 18);
        float th = ImGui::GetFontSize();
        dl->AddText(p + ImVec2{16 * S, (ph - th) * 0.5f}, ImGui::GetColorU32(ImVec4{tc.x, tc.y, tc.z, tc.w * 0.55f}), "#");
        float hx = ImGui::CalcTextSize("#").x + 4 * S;
        ImGui::SetCursorScreenPos(p + ImVec2{16 * S + hx - ImGui::GetStyle().FramePadding.x, (ph - ImGui::GetFrameHeight()) * 0.5f});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0, 0, 0, 0}); ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4{0, 0, 0, 0});
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4{0, 0, 0, 0}); ImGui::PushStyleColor(ImGuiCol_Text, tc);
        static char hex[8];
        static bool typing = false;
        if (!typing) snprintf(hex, sizeof hex, "%02X%02X%02X", (int)(c[0] * 255 + .5f), (int)(c[1] * 255 + .5f), (int)(c[2] * 255 + .5f));
        ImGui::SetNextItemWidth(W * 0.6f);
        if (ImGui::InputText("##hex", hex, sizeof hex, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase) && strlen(hex) == 6) {
            unsigned v = (unsigned)strtoul(hex, nullptr, 16);
            c[0] = ((v >> 16) & 255) / 255.f; c[1] = ((v >> 8) & 255) / 255.f; c[2] = (v & 255) / 255.f; ch = true; fromRGB();
        }
        typing = ImGui::IsItemActive();
        ImGui::PopStyleColor(4);
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(p + ImVec2{0, ph + 16 * S});

        // 2. carré saturation / luminosité, coins arrondis
        p = ImGui::GetCursorScreenPos();
        float sh = 168 * S, r = 14 * S;
        ImGui::InvisibleButton("##sv", {W, sh});
        if (ImGui::IsItemActive()) {
            ImVec2 m = ImGui::GetIO().MousePos;
            Sv = std::clamp((m.x - p.x) / W, 0.f, 1.f); V = 1 - std::clamp((m.y - p.y) / sh, 0.f, 1.f); toRGB();
        }
        ImVec4 hue{0, 0, 0, 1}; ImGui::ColorConvertHSVtoRGB(H, 1, 1, hue.x, hue.y, hue.z);
        start = dl->VtxBuffer.Size;
        dl->AddRectFilled(p, p + ImVec2{W, sh}, IM_COL32_WHITE, r);
        shadeVerts(dl, start, p.x, p.x + W, {1, 1, 1, 1}, hue, false);
        start = dl->VtxBuffer.Size;
        dl->AddRectFilled(p, p + ImVec2{W, sh}, IM_COL32_WHITE, r);
        shadeVerts(dl, start, p.y, p.y + sh, {0, 0, 0, 0}, {0, 0, 0, 1}, true);
        dl->AddRect(p, p + ImVec2{W, sh}, col(1, 1, 1, 0.08f), r, 0, 1 * S);
        auto knob = [&](ImVec2 k, float rad, ImVec4 fill) {  // rond blanc avec ombre, rempli de la couleur
            dl->AddCircleFilled(k + ImVec2{0, 1.5f * S}, rad + 2 * S, col(0, 0, 0, 0.35f), 32);
            dl->AddCircleFilled(k, rad, IM_COL32_WHITE, 32);
            dl->AddCircleFilled(k, rad - 3 * S, ImGui::GetColorU32(fill), 32);
        };
        knob(p + ImVec2{Sv * W, (1 - V) * sh}, 10 * S, cur);
        ImGui::Dummy({0, 6 * S});

        // 3. barre de teinte : pilule arc-en-ciel
        p = ImGui::GetCursorScreenPos();
        float bh = 14 * S, br = bh * 0.5f;
        ImGui::InvisibleButton("##hue", {W, bh + 8 * S});
        if (ImGui::IsItemActive()) { H = std::clamp((ImGui::GetIO().MousePos.x - p.x - br) / (W - bh), 0.f, 0.9999f); toRGB(); }
        float y0 = p.y + 4 * S;
        dl->AddCircleFilled({p.x + br, y0 + br}, br, col(1, 0, 0), 24);
        dl->AddCircleFilled({p.x + W - br, y0 + br}, br, col(1, 0, 0), 24);
        for (int i = 0; i < 6; i++) {
            ImVec4 a0{0, 0, 0, 1}, a1{0, 0, 0, 1};
            ImGui::ColorConvertHSVtoRGB(i / 6.f, 1, 1, a0.x, a0.y, a0.z); ImGui::ColorConvertHSVtoRGB((i + 1) / 6.f, 1, 1, a1.x, a1.y, a1.z);
            float x0 = p.x + br + (W - bh) * i / 6, x1 = p.x + br + (W - bh) * (i + 1) / 6;
            dl->AddRectFilledMultiColor({x0, y0}, {x1 + 0.5f, y0 + bh}, ImGui::GetColorU32(a0), ImGui::GetColorU32(a1), ImGui::GetColorU32(a1), ImGui::GetColorU32(a0));
        }
        knob({p.x + br + H * (W - bh), y0 + br}, bh * 0.5f + 5 * S, hue);
        ImGui::Dummy({0, 8 * S});

        // 4. pastilles toutes prêtes
        static const float presets[][3] = {{1, .27f, .33f}, {1, .55f, .2f}, {1, .82f, .25f}, {.3f, .85f, .45f}, {.2f, .8f, .75f},
                                           {.2f, .7f, 1}, {.35f, .45f, 1}, {.62f, .38f, 1}, {1, .42f, .75f}, {1, 1, 1}};
        float dr = 10 * S, step = (W - dr * 2) / 9;
        p = ImGui::GetCursorScreenPos();
        for (int i = 0; i < 10; i++) {
            ImVec2 q{p.x + dr + step * i, p.y + dr + 2 * S};
            ImGui::SetCursorScreenPos(q - ImVec2{dr, dr});
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##pr", {dr * 2, dr * 2})) { std::copy(presets[i], presets[i] + 3, c); ch = true; fromRGB(); }
            bool hov = ImGui::IsItemHovered();
            bool on = fabsf(c[0] - presets[i][0]) + fabsf(c[1] - presets[i][1]) + fabsf(c[2] - presets[i][2]) < 0.02f;
            float rr = dr * (hov ? 1.1f : 1);
            dl->AddCircleFilled(q, rr, ImGui::GetColorU32(ImVec4{presets[i][0], presets[i][1], presets[i][2], 1}), 32);
            if (on) dl->AddCircle(q, rr + 3.5f * S, IM_COL32_WHITE, 32, 2 * S);
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(p + ImVec2{0, dr * 2 + 4 * S});
        ImGui::Dummy({W, 0});
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopID();
    return ch;
}

static void applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.ChildRounding = g_set.rounding * S;
    s.FrameRounding = std::min(g_set.rounding, 18.f) * S;
    s.PopupRounding = std::min(g_set.rounding, 14.f) * S;
    s.GrabRounding = std::min(g_set.rounding, 8.f) * S;
    s.FontScaleMain = g_set.textScale;
    ImVec4* c = s.Colors;
    c[ImGuiCol_ChildBg] = ImVec4{1, 1, 1, g_set.glass};
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_CheckMark] = acc();
    c[ImGuiCol_TextSelectedBg] = ImVec4{acc().x, acc().y, acc().z, 0.35f};
    c[ImGuiCol_DragDropTarget] = acc();
    c[ImGuiCol_PopupBg] = ImVec4{g_set.tint[0] * 0.2f + 0.05f, g_set.tint[1] * 0.2f + 0.05f, g_set.tint[2] * 0.2f + 0.06f, 0.97f};  // verre sombre, comme les panneaux
    s.PopupBorderSize = 1;
}

static void applyTheme(const Theme& t) {
    std::copy(t.acc, t.acc + 3, g_set.accent);
    std::copy(t.tint, t.tint + 3, g_set.tint);
    g_set.bg = t.bg; g_set.glass = t.glass; g_set.dim = t.dim; g_set.tintAmt = t.tintAmt; g_set.rounding = t.rounding;
    g_set.neon = t.neon; g_set.accentAuto = t.accentAuto;
    g_set.particles = t.particles >= 0 ? t.particles : g_set.particles >= 4 ? 0 : g_set.particles;  // les effets d'un thème (citrouilles, champ AT) partent avec lui
    applyStyle();
}

// ---------- tes thèmes : les réglages d'apparence actuels, enregistrés sous un nom (themes.json) ----------
struct MyTheme { std::string name, wall; Theme t{}; };
static std::vector<MyTheme> g_myThemes;

static MyTheme currentTheme(const std::string& name) {
    MyTheme m{name, g_set.wall};
    std::copy(g_set.accent, g_set.accent + 3, m.t.acc);
    std::copy(g_set.tint, g_set.tint + 3, m.t.tint);
    m.t.bg = g_set.bg; m.t.glass = g_set.glass; m.t.dim = g_set.dim; m.t.tintAmt = g_set.tintAmt; m.t.rounding = g_set.rounding;
    m.t.neon = g_set.neon; m.t.accentAuto = g_set.accentAuto; m.t.particles = g_set.particles;
    return m;
}

static bool applyThemeNamed(const std::string& name) {
    for (auto& m : g_myThemes) if (m.name == name) { applyTheme(m.t); g_set.wall = m.wall; return true; }
    for (const Theme& t : kThemes) if (name == t.name) { applyTheme(t); return true; }
    return false;
}
// Thème selon l'heure : mis au moment du passage jour / nuit ; un thème choisi à la main entre-temps reste jusqu'au passage suivant.
static void dayNight() {  // g_mx tenu
    if (!g_set.dayNight) return;
    std::time_t tt = std::time(nullptr);
    int h = std::localtime(&tt)->tm_hour, d = g_set.dayAt, n = g_set.nightAt;
    int slot = d < n ? h >= d && h < n : h >= d || h < n;
    if (slot == g_set.themeSlot) return;
    g_set.themeSlot = slot;
    applyThemeNamed(slot ? g_set.dayTheme : g_set.nightTheme);
    saveSettings();
}

// Un fichier par thème dans le dossier themes (à côté des fonds Evangelion) : <nom>.glasstheme (JSON).
static fs::path themeDir() { return g_dir / "themes"; }
static fs::path themeFile(const std::string& name) {
    std::string f = name;
    for (char& c : f) if (strchr("\\/:*?\"<>|", c) || (unsigned char)c < 32) c = '_';  // caractères interdits dans un nom de fichier
    return themeDir() / upath(f + ".glasstheme");
}

static json themeJson(const MyTheme& m) {
    const Theme& t = m.t;
    return {{"name", m.name}, {"wall", m.wall}, {"acc", {t.acc[0], t.acc[1], t.acc[2]}}, {"tint", {t.tint[0], t.tint[1], t.tint[2]}}, {"bg", t.bg},
            {"glass", t.glass}, {"dim", t.dim}, {"tintAmt", t.tintAmt}, {"rounding", t.rounding}, {"neon", t.neon}, {"accentAuto", t.accentAuto}, {"particles", t.particles}};
}

static bool themeFrom(json& j, MyTheme& m) {  // false : pas un thème Glass
    if (!j.is_object() || jstr(j, "name").empty()) return false;
    m = currentTheme(jstr(j, "name"));  // champ absent ou abîmé : valeur actuelle
    m.wall = jstr(j, "wall");
    auto get = [&](const char* k, auto& v) { if (j.contains(k) && !j[k].is_null()) try { v = j[k].get<std::decay_t<decltype(v)>>(); } catch (...) {} };
    for (int i = 0; i < 3; i++) {
        if (j["acc"].is_array() && j["acc"].size() == 3 && j["acc"][i].is_number()) m.t.acc[i] = j["acc"][i].get<float>();
        if (j["tint"].is_array() && j["tint"].size() == 3 && j["tint"][i].is_number()) m.t.tint[i] = j["tint"][i].get<float>();
    }
    get("bg", m.t.bg); get("glass", m.t.glass); get("dim", m.t.dim); get("tintAmt", m.t.tintAmt); get("rounding", m.t.rounding);
    get("neon", m.t.neon); get("accentAuto", m.t.accentAuto); get("particles", m.t.particles);
    m.t.bg = m.t.bg >= 40 ? std::min(m.t.bg, 42) : std::clamp(m.t.bg, 0, 30); m.t.particles = std::clamp(m.t.particles, 0, 9);  // fond 10 à 30 : ASCII
    m.t.glass = std::clamp(m.t.glass, 0.f, 0.35f); m.t.dim = std::clamp(m.t.dim, 0.f, 0.9f); m.t.rounding = std::clamp(m.t.rounding, 0.f, 30.f);
    return true;
}

static void saveMyThemes() {  // réécrit le dossier : un fichier par thème, enlève ceux supprimés
    std::error_code ec;
    fs::create_directories(themeDir(), ec);
    std::set<fs::path> keep;
    for (auto& m : g_myThemes) { keep.insert(themeFile(m.name)); std::ofstream(themeFile(m.name), std::ios::binary) << themeJson(m).dump(1); }
    for (auto& e : fs::directory_iterator(themeDir(), ec))
        if (e.path().extension() == ".glasstheme" && !keep.count(e.path())) fs::remove(e.path(), ec);
}

static void loadMyThemes() {
    std::error_code ec;
    if (fileExists(g_dir / "themes.json")) {  // ancienne version : tout dans un seul fichier
        std::ifstream f(g_dir / "themes.json");
        json a = json::parse(f, nullptr, false);
        f.close();
        if (a.is_array()) for (auto& j : a) if (MyTheme m; themeFrom(j, m)) g_myThemes.push_back(m);
        saveMyThemes();
        fs::remove(g_dir / "themes.json", ec);
        return;
    }
    for (auto& e : fs::directory_iterator(themeDir(), ec)) {
        if (e.path().extension() != ".glasstheme") continue;
        json j = json::parse(readFile(e.path()), nullptr, false);
        if (MyTheme m; themeFrom(j, m)) g_myThemes.push_back(m);
    }
    std::sort(g_myThemes.begin(), g_myThemes.end(), [](const MyTheme& a, const MyTheme& b) { return a.name < b.name; });
}

// Exporter : un fichier à partager, avec ton image de fond dedans (les fonds de la galerie sont juste nommés).
static std::string exportTheme(const MyTheme& m, const fs::path& folder) {
    json j = themeJson(m);
    if (!m.wall.empty() && m.wall.rfind("wh:", 0) != 0 && fileExists(upath(m.wall))) {
        j["wall"] = "";
        j["wallExt"] = ustr(upath(m.wall).extension());
        j["wallImage"] = base64(readFile(upath(m.wall)));
    }
    fs::path out = folder / themeFile(m.name).filename();
    std::ofstream(out, std::ios::binary) << j.dump();
    return fileExists(out) ? "Theme exported: " + ustr(out) : "Couldn't export to this folder";
}

static std::string importTheme(const fs::path& file) {  // g_mx tenu
    json j = json::parse(readFile(file), nullptr, false);
    MyTheme m;
    if (!themeFrom(j, m)) return "This file isn't a Glass theme";
    if (std::string img = j.is_object() ? jstr(j, "wallImage") : ""; !img.empty()) {  // image de fond fournie : rangée dans le dossier des thèmes
        std::string ext = jstr(j, "wallExt");
        if (ext.empty() || ext.size() > 6 || ext.find_first_of("\\/:") != std::string::npos) ext = ".jpg";
        fs::path p = themeFile(m.name);
        p.replace_extension(upath(ext));
        std::error_code ec;
        fs::create_directories(themeDir(), ec);
        std::ofstream(p, std::ios::binary) << unbase64(img);
        m.wall = ustr(p);
    } else if (!m.wall.empty() && m.wall.rfind("wh:", 0) != 0 && !fileExists(upath(m.wall))) m.wall.clear();  // image d'un autre PC : absente ici
    auto it = std::find_if(g_myThemes.begin(), g_myThemes.end(), [&](const MyTheme& x) { return x.name == m.name; });
    if (it != g_myThemes.end()) *it = m; else g_myThemes.push_back(m);
    saveMyThemes();
    applyTheme(m.t); g_set.wall = m.wall; saveSettings();
    return "Theme \"" + m.name + "\" imported";
}

// ---------- sauvegarde complète : un seul fichier (JSON, contenus en base64) ----------
// Jamais dedans : les sessions (SoundCloud, Spotify, sites web), le cache et la musique elle-même.
static const char* const kBackupFiles[] = {"settings.json", "playlists.txt", "local.txt", "extras.json", "myplaylists.json", "overrides.json", "history.jsonl", "releases.json"};
static json g_restore;  // sauvegarde choisie, en attente de confirmation
static bool g_openRestore = false;

static bool isImageFile(const std::string& s) {
    std::string e = lower(s.substr(std::min(s.size(), s.rfind('.'))));
    return e == ".jpg" || e == ".jpeg" || e == ".png" || e == ".bmp" || e == ".gif" || e == ".webp";
}
static void eachString(json& j, const std::function<void(std::string&)>& f) {
    if (j.is_string()) f(j.get_ref<std::string&>());
    else if (j.is_structured()) for (auto& x : j) eachString(x, f);
}

static std::string backupTo(const fs::path& folder) {  // g_mx tenu
    saveSettings();
    json files = json::object();
    auto add = [&](const std::string& rel) {
        fs::path p = g_dir / upath(rel);
        if (!fileExists(p)) return;
        std::string s = readFile(p);
        std::string ext = ustr(p.extension());
        json j = ext == ".json" || ext == ".glasstheme" ? json::parse(s, nullptr, false) : json();
        if (j.is_structured()) {  // images à toi (fond, pochettes, logo) : copiées, et leur chemin remplacé car il change d'un PC à l'autre
            eachString(j, [&](std::string& v) {
                if (v.size() > 1000 || v.find("://") != std::string::npos || !isImageFile(v) || !upath(v).is_absolute() || !fileExists(upath(v))) return;
                std::string img = readFile(upath(v));
                std::string name = "images/" + std::to_string(std::hash<std::string>{}(img)) + lower(v.substr(v.rfind('.')));
                if (!files.contains(name)) files[name] = base64(img);
                v = "@glass/" + name;
            });
            s = j.dump();
        }
        files[rel] = base64(s);
    };
    for (const char* f : kBackupFiles) add(f);
    std::error_code ec;
    for (auto& e : fs::directory_iterator(themeDir(), ec)) if (e.path().extension() == ".glasstheme") add("themes/" + ustr(e.path().filename()));
    for (auto& e : fs::directory_iterator(g_dir / "lyrics", ec)) if (e.path().extension() == ".lrc" || e.path().extension() == ".json") add("lyrics/" + ustr(e.path().filename()));
    std::time_t tt = std::time(nullptr);
    char day[32];
    std::strftime(day, sizeof day, "%Y-%m-%d %H-%M", std::localtime(&tt));
    fs::path out = folder / upath(std::string("Glass ") + day + ".glassbackup");
    std::ofstream o(out, std::ios::binary);
    o << json{{"glassBackup", 1}, {"date", day}, {"files", std::move(files)}}.dump();
    o.close();
    return o ? "Backup saved: " + ustr(out) : "Couldn't save the backup in this folder";
}

static bool backupName(const std::string& n) {  // un fichier de sauvegarde peut venir de n'importe où : rien hors des endroits prévus
    for (const char* f : kBackupFiles) if (n == f) return true;
    size_t s = n.find('/');
    if (s == std::string::npos || s + 1 >= n.size() || n.find_first_of("/\\:", s + 1) != std::string::npos || n.find("..") != std::string::npos) return false;
    std::string dir = n.substr(0, s), ext = ustr(upath(n).extension());
    return (dir == "themes" && ext == ".glasstheme") || (dir == "lyrics" && (ext == ".lrc" || ext == ".json")) || (dir == "images" && isImageFile(n));
}

// Prépare les fichiers dans « restore » ; ils ne prennent leur place qu'au prochain lancement (sinon Glass les réécrirait en se fermant).
static bool stageRestore(json& b) {
    std::error_code ec;
    fs::path tmp = g_dir / "restore";
    fs::remove_all(tmp, ec);
    for (auto& [name, v] : b["files"].items()) {
        if (!backupName(name) || !v.is_string()) continue;
        std::string s = unbase64(v.get<std::string>());
        fs::path p = tmp / upath(name);
        if (p.extension() == ".json" || p.extension() == ".glasstheme") {
            json j = json::parse(s, nullptr, false);
            if (j.is_discarded()) continue;
            eachString(j, [](std::string& x) { if (x.rfind("@glass/", 0) == 0 && backupName(x.substr(7))) x = ustr((g_dir / upath(x.substr(7))).make_preferred()); });
            s = j.dump(1);
        }
        fs::create_directories(p.parent_path(), ec);
        std::ofstream o(p, std::ios::binary);
        o << s;
        o.close();
        if (!o) { fs::remove_all(tmp, ec); return false; }
    }
    std::ofstream done(tmp / "ready");  // écrit en dernier : une préparation interrompue est ignorée
    done << "1";
    done.close();
    return (bool)done;
}

static void finishRestore() {  // au lancement, avant de lire quoi que ce soit ; les anciens fichiers sont gardés dans « before-restore ... »
    std::error_code ec;
    fs::path tmp = g_dir / "restore", old = g_dir / ("before-restore " + std::to_string(nowId() / 1000));
    if (fileExists(tmp / "ready")) {
        std::vector<fs::path> rel;
        for (auto& e : fs::recursive_directory_iterator(tmp, ec)) if (e.is_regular_file(ec) && e.path().filename() != "ready") rel.push_back(e.path().lexically_relative(tmp));
        for (auto& r : rel) {
            fs::create_directories((old / r).parent_path(), ec);
            fs::create_directories((g_dir / r).parent_path(), ec);
            if (fileExists(g_dir / r)) { fs::copy_file(g_dir / r, old / r, ec); if (ec) continue; }  // pas de copie de l'ancien : on n'y touche pas
            fs::copy_file(tmp / r, g_dir / r, fs::copy_options::overwrite_existing, ec);
        }
    }
    fs::remove_all(tmp, ec);
}

// Réglages : catégories (menu de gauche) et réglages que la recherche rapide (Ctrl+K) sait ouvrir.
#ifdef _WIN32
#define ICO(win, mac) win
#else
#define ICO(win, mac) mac
#endif
static const struct { const char *name, *icon, *more; } kSetPages[] = {
    {"Themes", ICO(u8"\uE771", u8"\uE40A"), "gallery import export share community"}, {"Appearance", ICO(u8"\uE790", u8"\uE3AE"), "colors glass text font logo effects"},
    {"Background", ICO(u8"\uE8B9", u8"\uE3F4"), "wallpaper ascii visualizer image cover"},
#ifdef _WIN32
    {"Desktop & games", u8"\uE7FC", "wallpaper overlay lyrics stats"},
#endif
    {"Lyrics", ICO(u8"\uE720", u8"\uE029"), "translation karaoke ai"}, {"Sound", ICO(u8"\uE767", u8"\uE050"), "playback equalizer source"},
    {"Accounts", ICO(u8"\uE77B", u8"\uE7FD"), "spotify apple music soundcloud sign in log out"}, {"Discord & friends", ICO(u8"\uE716", u8"\uE7EF"), "status listen together obs stream"},
    {"Shortcuts", ICO(u8"\uE765", u8"\uE312"), "keyboard keys"}, {"System", ICO(u8"\uE770", u8"\uE30A"), "window notifications update backup"}};
#undef ICO
static const struct { const char *name, *page, *more; } kSetOpts[] = {
    {"Day and night themes", "Themes", "hour schedule"}, {"Accent color", "Appearance", "theme"}, {"Color from cover", "Appearance", "accent album"}, {"Background tint", "Appearance", "color"},
    {"Panel transparency", "Appearance", "glass"}, {"Darken background", "Appearance", "dim"}, {"Corner rounding", "Appearance", "corners"}, {"Neon glow", "Appearance", ""}, {"Font", "Appearance", "text"},
    {"Text size", "Appearance", "zoom"}, {"List density", "Appearance", "compact"}, {"Album column", "Appearance", ""}, {"Animations", "Appearance", "effects"}, {"Particles", "Appearance", "sakura snow halloween"},
    {"Vinyl in full screen", "Appearance", "record"}, {"Glass logo", "Appearance", "icon"},
#ifdef _WIN32
    {"Desktop wallpaper", "Desktop & games", "animated ascii background own lyrics"}, {"Stats on the desktop", "Desktop & games", "card"}, {"Lyrics on the desktop", "Desktop & games", "wallpaper cover full screen"},
    {"Pause during games", "Desktop & games", "fps performance full screen"}, {"Overlay", "Desktop & games", "game lyrics fps"},
    {"Close = minimize to tray", "System", ""}, {"Launch at Windows startup", "System", "boot"},
#endif
    {"Lyrics size", "Lyrics", "text"}, {"Centered lyrics", "Lyrics", ""}, {"Sung line animation", "Lyrics", "lyrics karaoke glitch neon wave typewriter"}, {"Translate lyrics", "Lyrics", "translation language"},
    {"Sync lyrics to the audio (AI)", "Lyrics", ""}, {"Write missing lyrics (AI)", "Lyrics", ""}, {"Spotify / Apple Music songs", "Sound", "audio source official youtube"},
    {"Preloaded songs (YouTube)", "Sound", "offline"}, {"YouTube audio cache", "Sound", "clear"}, {"Speed (files / YouTube)", "Sound", ""}, {"Crossfade", "Sound", "fade"}, {"Radio at end of list", "Sound", ""},
    {"Stop at end of list", "Sound", ""}, {"Equalizer", "Sound", "bass treble"}, {"Spotify", "Accounts", "account sign in log out premium free"}, {"Apple Music", "Accounts", "account sign in"},
    {"SoundCloud", "Accounts", "account sign in"}, {"Discord status", "Discord & friends", "lyrics get glass spotify"}, {"Listen together", "Discord & friends", "party session code"}, {"OBS overlay", "Discord & friends", "stream streaming twitch video lyrics"},
    {"Keyboard media keys", "Shortcuts", ""}, {"Always on top", "System", "window"}, {"Notification on song change", "System", ""}, {"Notification on new releases", "System", "artist"},
    {"Version", "System", "update changelog"}, {"Full backup", "System", "restore export"}};
static const char kLyrStyles[] = "Classic (karaoke fill)\0Typewriter\0Wave\0Glitch\0Neon\0Rise\0";
static bool g_openQuick = false;

static void settingsView() {
    static long long cacheBytes = -1;
    static double cacheT = 0;
    static std::string page = "Themes", flash;  // catégorie ouverte ; réglage à montrer (recherche rapide), allumé un instant
    static double flashT = -10;
    static int goN = 0;
    bool changed = false;
    if (!g_goSection.empty()) {  // demandé par la recherche rapide ou un menu : la catégorie, puis le réglage
        for (auto& p : kSetPages) if (g_goSection == p.name) page = p.name;
        for (auto& o : kSetOpts) if (g_goSection == o.name) page = o.page;
        if (goN++ == 0) { flash = g_goSection; flashT = now(); }
        else if (goN > 3) { g_goSection.clear(); goN = 0; }  // la page met une image ou deux à connaître sa hauteur
    }
    if (page == "Sound" && now() - cacheT > 5) { cacheBytes = dirSize((g_dir / "cache")); cacheT = now(); }
    ImGui::PushFont(g_bold, 34); ImGui::TextUnformatted("Settings"); ImGui::PopFont();
    ImGui::Spacing();
    // à gauche, les catégories
    ImGui::BeginChild("setnav", {186 * S, 0}, 0, ImGuiWindowFlags_NoBackground);
    if (ImGui::Button("Find a setting...", {-FLT_MIN, 0})) g_openQuick = true;
    ImGui::SetItemTooltip("Ctrl+K: type the name of a setting");
    ImGui::Dummy({0, 4 * S});
    for (auto& p : kSetPages) {
        ImVec2 at = ImGui::GetCursorScreenPos(), sz{ImGui::GetContentRegionAvail().x, 38 * S};
        bool sel = page == p.name;
        if (ImGui::InvisibleButton(p.name, sz)) page = p.name;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        rowHighlight(dl, at, sz, sel);
        iconAt(dl, at + ImVec2{22 * S, sz.y * 0.5f}, p.icon, 16 * S, sel ? accU() : col(1, 1, 1, 0.8f));
        dl->AddText(sel ? g_bold : ImGui::GetFont(), 14.5f * S, at + ImVec2{42 * S, sz.y * 0.5f - 9.5f * S}, col(1, 1, 1, sel ? 1.f : 0.8f), p.name);
    }
    ImGui::EndChild();
    ImGui::SameLine(0, 14 * S);

    // thème en cours de personnalisation : son nom, les deux pages utiles, enregistrer ou annuler ; reste au-dessus des réglages
    static bool editing = false;
    static MyTheme before;  // ce qu'il y avait avant : « Cancel » y revient
    static char tname[48];
    auto mine = [&](const char* name) { return std::find_if(g_myThemes.begin(), g_myThemes.end(), [&](const MyTheme& x) { return x.name == name; }); };
    auto saveTheme = [&] {  // l'apparence actuelle sous le nom tname ; même nom : remplacé
        MyTheme m = currentTheme(tname);
        if (auto it = mine(tname); it != g_myThemes.end()) *it = m; else g_myThemes.push_back(m);
        saveMyThemes();
        g_status = "Theme \"" + m.name + "\" saved";
        editing = false;
    };
    auto customize = [&](const Theme* t, const std::string& name, const MyTheme* own = nullptr) {  // t nul : à partir de l'apparence actuelle ; own : un thème à toi, modifié sous le même nom
        if (!editing) before = currentTheme("");
        if (t) { applyTheme(*t); changed = true; }
        if (own) g_set.wall = own->wall;
        std::string n = name;
        for (int i = 2; !own && mine(n.c_str()) != g_myThemes.end(); i++) n = name + " " + std::to_string(i);  // nouveau thème : un nom libre
        snprintf(tname, sizeof tname, "%s", n.c_str());
        editing = true;
        g_goSection = "Background"; g_anim = true;
    };
    ImGui::BeginGroup();
    if (editing && (page == "Themes" || page == "Appearance" || page == "Background")) {
        ImVec4 a = acc();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{a.x, a.y, a.z, 0.16f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14 * S, 10 * S});
        ImGui::BeginChild("edit", {ImGui::GetContentRegionAvail().x - 8 * S, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        auto button = [&](const char* text, bool on) {  // à la suite, ou à la ligne si la fenêtre est étroite
            ImGui::SameLine();
            if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(text).x + 2 * ImGui::GetStyle().FramePadding.x) ImGui::NewLine();
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{a.x, a.y, a.z, 0.45f});
            bool r = ImGui::Button(text);
            if (on) ImGui::PopStyleColor();
            return r;
        };
        ImGui::PushFont(g_bold, 16); ImGui::TextUnformatted("Your theme"); ImGui::PopFont();
        ImGui::SameLine(); ImGui::TextDisabled("change what you like, you see it live");
        ImGui::SetNextItemWidth(170 * S);
        ImGui::InputTextWithHint("##tn", "Theme name", tname, sizeof tname);
        if (button("Background", page == "Background")) page = "Background";
        if (button("Colors and effects", page == "Appearance")) page = "Appearance";
        ImGui::BeginDisabled(!tname[0]);
        if (button(mine(tname) != g_myThemes.end() ? "Save changes" : "Save theme", true)) { saveTheme(); page = "Themes"; }
        ImGui::EndDisabled();
        if (button("Cancel", false)) { applyTheme(before.t); g_set.wall = before.wall; changed = true; editing = false; page = "Themes"; }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Dummy({0, 6 * S});
    }

    // à droite, les réglages de la catégorie, par cartes
    ImGui::BeginChild(("set" + page).c_str(), {0, 0}, 0, ImGuiWindowFlags_NoBackground);
    const float pad = 16 * S, cardW = ImGui::GetContentRegionAvail().x - 8 * S;
    const float lw = std::clamp(cardW * 0.42f, 230 * S, 290 * S), ctlW = std::clamp(cardW - lw - pad, 120 * S, 280 * S);  // colonne des contrôles, leur largeur
    ImGuiID cardId = 0;
    float cardY = 0;
    ImGui::Indent(pad);
    auto cardEnd = [&] {  // hauteur de la carte, dessinée derrière à l'image suivante
        if (cardId) ImGui::GetStateStorage()->SetFloat(cardId, ImGui::GetCursorPosY() - cardY + 8 * S);
        cardId = 0;
    };
    auto section = [&](const char* s) {
        if (cardId) { cardEnd(); ImGui::Dummy({0, 16 * S}); }
        if (g_goSection == s) ImGui::SetScrollHereY(0);
        cardId = ImGui::GetID(s); cardY = ImGui::GetCursorPosY();
        ImVec2 p = ImGui::GetCursorScreenPos() - ImVec2{pad, 0};
        if (float h = ImGui::GetStateStorage()->GetFloat(cardId, 0); h > 0) ImGui::GetWindowDrawList()->AddRectFilled(p, p + ImVec2{cardW, h}, col(1, 1, 1, 0.045f), std::min(g_set.rounding, 16.f) * S);
        ImGui::Dummy({0, 6 * S});
        ImGui::PushFont(g_bold, 18); ImGui::TextUnformatted(s); ImGui::PopFont();
        ImGui::Dummy({0, 2 * S});
    };
    auto label = [&](const char* s) {
        if (g_goSection == s) ImGui::SetScrollHereY(0.3f);
        if (float k = flash == s ? 1 - (float)(now() - flashT) / 2.5f : 0; k > 0) {  // réglage cherché : allumé, puis s'éteint
            ImVec2 p = ImGui::GetCursorScreenPos() - ImVec2{8 * S, 3 * S};
            ImVec4 a = acc();
            ImGui::GetWindowDrawList()->AddRectFilled(p, p + ImVec2{cardW - pad, ImGui::GetFrameHeight() + 6 * S}, ImGui::GetColorU32(ImVec4{a.x, a.y, a.z, 0.35f * std::min(1.f, k * 2)}), 8 * S);
            g_anim = true;
        }
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(s); ImGui::SameLine(lw); ImGui::SetNextItemWidth(ctlW);
    };
    auto hint = [&](const char* s) {  // explication : à côté si elle tient, sinon dessous
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x - pad < ImGui::CalcTextSize(s).x) { ImGui::NewLine(); ImGui::SetCursorPosX(lw); }
        ImGui::PushTextWrapPos(cardW - pad);
        ImGui::TextDisabled("%s", s);
        ImGui::PopTextWrapPos();
    };

    if (page == "Themes") {
        section("Themes");
        {  // cartes de thème cliquables
            float cw = 150 * S, chh = 74 * S, x0 = ImGui::GetCursorPosX(), avail = ImGui::GetContentRegionAvail().x - pad;
            int perRow = std::max(1, (int)(avail / (cw + 10 * S))), n = 0, del = -1;
            auto card = [&](const Theme& t, const char* name) {  // 1 = cliquée, 2 = son crayon (personnaliser)
                if (n++ % perRow) ImGui::SameLine(); else ImGui::SetCursorPosX(x0);
                ImGui::PushID(n);
                ImVec2 p = ImGui::GetCursorScreenPos();
                bool click = ImGui::InvisibleButton("##t", {cw, chh});
                bool hov = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                float lift = animTo(ImGui::GetID("##lift"), ImGui::IsItemActive() ? 0.f : hov ? 3 * S : 0.f, 16), cr = 12 * S;
                p.y -= lift;  // la carte se soulève au survol
                for (int i = 1; i <= 3; i++) dl->AddRectFilled(p + ImVec2{0, i * 2.f * S + lift}, p + ImVec2{cw, chh + i * 2.f * S + lift}, col(0, 0, 0, 0.06f + 0.03f * lift / (3 * S)), cr + i * 2 * S);
                dl->AddRectFilled(p, p + ImVec2{cw, chh}, ImGui::GetColorU32(ImVec4{t.tint[0] + 0.06f, t.tint[1] + 0.06f, t.tint[2] + 0.06f, 1}), cr);
                for (int i = 1; i <= 5; i++) dl->AddRectFilled(p + ImVec2{0, chh * (1 - i / 5.f)}, p + ImVec2{cw, chh}, col(0, 0, 0, 0.09f), cr, ImDrawFlags_RoundCornersBottom);  // plus sombre en bas
                dl->AddRect(p, p + ImVec2{cw, chh}, hov ? ImGui::GetColorU32(ImVec4{t.acc[0], t.acc[1], t.acc[2], 0.9f}) : col(1, 1, 1, 0.12f), cr, 0, hov ? 2 * S : 1 * S);
                dl->AddCircleFilled(p + ImVec2{20 * S, 22 * S}, 9 * S, ImGui::GetColorU32(ImVec4{t.acc[0], t.acc[1], t.acc[2], 1}));
                dl->AddRectFilled(p + ImVec2{36 * S, 16 * S}, p + ImVec2{cw - 14 * S, 28 * S}, col(1, 1, 1, t.glass + 0.08f), 4 * S);
                if (t.bg == 6) pumpkin(dl, p + ImVec2{cw - 22 * S, chh - 22 * S}, 11 * S, 0.1f, true);
                if (t.bg == 8) geassSigil(dl, p + ImVec2{cw - 26 * S, chh - 22 * S}, 34 * S, col(1.f, 0.16f, 0.32f));
                if (t.bg == 9) getsuga(dl, p + ImVec2{cw - 30 * S, chh - 22 * S}, -0.5f, 14 * S, 1, 0, 0, false);
                if (t.bg == 7) hexagon(dl, p + ImVec2{cw - 22 * S, chh - 22 * S}, 11 * S, col(1.f, 0.42f, 0.1f, 0.25f), col(1.f, 0.5f, 0.15f), 2 * S);
                dl->AddText(g_bold, 14 * S, p + ImVec2{12 * S, chh - 26 * S}, IM_COL32_WHITE, name);
                ImVec2 pen = p + ImVec2{cw - 20 * S, 22 * S}, mp = ImGui::GetMousePos();
                bool onPen = hov && std::hypot(mp.x - pen.x, mp.y - pen.y) < 15 * S;
                if (hov) {
                    dl->AddCircleFilled(pen, 13 * S, onPen ? accU() : col(0, 0, 0, 0.6f));
                    iconAt(dl, pen, I_EDIT, 13 * S, IM_COL32_WHITE);
                }
                if (onPen) ImGui::SetTooltip("Customize this theme");
                ImGui::PopID();
                return !click ? 0 : onPen ? 2 : 1;
            };
            for (const Theme& t : kThemes) if (int c = card(t, t.name)) {
                if (c == 2) customize(&t, std::string("My ") + t.name); else { applyTheme(t); changed = true; }
            }
            for (int i = 0; i < (int)g_myThemes.size(); i++) {
                MyTheme& m = g_myThemes[i];
                if (int c = card(m.t, m.name.c_str())) {
                    if (c == 2) customize(&m.t, m.name, &m); else { applyTheme(m.t); g_set.wall = m.wall; changed = true; }
                }
                if (ImGui::BeginPopupContextItem(("mt" + std::to_string(i)).c_str())) {
                    if (ImGui::MenuItem("Customize")) customize(&m.t, m.name, &m);
                    if (ImGui::MenuItem("Replace with current settings")) { m = currentTheme(m.name); saveMyThemes(); }
                    if (ImGui::MenuItem("Export (choose a folder)...")) { g_pick = 7; g_pickUri = m.name; }
                    if (ImGui::MenuItem("Delete")) del = i;
                    ImGui::EndPopup();
                }
            }
            if (del >= 0) { pushUndo("Deleted the theme \"" + g_myThemes[del].name + "\"", [m = g_myThemes[del], del] { g_myThemes.insert(g_myThemes.begin() + std::min(del, (int)g_myThemes.size()), m); saveMyThemes(); }); g_myThemes.erase(g_myThemes.begin() + del); saveMyThemes(); }
            ImGui::SetCursorPosX(x0);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{acc().x, acc().y, acc().z, 0.45f});
            if (ImGui::Button("Create my theme")) customize(nullptr, "My theme");
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::Button("Import a theme...")) g_pick = 6;
            ImGui::SameLine();
            if (ImGui::Button("Themes folder")) { std::error_code ec; fs::create_directories(themeDir(), ec); plat::openUrl(ustr(themeDir())); }
            ImGui::PushTextWrapPos(cardW - pad);
            ImGui::TextDisabled("Create my theme starts from what you have now; the pencil on a card starts from that theme. Right-click one of yours to export or delete it.");
            ImGui::PopTextWrapPos();
            label("Day and night themes");
            if (ImGui::Checkbox("##dn", &g_set.dayNight)) {
                changed = true;
                g_set.themeSlot = -1;
                if (g_set.dayNight) pushUndo("Day and night themes turned on", [m = currentTheme("")] { g_set.dayNight = false; applyTheme(m.t); g_set.wall = m.wall; saveSettings(); });
            }
            hint("one theme for the day, another for the night");
            if (g_set.dayNight) {
                auto choose = [&](const char* id, std::string& name, int& at) {
                    bool ch = false;
                    if (ImGui::BeginCombo(id, name.c_str())) {
                        for (const Theme& t : kThemes) if (ImGui::Selectable(t.name, name == t.name)) { name = t.name; ch = true; }
                        if (!g_myThemes.empty()) ImGui::SeparatorText("Your themes");
                        ImGui::PushID("mine");
                        for (auto& m : g_myThemes) if (ImGui::Selectable(m.name.c_str(), name == m.name)) { name = m.name; ch = true; }
                        ImGui::PopID();
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine(); ImGui::TextUnformatted("from"); ImGui::SameLine();
                    ImGui::SetNextItemWidth(110 * S);
                    char b[16]; snprintf(b, sizeof b, "%02d:00", at);
                    ImGui::PushID(id);
                    if (ImGui::BeginCombo("##at", b)) {
                        for (int h = 0; h < 24; h++) { snprintf(b, sizeof b, "%02d:00", h); if (ImGui::Selectable(b, h == at)) { at = h; ch = true; } }
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                    if (ch) { g_set.themeSlot = -1; changed = true; }
                };
                label("Day"); choose("##dday", g_set.dayTheme, g_set.dayAt);
                label("Night"); choose("##dnight", g_set.nightTheme, g_set.nightAt);
            }
            // galerie partagée : thèmes publiés par les utilisateurs (dépôt GitHub public, ajoutés automatiquement)
            static const char* kThemesRepo = "lanaryy-hash/glass-themes";
            static std::vector<std::pair<MyTheme, std::string>> community;  // thème, auteur
            static int commState = 0;  // 0 fermé, 1 chargement, 2 prêt, 3 rien / hors ligne
            if (ImGui::Button(commState == 2 ? "Hide community themes" : "Community themes")) {
                if (commState == 2) commState = 0;
                else if (commState != 1) {
                    commState = 1;
                    std::thread([] {
                        std::string body = plat::httpGet(std::string("https://raw.githubusercontent.com/") + kThemesRepo + "/main/themes.json?t=" + std::to_string(nowId()));
                        std::vector<std::pair<MyTheme, std::string>> v;
                        try {
                            json j = json::parse(body);
                            if (j.is_array()) for (auto& e : j) { MyTheme m; if (e.is_object() && themeFrom(e, m)) v.push_back({m, jstr(e, "author")}); }
                        } catch (...) {}
                        std::lock_guard lk(g_mx);
                        community = std::move(v);
                        commState = community.empty() ? 3 : 2;
                        wake();
                    }).detach();
                }
            }
            ImGui::SameLine();
            static char sname[48];
            if (ImGui::Button("Share my theme...")) { sname[0] = 0; ImGui::OpenPopup("sharetheme"); }
            if (ImGui::BeginPopup("sharetheme")) {
                ImGui::TextUnformatted("Name of your theme");
                ImGui::SetNextItemWidth(260 * S);
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                bool ok = ImGui::InputTextWithHint("##sn", "My theme", sname, sizeof sname, ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::TextDisabled("Opens GitHub with your theme ready: press \"Create\" (free account).\nIt appears in everyone's gallery a minute later.");
                if ((ok || accentButton("Publish", {140 * S, 34 * S})) && sname[0]) {
                    MyTheme m = currentTheme(sname);
                    if (m.wall.rfind("wh:", 0) != 0 && m.wall.rfind("http", 0) != 0) m.wall.clear();  // une image de ton PC ne se partage pas
                    std::string body = "```json\n" + themeJson(m).dump(2) + "\n```\n\nSent from Glass: this theme is added to the gallery automatically.";
                    plat::openUrl(std::string("https://github.com/") + kThemesRepo + "/issues/new?title=" + urlEnc("Theme: " + m.name) + "&body=" + urlEnc(body));
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            if (commState == 1) { ImGui::SameLine(); ImGui::TextDisabled("Loading..."); }
            if (commState == 3) { ImGui::SameLine(); ImGui::TextDisabled("No community themes yet (or offline)."); }
            if (commState == 2) {
                n = 0;
                for (int i = 0; i < (int)community.size(); i++) {
                    auto& [m, author] = community[i];
                    ImGui::PushID(5000 + i);
                    if (card(m.t, m.name.c_str())) {  // clic : installé dans tes thèmes et appliqué
                        auto it = std::find_if(g_myThemes.begin(), g_myThemes.end(), [&](const MyTheme& x) { return x.name == m.name; });
                        if (it != g_myThemes.end()) *it = m; else g_myThemes.push_back(m);
                        saveMyThemes();
                        applyTheme(m.t); g_set.wall = m.wall; changed = true;
                        g_status = "Theme \"" + m.name + "\" installed";
                    }
                    ImGui::SetItemTooltip("by %s · click to install", author.empty() ? "someone" : author.c_str());
                    ImGui::PopID();
                }
                ImGui::SetCursorPosX(x0);
                ImGui::Dummy({0, 4 * S});
            }
        }
    }
    if (page == "Appearance") {
        section("Colors");
        label("Accent color");
        changed |= colorPick("acc", g_set.accent);
        label("Color from cover");
        changed |= ImGui::Checkbox("##aauto", &g_set.accentAuto);
        label("Background tint");
        changed |= colorPick("tint", g_set.tint);
        label("Tint strength");
        changed |= ImGui::SliderFloat("##tamt", &g_set.tintAmt, 0, 0.8f, "%.2f");
        section("Glass effect");
        label("Panel transparency");
        changed |= ImGui::SliderFloat("##glass", &g_set.glass, 0, 0.35f, "%.2f");
        label("Darken background");
        changed |= ImGui::SliderFloat("##dim", &g_set.dim, 0, 0.9f, "%.2f");
        label("Corner rounding");
        changed |= ImGui::SliderFloat("##round", &g_set.rounding, 0, 30, "%.0f");
        label("Neon glow");
        changed |= ImGui::SliderFloat("##neon", &g_set.neon, 0, 1, g_set.neon > 0 ? "%.2f" : "none");
        section("Text and lists");
        label("Font");
        if (ImGui::BeginCombo("##font", uiFont()->name)) {
            for (auto& f : kUIFonts) if (ImGui::Selectable(f.name, g_set.font == f.id)) chooseFont(f.id);
            ImGui::EndCombo();
        }
        ImGui::SameLine(); ImGui::TextDisabled("Aa Bb Cc 123 - Glass text");
        label("Text size");
        changed |= ImGui::SliderFloat("##ts", &g_set.textScale, 0.85f, 1.25f, "%.2f");
        label("List density");
        changed |= ImGui::Combo("##dens", &g_set.density, "Compact\0Normal\0Spacious\0");
        label("Album column");
        changed |= ImGui::Checkbox("##alb", &g_set.showAlbum);
        section("Effects");
        label("Animations");
        changed |= ImGui::Checkbox("##anim", &g_set.animations);
        hint("cover fades, lyrics scrolling");
        label("Particles");
        changed |= ImGui::Combo("##part", &g_set.particles, "None\0Sakura petals\0Snow\0Fireflies\0Halloween (embers, bats)\0AT Field (Evangelion)\0Geass sigil\0Chess (Code Geass)\0Getsuga Tensho (Bleach)\0Hell butterflies (Bleach)\0");
        if (g_set.particles) { hint("~30 fps while Glass is visible"); }
        label("Vinyl in full screen");
        changed |= ImGui::Checkbox("##vin", &g_set.vinyl);
        hint("the cover becomes a spinning record");
        section("Logo");
        label("Glass logo");
        {  // logos dessinés pour Glass (assets/logos du dépôt GitHub) : clic = téléchargé une fois, puis appliqué
            static const char* logos[] = {"onde", "vinyle", "casque", "son"};  // noms de fichiers
            static const char* logoTips[] = {"Wave", "Vinyl", "Headphones", "Sound"};
            float ls = 46 * S;
            for (int i = 0; i < (int)std::size(logos); i++) {
                if (i) ImGui::SameLine(0, 8 * S);
                std::string url = std::string("https://raw.githubusercontent.com/") + kRepo + "/main/assets/logos/" + logos[i] + ".png";
                fs::path file = g_dir / "logos" / (std::string(logos[i]) + ".png");
                ImGui::PushID(i);
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##lg", {ls, ls})) {
                    if (fileExists(file)) { g_set.logo = ustr(file); applyLogo(); changed = true; }
                    else std::thread([url, file] {
                        std::string png = plat::httpGet(url);
                        std::error_code ec;
                        fs::create_directories(file.parent_path(), ec);
                        if (png.rfind("\x89PNG", 0) == 0) std::ofstream(file, std::ios::binary) << png;  // une vraie image, pas une page d'erreur
                        std::lock_guard lk(g_mx);
                        if (fileExists(file)) { g_set.logo = ustr(file); g_logoDirty = true; } else g_status = "Logo: download failed";
                        wake();
                    }).detach();
                }
                ImGui::SetItemTooltip("%s", logoTips[i]);
                bool on = g_set.logo == ustr(file), hov = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (ImTextureID t = tex(fileExists(file) ? ustr(file) : url, 96)) dl->AddImage(t, p, p + ImVec2{ls, ls});
                else dl->AddRectFilled(p, p + ImVec2{ls, ls}, col(1, 1, 1, 0.06f), 10 * S);
                if (on || hov) dl->AddRect(p - ImVec2{3 * S, 3 * S}, p + ImVec2{ls + 3 * S, ls + 3 * S}, on ? accU() : col(1, 1, 1, 0.5f), 12 * S, 0, (on ? 2.5f : 1.5f) * S);
                ImGui::PopID();
            }
            ImGui::SameLine(0, 14 * S);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ls - ImGui::GetFrameHeight()) * 0.5f);
        }
        if (ImGui::Button("Choose an image...##logo")) g_pick = 4;
        if (!g_set.logo.empty()) { ImGui::SameLine(); if (ImGui::Button("Original logo")) { g_set.logo.clear(); applyLogo(); changed = true; } }
        hint("title bar, taskbar / Dock; square image recommended");
    }
    if (page == "Background") {
        section("Background");
        label("Background");
        {  // les fonds ASCII (10 à 13) sont une seule catégorie ici, choisis dans la galerie dessous
            int cur = g_set.bg >= 40 ? 11 : std::min(g_set.bg, 10), pick = cur;
            if (ImGui::Combo("##bg", &pick, "Blurred cover\0Blurred wallpaper\0Solid (tint)\0Cover gradient (Apple Music)\0Neon\0Animated aurora\0Halloween night\0Evangelion\0Code Geass\0Bleach\0ASCII art\0Visualizer\0"))
                if (pick != cur) { g_set.bg = pick == 11 ? 40 : pick; changed = true; }
        }
        if (g_set.bg == 5 || g_set.bg >= 10) hint("only moves when Glass is in the foreground");
        if (g_set.bg >= 40) {  // visualiseur
            label("Visualizer style");
            int v = g_set.bg - 40;
            if (ImGui::Combo("##viz", &v, "Circles\0Waves\0Particles\0")) { g_set.bg = 40 + v; changed = true; }
            ImGui::SameLine(); ImGui::TextDisabled(
#ifdef _WIN32
                "(dances to what your PC plays)");
#else
                "(gentle motion)");
#endif
        }
        if (g_set.bg >= 10 && g_set.bg <= 30) {  // galerie ASCII : aperçus animés, nom et description, coche sur celui choisi
            static const char* names[][2] = {{"Saturn", "Ringed planet, galaxy, stars"}, {"Starfield", "Stars flying at you"}, {"Rain", "Falling characters"}, {"Plasma", "Waves of color"},
                                             {"Fire", "Rising flames"}, {"Ocean", "Moonlit waves"}, {"Tunnel", "Endless tunnel"}, {"Aurora", "Northern lights"}, {"Donut", "The spinning torus"},
                                             {"Fuji", "Red sun, sakura petals"}, {"Neo Tokyo", "Neon city in the rain"}, {"Synthwave", "Striped sun, endless grid"}, {"Black hole", "Swirling disk of light"}, {"DNA", "Spinning double helix"},
                                             {"Galaxy", "Spiral of a billion stars"}, {"Lanterns", "Paper lanterns rising"}, {"Hyperspace", "Jump to light speed"}, {"Globe", "Spinning wireframe planet"},
                                             {"Storm", "Lightning and heavy rain"}, {"Equalizer", "Bars dancing to the beat"}, {"Cover", "Your song's cover in ASCII"}};
            static const struct { const char* title; std::vector<int> ids; } groups[] = {
                {"Music", {20, 19}}, {"Space", {0, 14, 12, 1}}, {"Japanese", {9, 10, 15}}, {"Futuristic", {11, 16, 17, 6, 2}}, {"Nature", {18, 4, 5, 7}}, {"Special", {13, 8, 3}}};
            float tw = 150 * S, th = 90 * S, gap = 12 * S;
            for (auto& g : groups) {
                ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", g.title); ImGui::SameLine(lw);
                float x0 = ImGui::GetCursorPosX();
                int perRow = std::max(1, (int)((ImGui::GetContentRegionAvail().x - pad + gap) / (tw + gap)));
                for (int n = 0; n < (int)g.ids.size(); n++) {
                    int i = g.ids[n];
                    if (n % perRow) ImGui::SameLine(0, gap); else if (n) ImGui::SetCursorPosX(x0);
                    ImGui::PushID(1700 + i);
                    ImGui::BeginGroup();
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##a", {tw, th + 40 * S})) { g_set.bg = 10 + i; changed = true; }
                    bool on = g_set.bg == 10 + i, hov = ImGui::IsItemHovered();
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->PushClipRect(p, p + ImVec2{tw, th}, true);
                        if (ImGui::IsItemVisible()) asciiBg(dl, p, p + ImVec2{tw, th}, i, 5);  // pas celles qui ont défilé hors de la page
                    dl->PopClipRect();
                    dl->AddRect(p, p + ImVec2{tw, th}, on ? col(1, 1, 1) : hov ? col(1, 1, 1, 0.6f) : col(1, 1, 1, 0.12f), 8 * S, 0, (on ? 2.5f : 1) * S);
                    if (on) {  // coche
                        ImVec2 c = p + ImVec2{tw - 14 * S, 14 * S};
                        dl->AddCircleFilled(c, 8 * S, col(1, 1, 1));
                        ImVec2 ck[3] = {c + ImVec2{-4 * S, 0}, c + ImVec2{-1 * S, 3 * S}, c + ImVec2{4 * S, -3 * S}};
                        dl->AddPolyline(ck, 3, col(0, 0, 0), 0, 1.8f * S);
                    }
                    dl->PushClipRect(p, p + ImVec2{tw, th + 40 * S}, true);  // texte coupé au bord de la carte
                    dl->AddText(p + ImVec2{2 * S, th + 6 * S}, col(1, 1, 1), names[i][0]);
                    dl->AddText(p + ImVec2{2 * S, th + 6 * S + ImGui::GetFontSize()}, col(1, 1, 1, 0.5f), names[i][1]);
                    dl->PopClipRect();
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
            }
            // réglages des fonds ASCII
            label("Characters");
            changed |= ImGui::Combo("##ach", &g_set.asciiChars, "ASCII\0Katakana\0Binary\0Blocks\0");
            label("Color");
            changed |= ImGui::Combo("##acol", &g_set.asciiColor, "Theme accent\0Effect colors\0White\0Custom\0Album colors\0");
            if (g_set.asciiColor == 3) { ImGui::SameLine(); changed |= colorPick("acust", g_set.asciiCustom); }
            label("Character size");
            { int v = (int)lroundf(g_set.asciiSize * 100); if (ImGui::SliderInt("##asz", &v, 50, 200, "%d %%")) { g_set.asciiSize = v / 100.f; changed = true; } }
            label("Speed");
            { int v = (int)lroundf(g_set.asciiSpeed * 100); if (ImGui::SliderInt("##asp", &v, 0, 300, "%d %%")) { g_set.asciiSpeed = v / 100.f; changed = true; } }
            label("React to the music");
            changed |= ImGui::Checkbox("##arc", &g_set.asciiReact);
            ImGui::SameLine();
#ifdef _WIN32
            ImGui::TextDisabled("(listens to what your PC plays: pulses on the bass, faster when it's loud)");
#else
            ImGui::TextDisabled("(Windows only)");
#endif
            label("Background intensity");
            { int v = (int)lroundf(g_set.asciiAlpha * 100); if (ImGui::SliderInt("##aal", &v, 10, 100, "%d %%")) { g_set.asciiAlpha = v / 100.f; changed = true; } }
        }
        if (g_set.bg >= 7 && g_set.bg <= 9) {  // galerie : clic = ce fond
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(g_set.bg == 9 ? "Bleach image" : g_set.bg == 8 ? "Code Geass image" : "Evangelion image"); ImGui::SameLine(lw);
            float tw = 128 * S, th = 72 * S, x0 = ImGui::GetCursorPosX();
            int perRow = std::max(1, (int)((ImGui::GetContentRegionAvail().x - pad + 8 * S) / (tw + 8 * S)));
            std::string sel = curWall();
            const auto& walls = themeWalls();
            for (int i = 0; i < (int)walls.size(); i++) {
                if (i % perRow) ImGui::SameLine(0, 8 * S); else if (i) ImGui::SetCursorPosX(x0);
                ImGui::PushID(i);
                ImVec2 p = ImGui::GetCursorScreenPos();
                std::string w = "wh:" + walls[i];
                if (ImGui::InvisibleButton("##w", {tw, th})) { g_set.wall = w; changed = true; }
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (ImTextureID tx = tex(evaThumb(walls[i]), 256)) dl->AddImageRounded(tx, p, p + ImVec2{tw, th}, {0, 0}, {1, 1}, IM_COL32_WHITE, 8 * S);
                else dl->AddRectFilled(p, p + ImVec2{tw, th}, col(1, 1, 1, 0.06f), 8 * S);
                bool on = w == sel;
                if (on || ImGui::IsItemHovered()) dl->AddRect(p, p + ImVec2{tw, th}, on ? accU() : col(1, 1, 1, 0.6f), 8 * S, 0, (on ? 3 : 1.5f) * S);
                ImGui::PopID();
            }
            ImGui::SetCursorPosX(x0);
            if (ImGui::Button("Your image...##wall")) g_pick = 5;
            if (sel.rfind("wh:", 0) != 0) { ImGui::SameLine(); ImGui::TextDisabled("%s", ustr(upath(sel).filename()).c_str()); }
        }
    }
#ifdef _WIN32
    if (page == "Desktop & games") {
        section("Desktop");
        label("Desktop wallpaper");
        if (int own = g_set.deskBg; ImGui::Combo("##desk", &own, "Your own wallpaper\0Glass background, animated\0")) { g_set.deskBg = own; applyDesk(); changed = true; }
        hint(g_set.deskBg ? "the background you chose in Background, behind your icons, across all your screens" : "Glass leaves your wallpaper alone; the lyrics and the stats just sit on it, even if it's animated");
        label("Stats on the desktop");
        if (ImGui::Checkbox("##dstat", &g_set.deskStats)) { applyDesk(); changed = true; }
        hint("a card with the minutes listened today, your top artist and your streak");
        section("Lyrics on the desktop");
        label("Show the lyrics");
        if (ImGui::Checkbox("##dlyr", &g_set.deskLyrics)) { applyDesk(); changed = true; }
        hint("the line being sung, big on your main screen; needs synced lyrics");
        if (g_set.deskLyrics) {
            label("Layout");
            if (ImGui::Combo("##dlm", &g_set.deskLyrMode, "Line being sung\0Cover and all the lyrics\0")) { applyDesk(); changed = true; }
            if (g_set.deskLyrMode) hint("like the full-screen player: the big cover on the left, the lyrics on the right; it covers your wallpaper");
            else {
                label("Position");
                changed |= ImGui::Combo("##dlp", &g_set.deskLyrPos, "Bottom\0Middle\0Top\0");
            }
            label("Size");
            changed |= ImGui::SliderInt("##dls", &g_set.deskLyrSize, 60, 200, "%d %%");
            label("Colors");
            changed |= ImGui::Combo("##dlc", &g_set.deskLyrColor, "White\0Theme accent\0Album colors\0");
            label("Animation");
            changed |= ImGui::Combo("##dla", &g_set.lyricsStyle, kLyrStyles);
            hint("the same everywhere: see the preview in Lyrics");
        }
        section("Games");
        label("Pause during games");
        changed |= ImGui::Checkbox("##gp", &g_set.gamePause);
        hint("the wallpaper and the desktop lyrics stop while a game is in full screen (not Discord or a browser)");
        label("Overlay");
        changed |= ImGui::Combo("##ov", &g_set.overlay, "Off\0During full-screen games\0Always\0");
        hint("the song and the line being sung over your game; the mouse goes through it");
        if (g_set.overlay) {
            label("Overlay position");
            changed |= ImGui::Combo("##ovp", &g_set.ovPos, "Top left\0Top center\0Top right\0Bottom left\0Bottom center\0Bottom right\0");
            label("Overlay size");
            changed |= ImGui::SliderInt("##ovs", &g_set.ovSize, 70, 200, "%d %%");
            label("");
            ImGui::PushTextWrapPos(cardW - pad);
            ImGui::TextDisabled("Shows over borderless / windowed full screen games, not over exclusive full screen. It can cost a few FPS.");
            ImGui::PopTextWrapPos();
        }
    }
#endif
    if (page == "Lyrics") {
        section("Lyrics");
        label("Lyrics size");
        changed |= ImGui::SliderInt("##ly", &g_set.lyricsSize, 18, 48);
        label("Centered lyrics");
        changed |= ImGui::Checkbox("##lyc", &g_set.lyricsCenter);
        label("Sung line animation");
        changed |= ImGui::Combo("##lys", &g_set.lyricsStyle, kLyrStyles);
        hint("everywhere: this window, the mini player, the desktop, OBS");
        label("");
        {  // aperçu : une phrase d'exemple qui tourne en boucle, même sans chanson
            const char *ex = "This is how a sung line looks", *end = ex + strlen(ex);
            float fs = 24 * S, w = g_bold->CalcTextSizeA(fs, FLT_MAX, 0, ex).x, fill = w * std::min(1.f, (float)fmod(now(), 4.0) / 3);
            ImVec2 p = ImGui::GetCursorScreenPos() + ImVec2{0, 6 * S};
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (g_set.lyricsStyle) sungText(dl, g_bold, fs, p, ex, end, w, fs * 1.3f, fill, g_set.lyricsStyle, 1, 0, S, acc(), {1, 1, 1, 1}, true);
            else {
                dl->AddText(g_bold, fs, p, col(1, 1, 1, 0.3f), ex);
                dl->PushClipRect(p, p + ImVec2{fill, fs * 1.3f}, true); dl->AddText(g_bold, fs, p, col(1, 1, 1), ex); dl->PopClipRect();
            }
            g_animBg = true;
            ImGui::Dummy({w, fs * 1.6f});
        }
        hint("it moves here but not on a song? That song's lyrics aren't synced");
        label("Translate lyrics");
        {
            static const char* codes[] = {"", "en", "fr", "es", "de", "it", "pt", "ja", "ko", "zh-CN", "ar", "ru", "tr"};
            int cur = 0;
            for (int i = 0; i < 13; i++) if (g_set.lyricsTr == codes[i]) cur = i;
            if (ImGui::Combo("##ltr", &cur, "Off\0English\0French\0Spanish\0German\0Italian\0Portuguese\0Japanese\0Korean\0Chinese\0Arabic\0Russian\0Turkish\0")) { g_set.lyricsTr = codes[cur]; changed = true; }
            hint("under each line, by Google Translate; songs already in that language stay as they are");
        }
        section("Lyrics AI");
        label("Sync lyrics to the audio (AI)");
        changed |= ImGui::Checkbox("##alg", &g_set.alignLyrics);
        hint("AI listens to each song once when you open its lyrics");
        label("Write missing lyrics (AI)");
        changed |= ImGui::Checkbox("##alyr", &g_set.autoLyrics);
        hint("only when you open lyrics for a song that has none");
    }
    if (page == "Sound") {
        section("Where the sound comes from");
        label("Spotify / Apple Music songs");
        changed |= ImGui::Combo("##src", &g_set.source, "Auto (official, else YouTube)\0Official only\0YouTube only\0");
        label("");
        ImGui::TextDisabled(spWebMode() ? (g_swAuth ? "Spotify Free: real Spotify sound through the Spotify web player, hidden (Spotify's ads play)."
                                                 : "Spotify Free: sign in once for the real Spotify sound; until then the sound comes from YouTube.")
                          : g_set.source == 2 ? "Lighter, but sometimes a different version of the song."
                                              : "Real version (Premium). Built-in player: ~100-150 MB more RAM.");
        label("Preloaded songs (YouTube)");
        {
            static const int counts[] = {0, 1, 2, 3, 5, 10, 20};
            int sel = (int)(std::find(std::begin(counts), std::end(counts), g_set.prefetch) - std::begin(counts));
            if (ImGui::Combo("##pre", &sel, "None\0" "1 song\0" "2 songs\0" "3 songs\0" "5 songs\0" "10 songs\0" "20 songs\0")) { g_set.prefetch = counts[sel]; changed = true; }
        }
        hint("in case the connection drops");
        label("Offline");
        if (g_dlRunning) {
            ImGui::Text("%d / %d songs", g_dlDone, g_dlTotal);
            ImGui::SameLine();
            if (ImGui::Button("Stop")) { g_dl.clear(); g_dlTotal = g_dlDone; }
        } else ImGui::TextDisabled("Right-click a playlist > Download for offline listening");
        label("YouTube audio cache");
        ImGui::Text("%.0f MB", cacheBytes / 1048576.0);
        ImGui::SameLine();
        if (ImGui::Button("Clear cache")) {
            std::error_code ec;
            for (auto& e : fs::directory_iterator((g_dir / "cache"), ec)) fs::remove(e.path(), ec);  // le titre en cours reste (fichier ouvert)
            cacheT = 0;
        }
        section("Playback");
        label("Speed (files / YouTube)");
        if (ImGui::SliderFloat("##spd", &g_set.speed, 0.5f, 2.0f, "x%.2f")) { plat::audioRate(g_set.speed); changed = true; }
        label("Crossfade");
        changed |= ImGui::SliderInt("##fade", &g_set.fade, 0, 12, g_set.fade ? "%d s" : "none");
        hint("files, SoundCloud, YouTube; not the official player");
        label("Radio at end of list");
        changed |= ImGui::Checkbox("##radio", &g_set.radio);
        hint("songs similar to the last artist; otherwise the list starts over");
        label("Stop at end of list");
        changed |= ImGui::Checkbox("##sae", &g_set.stopAtEnd);
        section("Equalizer");
        {
            static const struct { const char* name; float g[10]; } kEqPresets[] = {
                {"Flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},           {"Bass boost", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}},
                {"Bass reducer", {-6, -5, -4, -2, 0, 0, 0, 0, 0, 0}}, {"Treble boost", {0, 0, 0, 0, 0, 1, 2, 4, 5, 6}},
                {"Vocal", {-2, -2, -1, 1, 3, 4, 3, 1, 0, -1}},       {"Electronic", {4, 3, 1, 0, -1, 1, 0, 1, 3, 4}},
                {"Hip-hop", {5, 4, 1, 2, -1, -1, 1, -1, 2, 3}},      {"Rock", {4, 3, 2, 0, -1, -1, 1, 2, 3, 4}},
                {"Acoustic", {3, 3, 2, 1, 1, 1, 2, 2, 2, 1}},        {"Loudness", {5, 3, 0, 0, -1, 0, -1, 0, 3, 5}},
            };
            static const char* kBand[10] = {"31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"};
            bool eqChanged = false;
            label("Equalizer");
            eqChanged |= ImGui::Checkbox("##eqon", &g_set.eqOn);
            ImGui::SameLine(); ImGui::TextDisabled(kWebEq[0] ? "(every source, official Spotify and Apple Music included)" : "(YouTube, SoundCloud, your files; not the official Spotify / Apple players)");
            label("Preset");
            int pi = g_set.eqPreset;
            if (ImGui::BeginCombo("##eqpre", pi >= 0 && pi < (int)std::size(kEqPresets) ? kEqPresets[pi].name : "Custom")) {
                for (int i = 0; i < (int)std::size(kEqPresets); i++)
                    if (ImGui::Selectable(kEqPresets[i].name, pi == i)) { g_set.eqPreset = i; std::copy(kEqPresets[i].g, kEqPresets[i].g + 10, g_set.eq); g_set.eqOn = true; eqChanged = true; }
                ImGui::EndCombo();
            }
            // 10 curseurs verticaux, fréquence dessous
            ImGui::SetCursorPosX(std::max(pad, std::min(lw, cardW - 540 * S)));  // fenêtre étroite : les curseurs partent plus à gauche
            float sw = 34 * S, sh = 150 * S;
            ImGui::BeginDisabled(!g_set.eqOn);
            for (int i = 0; i < 10; i++) {
                if (i) ImGui::SameLine(0, 10 * S);
                ImGui::BeginGroup();
                ImGui::PushID(i);
                if (ImGui::VSliderFloat("##b", {sw, sh}, &g_set.eq[i], -12, 12, "")) { g_set.eqPreset = -1; eqChanged = true; }
                if (ImGui::IsItemActive() || ImGui::IsItemHovered()) ImGui::SetTooltip("%s Hz: %+.1f dB", kBand[i], g_set.eq[i]);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { g_set.eq[i] = 0; g_set.eqPreset = -1; eqChanged = true; }  // double-clic : 0 dB
                float tw = ImGui::CalcTextSize(kBand[i]).x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (sw - tw) / 2);
                ImGui::TextDisabled("%s", kBand[i]);
                ImGui::PopID();
                ImGui::EndGroup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0, 18 * S);
            ImGui::BeginGroup();
            ImGui::TextDisabled("+12 dB");
            ImGui::Dummy({0, sh - 2 * ImGui::GetTextLineHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y});
            ImGui::TextDisabled("-12 dB");
            ImGui::EndGroup();
            label("");
            ImGui::TextDisabled("Double-click a slider: back to 0. Boosting lowers the overall volume a bit, so it never distorts.");
            if (eqChanged) { plat::setEq(g_set.eq, g_set.eqOn); webEq(); changed = true; }
        }
    }
    if (page == "Accounts") {
        section("Spotify");
        label(g_spReady ? "Library: connected" : "Library: not connected");
        if (ImGui::Button(g_spReady ? "Log out" : "Log in")) logout();
        if (g_set.source != 2) {
            label("Official player");
            if (!g_webOk) {
                bool known = g_spKnown && g_spReady;
                if (ImGui::Button("Connect Spotify")) {
                    if (known) { send({{"cmd", "webauth"}, {"client_id", ""}}); g_status = "Approve the sign-in in the page that opens..."; }
                    else ImGui::OpenPopup("websetup");
                }
                if (known) { ImGui::SameLine(); if (ImGui::SmallButton("Other Client ID...")) ImGui::OpenPopup("websetup"); }
            }
            else {
                ImGui::TextDisabled(g_sdkReady ? "player ready" : "starting player...");
                if (!g_spEdit) ImGui::SameLine();
                if (!g_spEdit && ImGui::SmallButton("Allow changes")) {  // anciennes connexions : sans le droit de modifier tes playlists et tes likes
                    send({{"cmd", "webauth"}, {"client_id", ""}});
                    g_status = "Approve the sign-in in the page that opens...";
                }
                if (!g_spEdit) ImGui::SetItemTooltip("Reconnect Spotify so you can edit your playlists and Liked Songs from Glass");
            }
            webSetup();
        }
        if ((g_webOk || g_spReady) && !g_spFree && g_set.source != 2) {
            label("Spotify Free: use Spotify's web player");
            changed |= ImGui::Checkbox("##spweb", &g_set.spWeb);
            hint("real Spotify sound without Premium (with Spotify's ads): tick it, then sign in once below");
        }
        if (spWebMode()) {  // Spotify Free : le vrai son passe par le lecteur web de Spotify (connexion une fois)
            label("Spotify Free player");
            if (g_swAuth) ImGui::TextUnformatted("Connected");
            else if (ImGui::Button("Sign in to Spotify (once)")) { g_swLogin = true; if (g_swStarted) plat::webShow(3, true); }
            if (g_swAuth) { ImGui::SameLine(); if (ImGui::Button("Show the Spotify page")) { g_swLogin = true; plat::webShow(3, true); } }
        }
        section("Apple Music");
        label(g_amAuth ? "Connected" : g_set.apple && !g_amReady ? "Starting..." : "Not connected");
        if (!g_set.apple || !g_amAuth) {
            if (ImGui::Button("Connect Apple Music")) { g_set.apple = true; g_amLogin = true; changed = true; if (g_amStarted) plat::webShow(1, true); }
        } else if (ImGui::Button("Show Apple Music page")) { g_amLogin = true; plat::webShow(1, true); }
        if (g_set.apple) { ImGui::SameLine(); if (ImGui::Button("Remove from Glass##am")) { g_set.apple = false; changed = true; } }
        label("");
        ImGui::TextDisabled("Apple's real player, hidden inside Glass. Subscription required for full songs (otherwise 30 s previews).");
        label("");
        ImGui::TextDisabled("Your playlists show up on the left. No account? Paste an Apple Music link with \"+\".");
        if (!g_amDiag.empty()) { label("Diagnostic"); ImGui::TextDisabled("%s", g_amDiag.c_str()); }
        section("SoundCloud");
        label(g_scId ? ("Connected as " + g_scUser).c_str() : !g_scToken.empty() ? "Connecting..." : "Not connected");
        if (g_scToken.empty()) { if (ImGui::Button("Connect SoundCloud")) g_scLogin = true; }
        else if (ImGui::Button("Disconnect##sc")) scDisconnect();
        label("");
        ImGui::TextDisabled("Sign in on the real soundcloud.com page: your likes (even private) and your playlists show up on the left,");
        label("");
        ImGui::TextDisabled("and the heart in Glass likes or unlikes songs on SoundCloud too.");
    }
    if (page == "Discord & friends") {
        section("Discord");
        label("Discord status");
        changed |= ImGui::Checkbox("##dc", &g_set.discord);
        hint("\"Listening to Glass\" on your profile");
        if (g_set.discord) {
            label("Glass instead of Spotify");
            changed |= ImGui::Checkbox("##dcs", &g_set.discordSp);
            hint("then in Discord > Settings > Connected apps > Spotify, turn off \"Display Spotify as your status\"");
            label("Lyrics on Discord");
            changed |= ImGui::Checkbox("##dcl", &g_set.discordLyrics);
            hint("the line being sung and the next one; Discord only allows a change every 5 seconds or so");
            label("\"Get Glass\" button");
            changed |= ImGui::Checkbox("##dcb", &g_set.discordBtn);
            hint("on your status, for the others: opens the Glass page");
        }
        section("Streaming (OBS)");
        label("OBS overlay");
        changed |= ImGui::Checkbox("##obs", &g_set.obs);
        hint("the song, its cover and the lyrics on your stream or your videos, on a transparent background");
        if (g_set.obs) {
            label("Show in OBS");
            changed |= ImGui::Combo("##obss", &g_set.obsShow, "Song and lyrics\0Song only\0Lyrics only\0");
            label("Colors in OBS");
            changed |= ImGui::Combo("##obsc", &g_set.obsColor, "White\0Theme accent\0Album colors\0");
            label("Page for OBS");
            if (ImGui::Button("Copy the file's address")) { ImGui::SetClipboardText(ustr(g_dir / "obs" / "glass-obs.html").c_str()); g_status = "Copied: paste it in OBS"; }
            ImGui::SameLine();
            if (ImGui::Button("Open the folder")) plat::openUrl(ustr(g_dir / "obs"));
            label("");
            ImGui::PushTextWrapPos(cardW - pad);
            ImGui::TextDisabled("In OBS: Sources > + > Browser, tick \"Local file\" and choose glass-obs.html. The animation is the one chosen in Lyrics; it hides itself when the music is paused.");
            ImGui::PopTextWrapPos();
        }
        section("Listen together");
        label("Listen together");
        {
            static char code[16];
            if (g_partyRole == 0) {
                if (ImGui::Button("Start a session")) {
                    std::string c;
                    std::mt19937 rng{std::random_device{}()};
                    for (int i = 0; i < 6; i++) c += "abcdefghjkmnpqrstuvwxyz23456789"[rng() % 31];
                    partyStart(true, c);
                }
                ImGui::SameLine(); ImGui::SetNextItemWidth(110 * S);
                ImGui::InputTextWithHint("##pc", "code", code, sizeof code, ImGuiInputTextFlags_CharsNoBlank);
                ImGui::SameLine();
                if (ImGui::Button("Join") && strlen(code) >= 4) { std::string c = code; for (char& ch : c) ch = (char)tolower((unsigned char)ch); partyStart(false, c); }
            } else {
                ImGui::AlignTextToFramePadding();
                ImGui::Text(g_partyRole == 1 ? "Hosting, code %s" : "Listening with code %s", g_partyCode.c_str());
                if (g_partyRole == 1) { ImGui::SameLine(); if (ImGui::SmallButton("Copy code")) ImGui::SetClipboardText(g_partyCode.c_str()); }
                ImGui::SameLine();
                if (ImGui::SmallButton("Leave")) { g_partyGen++; g_partyRole = 0; g_status = "Left the session"; }
            }
            label("");
            ImGui::TextDisabled("(a friend enters your code in their Glass: same song at the same moment; goes through ntfy.sh, a free public relay)");
        }
    }
    if (page == "Shortcuts") {
        section("Media keys and global shortcuts");
        label("Keyboard media keys");
        if (ImGui::Checkbox("##mk", &g_set.mediaKeys)) { plat::setMediaKeys(g_set.mediaKeys); changed = true; }
#ifdef _WIN32
        {  // raccourcis globaux : marchent même quand Glass est derrière
            static int cap = -1;
            for (int i = 0; i < 5; i++) {
                label(kHkNames[i]);
                ImGui::PushID(800 + i);
                std::string txt = cap == i ? "Press the keys... (Esc: none)" : hkText(g_set.hk[i * 2], g_set.hk[i * 2 + 1]);
                if (ImGui::Button(txt.c_str(), {240 * S, 0})) cap = cap == i ? -1 : i;
                ImGui::PopID();
                if (i == 0) { hint("global shortcuts: work even when Glass is in the background"); }
                if (cap != i) continue;
                ImGuiIO& io = ImGui::GetIO();
                for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; k++) {
                    if ((k >= ImGuiKey_LeftCtrl && k <= ImGuiKey_RightSuper) || !ImGui::IsKeyPressed((ImGuiKey)k, false)) continue;
                    if (k == ImGuiKey_Escape) g_set.hk[i * 2] = g_set.hk[i * 2 + 1] = 0;
                    else { g_set.hk[i * 2] = (io.KeyCtrl ? 1 : 0) | (io.KeyShift ? 2 : 0) | (io.KeyAlt ? 4 : 0) | (io.KeySuper ? 8 : 0); g_set.hk[i * 2 + 1] = k; }
                    cap = -1; changed = true; applyHotkeys();
                    break;
                }
            }
        }
#endif
        section("In Glass");
        for (const char* s : {"Space: play / pause", "Ctrl + Left/Right arrows: previous / next", "Ctrl + Up/Down arrows: volume",
                              "Ctrl + K: quick search (songs, playlists, themes, settings)", "Ctrl + F: search", "Ctrl + Z: undo a removal (song, playlist, queue, theme)", "Ctrl + L: lyrics", "Ctrl + Q: queue", "Ctrl + M: mini player",
                              "Alt + Left/Right arrows, mouse side buttons: back / forward"})
            ImGui::TextDisabled("%s", s);
    }
    if (page == "System") {
        section("Window");
        label("Always on top");
        if (ImGui::Checkbox("##top", &g_set.topmost)) { setTopmost(); changed = true; }
#ifdef _WIN32
        label("Close = minimize to tray");
        changed |= ImGui::Checkbox("##tray", &g_set.tray);
        hint("music keeps playing");
        label("Launch at Windows startup");
#else
        label("Open at login");
#endif
        if (ImGui::Checkbox("##st", &g_set.startup)) { plat::setStartup(g_set.startup); changed = true; }
        section("Notifications");
        label("Notification on song change");
        changed |= ImGui::Checkbox("##ntf", &g_set.notify);
        hint("only when Glass isn't the window in front");
        label("Notification on new releases");
        changed |= ImGui::Checkbox("##ntr", &g_set.notifyRel);
        hint("when one of your artists releases something");
        section("Updates and backup");
        label("Version");
        if (GLASS_VERSION <= 0) ImGui::TextDisabled("built on this PC");
        else ImGui::Text("%d", GLASS_VERSION);
        ImGui::SameLine();
        if (g_update.version > GLASS_VERSION) {
            if (ImGui::Button(g_update.busy ? "Installing..." : "View and install update") && !g_update.busy) g_openUpdate = true;
        } else if (ImGui::Button("Check for updates")) { g_updT = now(); checkUpdate(true); }
        if (GLASS_VERSION > 0) { ImGui::SameLine(); if (ImGui::Button("Changelog")) showNews(GLASS_VERSION); }
        if (!g_updMsg.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", g_updMsg.c_str()); }
        label("Glass folder");
        if (ImGui::Button("Open")) plat::openUrl(ustr(g_dir));
        label("Full backup");
        if (ImGui::Button("Back up (choose a folder)...")) g_pick = 9;
        ImGui::SameLine();
        if (ImGui::Button("Restore a backup...")) g_pick = 10;
        ImGui::TextDisabled("One file with your settings, playlists, themes, lyrics and listening history. Your accounts and music files aren't in it.");
        label("Memory used");
        ImGui::Text("Glass %zu MB + engine %zu MB", plat::memMB(false), plat::memMB(true));
    }
    cardEnd();
    ImGui::Unindent(pad);
    ImGui::Dummy({0, 20 * S});
    ImGui::EndChild();
    ImGui::EndGroup();
    static bool dirty = false;  // curseur tiré : écrit une fois, quand on le lâche
    if (changed) { applyStyle(); dirty = true; }
    if (dirty && !ImGui::IsMouseDown(0)) { dirty = false; saveSettings(); }
}

// Carte à partager : couleurs du thème, police de Glass ; dessinée et copiée en arrière-plan (téléchargement de la pochette).
static plat::ShareCard makeCard(const std::string& kicker, const std::string& title, const std::string& sub, const std::string& image, bool round) {
    plat::ShareCard c;
    c.kicker = kicker; c.title = title; c.sub = sub; c.image = image; c.round = round;
    float h, sa, v;
    ImVec4 a = acc();
    ImGui::ColorConvertRGBtoHSV(a.x, a.y, a.z, h, sa, v);
    ImGui::ColorConvertHSVtoRGB(h, std::max(sa, 0.45f), 0.42f, c.c1[0], c.c1[1], c.c1[2]);
    ImGui::ColorConvertHSVtoRGB(fmodf(h + 0.3f, 1), std::max(sa, 0.45f) * 0.9f, 0.10f, c.c2[0], c.c2[1], c.c2[2]);
    for (auto& f : kUIFonts)
        if (g_set.font == f.id && *f.reg) {
            std::error_code ec;
            if (fs::exists(fontPath(f.reg), ec)) c.fontReg = fontPath(f.reg).u8string();
            if (fs::exists(fontPath(f.bold), ec)) c.fontBold = fontPath(f.bold).u8string();
        }
    return c;
}
static void shareCard(const plat::ShareCard& c) {  // g_mx tenu
    g_status = "Making your card...";
    std::thread([c] {
        std::string file;
        bool ok = plat::shareCard(c, file);
        std::lock_guard lk(g_mx);
        g_status = ok ? "Card copied: paste it anywhere (Ctrl+V)" + (file.empty() ? std::string() : " - also saved in " + fs::path(file).parent_path().string()) : "Couldn't make the card";
        wake();
    }).detach();
}

// Menu clic droit d'un titre, où qu'il soit : listes, file d'attente, titre en cours.
static void copyItems(const Track& t);
static void songItems(Track t) {  // copie : ajouter à une playlist peut déplacer l'original
    if (ImGui::MenuItem("Play next")) g_queue.push_front(t);
    if (ImGui::MenuItem("Add to queue")) g_queue.push_back(t);
    if (!t.title.empty() && ImGui::MenuItem("Start radio")) g_radioFrom = t;
    if (!t.title.empty() && ImGui::MenuItem("Share card")) shareCard(makeCard(g_has && g_cur.uri == t.uri ? "NOW PLAYING" : "LISTEN TO THIS", t.title, t.artist, t.image, false));  // créée plus tard : g_lists ne doit pas bouger pendant qu'on parcourt une liste
    if (ImGui::MenuItem(isFav(t.uri) ? "Remove from favorites" : "Add to favorites")) toggleFav(t);
    if (ImGui::BeginMenu("Add to playlist")) {
        for (auto& p : g_lists) if (p.own && canAdd(p, t) && ImGui::MenuItem(p.name.c_str())) addToList(p, t);
        bool sp = false;
        for (auto& p : g_lists) if (!p.own && !p.hidden && canAdd(p, t)) {
            if (!sp) { sp = true; ImGui::SeparatorText("Spotify"); }
            if (ImGui::MenuItem(onSpotify(p, t) ? p.name.c_str() : (p.name + "  (in Glass only)").c_str())) addToList(p, t);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New playlist...")) { g_pendingAdd = {t}; g_openNew = true; }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Copy")) { copyItems(t); ImGui::EndMenu(); }
    if (ImGui::MenuItem("Change cover (COV)...")) { g_coverTrack = t; g_openCover = true; }
}
static bool g_wasExtra = false;  // le titre retiré n'était que dans Glass (extras.json), pas sur Spotify
static void trackMenu(List& l, int i, int& removeAt) {  // dans une liste : on peut aussi le retirer
    Track t = l.tracks[i];
    songItems(t);
    if (l.own && ImGui::MenuItem("Remove from this playlist")) removeAt = i;
    if (isExtra(l.uri, t.uri) && ImGui::MenuItem("Remove from this playlist (in Glass only)")) {
        auto& ex = g_extras[l.uri];
        ex.erase(std::remove_if(ex.begin(), ex.end(), [&](const Track& x) { return x.uri == t.uri; }), ex.end());
        saveExtras();
        g_wasExtra = true;
        removeAt = i;
    } else if (l.editable && g_webOk && isSpotifyTrack(t) && ImGui::MenuItem("Remove from this playlist")) {  // aussi sur ton compte Spotify
        json item = {{"uri", t.uri}};
        spWrite("DELETE", "/v1/playlists/" + l.uri.substr(17) + "/items", {{"items", json::array({item})}}, "Removed from \"" + l.name + "\" (Spotify)", l.uri);
        removeAt = i;
    }
    if (l.uri == "local" && ImGui::MenuItem("Remove from My Music")) removeAt = i;
}

// Historique des pages (g_view) pour les flèches retour / avant, avec le défilement de chaque page.
static std::vector<std::string> g_hist;
static std::vector<float> g_histScroll;
static int g_histPos = -1;
static float g_scrollTo = 0;
static int g_scrollFrames = 0;  // 2 images : la 1re, la fenêtre a encore la taille de la page précédente
static bool g_scrollUsed = false;
static void histGo(int d) {
    int p = g_histPos + d;
    if (p < 0 || p >= (int)g_hist.size()) return;
    g_histPos = p; g_view = g_hist[p]; g_lyricsOpen = false;
    g_scrollTo = g_histScroll[p]; g_scrollFrames = 2;
}
// À appeler dans la fenêtre qui défile pour la page affichée : retient sa position, la remet au retour.
static void pageScroll() {
    g_scrollUsed = true;
    if (g_histPos < 0) return;
    if (g_scrollFrames > 0) { ImGui::SetScrollY(g_scrollTo); g_scrollFrames--; }
    else if (!g_lyricsOpen) g_histScroll[g_histPos] = ImGui::GetScrollY();
}

// Tableau des titres d'une liste : tri par colonne, filtre, glisser-déposer, menu clic droit.
static void trackTable(List& l, const char* filter) {
    std::vector<int> idx;
    for (int i = 0; i < (int)l.tracks.size(); i++) {
        auto& t = l.tracks[i];
        if (!filter || !filter[0] || hasI(t.title, filter) || hasI(t.artist, filter) || hasI(t.album, filter)) idx.push_back(i);
    }
    bool dupFix = false;
    if (g_dupList == l.uri) {  // doublons seulement, rangés ensemble
        std::map<std::string, int> n;
        for (auto& t : l.tracks) n[dupKey(t)]++;
        idx.erase(std::remove_if(idx.begin(), idx.end(), [&](int i) { return n[dupKey(l.tracks[i])] < 2; }), idx.end());
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return dupKey(l.tracks[a]) < dupKey(l.tracks[b]); });
        int extra = 0;
        for (auto& [k, c] : n) extra += std::max(0, c - 1);
        if (!extra) ImGui::TextDisabled("No duplicates in this list.");
        else {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%d extra cop%s", extra, extra > 1 ? "ies" : "y");
            if (l.own || l.uri == "local") { ImGui::SameLine(); dupFix = ImGui::SmallButton("Keep one of each"); }
            else { ImGui::SameLine(); ImGui::TextDisabled("(right-click a song to remove it)"); }
        }
    }
    float rowH = (g_set.density == 0 ? 44 : g_set.density == 1 ? 56 : 68) * S, cov = rowH - 16 * S;
    bool canReorder = l.own && l.uri != "glass:recent" && (!filter || !filter[0]);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{10 * S, 0});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0, 0, 0, 0});
    int cols = g_set.showAlbum ? 4 : 3;
    if (ImGui::BeginTable("tracks", cols, ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate)) {
        pageScroll();
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, 34 * S);
        ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 2);
        if (g_set.showAlbum) ImGui::TableSetupColumn("Album", ImGuiTableColumnFlags_WidthStretch, 1);
        ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 56 * S);
        ImGui::TableHeadersRow();
        bool sorted = false;
        if (ImGuiTableSortSpecs* sp = ImGui::TableGetSortSpecs(); sp && sp->SpecsCount) {
            sorted = true; canReorder = false;
            auto s = sp->Specs[0];
            int c = s.ColumnIndex - (!g_set.showAlbum && s.ColumnIndex >= 2 ? -1 : 0);  // sans colonne Album, la 2 est Durée
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
                const Track &x = l.tracks[a], &y = l.tracks[b];
                int r = c == 1 ? _stricmp(x.title.c_str(), y.title.c_str()) : c == 2 ? _stricmp(x.album.c_str(), y.album.c_str()) : (x.ms > y.ms) - (x.ms < y.ms);
                return s.SortDirection == ImGuiSortDirection_Ascending ? r < 0 : r > 0;
            });
        }
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImGuiListClipper clip;
        clip.Begin((int)idx.size(), rowH);
        int removeAt = -1, moveFrom = -1, moveTo = -1;
        while (clip.Step()) for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            int i = idx[r];
            Track& t = l.tracks[i];
            bool cur = isCurrent(l, i);
            ImGui::TableNextRow(0, rowH);
            ImGui::TableNextColumn();
            ImGui::PushID(i);
            ImVec2 c0 = ImGui::GetCursorScreenPos();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ImGui::GetStyle().ItemSpacing.x, 0});  // sinon les surlignages des lignes se chevauchent
            bool clicked = ImGui::Selectable("##r", cur, ImGuiSelectableFlags_SpanAllColumns, {0, rowH});
            ImGui::PopStyleVar();
            if (clicked)  // un clic suffit
                play(l.uri, i, (sorted || (filter && filter[0])) ? &idx : nullptr);
            bool hov = ImGui::IsItemHovered();
            if (ImGui::BeginDragDropSource()) {  // vers une playlist à gauche, ou pour réordonner
                g_dragTrack = t; g_dragFrom = l.uri; g_dragIdx = i;
                ImGui::SetDragDropPayload("TRACK", &i, sizeof i);
                ImGui::TextUnformatted(t.title.c_str());
                ImGui::EndDragDropSource();
            }
            if (canReorder && ImGui::BeginDragDropTarget()) {
                if (ImGui::AcceptDragDropPayload("TRACK")) {
                    if (g_dragFrom == l.uri) { moveFrom = g_dragIdx; moveTo = i; }
                    else { moveFrom = -2; moveTo = i; }  // titre venu d'une autre liste : inséré ici
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::BeginPopupContextItem()) { trackMenu(l, i, removeAt); ImGui::EndPopup(); }
            ImGui::PopID();
            float cy = c0.y + rowH * 0.5f;
            ImU32 dim = col(1, 1, 1, 0.55f), green = accU();
            if (cur) {
                if (g_set.neon > 0) {  // barre néon sur le titre en cours
                    ImVec4 a4 = acc();
                    for (int g = 3; g >= 1; g--) tdl->AddRectFilled({c0.x - 10 * S - g * 2 * S, c0.y + 8 * S}, {c0.x - 7 * S + g * 2 * S, c0.y + rowH - 8 * S}, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.12f * g_set.neon}), 4 * S);
                    tdl->AddRectFilled({c0.x - 10 * S, c0.y + 8 * S}, {c0.x - 7 * S, c0.y + rowH - 8 * S}, green, 2 * S);
                }
                iconAt(tdl, {c0.x + 12 * S, cy}, isPlaying() ? I_VOL : I_PAUSE, 14 * S, green);
            }
            else if (hov) iconAt(tdl, {c0.x + 12 * S, cy}, I_PLAY, 14 * S, col(1, 1, 1));
            else { std::string n = std::to_string(r + 1); tdl->AddText({c0.x + 12 * S - ImGui::CalcTextSize(n.c_str()).x * 0.5f, cy - 9 * S}, dim, n.c_str()); }

            ImGui::TableNextColumn();
            ImVec2 c1 = ImGui::GetCursorScreenPos();
            float cw = ImGui::GetContentRegionAvail().x;
            coverAt(tdl, t.image, "", {c1.x, cy - cov / 2}, cov, 6 * S);
            bool fav = isFav(t.uri);
            float tx = c1.x + cov + 12 * S;
            textAt(tdl, {tx, cy - 19 * S}, cw - cov - 16 * S - (fav ? 18 * S : 0), cur ? green : col(1, 1, 1, 0.95f), t.title);
            if (fav) iconAt(tdl, {c1.x + cw - 8 * S, cy - 10 * S}, I_HEART, 11 * S, green);
            if (!t.local && isCached(t)) iconAt(tdl, {c1.x + cw - 8 * S, cy + 10 * S}, I_DOWNLOAD, 11 * S, col(1, 1, 1, 0.45f));  // dispo hors ligne
            textAt(tdl, {tx, cy + 1 * S}, cw - cov - 16 * S, dim, t.artist.empty() ? "Unknown artist" : t.artist);

            if (g_set.showAlbum) { ImGui::TableNextColumn(); textAt(tdl, {ImGui::GetCursorScreenPos().x, cy - 9 * S}, ImGui::GetContentRegionAvail().x, dim, t.album); }
            ImGui::TableNextColumn();
            tdl->AddText({ImGui::GetCursorScreenPos().x, cy - 9 * S}, dim, fmtTime(t.ms).c_str());
        }
        ImGui::EndTable();
        bool changedList = false;
        if (moveTo >= 0 && moveFrom != moveTo) {
            if (moveFrom == -2) {
                if (std::none_of(l.tracks.begin(), l.tracks.end(), [](const Track& x) { return x.uri == g_dragTrack.uri; })) l.tracks.insert(l.tracks.begin() + moveTo, g_dragTrack);
            } else if (moveFrom >= 0) {
                Track tmp = l.tracks[moveFrom];
                l.tracks.erase(l.tracks.begin() + moveFrom);
                l.tracks.insert(l.tracks.begin() + moveTo, tmp);
            }
            changedList = true;
        }
        if (removeAt >= 0) {
            Track gone = l.tracks[removeAt];
            pushUndo("Removed \"" + gone.title + "\"", [uri = l.uri, gone, at = removeAt, extra = g_wasExtra] {
                List* x = findList(uri);
                if (!x) return;
                if (extra) { if (!isExtra(uri, gone.uri)) { g_extras[uri].push_back(gone); saveExtras(); } }
                else if (x->editable) spWrite("POST", "/v1/playlists/" + uri.substr(17) + "/items", {{"uris", {gone.uri}}, {"position", at}}, "Back in \"" + x->name + "\" (Spotify)", uri);
                x->tracks.insert(x->tracks.begin() + std::min(at, (int)x->tracks.size()), gone);
                listChanged(*x);
            });
            g_wasExtra = false;
            l.tracks.erase(l.tracks.begin() + removeAt); changedList = true;
        }
        if (dupFix) {  // « Keep one of each » : on garde la 1re copie
            pushUndo("Removed the duplicates", [uri = l.uri, all = l.tracks] { if (List* x = findList(uri)) {
                std::vector<Track> back = all;  // plus les titres ajoutés depuis
                for (auto& t : x->tracks) if (std::none_of(all.begin(), all.end(), [&](const Track& y) { return y.uri == t.uri; })) back.push_back(t);
                x->tracks = std::move(back); listChanged(*x);
            } });
            std::map<std::string, int> seen;
            l.tracks.erase(std::remove_if(l.tracks.begin(), l.tracks.end(), [&](const Track& x) { return seen[dupKey(x)]++ > 0; }), l.tracks.end());
            changedList = true;
        }
        if (changedList) listChanged(l);
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

static void copyItems(const Track& t) {  // entrées « copier » d'un clic droit sur un titre
    auto item = [](const char* name, const std::string& text) { if (!text.empty() && ImGui::MenuItem(name)) { ImGui::SetClipboardText(text.c_str()); g_status = "Copied: " + text; } };
    item("Song and artist", t.artist.empty() ? t.title : t.title + " - " + t.artist);
    item("Song", t.title);
    item("Artist", t.artist);
    if (!t.local && t.uri.rfind("spotify:track:", 0) == 0) item("Spotify link", "https://open.spotify.com/track/" + t.uri.substr(14));
}

static void queueView() {
    ImGui::PushFont(g_bold, 34); ImGui::TextUnformatted("Queue"); ImGui::PopFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto row = [&](const Track& t, const char* id, bool playing, bool smart = false) {
        ImGui::PushID(id);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = 52 * S;
        bool dbl = ImGui::Selectable("##q", playing, ImGuiSelectableFlags_AllowDoubleClick, {w - 40 * S, h}) && ImGui::IsMouseDoubleClicked(0);
        if (ImGui::BeginPopupContextItem("song")) { songItems(t); ImGui::EndPopup(); }
        coverAt(dl, t.image, "", p + ImVec2{4 * S, 6 * S}, 40 * S, 6 * S);
        textAt(dl, p + ImVec2{56 * S, 7 * S}, w - 110 * S, playing ? accU() : col(1, 1, 1, 0.95f), t.title);
        textAt(dl, p + ImVec2{56 * S, 27 * S}, w - 110 * S, smart ? accU() : col(1, 1, 1, 0.55f), smart ? u8"Suggested · " + t.artist : t.artist);
        ImGui::PopID();
        return dbl;
    };
    ImGui::Spacing(); ImGui::TextDisabled("NOW PLAYING");
    if (Track* t = current()) row(*t, "cur", true); else ImGui::TextDisabled("Nothing yet");
    ImGui::Spacing(); ImGui::TextDisabled("IN QUEUE (%d)", (int)g_queue.size());
    if (!g_queue.empty()) { ImGui::SameLine(); if (ImGui::SmallButton("Clear")) { pushUndo("Cleared the queue", [q = g_queue] { g_queue.insert(g_queue.begin(), q.begin(), q.end()); }); g_queue.clear(); } }
    for (int i = 0; i < (int)g_queue.size(); i++) {
        std::string id = "q" + std::to_string(i);
        if (row(g_queue[i], id.c_str(), false)) { Track t = g_queue[i]; g_queue.erase(g_queue.begin() + i); g_tr = -1; startTrack(t); break; }
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10 * S);
        if (iconBtn(id.c_str(), I_CLOSE, 30 * S)) { pushUndo("Removed \"" + g_queue[i].title + "\" from the queue", [t = g_queue[i], i] { g_queue.insert(g_queue.begin() + std::min(i, (int)g_queue.size()), t); }); g_queue.erase(g_queue.begin() + i); break; }
    }
    List* l = findList(g_plUri);
    if (l && !g_order.empty()) {
        ImGui::Spacing(); ImGui::TextDisabled("NEXT IN \"%s\"", l->name.c_str());
        int k = 0;
        for (auto& x : nextUp(30)) {
            std::string id = "n" + std::to_string(++k);
            if (row(x.t, id.c_str(), false, x.pos < 0)) { if (x.pos < 0) playSmart(-1 - x.pos); else { smartReset(); playPos(x.pos); smartFill(); } break; }
        }
    }
}

// Rangée de cartes (artistes ronds ou albums carrés) ; un clic ouvre la page.
static void cardRow(const std::vector<Card>& cards, bool round) {
    float cs = 112 * S, cw = cs + 16 * S, avail = ImGui::GetContentRegionAvail().x;
    int n = std::min((int)cards.size(), std::max(1, (int)(avail / cw)));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Card open;
    for (int i = 0; i < n; i++) {
        const Card& c = cards[i];
        if (i) ImGui::SameLine(0, 0);
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##c", {cw, cs + 42 * S})) open = c;
        bool hov = ImGui::IsItemHovered();
        ImVec2 a = p + ImVec2{8 * S, 4 * S};
        float k = animTo(ImGui::GetID("##k"), hov ? 1.04f : 1.f, 16), d = cs * (k - 1) * 0.5f;
        if (ImTextureID t = tex(c.image, 300)) dl->AddImageRounded(t, a - ImVec2{d, d}, a + ImVec2{cs + d, cs + d}, {0, 0}, {1, 1}, IM_COL32_WHITE, round ? cs : 10 * S);
        else dl->AddRectFilled(a, a + ImVec2{cs, cs}, col(1, 1, 1, 0.08f), round ? cs : 10 * S);
        if (hov && g_set.neon > 0) neonRect(dl, a - ImVec2{d, d}, a + ImVec2{cs + d, cs + d}, round ? cs : 10 * S, g_set.neon * 0.6f);
        float tw = ImGui::CalcTextSize(c.name.c_str()).x;
        textAt(dl, {a.x + std::max(0.f, (cs - tw) * 0.5f), a.y + cs + 8 * S}, cs, hov ? accU() : col(1, 1, 1, 0.9f), c.name);
        ImGui::PopID();
    }
    if (!open.uri.empty()) openCard(open);
}

// ---------- accueil : tous les artistes de ta bibliothèque (photos de Deezer : publiques, sans compte) ----------
static std::map<std::string, std::string> g_artistPic;  // nom -> photo ; "" = demandée, "-" = aucune
static std::deque<std::string> g_picQueue;
static bool g_picBusy = false;

static std::string artistPic(const std::string& name) {  // g_mx tenu ; "" tant que pas connue
    auto it = g_artistPic.find(name);
    if (it != g_artistPic.end()) return it->second == "-" ? "" : it->second;
    g_artistPic[name] = "";
    g_picQueue.push_back(name);
    if (!g_picBusy) {
        g_picBusy = true;
        std::thread([] {  // une à la fois : seules les cartes visibles en demandent
            for (;;) {
                std::string n;
                { std::lock_guard lk(g_mx); if (g_picQueue.empty()) { g_picBusy = false; return; } n = g_picQueue.front(); g_picQueue.pop_front(); }
                json r = json::parse(plat::httpGet("https://api.deezer.com/search/artist?limit=10&q=" + urlEnc(n)), nullptr, false);
                std::string pic, low = n;
                low = lower(low);
                double best = -1;
                for (auto& a : jget(r, "data")) {  // même nom exactement, le plus suivi (« Jul » ne doit pas donner un homonyme)
                    if (!a.is_object()) continue;
                    std::string an = jstr(a, "name");
                    an = lower(an);
                    double fans = jnum(a, "nb_fan") + (an == low ? 1e12 : 0);
                    if (fans > best) { best = fans; pic = jstr(a, "picture_medium"); }
                }
                if (pic.find("/artist//") != std::string::npos) pic.clear();  // image vide de Deezer
                std::lock_guard lk(g_mx);
                g_artistPic[n] = pic.empty() ? "-" : pic;
                wake();
            }
        }).detach();
    }
    return "";
}

struct LibArtist { std::string name; int n; };
static const std::vector<LibArtist>& libraryArtists() {  // g_mx tenu ; recalculé seulement quand la bibliothèque change
    static std::vector<LibArtist> out;
    static size_t sig = SIZE_MAX;
    size_t s = g_lists.size();
    for (auto& l : g_lists) s = s * 31 + l.tracks.size() + l.hidden;
    if (s == sig) return out;
    sig = s;
    std::map<std::string, std::set<std::string>> m;  // artiste principal -> ses titres
    for (auto& l : g_lists) if (!l.hidden) for (auto& t : l.tracks) if (std::string a = firstArtist(t.artist); !a.empty()) m[a].insert(t.uri);
    out.clear();
    for (auto& [a, u] : m) out.push_back({a, (int)u.size()});
    std::stable_sort(out.begin(), out.end(), [](const LibArtist& x, const LibArtist& y) { return x.n > y.n; });
    return out;
}

static void openLibArtist(const std::string& name) {  // g_mx tenu : ses titres de ta bibliothèque
    List l{"artist:lib:" + name, name, artistPic(name)};
    std::set<std::string> seen;
    for (auto& x : g_lists) if (!x.hidden) for (auto& t : x.tracks) if (firstArtist(t.artist) == name && seen.insert(t.uri).second) l.tracks.push_back(t);
    l.hidden = l.loaded = l.requested = true;
    std::string uri = l.uri;
    if (List* old = findList(uri)) *old = std::move(l); else g_lists.push_back(std::move(l));
    g_view = uri; g_lyricsOpen = false;
}

// Accueil façon Apple Music / Spotify : raccourcis vers tes listes, puis des étagères (récents, artistes, playlists).
static bool g_homeAllArtists = false;  // « Tout afficher » : la grille de tous les artistes
static float dist2(ImVec2 a, ImVec2 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

static void shelfTitle(const char* title, const char* more = nullptr, bool* clicked = nullptr) {
    ImGui::Dummy({0, 14 * S});
    ImGui::PushFont(g_bold, 22); ImGui::TextUnformatted(title); ImGui::PopFont();
    if (more) {
        float tw = ImGui::CalcTextSize(more).x;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - tw - 4 * S);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5 * S);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushID(title); // several shelves share "Show all"
        if (ImGui::InvisibleButton(more, {tw, ImGui::GetFontSize()}) && clicked) *clicked = true;
        ImGui::PopID();
        ImGui::GetWindowDrawList()->AddText(p, ImGui::IsItemHovered() ? accU() : col(1, 1, 1, 0.55f), more);
    }
    ImGui::Dummy({0, 4 * S});
}

// Carte d'étagère : image (ronde pour un artiste), ombre, se soulève au survol, bouton lecture qui apparaît.
// Renvoie 1 = ouvrir, 2 = lire.
static int shelfCard(const char* id, const std::string& img, const std::string& uri, const std::string& title, const std::string& sub, float cs, bool round) {
    ImGui::PushID(id);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool click = ImGui::InvisibleButton("##c", {cs, cs + 50 * S});
    bool hov = ImGui::IsItemHovered();
    float lift = animTo(ImGui::GetID("##l"), hov && !ImGui::IsItemActive() ? 4 * S : 0.f, 16), r = round ? cs * 0.5f : 10 * S;
    ImVec2 a = p - ImVec2{0, lift};
    for (int i = 1; i <= 4; i++) dl->AddRectFilled(a + ImVec2{0, i * 2.f * S + lift * 0.5f}, a + ImVec2{cs, cs + i * 2.f * S + lift * 0.5f}, col(0, 0, 0, 0.06f), r + i * 2 * S);
    if (round) {
        if (ImTextureID t = tex(img, 300)) dl->AddImageRounded(t, a, a + ImVec2{cs, cs}, {0, 0}, {1, 1}, IM_COL32_WHITE, r);
        else dl->AddCircleFilled(a + ImVec2{cs, cs} * 0.5f, r, col(1, 1, 1, 0.08f), 48);
    } else coverAt(dl, img, uri, a, cs, r);
    ImVec2 pc = a + ImVec2{cs - 26 * S, cs - 26 * S};
    float pv = animTo(ImGui::GetID("##pv"), hov ? 1.f : 0.f, 18);
    bool onPlay = hov && dist2(ImGui::GetIO().MousePos, pc) < 22 * 22 * S * S;
    if (pv > 0.01f) {  // bouton lecture : monte et apparaît au survol
        ImVec2 c = pc + ImVec2{0, (1 - pv) * 8 * S};
        dl->AddCircleFilled(c + ImVec2{0, 3 * S}, 20 * S, col(0, 0, 0, 0.35f * pv), 32);
        dl->AddCircleFilled(c, 20 * S * (onPlay ? 1.08f : 1.f), ImGui::GetColorU32(ImVec4{acc().x, acc().y, acc().z, pv}), 32);
        iconAt(dl, c + ImVec2{1.5f * S, 0}, I_PLAY, 15 * S, col(0, 0, 0, 0.9f * pv));
    }
    float tw = round ? g_bold->CalcTextSizeA(14 * S * g_set.textScale, FLT_MAX, 0, title.c_str()).x : 0;
    textAt(dl, {a.x + (round ? std::max(0.f, (cs - tw) * 0.5f) : 2 * S), p.y + cs + 10 * S}, cs, hov ? col(1, 1, 1) : col(1, 1, 1, 0.92f), title, g_bold, 14);
    if (!sub.empty()) {
        float sw = round ? ImGui::CalcTextSize(sub.c_str()).x : 0;
        textAt(dl, {a.x + (round ? std::max(0.f, (cs - sw) * 0.5f) : 2 * S), p.y + cs + 30 * S}, cs, col(1, 1, 1, 0.5f), sub);
    }
    ImGui::PopID();
    return click ? (onPlay ? 2 : 1) : 0;
}

// Boutons en pastille (onglets) : true quand on change ; sel = index choisi.
static bool pills(const char* id, std::initializer_list<const char*> names, int& sel) {
    ImGui::PushID(id);
    bool changed = false;
    int i = 0;
    for (const char* n : names) {
        if (i) ImGui::SameLine(0, 8 * S);
        bool on = sel == i;
        ImVec4 a = acc();
        ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4{a.x, a.y, a.z, 0.9f} : ImVec4{1, 1, 1, 0.08f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? ImVec4{a.x, a.y, a.z, 1} : ImVec4{1, 1, 1, 0.14f});
        ImGui::PushStyleColor(ImGuiCol_Text, on ? ImVec4{0, 0, 0, 0.9f} : ImVec4{1, 1, 1, 0.9f});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 999);
        if (ImGui::Button(n) && !on) { sel = i; changed = true; }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        i++;
    }
    ImGui::PopID();
    return changed;
}

// Mix d'un artiste (sa radio Deezer) : ouvrir la liste, ou la lancer dès qu'elle est chargée.
static void openMix(const std::string& artist, bool playNow) {  // g_mx tenu
    std::string uri = "mix:" + artist;
    if (!findList(uri)) { List l{uri, artist + " Mix", artistPic(artist)}; l.hidden = true; g_lists.push_back(l); }
    List* l = findList(uri);
    requestTracks(*l);
    if (!playNow) { g_view = uri; g_lyricsOpen = false; return; }
    if (l->loaded && !l->tracks.empty()) play(uri, 0); else g_pendingPlay = uri;
}

static std::string forYouUri() {  // une nouvelle sélection chaque jour
    char b[16] = "";
    std::time_t tt = (std::time_t)(nowId() / 1000);
    std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&tt));
    return std::string("foryou:") + b;
}
static void openForYou(bool playNow) {  // g_mx tenu
    std::string uri = forYouUri();
    if (!findList(uri)) { List l{uri, "For you", ""}; l.hidden = true; g_lists.push_back(l); }
    List* l = findList(uri);
    requestTracks(*l);
    if (!playNow) { g_view = uri; g_lyricsOpen = false; return; }
    if (l->loaded && !l->tracks.empty()) play(uri, 0); else g_pendingPlay = uri;
}

// Découvrir : des artistes proches de tes 3 préférés (Deezer), que tu n'as pas encore dans ta bibliothèque.
struct Disc { std::string name, image; };
static std::vector<Disc> g_discover;
static void discoverArtists(const std::vector<LibArtist>& as) {  // g_mx tenu : une fois par lancement
    static bool started = false;
    if (started || as.empty()) return;
    started = true;
    std::set<std::string> mine;
    std::vector<std::string> top;
    for (auto& a : as) mine.insert(lower(a.name));
    for (int i = 0; i < std::min(3, (int)as.size()); i++) top.push_back(as[i].name);
    std::thread([top, mine] {
        std::vector<Disc> out;
        std::set<std::string> seen = mine;
        for (auto& n : top) {
            json a = json::parse(plat::httpGet("https://api.deezer.com/search/artist?limit=1&q=" + urlEnc(n)), nullptr, false);
            const json& f = jget(a, "data");
            if (!f.is_array() || f.empty() || !f[0].is_object()) continue;
            json r = json::parse(plat::httpGet("https://api.deezer.com/artist/" + std::to_string((long long)jnum(f[0], "id")) + "/related?limit=12"), nullptr, false);
            for (auto& x : jget(r, "data"))
                if (std::string nm = jstr(x, "name"); !nm.empty() && seen.insert(lower(nm)).second) out.push_back({nm, jstr(x, "picture_medium")});
        }
        std::lock_guard lk(g_mx);
        g_discover = std::move(out);
        wake();
    }).detach();
}

// Nouvelles sorties (Deezer) : albums et singles des 90 derniers jours de tes artistes. releases.json garde ce qui a déjà été vu.
struct Release { std::string uri, title, artist, image, date, type; };
static std::vector<Release> g_releases;
static void checkReleases() {  // g_mx tenu : au lancement puis toutes les 6 h
    static double last = -1e9;
    if (now() - last < 6 * 3600) return;
    const auto& as = libraryArtists();
    if (as.empty()) return;
    last = now();
    std::vector<std::string> who;
    auto want = [&](const std::string& a) { if (!a.empty() && std::find(who.begin(), who.end(), a) == who.end()) who.push_back(a); };
    std::map<std::string, double> ms;  // les plus écoutés depuis 90 jours, puis les plus présents dans la bibliothèque
    for (auto& p : g_history) if (p.t > nowId() / 1000 - 90 * 86400) ms[firstArtist(p.artist)] += p.ms;
    std::vector<std::pair<double, std::string>> top;
    for (auto& [a, v] : ms) top.push_back({v, a});
    std::sort(top.rbegin(), top.rend());
    for (int i = 0; i < std::min(20, (int)top.size()); i++) want(top[i].second);
    for (int i = 0; i < std::min(20, (int)as.size()); i++) want(as[i].name);
    std::thread([who] {
        fs::path file = g_dir / "releases.json";
        json st = json::parse(readFile(file), nullptr, false);
        if (!st.is_object()) st = json::object();
        for (const char* k : {"artists", "seen"}) if (!st.contains(k) || !st[k].is_object()) st[k] = json::object();
        auto day = [](int back) { std::time_t t = std::time(nullptr) - back * 86400LL; char b[16]; std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t)); return std::string(b); };
        std::string today = day(0), from = day(90), recent = day(14);
        std::vector<Release> all, fresh;
        for (auto& a : who) {
            std::string key = lower(a);
            bool known = st["artists"].contains(key);  // déjà suivi : sinon ses sorties ne sont pas « nouvelles », on commence juste
            long long id = (long long)jnum(st["artists"], key.c_str());
            if (!id) {
                json f = json::parse(plat::httpGet("https://api.deezer.com/search/artist?limit=5&q=" + urlEnc(a)), nullptr, false);
                for (auto& x : jget(f, "data")) if (!id && x.is_object() && lower(jstr(x, "name")) == key) id = (long long)jnum(x, "id");
                std::this_thread::sleep_for(std::chrono::milliseconds(150));  // Deezer : 50 demandes par 5 s au plus
            }
            if (!id) continue;
            json r = json::parse(plat::httpGet("https://api.deezer.com/artist/" + std::to_string(id) + "/albums?limit=500"), nullptr, false);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            if (!jget(r, "data").is_array()) continue;  // hors ligne ou refusé : on réessaiera
            st["artists"][key] = id;
            std::vector<Release> mine;
            for (auto& x : r["data"]) {
                if (!x.is_object()) continue;
                Release e{"deezer:album:" + std::to_string((long long)jnum(x, "id")), jstr(x, "title"), a, jstr(x, "cover_medium"), jstr(x, "release_date"), jstr(x, "record_type")};
                if (e.date < from || e.date > today || e.type == "compile") continue;
                if (std::any_of(mine.begin(), mine.end(), [&](const Release& m) { return lower(m.title) == lower(e.title); })) continue;  // versions explicite et censurée
                mine.push_back(e);
            }
            std::sort(mine.begin(), mine.end(), [](const Release& x, const Release& y) { return x.date > y.date; });
            for (auto& e : mine) {
                std::string sk = key + "|" + lower(e.title);
                if (known && e.date >= recent && !st["seen"].contains(sk)) fresh.push_back(e);
                st["seen"][sk] = e.date;
            }
            if (mine.size() > 2) mine.resize(2);  // un artiste très productif ne remplit pas toute l'étagère
            all.insert(all.end(), mine.begin(), mine.end());
        }
        for (auto it = st["seen"].begin(); it != st["seen"].end();) if (!it->is_string() || it->get<std::string>() < from) it = st["seen"].erase(it); else ++it;
        std::ofstream(file, std::ios::binary) << st.dump();
        std::stable_sort(all.begin(), all.end(), [](const Release& x, const Release& y) { return x.date > y.date; });
        std::lock_guard lk(g_mx);
        if (!all.empty()) g_releases = std::move(all);  // hors ligne : on garde l'étagère d'avant
        if (!fresh.empty() && g_set.notifyRel) {
            std::string names;
            for (auto& e : fresh) if (names.find(e.artist) == std::string::npos) names += (names.empty() ? "" : ", ") + e.artist;
            if (fresh.size() == 1) plat::notify(fresh[0].title, fresh[0].artist, fresh[0].type == "album" ? "New album" : fresh[0].type == "ep" ? "New EP" : "New single", fresh[0].image, true);
            else plat::notify(std::to_string(fresh.size()) + " new releases", names, "New releases", fresh[0].image, true);
        }
        wake();
    }).detach();
}

static void homeView() {
    std::time_t tt = std::time(nullptr);
    std::tm d = *std::localtime(&tt);
    static const char* days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char* months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    ImGui::TextDisabled("%s, %s %d", days[d.tm_wday], months[d.tm_mon], d.tm_mday);
    ImGui::PushFont(g_bold, 36); ImGui::TextUnformatted(d.tm_hour < 5 || d.tm_hour >= 18 ? "Good evening" : d.tm_hour < 12 ? "Good morning" : "Good afternoon"); ImGui::PopFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float avail = ImGui::GetContentRegionAvail().x;
    const auto& as = libraryArtists();

    if (g_homeAllArtists) {  // tous les artistes, en grille
        bool back = false;
        shelfTitle(("Your artists · " + std::to_string(as.size())).c_str(), "Back", &back);
        if (back) g_homeAllArtists = false;
        float cs = 148 * S;
        int per = std::max(1, (int)((avail + 20 * S) / (cs + 20 * S)));
        float gap = per > 1 ? (avail - per * cs) / (per - 1) : 0;
        std::string open;
        for (int i = 0; i < (int)as.size(); i++) {
            if (i % per) ImGui::SameLine(0, gap);
            ImGui::PushID(i);
            if (ImVec2 cell{cs, cs + 50 * S}; !ImGui::IsRectVisible(cell)) ImGui::Dummy(cell);  // hors de l'écran : ni photo à télécharger, ni dessin
            else if (shelfCard("a", artistPic(as[i].name), "", as[i].name, std::to_string(as[i].n) + (as[i].n > 1 ? " songs" : " song"), cs, true)) open = as[i].name;
            ImGui::PopID();
            if (i % per == per - 1) ImGui::Dummy({0, 8 * S});
        }
        if (!open.empty()) openLibArtist(open);
        return;
    }

    // raccourcis : tes listes en tuiles (pochette + nom), comme l'accueil de Spotify
    std::vector<int> quick;
    for (auto& u : g_set.pinned) for (int i = 0; i < (int)g_lists.size(); i++) if (g_lists[i].uri == u && !g_lists[i].hidden) quick.push_back(i);
    for (int i = 0; i < (int)g_lists.size() && quick.size() < 8; i++)
        if (!g_lists[i].hidden && g_lists[i].uri != "local" && std::find(quick.begin(), quick.end(), i) == quick.end()) quick.push_back(i);
    if (quick.size() > 8) quick.resize(8);
    ImGui::Dummy({0, 10 * S});
    {
        int per = avail > 900 * S ? 4 : 2;
        float gap = 12 * S, tw = (avail - gap * (per - 1)) / per, th = 64 * S;
        std::string open, playUri;
        for (int k = 0; k < (int)quick.size(); k++) {
            List& l = g_lists[quick[k]];
            if (k % per) ImGui::SameLine(0, gap);
            ImGui::PushID(k);
            ImVec2 p = ImGui::GetCursorScreenPos();
            bool click = ImGui::InvisibleButton("##q", {tw, th});
            bool hov = ImGui::IsItemHovered();
            float hv = animTo(ImGui::GetID("##h"), hov ? 1.f : 0.f, 18);
            dl->AddRectFilled(p, p + ImVec2{tw, th}, col(1, 1, 1, 0.07f + 0.06f * hv), 8 * S);
            coverAt(dl, l.image, l.uri, p, th, 8 * S);
            textAt(dl, p + ImVec2{th + 14 * S, th * 0.5f - 10 * S}, tw - th - 70 * S, col(1, 1, 1), l.name, g_bold, 15);
            ImVec2 pc = p + ImVec2{tw - 30 * S, th * 0.5f};
            bool onPlay = hov && dist2(ImGui::GetIO().MousePos, pc) < 20 * 20 * S * S;
            if (hv > 0.01f) {
                dl->AddCircleFilled(pc, 17 * S * (onPlay ? 1.08f : 1.f), ImGui::GetColorU32(ImVec4{acc().x, acc().y, acc().z, hv}), 32);
                iconAt(dl, pc + ImVec2{1.5f * S, 0}, I_PLAY, 13 * S, col(0, 0, 0, 0.9f * hv));
            }
            if (click) (onPlay ? playUri : open) = l.uri;
            ImGui::PopID();
            if (k % per == per - 1) ImGui::Dummy({0, 2 * S});
        }
        if (!playUri.empty()) { if (List* l = findList(playUri)) { requestTracks(*l); if (!l->tracks.empty()) play(playUri, 0); else { g_view = playUri; g_lyricsOpen = false; } } }
        else if (!open.empty()) { g_view = open; g_lyricsOpen = false; }
    }

    // étagères : autant de cartes que la largeur permet, comme Apple Music
    float cs = 158 * S, gap = 20 * S;
    int per = std::max(1, (int)((avail + gap) / (cs + gap)));
    float g2 = per > 1 ? (avail - per * cs) / (per - 1) : 0;

    if (List* r = findList("glass:recent"); r && !r->tracks.empty()) {
        bool more = false;
        shelfTitle("Recently played", "Show all", &more);
        if (more) { g_view = r->uri; g_lyricsOpen = false; }
        int pick = -1;
        for (int i = 0; i < std::min(per, (int)r->tracks.size()); i++) {
            const Track& t = r->tracks[i];
            if (i) ImGui::SameLine(0, g2);
            ImGui::PushID(1000 + i);
            if (shelfCard("r", t.image, t.local ? "local" : "", t.title, t.artist, cs, false)) pick = i;
            ImGui::PopID();
        }
        if (pick >= 0) play(r->uri, pick);  // un titre récent : clic = on l'écoute
    }

    // « ce jour-là » : ce que tu écoutais il y a un an, sinon il y a un mois, sinon il y a une semaine (le jour même)
    {
        static size_t seenN = (size_t)-1; static int seenDay = -1;
        static std::vector<Track> past; static std::string label;
        if (seenN != g_history.size() || seenDay != d.tm_yday) {  // recalculé seulement si l'historique ou le jour change
            seenN = g_history.size(); seenDay = d.tm_yday;
            past.clear(); label.clear();
            struct Ago { int y, m, dd; const char* name; };
            for (Ago a : {Ago{1, 0, 0, "On this day, a year ago"}, Ago{0, 1, 0, "A month ago today"}, Ago{0, 0, 7, "A week ago today"}}) {
                std::tm w = d; w.tm_year -= a.y; w.tm_mon -= a.m; w.tm_mday -= a.dd; w.tm_hour = 12; w.tm_min = w.tm_sec = 0;
                std::mktime(&w);  // normalise (ex. 31 mars - 1 mois)
                std::map<std::string, std::pair<int, Track>> n;  // titre -> écoutes ce jour-là
                for (auto& pl : g_history) {
                    std::time_t pt = (std::time_t)pl.t; std::tm x = *std::localtime(&pt);
                    if (x.tm_year == w.tm_year && x.tm_yday == w.tm_yday) {
                        auto& e = n[pl.uri]; e.first++; e.second = Track{pl.uri, pl.title, pl.artist, "", pl.image, 0};
                    }
                }
                if (n.empty()) continue;
                std::vector<std::pair<int, Track>> v;
                for (auto& [u, e] : n) v.push_back(e);
                std::stable_sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.first > y.first; });  // les plus écoutés ce jour-là d'abord
                for (auto& e : v) past.push_back(e.second);
                label = a.name;
                break;
            }
        }
        if (!past.empty()) {
            bool all = false;
            shelfTitle(label.c_str(), "Play all", &all);
            int pick = all ? 0 : -1;
            for (int i = 0; i < std::min(per, (int)past.size()); i++) {
                const Track& t = past[i];
                if (i) ImGui::SameLine(0, g2);
                ImGui::PushID(1500 + i);
                if (shelfCard("o", t.image, "", t.title, t.artist, cs, false)) pick = i;
                ImGui::PopID();
            }
            if (pick >= 0) {
                List l{"glass:onthisday", label};
                l.tracks = past; l.hidden = l.loaded = l.requested = true;
                if (List* old = findList(l.uri)) *old = std::move(l); else g_lists.push_back(std::move(l));
                play("glass:onthisday", pick);
            }
        }
    }

    if (!as.empty()) {
        bool more = false;
        shelfTitle("Your artists", "Show all", &more);
        if (more) g_homeAllArtists = true;
        std::string open;
        for (int i = 0; i < std::min(per, (int)as.size()); i++) {
            if (i) ImGui::SameLine(0, g2);
            ImGui::PushID(2000 + i);
            int r = shelfCard("a", artistPic(as[i].name), "", as[i].name, "Artist", cs, true);
            if (r == 1) open = as[i].name;
            if (r == 2) { openLibArtist(as[i].name); if (List* l = findList(g_view); l && !l->tracks.empty()) play(l->uri, 0); }
            ImGui::PopID();
        }
        if (!open.empty()) openLibArtist(open);
    }

    if (!as.empty()) {  // pour toi : une sélection du jour de sons que tu n'as jamais écoutés
        shelfTitle("Made for you today");
        List* fl = findList(forYouUri());
        ImGui::PushID(3900);
        int r = shelfCard("fy", fl && !fl->tracks.empty() ? fl->tracks[0].image : artistPic(as[0].name), "", "For you", "New songs like the ones you love", cs, false);
        ImGui::PopID();
        if (r == 1) openForYou(false); else if (r == 2) openForYou(true);
    }
    if (!g_releases.empty()) {
        shelfTitle("New releases");
        int open = -1, start = -1;
        for (int i = 0; i < std::min(per, (int)g_releases.size()); i++) {
            const Release& e = g_releases[i];
            if (i) ImGui::SameLine(0, g2);
            ImGui::PushID(6000 + i);
            std::string kind = e.type == "album" ? "Album" : e.type == "ep" ? "EP" : "Single";
            int r = shelfCard("nr", e.image, "", e.title, e.artist + u8" \u00B7 " + kind, cs, false);
            ImGui::SetItemTooltip("%s, %s, released on %s", e.title.c_str(), e.artist.c_str(), e.date.c_str());
            if (r == 1) open = i;
            if (r == 2) start = i;
            ImGui::PopID();
        }
        if (int i = std::max(open, start); i >= 0) {
            std::string view = g_view, uri = g_releases[i].uri;
            openCard({uri, g_releases[i].title, g_releases[i].image});
            if (start >= 0) { g_view = view; if (List* l = findList(uri)) { requestTracks(*l); g_pendingPlay = uri; } }
        }
    }
    if (!as.empty()) {  // mix pour toi : la radio de tes artistes les plus écoutés
        shelfTitle("Mixes for you");
        std::string open, playMix;
        for (int i = 0; i < std::min(per, (int)as.size()); i++) {
            if (i) ImGui::SameLine(0, g2);
            ImGui::PushID(4000 + i);
            int r = shelfCard("m", artistPic(as[i].name), "", as[i].name + " Mix", "With similar artists", cs, false);
            if (r == 1) open = as[i].name;
            if (r == 2) playMix = as[i].name;
            ImGui::PopID();
        }
        if (!open.empty()) openMix(open, false);
        else if (!playMix.empty()) openMix(playMix, true);
    }
    discoverArtists(as);
    if (!g_discover.empty()) {  // découvrir : des artistes proches, que tu n'écoutes pas encore
        shelfTitle("Discover");
        std::string open, playMix;
        for (int i = 0; i < std::min(per, (int)g_discover.size()); i++) {
            if (i) ImGui::SameLine(0, g2);
            ImGui::PushID(5000 + i);
            int r = shelfCard("d", g_discover[i].image, "", g_discover[i].name, "Similar to your artists", cs, true);
            if (r == 1) open = g_discover[i].name;
            if (r == 2) playMix = g_discover[i].name;
            ImGui::PopID();
        }
        if (!open.empty()) openMix(open, false);
        else if (!playMix.empty()) openMix(playMix, true);
    }

    std::vector<int> lists;
    for (int i = 0; i < (int)g_lists.size(); i++) if (!g_lists[i].hidden && g_lists[i].uri != "local" && !g_lists[i].own) lists.push_back(i);
    if (!lists.empty()) {
        shelfTitle("Your playlists");
        std::string open, playUri;
        for (int k = 0; k < std::min(per, (int)lists.size()); k++) {
            List& l = g_lists[lists[k]];
            if (k) ImGui::SameLine(0, g2);
            ImGui::PushID(3000 + k);
            std::string sub = isAlbum(l.uri) ? "Album" : l.loaded ? std::to_string(l.tracks.size()) + " songs" : "Playlist";
            int r = shelfCard("p", l.image, l.uri, l.name, sub, cs, false);
            if (r == 1) open = l.uri;
            if (r == 2) playUri = l.uri;
            ImGui::PopID();
        }
        if (!playUri.empty()) { if (List* l = findList(playUri)) { requestTracks(*l); if (!l->tracks.empty()) play(playUri, 0); else g_view = playUri; } }
        else if (!open.empty()) { g_view = open; g_lyricsOpen = false; }
    }
    if (as.empty() && quick.empty()) ImGui::TextDisabled("Add playlists with the + on the left: they'll show up here.");
    ImGui::Dummy({0, 20 * S});
}

// Stats façon « Wrapped » : temps d'écoute, artistes et titres les plus écoutés, heures d'écoute (depuis history.jsonl).
// Chiffres d'une période d'écoute (page Stats et Wrapped). Copies des écoutes : g_history peut grandir pendant qu'on les affiche.
struct Agg { long long ms = 0; int plays = 0; Play last; };
struct Recap {
    long long total = 0, prevMs = 0, bestDay = 0, bestMs = 0;  // bestDay : jour (secondes, midi local)
    int plays = 0, streak = 0, fresh = 0, days = 0, topHour = 0;
    double hours[24] = {};
    std::vector<std::pair<std::string, Agg>> arts, songs;  // triés : minutes / écoutes
};
static Recap recapSince(long long since, long long nowS) {
    Recap r;
    std::map<std::string, Agg> byArtist, bySong;
    std::map<long long, long long> days;     // jour -> ms écoutées
    std::map<std::string, long long> first;  // première écoute de chaque artiste, sur tout l'historique
    long long span = nowS - since;
    auto dayOf = [](long long t) { std::time_t tt = (std::time_t)t; std::tm d = *std::localtime(&tt); d.tm_hour = 12; d.tm_min = d.tm_sec = 0; return (long long)std::mktime(&d); };
    for (auto& p : g_history) {
        first.emplace(firstArtist(p.artist), p.t);
        if (p.t < since) { if (since > 0 && p.t >= since - span) r.prevMs += p.ms; continue; }
        r.total += p.ms; r.plays++;
        Agg& a = byArtist[firstArtist(p.artist)]; a.ms += p.ms; a.plays++; a.last = p;
        Agg& t = bySong[p.uri]; t.ms += p.ms; t.plays++; t.last = p;
        std::time_t pt = (std::time_t)p.t;
        r.hours[std::localtime(&pt)->tm_hour] += p.ms / 60000.0;
        days[dayOf(p.t)] += p.ms;
    }
    r.arts.assign(byArtist.begin(), byArtist.end());
    r.songs.assign(bySong.begin(), bySong.end());
    std::sort(r.arts.begin(), r.arts.end(), [](auto& x, auto& y) { return x.second.ms > y.second.ms; });
    std::sort(r.songs.begin(), r.songs.end(), [](auto& x, auto& y) { return x.second.plays != y.second.plays ? x.second.plays > y.second.plays : x.second.ms > y.second.ms; });
    int run = 0; long long prev = 0;
    for (auto& [d, ms] : days) {
        run = d - prev > 0 && d - prev < 86400 + 7200 ? run + 1 : 1;  // jour suivant (± changement d'heure)
        r.streak = std::max(r.streak, run); prev = d;
        if (ms > r.bestMs) { r.bestMs = ms; r.bestDay = d; }
    }
    r.days = (int)days.size();
    for (auto& [a, t] : first) if (since > 0 && t >= since) r.fresh++;
    r.topHour = (int)(std::max_element(r.hours, r.hours + 24) - r.hours);
    return r;
}
// Genre principal des 8 artistes les plus écoutés (iTunes, sans compte) ; "" tant que les réponses ne sont pas là. g_mx tenu.
static std::map<std::string, std::string> g_genre;  // artiste -> genre, "?" pendant la recherche
static std::string topGenre(const Recap& r) {
    std::map<std::string, long long> by;
    for (size_t i = 0; i < std::min<size_t>(8, r.arts.size()); i++) {
        const std::string& a = r.arts[i].first;
        auto it = g_genre.find(a);
        if (it == g_genre.end()) {
            g_genre[a] = "?";
            std::thread([a] {
                json j = json::parse(plat::httpGet("https://itunes.apple.com/search?entity=musicArtist&limit=1&term=" + urlEnc(a)), nullptr, false);
                const json& res = jget(j, "results");
                std::string g = res.is_array() && !res.empty() ? jstr(res[0], "primaryGenreName") : "";
                std::lock_guard lk(g_mx); g_genre[a] = g; wake();
            }).detach();
        } else if (it->second != "?" && !it->second.empty()) by[it->second] += r.arts[i].second.ms;
    }
    return by.empty() ? "" : std::max_element(by.begin(), by.end(), [](auto& x, auto& y) { return x.second < y.second; })->first;
}
static std::string dayName(long long d, const char* fmt = "%b %d") { char b[32] = ""; std::time_t tt = (std::time_t)d; std::strftime(b, sizeof b, fmt, std::localtime(&tt)); return b; }
static void savePlaylist(const std::string& name, const Recap& r) {  // tes 30 titres les plus écoutés, dans tes playlists Glass. g_mx tenu
    List l{"glass:" + std::to_string(nowId()), name};
    for (size_t i = 0; i < std::min<size_t>(30, r.songs.size()); i++) {
        const Play& q = r.songs[i].second.last;
        l.tracks.push_back(Track{q.uri, q.title, q.artist, "", q.image, 0});
    }
    l.own = l.loaded = true;
    g_lists.push_back(l); saveMine(); g_view = l.uri;
}
static long long yearStart(long long nowS) { std::time_t tt = (std::time_t)nowS; std::tm y = *std::localtime(&tt); y.tm_mon = 0; y.tm_mday = 1; y.tm_hour = y.tm_min = y.tm_sec = 0; return (long long)std::mktime(&y); }
static void openWrapped();

// Calendrier d'écoute : les 53 dernières semaines, une case par jour, plus vive quand tu as beaucoup écouté. Clic : les titres du jour.
static int dayKey(const std::tm& d) { return (d.tm_year + 1900) * 10000 + (d.tm_mon + 1) * 100 + d.tm_mday; }
static int dayKeyOf(long long t) { std::time_t tt = (std::time_t)t; return dayKey(*std::localtime(&tt)); }
static void openDay(int key, const std::string& name) {
    List l{"stats:day", name};
    std::map<std::string, int> dur;  // l'historique garde le temps écouté, pas la durée du titre
    for (auto& x : g_lists) for (auto& t : x.tracks) if (t.ms > 0) dur.emplace(t.uri, t.ms);
    std::set<std::string> seen;
    for (auto& p : g_history) if (dayKeyOf(p.t) == key && seen.insert(p.uri).second) l.tracks.push_back(Track{p.uri, p.title, p.artist, "", p.image, dur.count(p.uri) ? dur[p.uri] : 0});
    if (l.tracks.empty()) return;
    l.image = l.tracks[0].image;
    l.hidden = l.loaded = l.requested = true;
    if (List* old = findList(l.uri)) *old = std::move(l); else g_lists.push_back(std::move(l));
    g_view = "stats:day"; g_lyricsOpen = false;
}
static void calendarView(float avail) {
    const int W = 53;
    static std::map<int, long long> ms;
    static std::vector<std::tm> cells;  // semaine * 7 + jour (lundi en haut)
    static size_t sigN = SIZE_MAX;
    static int sigDay = 0, row0 = 0;
    std::time_t tt = std::time(nullptr);
    std::tm today = *std::localtime(&tt);
    if (sigN != g_history.size() || sigDay != dayKey(today)) {  // recalculé seulement quand quelque chose change
        sigN = g_history.size(); sigDay = dayKey(today);
        ms.clear(); cells.clear();
        for (auto& p : g_history) ms[dayKeyOf(p.t)] += p.ms;
        row0 = (today.tm_wday + 6) % 7;
        for (int i = 0; i < W * 7; i++) {
            std::tm x = today;
            x.tm_mday += i - ((W - 1) * 7 + row0);
            x.tm_hour = 12; x.tm_min = x.tm_sec = 0; x.tm_isdst = -1;
            std::mktime(&x);
            cells.push_back(x);
        }
    }
    int last = (W - 1) * 7 + row0, played = 0;
    long long best = 1;
    for (int i = 0; i <= last; i++) if (auto it = ms.find(dayKey(cells[i])); it != ms.end()) { played++; best = std::max(best, it->second); }
    shelfTitle("Your listening calendar");
    ImGui::TextDisabled("%d %s with music in the last 12 months. Click a day to see what you played.", played, played == 1 ? "day" : "days");
    ImGui::Dummy({0, 4 * S});
    float left = 40 * S, top = 20 * S, step = std::min(23 * S, (avail - left) / W), cell = step * 0.86f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos(), m = ImGui::GetIO().MousePos;
    bool click = ImGui::InvisibleButton("##cal", {left + step * W, top + step * 7});
    int hov = -1;
    if (ImGui::IsItemHovered() && m.x >= p.x + left && m.y >= p.y + top) {
        int w = (int)((m.x - p.x - left) / step), d = (int)((m.y - p.y - top) / step);
        if (w < W && d < 7 && w * 7 + d <= last) hov = w * 7 + d;
    }
    ImVec4 a4 = acc();
    ImFont* f = ImGui::GetFont();
    float fs = 12 * S, free = 0;  // free : où le nom de mois précédent se termine
    for (int d : {0, 2, 4}) { static const char* n[] = {"Mon", "", "Wed", "", "Fri"}; dl->AddText(f, fs, p + ImVec2{0, top + step * d + (cell - fs) / 2}, col(1, 1, 1, 0.45f), n[d]); }
    for (int w = 0; w < W; w++) {
        if (w == 0 || cells[w * 7].tm_mon != cells[(w - 1) * 7].tm_mon) {
            char b[8]; std::strftime(b, sizeof b, "%b", &cells[w * 7]);
            float x = left + step * w, tw = f->CalcTextSizeA(fs, FLT_MAX, 0, b).x;
            if (x >= free && (w == 0 ? cells[21].tm_mon == cells[0].tm_mon : x + tw < left + step * W)) { dl->AddText(f, fs, p + ImVec2{x, 0}, col(1, 1, 1, 0.45f), b); free = x + tw + 6 * S; }
        }
        for (int d = 0; d < 7; d++) {
            int i = w * 7 + d;
            if (i > last) break;
            auto it = ms.find(dayKey(cells[i]));
            ImVec2 q = p + ImVec2{left + step * w, top + step * d};
            ImU32 c = it == ms.end() ? col(1, 1, 1, 0.06f) : ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.18f + 0.82f * sqrtf((float)it->second / best)});
            dl->AddRectFilled(q, q + ImVec2{cell, cell}, c, cell * 0.25f);
            if (i == hov || i == last) dl->AddRect(q, q + ImVec2{cell, cell}, col(1, 1, 1, i == hov ? 0.9f : 0.35f), cell * 0.25f, 0, 1.5f * S);  // survol, et aujourd'hui
        }
    }
    if (hov >= 0) {
        char b[48]; std::strftime(b, sizeof b, "%A, %B %d", &cells[hov]);
        auto it = ms.find(dayKey(cells[hov]));
        ImGui::SetTooltip("%s\n%s", b, it == ms.end() ? "No music" : (std::to_string(std::max(1LL, it->second / 60000)) + " min").c_str());
        if (click && it != ms.end()) openDay(dayKey(cells[hov]), b);
    }
    ImGui::Dummy({0, 6 * S});
}

static void statsView() {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(g_bold, 36); ImGui::TextUnformatted("Your stats"); ImGui::PopFont();
    static int period = 1;  // 0 7 jours, 1 30 jours, 2 cette année, 3 depuis le début
    pills("per", {"7 days", "30 days", "This year", "All time"}, period);
    long long nowS = nowId() / 1000, since = 0;
    if (period == 0) since = nowS - 7 * 86400;
    else if (period == 1) since = nowS - 30 * 86400;
    else if (period == 2) since = yearStart(nowS);
    static Recap rc;  // relu seulement si l'historique, la période ou la minute changent
    static size_t rcN = SIZE_MAX;
    static int rcP = -1;
    static long long rcMin = 0;
    if (rcN != g_history.size() || rcP != period || rcMin != nowS / 60) { rcN = g_history.size(); rcP = period; rcMin = nowS / 60; rc = recapSince(since, nowS); }
    long long total = rc.total;
    int plays = rc.plays;
    auto& arts = rc.arts; auto& songs = rc.songs; double* hours = rc.hours;
    ImGui::Dummy({0, 10 * S});
    if (!plays) {
        ImGui::TextDisabled(g_history.empty() ? "Glass counts every song you listen to for at least 30 seconds, starting now. Play some music and come back!"
                                              : "Nothing listened to in this period.");
        return;
    }
    float avail = ImGui::GetContentRegionAvail().x, gap = 14 * S;
    ImVec4 a4 = acc();

    // ton année en histoire animée
    {
        std::string y = dayName(nowS, "%Y");
        ImGui::PushStyleColor(ImGuiCol_Button, a4); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0, 0, 0, 1});
        if (ImGui::Button(("  Your " + y + " Wrapped  ").c_str(), {0, 40 * S})) openWrapped();
        ImGui::PopStyleColor(2);
        ImGui::Dummy({0, 6 * S});
    }

    // trois grands chiffres
    {
        std::string nums[3] = {std::to_string(total / 60000), std::to_string(plays), std::to_string(arts.size())};
        const char* labels[3] = {"minutes listened", "songs played", "artists"};
        float cw = (avail - gap * 2) / 3, ch = 118 * S;
        ImVec2 p = ImGui::GetCursorScreenPos();
        for (int i = 0; i < 3; i++) {
            ImVec2 q = p + ImVec2{(cw + gap) * i, 0};
            dl->AddRectFilled(q, q + ImVec2{cw, ch}, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.16f + 0.06f * (2 - i)}), 18 * S);
            dl->AddRect(q, q + ImVec2{cw, ch}, col(1, 1, 1, 0.08f), 18 * S);
            dl->AddText(g_bold, 44 * S, q + ImVec2{20 * S, 16 * S}, col(1, 1, 1), nums[i].c_str());
            dl->AddText(ImGui::GetFont(), 15 * S, q + ImVec2{22 * S, ch - 32 * S}, col(1, 1, 1, 0.7f), labels[i]);
        }
        ImGui::Dummy({avail, ch});
    }

    // récap : genre, série de jours, plus gros jour, nouveaux artistes, évolution ; et tes top titres en playlist
    {
        shelfTitle("Your recap");
        std::string g = topGenre(rc);
        std::string val[4] = {g.empty() ? "..." : g, std::to_string(rc.streak) + (rc.streak > 1 ? " days" : " day"),
                              dayName(rc.bestDay) + " · " + std::to_string(rc.bestMs / 60000) + " min", std::to_string(since > 0 ? rc.fresh : rc.days)};
        const char* lab[4] = {"top genre", "longest streak in a row", "biggest day", since > 0 ? "new artists discovered" : "days with music"};
        float cw = (avail - gap * 3) / 4, ch = 84 * S;
        ImVec2 p = ImGui::GetCursorScreenPos();
        for (int i = 0; i < 4; i++) {
            ImVec2 q = p + ImVec2{(cw + gap) * i, 0};
            dl->AddRectFilled(q, q + ImVec2{cw, ch}, col(1, 1, 1, 0.05f), 16 * S);
            textAt(dl, q + ImVec2{16 * S, 14 * S}, cw - 28 * S, col(1, 1, 1), val[i], g_bold, 22);
            textAt(dl, q + ImVec2{16 * S, ch - 28 * S}, cw - 28 * S, col(1, 1, 1, 0.6f), lab[i]);
        }
        ImGui::Dummy({avail, ch + 6 * S});
        if (rc.prevMs > 0) {  // par rapport à la période d'avant, de même durée
            int pct = (int)std::lround(100.0 * (total - rc.prevMs) / rc.prevMs);
            std::string cmp = (pct >= 0 ? "+" : "") + std::to_string(pct) + "% listening time compared to the previous " + (period == 0 ? "7 days" : period == 1 ? "30 days" : "period");
            ImGui::TextColored(pct >= 0 ? acc() : ImVec4{1, 1, 1, 0.6f}, "%s", cmp.c_str());
            ImGui::SameLine();
        }
        static const char* names[4] = {"7 days", "30 days", "This year", "All time"};
        if (ImGui::SmallButton("Save my top songs as a playlist")) { savePlaylist(std::string("Wrapped · ") + names[period], rc); return; }
        ImGui::Dummy({0, 6 * S});
    }

    calendarView(avail);

    // ton artiste n°1, en grand
    {
        shelfTitle("Top artists");
        auto& [name, ag] = arts[0];
        float hh = 150 * S, r = 56 * S;
        ImVec2 p = ImGui::GetCursorScreenPos();
        glow(dl, p + ImVec2{90 * S, hh / 2}, hh * 1.1f, a4, 0.35f);
        dl->AddRectFilled(p, p + ImVec2{avail, hh}, col(1, 1, 1, 0.05f), 18 * S);
        ImVec2 c = p + ImVec2{24 * S + r, hh / 2};
        if (ImTextureID t = tex(artistPic(name), 300)) dl->AddImageRounded(t, c - ImVec2{r, r}, c + ImVec2{r, r}, {0, 0}, {1, 1}, IM_COL32_WHITE, r);
        else dl->AddCircleFilled(c, r, col(1, 1, 1, 0.1f), 48);
        float tx = 24 * S + r * 2 + 24 * S;
        dl->AddText(g_bold, 14 * S, p + ImVec2{tx, 34 * S}, accU(), "#1  YOUR TOP ARTIST");
        textAt(dl, p + ImVec2{tx, 54 * S}, avail - tx - 20 * S, col(1, 1, 1), name, g_bold, 30);
        std::string sub = std::to_string(ag.ms / 60000) + " minutes · " + std::to_string(ag.plays) + (ag.plays > 1 ? " plays" : " play");
        dl->AddText(p + ImVec2{tx, 100 * S}, col(1, 1, 1, 0.65f), sub.c_str());
        ImGui::Dummy({avail, hh + 8 * S});
        // n°2 à 6 : rang, photo, nom, barre de proportion, minutes
        for (int i = 1; i < std::min(6, (int)arts.size()); i++) {
            ImVec2 q = ImGui::GetCursorScreenPos();
            float rh = 50 * S, pr = 20 * S;
            char rk[8]; snprintf(rk, sizeof rk, "%d", i + 1);
            dl->AddText(g_bold, 18 * S, q + ImVec2{8 * S, rh / 2 - 11 * S}, col(1, 1, 1, 0.45f), rk);
            ImVec2 pc = q + ImVec2{40 * S + pr, rh / 2};
            if (ImTextureID t = tex(artistPic(arts[i].first), 96)) dl->AddImageRounded(t, pc - ImVec2{pr, pr}, pc + ImVec2{pr, pr}, {0, 0}, {1, 1}, IM_COL32_WHITE, pr);
            else dl->AddCircleFilled(pc, pr, col(1, 1, 1, 0.1f), 24);
            float nx = 40 * S + pr * 2 + 14 * S, bw = avail - nx - 110 * S;
            textAt(dl, q + ImVec2{nx, 8 * S}, bw, col(1, 1, 1, 0.95f), arts[i].first, g_bold, 15);
            float f = (float)arts[i].second.ms / std::max(1LL, arts[0].second.ms);
            dl->AddRectFilled(q + ImVec2{nx, 32 * S}, q + ImVec2{nx + bw, 36 * S}, col(1, 1, 1, 0.08f), 2 * S);
            dl->AddRectFilled(q + ImVec2{nx, 32 * S}, q + ImVec2{nx + bw * f, 36 * S}, accU(), 2 * S);
            std::string m = std::to_string(arts[i].second.ms / 60000) + " min";
            dl->AddText(q + ImVec2{avail - ImGui::CalcTextSize(m.c_str()).x - 8 * S, rh / 2 - 9 * S}, col(1, 1, 1, 0.6f), m.c_str());
            ImGui::Dummy({avail, rh});
        }
    }

    // titres les plus écoutés : un clic les lance (dans une liste « Top songs »)
    {
        shelfTitle("Top songs");
        int playAt = -1, n = std::min(10, (int)songs.size());
        for (int i = 0; i < n; i++) {
            const Play& p = songs[i].second.last;
            ImGui::PushID(6000 + i);
            ImVec2 q = ImGui::GetCursorScreenPos();
            float rh = 56 * S, cs = 44 * S;
            if (ImGui::InvisibleButton("##s", {avail, rh})) playAt = i;
            rowHighlight(dl, q, {avail, rh}, g_has && g_cur.uri == p.uri);
            char rk[8]; snprintf(rk, sizeof rk, "%d", i + 1);
            dl->AddText(g_bold, 18 * S, q + ImVec2{8 * S, rh / 2 - 11 * S}, col(1, 1, 1, 0.45f), rk);
            coverAt(dl, p.image, "", q + ImVec2{40 * S, (rh - cs) / 2}, cs, 8 * S);
            float nx = 40 * S + cs + 14 * S, tw = avail - nx - 110 * S;
            textAt(dl, q + ImVec2{nx, 9 * S}, tw, col(1, 1, 1), p.title, g_bold, 15);
            textAt(dl, q + ImVec2{nx, 30 * S}, tw, col(1, 1, 1, 0.55f), p.artist);
            std::string c = std::to_string(songs[i].second.plays) + (songs[i].second.plays > 1 ? " plays" : " play");
            dl->AddText(q + ImVec2{avail - ImGui::CalcTextSize(c.c_str()).x - 10 * S, rh / 2 - 9 * S}, col(1, 1, 1, 0.6f), c.c_str());
            ImGui::PopID();
        }
        if (playAt >= 0) {
            List l{"stats:top", "Top songs"};
            for (int i = 0; i < n; i++) { const Play& p = songs[i].second.last; l.tracks.push_back(Track{p.uri, p.title, p.artist, "", p.image, 0}); }
            l.hidden = l.loaded = l.requested = true;
            if (List* old = findList(l.uri)) *old = std::move(l); else g_lists.push_back(std::move(l));
            play("stats:top", playAt);
        }
    }

    // à quelle heure tu écoutes
    {
        shelfTitle("When you listen");
        float ch = 120 * S, bw = avail / 24, mx = *std::max_element(hours, hours + 24);
        ImVec2 p = ImGui::GetCursorScreenPos();
        for (int h = 0; h < 24; h++) {
            float f = mx > 0 ? (float)(hours[h] / mx) : 0, bh = std::max(3 * S, (ch - 22 * S) * f);
            ImVec2 b0{p.x + bw * h + 3 * S, p.y + ch - 22 * S - bh}, b1{p.x + bw * (h + 1) - 3 * S, p.y + ch - 22 * S};
            dl->AddRectFilled(b0, b1, f > 0.999f ? accU() : ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, 0.25f + 0.5f * f}), 4 * S, ImDrawFlags_RoundCornersTop);
            if (h % 6 == 0) { char lb[8]; snprintf(lb, sizeof lb, "%dh", h); dl->AddText(ImGui::GetFont(), 12 * S, {b0.x, p.y + ch - 16 * S}, col(1, 1, 1, 0.45f), lb); }
        }
        ImGui::Dummy({avail, ch});
    }
    ImGui::Dummy({0, 20 * S});
}

static void searchView() {
    ImGui::PushFont(g_bold, 34); ImGui::TextUnformatted("Search"); ImGui::PopFont();
    if (!g_searchBuf[0]) { ImGui::TextDisabled("Type a song, artist or album in the bar on the left."); return; }
    static int tab = 0;  // 0 tout (bibliothèque + catalogue), 1 SoundCloud, 2 YouTube Music
    ImGui::Spacing();
    pills("srch", {"All", "SoundCloud", "YouTube"}, tab);
    ImGui::Spacing();
    if (tab != 0) {
        List* l = findList(tab == 1 ? "search:sc" : "search:yt");
        if (!l || !l->loaded) ImGui::TextDisabled(tab == 1 ? "Searching SoundCloud..." : "Searching YouTube...");
        else if (l->tracks.empty()) ImGui::TextDisabled("Nothing found.");
        else { ImGui::TextDisabled("%s (%d)", tab == 1 ? "SOUNDCLOUD" : "YOUTUBE", (int)l->tracks.size()); trackTable(*l, nullptr); }
        return;
    }
    if (!g_artists.empty()) {  // artistes : photo ronde + nom, un clic ouvre sa page
        ImGui::Spacing(); ImGui::TextDisabled("ARTISTS");
        cardRow(g_artists, true);
    }
    ImGui::Spacing();
    ImGui::TextDisabled(g_webOk ? "SONGS (your library + Spotify catalog, %d)" : "SONGS (your library + Apple Music catalog, %d)", (int)g_search.tracks.size());
    trackTable(g_search, nullptr);
}

static void navArrows() {
    // g_view est changé à ~25 endroits : on note chaque nouvelle page ici, une fois par image
    if (g_histPos < 0 || g_hist[g_histPos] != g_view) {
        g_hist.resize(g_histPos + 1); g_histScroll.resize(g_histPos + 1);
        g_hist.push_back(g_view); g_histScroll.push_back(0); g_histPos++;
        g_scrollTo = 0; g_scrollFrames = 2;  // une nouvelle page s'ouvre en haut
    }
    ImGui::BeginDisabled(g_histPos <= 0);
    if (iconBtn("back", I_BACK, 30 * S)) histGo(-1);
    ImGui::EndDisabled();
    ImGui::SameLine(0, 4 * S);
    ImGui::BeginDisabled(g_histPos + 1 >= (int)g_hist.size());
    if (iconBtn("fwd", I_FWD, 30 * S)) histGo(1);
    ImGui::EndDisabled();
}

static void mainView() {
    static char filter[128];
    if (g_lyricsOpen) { lyricsView(); return; }
    if (g_view == "settings") { settingsView(); return; }
    if (g_view == "queue") { queueView(); return; }
    if (g_view == "search") { searchView(); return; }
    if (g_view == "home") { homeView(); return; }
    if (g_view == "stats") { statsView(); return; }
    List* l = findList(g_view);
    if (!l) { if (g_lists.empty()) return; l = &g_lists[0]; g_view = l->uri; }
    if (l->uri.rfind("spotify:", 0) == 0 && !g_spReady) { loginPanel(); return; }
    requestTracks(*l);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool local = l->uri == "local";

    // --- en-tête ---
    float hero = 200 * S, w = ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool artist = l->uri.rfind("artist:", 0) == 0, libArtist = l->uri.rfind("artist:lib:", 0) == 0;
    if (libArtist && l->image.empty()) l->image = artistPic(l->name);  // photo arrivée après l'ouverture
    if (!g_texClear.count(l->image + "|300"))  // un logo aux coins transparents laisserait voir un second carré
        dl->AddRectFilled(p + ImVec2{4 * S, 8 * S}, p + ImVec2{hero + 4 * S, hero + 8 * S}, col(0, 0, 0, 0.35f), artist ? hero : 16 * S);  // ombre (ronde pour un artiste)
    if (ImTextureID t = artist ? tex(l->image, 300) : 0) dl->AddImageRounded(t, p, p + ImVec2{hero, hero}, {0, 0}, {1, 1}, IM_COL32_WHITE, hero);
    else coverAt(dl, l->image, l->uri, p, hero, 14 * S);
    ImGui::Dummy({hero, hero});
    ImGui::SameLine(0, 28 * S);
    ImGui::BeginGroup();
    float tx = w - hero - 28 * S;
    long long total = 0;
    for (auto& t : l->tracks) total += t.ms;
    ImVec2 q = ImGui::GetCursorScreenPos();
    const char* kind = local ? "MY MUSIC" : l->uri == "stats:day" ? "WHAT YOU PLAYED ON" : l->own ? "GLASS PLAYLIST" : l->uri.rfind("mix:", 0) == 0 ? "MIX · ARTIST RADIO" : l->uri.rfind("radio:", 0) == 0 ? "RADIO · SONG / STYLE" : libArtist ? "ARTIST · IN YOUR LIBRARY" : artist ? "ARTIST · TOP SONGS" : l->uri.rfind("itunes:album:", 0) == 0 ? "ALBUM"
                     : isAlbum(l->uri) ? (isApple(l->uri) ? "APPLE MUSIC ALBUM" : "ALBUM") : isApple(l->uri) ? "APPLE MUSIC PLAYLIST" : "PLAYLIST";
    dl->AddText(g_bold, 12 * S, q + ImVec2{0, 26 * S}, col(1, 1, 1, 0.7f), kind);
    textAt(dl, q + ImVec2{0, 40 * S}, tx, col(1, 1, 1), l->name, g_bold, 46);
    char meta[96];
    snprintf(meta, sizeof meta, "%d songs · %lld h %lld min", (int)l->tracks.size(), total / 3600000, total / 60000 % 60);
    dl->AddText(q + ImVec2{0, 108 * S}, col(1, 1, 1, 0.6f), l->loaded ? meta : "Loading...");
    ImGui::SetCursorScreenPos(q + ImVec2{0, 144 * S});
    bool playingThis = g_plUri == l->uri && isPlaying();
    if (playBtn("hero", 54 * S, playingThis, accU(), col(0, 0, 0))) {
        if (g_plUri == l->uri && current()) togglePlay();
        else if (!l->tracks.empty()) play(l->uri, g_shuffle ? std::mt19937{std::random_device{}()}() % l->tracks.size() : 0);
    }
    float bx = 68 * S;
    auto btn = [&](const char* id, const char* icon, bool active, const char* tip) {
        ImGui::SetCursorScreenPos(q + ImVec2{bx, 153 * S}); bx += 42 * S;
        bool r = iconBtn(id, icon, 36 * S, active);
        ImGui::SetItemTooltip("%s", tip);
        return r;
    };
    ImGui::SetCursorScreenPos(q + ImVec2{bx, 153 * S}); bx += 42 * S;
    if (shuffleBtn("shuf", 36 * S)) toggleShuffle();
    if (btn("edit", I_EDIT, false, "Customize (name, cover)")) { g_editUri = l->uri; g_openPerso = true; }
    if (btn("qadd", I_QUEUE, false, "Add all to queue")) { for (auto& t : l->tracks) g_queue.push_back(t); g_status = "Added to queue"; }
    if (!local && btn("dl", I_DOWNLOAD, g_dlRunning, g_dlRunning ? "Downloading (see top)" : "Download for offline listening")) downloadAll(*l);
    if (local) {
        ImGui::SetCursorScreenPos(q + ImVec2{bx + 6 * S, 153 * S});
        if (ImGui::Button("+ Files")) g_pick = 1;
        ImGui::SameLine();
        if (ImGui::Button("+ Folder")) g_pick = 2;
    }
    ImGui::SetCursorScreenPos({std::max(q.x + 420 * S, q.x + tx - 380 * S), q.y + 153 * S});
    ImGui::SetNextItemWidth(260 * S);
    ImGui::InputTextWithHint("##f", "Search in list", filter, sizeof filter);
    ImGui::SameLine();
    {
        bool dup = g_dupList == l->uri;
        if (ImGui::Button(dup ? "All songs" : "Duplicates")) g_dupList = dup ? "" : l->uri;
        ImGui::SetItemTooltip("Show only the songs that are in this list more than once");
    }
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(p + ImVec2{0, hero + 18 * S});
    ImGui::Dummy({0, 0});  // ImGui exige un élément après un déplacement du curseur
    if (artist) if (auto it = g_albums.find(l->uri); it != g_albums.end() && !it->second.empty()) {  // ses albums
        ImGui::TextDisabled("ALBUMS (%d)", (int)it->second.size());
        ImGui::BeginChild("albums", {0, 170 * S}, 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_HorizontalScrollbar);
        std::vector<Card> albums = it->second;  // copie : un clic ajoute une liste
        float cw = 128 * S;
        ImGui::Dummy({cw * albums.size(), 0});
        ImGui::SetCursorPos({0, 0});
        for (size_t i = 0; i < albums.size(); i++) {
            if (i) ImGui::SameLine(0, 0);
            ImGui::PushID((int)i);
            ImVec2 a = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##a", {cw, 160 * S})) { openCard(albums[i]); ImGui::PopID(); break; }
            bool hov = ImGui::IsItemHovered();
            ImDrawList* adl = ImGui::GetWindowDrawList();
            coverAt(adl, albums[i].image, "", a + ImVec2{6 * S, 0}, 112 * S, 10 * S);
            textAt(adl, a + ImVec2{6 * S, 118 * S}, 112 * S, hov ? accU() : col(1, 1, 1, 0.85f), albums[i].name);
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::TextDisabled("SONGS");
    }

    if (l->tracks.empty() && l->loaded) {
        if (!local && !l->own) ImGui::TextDisabled("No songs in this list.");
        if (local) {
            ImGui::TextDisabled("Drop your music files or folders (mp3, flac, m4a, wav...) into the window,");
            ImGui::TextDisabled("or click \"+ Files\" / \"+ Folder\".");
        } else if (l->own) {
            ImGui::TextDisabled("Empty playlist: right-click a song > \"Add to playlist\",");
            ImGui::TextDisabled("or drag a song onto this playlist in the left column.");
        }
        return;
    }
    trackTable(*l, filter);
}

static void playerBar() {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    float w = avail.x, h = avail.y, cy = o.y + h * 0.5f;
    Track* t = current();

    // gauche : piste en cours (clic = aller à sa liste) + favori
    if (t) {
        float cs = 60 * S, tw = w * 0.3f - cs - 54 * S;
        coverAt(dl, t->image, t->local ? "local" : "", {o.x, cy - cs / 2}, cs, 8 * S);
        textAt(dl, {o.x + cs + 14 * S, cy - 20 * S}, tw, col(1, 1, 1), t->title, g_bold, 16);
        textAt(dl, {o.x + cs + 14 * S, cy + 2 * S}, tw, col(1, 1, 1, 0.6f), t->artist);
        ImGui::SetCursorScreenPos({o.x, cy - cs / 2});
        if (ImGui::InvisibleButton("##now", {cs + tw, cs})) { if (findList(g_plUri)) g_view = g_plUri; g_lyricsOpen = false; }
        if (ImGui::BeginPopupContextItem("song")) { songItems(*t); ImGui::EndPopup(); }
        ImGui::SetCursorScreenPos({o.x + cs + 14 * S + tw + 6 * S, cy - 17 * S});
        bool fav = isFav(t->uri);
        if (iconBtn("fav", fav ? I_HEART : I_HEART_O, 34 * S, fav)) toggleFav(*t);
        ImGui::SetItemTooltip(fav ? "Remove from favorites" : "Add to favorites");
    }

    // centre : contrôles + progression
    float cw = std::min(w * 0.40f, 620 * S), cx = o.x + (w - cw) * 0.5f;
    float bs = 36 * S, ps = 44 * S, gap = 12 * S, row = bs * 4 + ps + gap * 4;
    float bx = cx + (cw - row) * 0.5f, by = o.y + 2 * S;
    ImGui::SetCursorScreenPos({bx, by + (ps - bs) / 2});
    if (shuffleBtn("shuffle", bs)) toggleShuffle();
    ImGui::SetCursorScreenPos({bx + (bs + gap), by + (ps - bs) / 2});
    if (iconBtn("prev", I_PREV, bs)) { if (posMs() > 3000) seekMs(0); else step(-1); }
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2, by});
    if (playBtn("main", ps, isPlaying() || g_loading, col(1, 1, 1), col(0, 0, 0))) togglePlay();
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("next", I_NEXT, bs)) step(1);
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 3 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("repeat", I_REPEAT1, bs, g_repeat)) toggleRepeat();
    ImGui::SetItemTooltip("Repeat song");

    static float sv = 0;
    static bool drag = false;
    double dur = durMs();
    if (!drag) sv = (float)posMs();
    float sy = by + ps + 8 * S, tw = 44 * S;
    std::string a = g_loading && t ? "..." : fmtTime(sv), b = fmtTime(dur);
    dl->AddText({cx + tw - ImGui::CalcTextSize(a.c_str()).x - 8 * S, sy - 1 * S}, col(1, 1, 1, 0.6f), a.c_str());
    ImGui::SetCursorScreenPos({cx + tw, sy});
    bool rel = scrub("##seek", &sv, (float)std::max(dur, 1.0), cw - tw * 2);
    drag = ImGui::IsItemActive();
    if (rel && t) seekMs(sv);
    dl->AddText({cx + cw - tw + 8 * S, sy - 1 * S}, col(1, 1, 1, 0.6f), b.c_str());

    // droite : paroles, file, plus, volume
    float vw = 100 * S, rx = o.x + w - vw - 30 * S - 34 * S * 3;
    ImGui::SetCursorScreenPos({rx - 34 * S, cy - 17 * S});
    if (iconBtn("full", I_EXPAND, 34 * S)) toggleFull();
    ImGui::SetItemTooltip("Full screen player (F11)");
    ImGui::SetCursorScreenPos({rx, cy - 17 * S});
    if (iconBtn("lyrics", I_LYRICS, 34 * S, g_lyricsOpen)) g_lyricsOpen = !g_lyricsOpen;
    ImGui::SetItemTooltip("Lyrics (Ctrl+L)");
    ImGui::SetCursorScreenPos({rx + 34 * S, cy - 17 * S});
    if (iconBtn("queue", I_QUEUE, 34 * S, g_view == "queue" && !g_lyricsOpen)) { g_view = "queue"; g_lyricsOpen = false; }
    ImGui::SetItemTooltip("Queue (Ctrl+Q)");
    ImGui::SetCursorScreenPos({rx + 68 * S, cy - 17 * S});
    if (iconBtn("more", I_MORE, 34 * S, g_sleepAt > 0 || g_sleepEnd)) ImGui::OpenPopup("more");
    ImGui::SetItemTooltip("Sleep timer, speed, mini player");
    if (ImGui::BeginPopup("more")) {
        ImGui::TextDisabled("SLEEP TIMER");
        if (g_sleepAt > 0) ImGui::Text("Stopping in %d min", (int)((g_sleepAt - now()) / 60) + 1);
        if (g_sleepEnd) ImGui::Text("Stopping at end of song");
        for (int m : {15, 30, 45, 60, 90}) if (ImGui::MenuItem((std::to_string(m) + " minutes").c_str())) { g_sleepAt = now() + m * 60; g_sleepEnd = false; }
        if (ImGui::MenuItem("At end of song")) { g_sleepEnd = true; g_sleepAt = 0; }
        if ((g_sleepAt > 0 || g_sleepEnd) && ImGui::MenuItem("Turn off sleep timer")) { g_sleepAt = 0; g_sleepEnd = false; }
        ImGui::Separator();
        ImGui::TextDisabled("SPEED (files / YouTube)");
        ImGui::SetNextItemWidth(200 * S);
        if (ImGui::SliderFloat("##spd2", &g_set.speed, 0.5f, 2.0f, "x%.2f")) { plat::audioRate(g_set.speed); saveSettings(); }
        ImGui::Separator();
        if (ImGui::MenuItem("Equalizer...")) { g_view = "settings"; g_lyricsOpen = false; g_goSection = "Equalizer"; }
        if (ImGui::MenuItem("Mini player", "Ctrl+M")) toggleMini();
        if (g_update.version > GLASS_VERSION) { if (ImGui::MenuItem("Update available...")) g_openUpdate = true; }
        else if (ImGui::MenuItem("Check for updates")) { g_updT = now(); checkUpdate(true); }
        ImGui::EndPopup();
    }
    iconAt(dl, {o.x + w - vw - 16 * S, cy}, I_VOL, 15 * S, col(1, 1, 1, 0.75f));
    ImGui::SetCursorScreenPos({o.x + w - vw, cy - 8 * S});
    float old = g_set.vol;
    if (scrub("##vol", &g_set.vol, 1, vw, 0.05f)) saveSettings();
    if (g_set.vol != old) setVolume();
}

// Texte centré sur une ligne, coupé avec « … » ; fill = partie déjà chantée (karaoké, 0..1).
static void centeredLine(ImDrawList* dl, float cx, float y, float maxW, const std::string& txt, ImFont* f, float size, ImU32 dim, ImU32 bright, float fill) {
    float tw = std::min(maxW, f->CalcTextSizeA(size * S * g_set.textScale, FLT_MAX, 0, txt.c_str()).x);
    ImVec2 p{cx - tw * 0.5f, y};
    textAt(dl, p, maxW, dim, txt, f, size);
    if (fill > 0) {
        dl->PushClipRect(p, p + ImVec2{tw * fill, size * S * 2}, true);
        textAt(dl, p, maxW, bright, txt, f, size);
        dl->PopClipRect();
    }
}

static void miniPlayer(ImGuiViewport* vp) {  // fenêtre compacte, toujours au premier plan
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = vp->Pos, sz = vp->Size;
    Track* t = current();
    float pad = 16 * S, cs = 120 * S, x = o.x + pad + cs + 18 * S, right = o.x + sz.x - pad;

    // pochette : ombre douce + coins arrondis
    ImVec2 cp = o + ImVec2{pad, pad};
    for (int i = 1; i <= 4; i++) dl->AddRectFilled(cp + ImVec2{0, i * 2.f * S}, cp + ImVec2{cs, cs + i * 2.f * S}, col(0, 0, 0, 0.07f), 14 * S + i * 2 * S);
    coverAt(dl, t ? t->image : "icon:", "", cp, cs, 14 * S);

    // en haut à droite : paroles, agrandir (discrets)
    ImGui::SetCursorScreenPos({right - 56 * S, o.y + 10 * S});
    if (iconBtn("mlyr", I_LYRICS, 28 * S, g_miniLyrics)) toggleMiniLyrics();
    ImGui::SetItemTooltip("Lyrics");
    ImGui::SetCursorScreenPos({right - 28 * S, o.y + 10 * S});
    if (iconBtn("expand", I_EXPAND, 28 * S)) toggleMini();
    ImGui::SetItemTooltip("Expand (Ctrl+M)");
    float tw = right - 62 * S - x;
    textAt(dl, {x, o.y + 19 * S}, tw, col(1, 1, 1), t ? t->title : "Glass", g_bold, 17);
    textAt(dl, {x, o.y + 44 * S}, tw, col(1, 1, 1, 0.65f), t ? t->artist : "Nothing playing");

    // progression sur toute la largeur, temps en petit dessous
    static float sv = 0;
    static bool drag = false;
    double dur = durMs();
    if (!drag) sv = (float)posMs();
    float py = o.y + 70 * S, fw = right - x;
    ImGui::SetCursorScreenPos({x, py});
    bool rel = scrub("##mseek", &sv, (float)std::max(dur, 1.0), fw);
    drag = ImGui::IsItemActive();
    if (rel && t) seekMs(sv);
    std::string a1 = g_loading && t ? "..." : fmtTime(sv), a2 = "-" + fmtTime(std::max(0.0, dur - sv));
    float fs = 12 * S * g_set.textScale;
    dl->AddText(ImGui::GetFont(), fs, {x, py + 17 * S}, col(1, 1, 1, 0.5f), a1.c_str());
    dl->AddText(ImGui::GetFont(), fs, {right - ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, a2.c_str()).x, py + 17 * S}, col(1, 1, 1, 0.5f), a2.c_str());

    // contrôles centrés : favori, précédent, lecture, suivant, répéter
    float ps = 44 * S, bs = 34 * S, gap = 8 * S, row = bs * 4 + ps + gap * 4, bx = x + (fw - row) * 0.5f, by = o.y + 100 * S;
    bool fav = t && isFav(t->uri);
    ImGui::SetCursorScreenPos({bx, by + (ps - bs) / 2});
    if (iconBtn("mfav", fav ? I_HEART : I_HEART_O, bs, fav) && t) toggleFav(*t);
    ImGui::SetCursorScreenPos({bx + bs + gap, by + (ps - bs) / 2});
    if (iconBtn("mprev", I_PREV, bs)) { if (posMs() > 3000) seekMs(0); else step(-1); }
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2, by});
    if (playBtn("mplay", ps, isPlaying() || g_loading, col(1, 1, 1), col(0, 0, 0))) togglePlay();
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("mnext", I_NEXT, bs)) step(1);
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 3 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("mrep", I_REPEAT1, bs, g_repeat)) toggleRepeat();
    ImGui::SetItemTooltip("Repeat song");

    // volume : molette n'importe où sur le mini-lecteur
    if (float wh = ImGui::GetIO().MouseWheel; wh != 0 && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        g_set.vol = std::clamp(g_set.vol + wh * 0.05f, 0.f, 1.f);
        setVolume(); saveSettings();
    }

    // paroles sous le lecteur : ligne précédente, ligne chantée (karaoké), ligne suivante
    if (g_miniLyrics) {
        float ly = o.y + 164 * S, cx = o.x + sz.x * 0.5f, mw = sz.x - pad * 2;
        dl->AddLine({o.x + pad, ly - 6 * S}, {right, ly - 6 * S}, col(1, 1, 1, 0.08f));
        if (!t) { centeredLine(dl, cx, ly + 40 * S, mw, "Play a song", g_bold, 15, col(1, 1, 1, 0.5f), 0, 0); return; }
        ensureLyrics(*t);
        if (g_lyrState != 2) {
            const char* m = g_lyrState == 1 ? "Loading lyrics..." : g_lyrState == 4 ? "AI is writing the lyrics..." : "No lyrics for this song";
            centeredLine(dl, cx, ly + 40 * S, mw, m, g_bold, 15, col(1, 1, 1, 0.5f), 0, 0);
            return;
        }
        double pos = posMs() + g_lyrOff[t->uri];
        int cur = -1;
        if (g_lyrSynced) for (int i = 0; i < (int)g_lyr.size(); i++) if (g_lyr[i].t <= pos + 120) cur = i;
        auto line = [&](int i) { return i >= 0 && i < (int)g_lyr.size() ? (g_lyr[i].w.empty() ? std::string(u8"♪") : g_lyr[i].w) : std::string(); };
        float fill = 0;
        if (cur >= 0) {
            int end = cur + 1 < (int)g_lyr.size() ? g_lyr[cur + 1].t : g_lyr[cur].t + 4000;
            fill = std::clamp((float)((pos - g_lyr[cur].t) / std::max(1, std::min(end - g_lyr[cur].t, 8000))), 0.f, 1.f);
        }
        if (!g_lyrSynced) cur = 0;
        ImVec4 a4 = acc();
        centeredLine(dl, cx, ly + 4 * S, mw, line(cur - 1), ImGui::GetFont(), 14, col(1, 1, 1, 0.35f), 0, 0);
        if (g_set.neon > 0 && cur >= 0) glow(dl, {cx, ly + 50 * S}, mw * 0.35f, a4, 0.18f * g_set.neon);
        if (g_lyrSynced && cur >= 0 && g_set.lyricsStyle) {  // avec l'effet choisi ; phrase longue : plus petite, puis coupée
            std::string l = line(cur);
            float fs = 19 * S * g_set.textScale, w = g_bold->CalcTextSizeA(fs, FLT_MAX, 0, l.c_str()).x, r = std::clamp(mw / std::max(w, 1.f), 0.6f, 1.f);
            fs *= r; w *= r;
            ImVec2 p{cx - std::min(w, mw) * 0.5f, ly + 36 * S + 19 * S * (1 - r) * 0.5f};
            dl->PushClipRect({cx - mw * 0.5f, ly}, {cx + mw * 0.5f, ly + 74 * S}, true);
            sungText(dl, g_bold, fs, p, l.c_str(), l.c_str() + l.size(), w, fs * 1.3f, w * fill, g_set.lyricsStyle, 1, cur, S * 0.7f, a4, {1, 1, 1, 1}, true);
            dl->PopClipRect();
        } else centeredLine(dl, cx, ly + 36 * S, mw, cur >= 0 ? line(cur) : std::string(u8"• • •"), g_bold, 19, col(1, 1, 1, 0.45f), col(1, 1, 1), g_lyrSynced ? fill : 1);
        centeredLine(dl, cx, ly + 74 * S, mw, line(cur + 1), ImGui::GetFont(), 14, col(1, 1, 1, 0.35f), 0, 0);
    }
}

static void toggleMini();
static void toggleFull() {  // lecteur plein écran ; Échap ou F11 pour sortir
    if (g_mini) toggleMini();
    g_full = !g_full;
    plat::setFullscreen(g_full);
}

// Mode vinyle : la pochette au centre d'un disque qui tourne, un bras qui avance avec le titre ; au changement de titre, on change de disque.
static void vinylDisc(ImDrawList* dl, ImVec2 c, float R, const std::string& img, float ang, float alpha) {
    if (alpha <= 0.01f) return;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * alpha);
    ImVec4 a = acc();
    for (int i = 1; i <= 6; i++) dl->AddCircleFilled(c + ImVec2{0, i * 3.f * S}, R + i * 2.5f * S, col(0, 0, 0, 0.09f), 96);  // ombre
    dl->AddCircleFilled(c, R, ImGui::GetColorU32(ImVec4{0.025f + a.x * 0.03f, 0.025f + a.y * 0.03f, 0.025f + a.z * 0.03f, 1}), 128);
    float lab = R * 0.56f;
    for (float r = lab + 5 * S; r < R - 3 * S; r += 3.5f * S) {  // sillons, avec des plages plus lisses entre les morceaux
        bool gap = std::fmod((r - lab) / (R - lab), 0.27f) < 0.02f;
        dl->AddCircle(c, r, gap ? col(0, 0, 0, 0.7f) : col(1, 1, 1, 0.035f + 0.02f * hash2((int)(r / S), 5)), 96, gap ? 3 * S : 1 * S);
    }
    ImDrawListFlags old = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;  // tranches collées : sans bords adoucis, sinon on voit les jointures
    for (float base : {-0.75f, 2.39f}) for (int j = -8; j < 8; j++) {  // reflets de la lampe : ils restent en place pendant que le disque tourne
        float u = 1 - std::fabs(j + 0.5f) / 8, a0 = base + j * 0.055f, a1 = a0 + 0.055f;
        dl->AddTriangleFilled(c, c + ImVec2{cosf(a0), sinf(a0)} * (R - 2 * S), c + ImVec2{cosf(a1), sinf(a1)} * (R - 2 * S), col(1, 1, 1, 0.13f * u * u));
    }
    dl->Flags = old;
    dl->AddCircle(c, R - 0.5f * S, col(1, 1, 1, 0.14f), 128, 1.2f * S);
    ImTextureID tx = img.empty() ? 0 : tex(hiRes(img), 1280);
    if (!tx && !img.empty()) tx = tex(img, 300);
    if (tx) {  // étiquette : la pochette, tournée par ses coordonnées de texture
        const int N = 96;
        ImU32 white = ImGui::GetColorU32(ImVec4{1, 1, 1, 1});
        dl->PushTexture(tx);
        dl->PrimReserve(N * 3, N + 1);
        ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
        for (int k = 0; k < N; k++) { dl->PrimWriteIdx(i0); dl->PrimWriteIdx((ImDrawIdx)(i0 + 1 + k)); dl->PrimWriteIdx((ImDrawIdx)(i0 + 1 + (k + 1) % N)); }
        dl->PrimWriteVtx(c, {0.5f, 0.5f}, white);
        for (int k = 0; k < N; k++) {
            float t = k * 6.28318f / N;
            dl->PrimWriteVtx(c + ImVec2{cosf(t), sinf(t)} * lab, {0.5f + 0.5f * cosf(t - ang), 0.5f + 0.5f * sinf(t - ang)}, white);
        }
        dl->PopTexture();
    } else {
        dl->AddCircleFilled(c, lab, accU(), 96);
        iconAt(dl, c + ImVec2{cosf(ang), sinf(ang)} * (lab * 0.5f), I_NOTE, lab * 0.35f, col(0, 0, 0, 0.6f));
    }
    dl->AddCircle(c, lab, col(0, 0, 0, 0.75f), 96, 3 * S);
    dl->AddCircleFilled(c, R * 0.035f, col(0.03f, 0.03f, 0.03f), 32);  // trou central
    dl->AddCircle(c, R * 0.035f, col(1, 1, 1, 0.35f), 32, 1.2f * S);
    ImGui::PopStyleVar();
}
static void vinylPlayer(ImDrawList* dl, ImVec2 c, float R, const Track* t) {
    static std::string uri, img, oldImg;
    static double swapT = -10;
    static float ang = 0;
    if (std::string u = t ? t->uri : ""; u != uri) { if (!uri.empty()) swapT = now(); oldImg = img; uri = u; }  // pas d'échange pour le tout premier disque
    img = t ? t->image : "";
    float s = g_set.animations ? (float)std::clamp((now() - swapT) / 1.1, 0.0, 1.0) : 1.f;  // 0 à 1 : l'ancien part, le nouveau arrive
    float spin = animTo(ImGui::GetID("##spin"), isPlaying() ? 1.f : 0.f, 2.5f);  // le plateau met un instant à démarrer et à s'arrêter
    if (g_set.animations && (spin > 0 || s < 1)) { ang = std::fmod(ang + std::min(ImGui::GetIO().DeltaTime, 0.1f) * 2.2f * spin, 6.28318f); g_anim = true; }
    auto ease = [](float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3 - 2 * x); };
    float out = ease(s / 0.5f), in = ease((s - 0.4f) / 0.6f);
    dl->AddCircle(c, R * 0.98f, col(1, 1, 1, 0.05f), 96, 2 * S);  // le plateau, visible entre deux disques
    if (s < 0.5f) vinylDisc(dl, c - ImVec2{R * 0.9f * out, 0}, R, oldImg, ang, 1 - out);
    vinylDisc(dl, c - ImVec2{R * 0.9f * (1 - in), 0}, R, img, ang, in);

    // bras : pivot en haut à droite ; la pointe va du bord du disque vers l'étiquette, et se range en pause
    ImVec2 pv = c + ImVec2{R * 1.02f, -R * 0.92f};
    float D = std::hypot(c.x - pv.x, c.y - pv.y), L = R * 1.25f;
    float prog = (float)std::clamp(posMs() / std::max(durMs(), 1.0), 0.0, 1.0), r = R * (0.95f - 0.35f * prog);
    float A = isPlaying() && s >= 1 ? acosf(std::clamp((D * D + L * L - r * r) / (2 * D * L), -1.f, 1.f)) : 0.95f;
    ImGuiID aid = ImGui::GetID("##arm");
    A = animTo(aid, A * 100, 4) / 100;  // x100 : animTo s'arrête à 0,01 près
    float th = atan2f(c.y - pv.y, c.x - pv.x) - A;
    ImVec2 d{cosf(th), sinf(th)}, n{-d.y, d.x}, tip = pv + d * L, sh{3 * S, 6 * S};
    float w = std::max(3 * S, R * 0.022f), hw = R * 0.045f, hl = R * 0.15f;
    ImVec2 back = pv - d * (R * 0.2f);
    dl->AddLine(back + sh, tip + sh, col(0, 0, 0, 0.35f), w * 1.4f);
    dl->AddCircleFilled(pv + sh, R * 0.12f, col(0, 0, 0, 0.35f), 48);
    dl->AddCircleFilled(pv, R * 0.12f, col(0.13f, 0.13f, 0.14f), 48);
    dl->AddCircle(pv, R * 0.12f, col(1, 1, 1, 0.18f), 48, 1.2f * S);
    dl->AddLine(back, tip - d * hl * 0.8f, col(0.78f, 0.78f, 0.8f), w);
    dl->AddLine(back - d * (R * 0.05f), back + d * (R * 0.05f), col(0.3f, 0.3f, 0.32f), w * 3.2f);  // contrepoids
    ImVec2 h0 = tip - d * hl;
    dl->AddQuadFilled(h0 - n * hw * 0.7f, h0 + n * hw * 0.7f, tip + n * hw, tip - n * hw, col(0.9f, 0.9f, 0.92f));  // tête de lecture
    dl->AddCircleFilled(tip - d * hl * 0.25f, 2.5f * S, accU(), 16);
    dl->AddCircleFilled(pv, R * 0.05f, col(0.8f, 0.8f, 0.82f), 32);
}

// Lecteur plein écran façon Apple Music : la pochette en grand, collée à gauche, qui fond vers la droite ;
// titre et commandes par-dessus son bas ; paroles synchronisées à droite.
static void fullPlayer(ImGuiViewport* vp) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = vp->Pos, sz = vp->Size;
    Track* t = current();
    bool portrait = sz.y > sz.x * 1.1f;  // écran vertical : pochette en haut, paroles au milieu, commandes en bas
    bool lyr = portrait || sz.x > 1000 * S;
    float cs = portrait ? sz.x : lyr ? sz.y : std::min(sz.y, sz.x);  // toute la largeur / toute la hauteur
    ImVec2 ca{o.x, portrait ? o.y : o.y + (sz.y - cs) * 0.5f};
    // fond ASCII : tout flotte au-dessus de la scène (pochette en carte, paroles sur un panneau sombre) au lieu de la pochette géante
    bool floating = g_set.bg >= 10 || g_set.vinyl;
    float colW = sz.x * 0.4f, fcs = portrait ? std::min({sz.x * 0.58f, sz.y * 0.3f, 520 * S}) : std::min({colW * 0.72f, sz.y * 0.46f, 520 * S});
    ImVec2 fca = portrait ? ImVec2{o.x + (sz.x - fcs) * 0.5f, o.y + 80 * S}  // écran vertical : carte centrée en haut
                          : ImVec2{o.x + (colW - fcs) * 0.5f + 24 * S, o.y + (sz.y - fcs - 300 * S) * 0.5f};

    if (g_set.vinyl) {
        glow(dl, fca + ImVec2{fcs, fcs} * 0.5f, fcs * 0.95f, acc(), 0.3f);
        vinylPlayer(dl, fca + ImVec2{fcs, fcs} * 0.5f, fcs * 0.5f, t);
    } else if (floating) {
        float k = animTo(ImGui::GetID("##fcov"), isPlaying() || !t ? 1.f : 0.92f, 4);  // la carte « respire » : un peu plus petite en pause
        float r = 22 * S, grow = (1 - k) * fcs * 0.5f;
        ImVec2 a = fca + ImVec2{grow, grow}, b = fca + ImVec2{fcs - grow, fcs - grow};
        ImVec4 ac = acc();
        glow(dl, (a + b) * 0.5f, fcs * 0.9f, ac, 0.35f);  // halo de la couleur d'accent derrière la carte
        for (int i = 1; i <= 6; i++) dl->AddRectFilled(a + ImVec2{0, i * 4.f * S}, b + ImVec2{0, i * 5.f * S}, col(0, 0, 0, 0.07f), r + i * 3 * S);
        ImTextureID ftx = t ? tex(hiRes(t->image), 1280) : 0;
        if (!ftx && t) ftx = tex(t->image, 300);
        if (ftx) dl->AddImageRounded(ftx, a, b, {0, 0}, {1, 1}, IM_COL32_WHITE, r);
        else coverAt(dl, "icon:", "", a, b.x - a.x, r);
        dl->AddRect(a, b, col(1, 1, 1, 0.12f), r, 0, 1 * S);
    } else {
    // la pochette en haute définition (la petite en attendant), puis un voile sombre en bas pour lire le titre et les commandes
    float k = animTo(ImGui::GetID("##fcov"), isPlaying() || !t ? 1.f : 0.6f, 4);  // s'assombrit un peu en pause
    ImTextureID tx = t ? tex(hiRes(t->image), 1280) : 0;
    if (!tx && t) tx = tex(t->image, 300);  // en cours de chargement, ou pas de grande version (lien refusé)
    if (tx) imageFade(dl, tx, ca, ca + ImVec2{cs, cs}, portrait ? 0.55f : 0.4f, 0.4f + 0.6f * k, portrait);
    else coverAt(dl, "icon:", "", ca + ImVec2{cs * 0.25f, cs * 0.25f}, cs * 0.4f, 24 * S);
    float sh = sz.y * (portrait ? 0.4f : 0.55f);  // plus sombre en bas, là où sont le titre et les commandes
    dl->AddRectFilledMultiColor({o.x, o.y + sz.y - sh}, {o.x + sz.x, o.y + sz.y}, col(0, 0, 0, 0), col(0, 0, 0, 0), col(0, 0, 0, 0.3f), col(0, 0, 0, 0.88f));
    }

    // en haut à gauche : quitter le plein écran (sur un rond sombre, lisible sur n'importe quelle pochette)
    dl->AddCircleFilled(o + ImVec2{38 * S, 36 * S}, 20 * S, col(0, 0, 0, 0.35f), 32);
    ImGui::SetCursorScreenPos(o + ImVec2{20 * S, 18 * S});
    if (iconBtn("fexit", I_MINI, 36 * S)) toggleFull();
    ImGui::SetItemTooltip("Exit full screen (Esc)");
    dl->AddCircleFilled(o + ImVec2{84 * S, 36 * S}, 20 * S, col(0, 0, 0, 0.35f), 32);
    ImGui::SetCursorScreenPos(o + ImVec2{66 * S, 18 * S});
    if (iconBtn("fvinyl", I_NOTE, 36 * S, g_set.vinyl)) { g_set.vinyl = !g_set.vinyl; saveSettings(); }
    ImGui::SetItemTooltip(g_set.vinyl ? "Back to the cover" : "Vinyl mode");

    // titre, artiste, favori, progression, commandes, volume : en bas à gauche, sur la pochette
    float cw = portrait ? std::min(sz.x - 96 * S, 620 * S) : std::min(cs * 0.72f, 560 * S), x0 = portrait ? o.x + (sz.x - cw) / 2 : o.x + 48 * S, cx = x0 + cw / 2;
    float ty = o.y + sz.y - 290 * S;
    if (floating && !portrait) { cw = fcs; x0 = fca.x; cx = x0 + cw / 2; ty = fca.y + fcs + 34 * S; }  // sous la carte, même largeur
    textAt(dl, {x0, ty}, cw - 48 * S, col(1, 1, 1), t ? t->title : "Glass", g_bold, 30);
    textAt(dl, {x0, ty + 40 * S}, cw - 48 * S, col(1, 1, 1, 0.7f), t ? t->artist : "Nothing playing", nullptr, 19);
    ImGui::SetCursorScreenPos({x0 + cw - 40 * S, ty + 8 * S});
    bool fav = t && isFav(t->uri);
    if (iconBtn("ffav", fav ? I_HEART : I_HEART_O, 40 * S, fav) && t) toggleFav(*t);

    static float sv = 0;
    static bool drag = false;
    double dur = durMs();
    if (!drag) sv = (float)posMs();
    float py = ty + 84 * S;
    ImGui::SetCursorScreenPos({x0, py});
    bool rel = scrub("##fseek", &sv, (float)std::max(dur, 1.0), cw);
    drag = ImGui::IsItemActive();
    if (rel && t) seekMs(sv);
    std::string a1 = g_loading && t ? "..." : fmtTime(sv), a2 = "-" + fmtTime(std::max(0.0, dur - sv));
    float fs = 13 * S * g_set.textScale;
    dl->AddText(ImGui::GetFont(), fs, {x0, py + 20 * S}, col(1, 1, 1, 0.6f), a1.c_str());
    dl->AddText(ImGui::GetFont(), fs, {x0 + cw - ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, a2.c_str()).x, py + 20 * S}, col(1, 1, 1, 0.6f), a2.c_str());

    float ps = 66 * S, bs = 44 * S, gap = 18 * S, row = bs * 4 + ps + gap * 4, bx = cx - row / 2, by = py + 44 * S;
    ImGui::SetCursorScreenPos({bx, by + (ps - bs) / 2});
    if (shuffleBtn("fshuf", bs)) toggleShuffle();
    ImGui::SetCursorScreenPos({bx + bs + gap, by + (ps - bs) / 2});
    if (iconBtn("fprev", I_PREV, bs)) { if (posMs() > 3000) seekMs(0); else step(-1); }
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2, by});
    if (playBtn("fplay", ps, isPlaying() || g_loading, col(1, 1, 1), col(0, 0, 0))) togglePlay();
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 2 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("fnext", I_NEXT, bs)) step(1);
    ImGui::SetCursorScreenPos({bx + (bs + gap) * 3 + ps + gap, by + (ps - bs) / 2});
    if (iconBtn("frep", I_REPEAT1, bs, g_repeat)) toggleRepeat();

    float vy = by + ps + 24 * S, vw = cw * 0.6f;
    iconAt(dl, {cx - vw / 2 - 18 * S, vy + 8 * S}, I_VOL, 15 * S, col(1, 1, 1, 0.7f));
    ImGui::SetCursorScreenPos({cx - vw / 2, vy});
    float old = g_set.vol;
    if (scrub("##fvol", &g_set.vol, 1, vw, 0.05f)) saveSettings();
    if (g_set.vol != old) setVolume();

    // paroles à droite, synchronisées (la vue paroles de Glass, sans son en-tête)
    if (lyr) {  // à droite, ou (écran vertical) entre la pochette et les commandes
        float lx = portrait ? x0 : o.x + std::max(cs * 0.88f, sz.x * 0.52f);  // là où la pochette s'est presque effacée
        float ly = portrait ? o.y + cs * 0.72f : o.y + 60 * S, lw = portrait ? cw : o.x + sz.x - 60 * S - lx, lh = portrait ? ty - 40 * S - ly : sz.y - 120 * S;
        if (floating) {  // panneau sombre arrondi sous les paroles : lisibles sur n'importe quelle scène
            if (portrait) { lx = x0; ly = fca.y + fcs + 60 * S; lw = cw; lh = ty - 50 * S - ly; }  // entre la carte et les commandes
            else { lx = o.x + colW + 70 * S; ly = o.y + 70 * S; lw = sz.x - colW - 150 * S; lh = sz.y - 140 * S; }
            ImVec2 pa{lx - 36 * S, ly - 26 * S}, pb{lx + lw + 36 * S, ly + lh + 26 * S};
            dl->AddRectFilled(pa, pb, col(0, 0, 0, 0.5f), 30 * S);
            dl->AddRect(pa, pb, col(1, 1, 1, 0.07f), 30 * S, 0, 1 * S);
        }
        ImGui::SetCursorScreenPos({lx, ly});
        if (lh > 120 * S) ImGui::BeginChild("fulllyr", {lw, lh}, 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        else { lyr = false; }
    }
    if (lyr) {
        lyricsView(false);
        ImGui::EndChild();
    }
}

static bool g_spooky = false;  // période d'Halloween : fenêtres des nouveautés en orange, avec des citrouilles
static ImVec4 newsAcc() { return g_spooky ? ImVec4{1.f, 0.5f, 0.05f, 1} : acc(); }

// Notes de version (texte des versions GitHub) : 1re ligne = titre, « ## New / Improved / Fixed » = sections, « - » = puces.
static void notesText(const std::string& notes) {
    std::istringstream in(notes);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool first = true;
    for (std::string l; std::getline(in, l);) {
        if (l.empty()) continue;
        if (first) { first = false; ImGui::PushFont(g_bold, 17); ImGui::TextWrapped("%s", l.c_str()); ImGui::PopFont(); ImGui::Spacing(); continue; }
        if (l.rfind("## ", 0) == 0) {  // section : pastille colorée
            std::string name = l.substr(3);
            ImVec4 c = name == "Fixed" ? ImVec4{1.f, 0.55f, 0.35f, 1} : name == "Improved" ? ImVec4{0.35f, 0.75f, 1.f, 1} : newsAcc();
            ImGui::Dummy({0, 6 * S});
            ImVec2 p = ImGui::GetCursorScreenPos(), ts = g_bold->CalcTextSizeA(12 * S, FLT_MAX, 0, name.c_str());
            dl->AddRectFilled(p, p + ImVec2{ts.x + 20 * S, 22 * S}, ImGui::GetColorU32(ImVec4{c.x, c.y, c.z, 0.22f}), 11 * S);
            dl->AddText(g_bold, 12 * S, p + ImVec2{10 * S, 11 * S - ts.y * 0.5f}, ImGui::GetColorU32(c), name.c_str());
            ImGui::Dummy({ts.x + 20 * S, 26 * S});
            continue;
        }
        bool bullet = l.rfind("- ", 0) == 0 || l.rfind("* ", 0) == 0;
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (bullet) dl->AddCircleFilled(p + ImVec2{6 * S, ImGui::GetTextLineHeight() * 0.5f + 1 * S}, 3 * S, ImGui::GetColorU32(newsAcc()));
        ImGui::Indent(18 * S);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1, 1, 1, bullet ? 0.88f : 0.7f});
        ImGui::TextWrapped("%s", l.c_str() + (bullet ? 2 : 0));
        ImGui::PopStyleColor();
        ImGui::Unindent(18 * S);
        ImGui::Dummy({0, 2 * S});
    }
}

// Fenêtre des nouveautés / de la mise à jour : bandeau aux couleurs du thème, notes, bouton principal.
static bool newsWindow(const char* id, const char* heading, const std::string& sub, const std::string& notes, const char* primary, const char* secondary, bool& primaryClicked, int nav = 0) {  // nav : version affichée, pour voir les plus anciennes
    primaryClicked = false;
    ImGui::SetNextWindowSize({560 * S, 0});
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});  // ouverte pendant que Glass est réduit : sinon collée en haut à gauche
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18 * S);
    bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar(2);
    if (!open) return false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    float hh = 96 * S;
    ImVec4 a = newsAcc();
    // bandeau : dégradé de l'accent, halo, logo (Halloween : nuit violette et citrouilles)
    ImU32 sky = g_spooky ? col(0.14f, 0.04f, 0.2f) : ImGui::GetColorU32(ImVec4{a.x * 0.35f, a.y * 0.35f, a.z * 0.35f, 1});
    dl->AddRectFilled(p, p + ImVec2{sz.x, hh}, sky, 18 * S, ImDrawFlags_RoundCornersTop);
    dl->PushClipRect(p, p + ImVec2{sz.x, hh}, true);
    glow(dl, p + ImVec2{sz.x * 0.85f, hh * 0.2f}, hh * 1.6f, a, g_spooky ? 0.4f : 0.55f);
    glow(dl, p + ImVec2{sz.x * 0.15f, hh}, hh * 1.2f, ImVec4{0.55f, 0.3f, 1.f, 1}, 0.35f);
    if (g_spooky) {
        float k = (float)ImGui::GetTime();  // elles se balancent un peu
        pumpkin(dl, p + ImVec2{sz.x - 152 * S, hh * 0.36f}, 10 * S, 0.3f + sinf(k * 1.3f) * 0.12f, true);
        pumpkin(dl, p + ImVec2{sz.x - 108 * S, hh * 0.7f}, 17 * S, -0.2f + sinf(k * 1.1f + 1) * 0.1f, true);
        pumpkin(dl, p + ImVec2{sz.x - 54 * S, hh * 0.6f}, 27 * S, 0.1f + sinf(k * 0.9f + 2) * 0.08f, true);
        g_animBg = true;
    }
    dl->PopClipRect();
    if (ImTextureID logo = tex(logoSrc(), 64)) dl->AddImageRounded(logo, p + ImVec2{24 * S, hh * 0.5f - 24 * S}, p + ImVec2{72 * S, hh * 0.5f + 24 * S}, {0, 0}, {1, 1}, IM_COL32_WHITE, 12 * S);
    dl->AddText(g_bold, 24 * S, p + ImVec2{88 * S, hh * 0.5f - 26 * S}, IM_COL32_WHITE, heading);
    dl->AddText(ImGui::GetFont(), 14 * S, p + ImVec2{88 * S, hh * 0.5f + 4 * S}, col(1, 1, 1, 0.7f), sub.c_str());
    ImGui::Dummy({sz.x, hh + 14 * S});
    // notes
    ImGui::SetCursorPosX(24 * S);
    ImGui::BeginChild("notes", {sz.x - 48 * S, std::min(340 * S, ImGui::GetTextLineHeightWithSpacing() * 15)}, 0, ImGuiWindowFlags_NoBackground);
    notesText(notes.empty() ? "No release notes for this version." : notes);
    ImGui::EndChild();
    // boutons
    ImGui::Dummy({0, 10 * S});
    if (nav) {  // journal : versions précédentes / suivantes
        ImGui::SetCursorPosX(24 * S);
        ImGui::BeginDisabled(nav <= 1);
        if (ImGui::Button("< Older", {100 * S, 38 * S})) showNews(nav - 1);
        ImGui::EndDisabled();
        ImGui::SameLine(0, 8 * S);
        ImGui::BeginDisabled(nav >= std::max(GLASS_VERSION, g_update.version));
        if (ImGui::Button("Newer >", {100 * S, 38 * S})) showNews(nav + 1);
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    float bw = 170 * S, sw = secondary ? 110 * S : 0, x = sz.x - 24 * S - bw - (secondary ? sw + 10 * S : 0);
    ImGui::SetCursorPosX(x);
    if (secondary) { if (ImGui::Button(secondary, {sw, 38 * S})) ImGui::CloseCurrentPopup(); ImGui::SameLine(0, 10 * S); }
    ImGui::PushStyleColor(ImGuiCol_Button, a);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{std::min(1.f, a.x * 1.15f), std::min(1.f, a.y * 1.15f), std::min(1.f, a.z * 1.15f), 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, scale(a, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0, 0, 0, 0.9f});
    ImGui::PushFont(g_bold, 15);
    if (ImGui::Button(primary, {bw, 38 * S})) { primaryClicked = true; ImGui::CloseCurrentPopup(); }
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    ImGui::Dummy({0, 14 * S});
    ImGui::EndPopup();
    return true;
}

// Fenêtres « Personnaliser » et « Nouvelle playlist ».
// Fenêtre de dialogue au style de Glass : centrée, arrondie, aérée, titre en gras (pas la barre de titre bleue d'ImGui).
static bool beginDialog(const char* name, float w) {
    ImGui::SetNextWindowSize({w * S, 0});
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {24 * S, 22 * S});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1, 1, 1, 0.1f});
    bool open = ImGui::BeginPopupModal(name, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (open) {
        glassSheen(18 * S);
        ImGui::PushFont(g_bold, 20); const char* e = strstr(name, "##"); ImGui::TextUnformatted(name, e ? e : nullptr); ImGui::PopFont();
        ImGui::Dummy({0, 6 * S});
    }
    return open;
}

// ---------- recherche rapide (Ctrl+K) : titres, listes, artistes, thèmes, réglages et actions, tout au clavier ----------
struct Hit { int rank; std::string title, sub, kind, image, uri; const char* icon; ImVec4 dot; std::function<void()> go; };
static void quickHits(const std::string& q, std::vector<Hit>& out) {  // g_mx tenu
    out.clear();
    std::vector<std::string> words;
    std::stringstream ss(q);
    for (std::string w; ss >> w;) words.push_back(w);
    std::string lq = lower(q);
    auto add = [&](int base, const std::string& title, const std::string& sub, const char* kind, const std::string& more, auto&& fill) {
        for (auto& w : words) if (!hasI(title, w.c_str()) && !hasI(sub, w.c_str()) && !hasI(more, w.c_str())) return;
        std::string t = lower(title);
        int m = t == lq ? 0 : t.rfind(lq, 0) == 0 ? 1 : t.find(" " + lq) != std::string::npos ? 2 : t.find(lq) != std::string::npos ? 3 : 4;
        Hit h{m * 10 + base, title, sub, kind, "", "", nullptr, {0, 0, 0, 0}, nullptr};
        fill(h);
        out.push_back(std::move(h));
    };
    auto view = [](const char* v) { return [v] { g_view = v; g_lyricsOpen = false; }; };
    const struct { const char *name, *more, *icon; std::function<void()> go; } acts[] = {
        {isPlaying() ? "Pause" : "Play", "stop resume", isPlaying() ? I_PAUSE : I_PLAY, [] { togglePlay(); }},
        {"Next song", "skip", I_NEXT, [] { step(1); }},
        {"Previous song", "back", I_PREV, [] { step(-1); }},
        {"Shuffle", "random", I_SHUFFLE, [] { setShuffle(g_set.shuffle == 1 ? 0 : 1); }},
        {"Smart shuffle", "random suggestions recommended", I_SHUFFLE, [] { setShuffle(g_set.shuffle == 2 ? 0 : 2); }},
        {"Undo", "restore deleted removed cancel", I_BACK, [] { undoLast(); }},
        {g_set.vinyl ? "Vinyl mode: off" : "Vinyl mode: on", "record disc turntable full screen", I_NOTE, [] { g_set.vinyl = !g_set.vinyl; saveSettings(); if (g_set.vinyl && !g_full) toggleFull(); }},
        {"Like this song", "favorite heart", I_HEART, [] { if (g_has) toggleFav(g_cur); }},
        {"Home", "", I_HOME, view("home")},
        {"Lyrics", "words karaoke", I_LYRICS, [] { g_lyricsOpen = true; }},
        {"Queue", "next", I_QUEUE, view("queue")},
        {"Stats", "history top", I_STATS, view("stats")},
        {"Your Wrapped", "year recap", I_STATS, [] { openWrapped(); }},
        {"Full screen", "big player", I_EXPAND, [] { toggleFull(); }},
        {"Mini player", "small", I_MINI, [] { toggleMini(); }},
        {"New playlist", "create add", I_ADD, [] { g_pendingAdd.clear(); g_openNew = true; }},
        {"Settings", "options preferences", I_GEAR, view("settings")},
    };
    for (auto& a : acts) add(1, a.name, "", "Action", a.more, [&](Hit& h) { h.icon = a.icon; h.go = a.go; });
    for (auto& l : g_lists) if (!l.hidden)
        add(0, l.name, "", isAlbum(l.uri) ? "Album" : "Playlist", "", [&](Hit& h) { h.image = l.image; h.uri = l.uri; h.go = [u = l.uri] { g_view = u; g_lyricsOpen = false; }; });
    if (words.empty()) return;  // rien de tapé : les actions et tes listes
    auto go = [](const char* n) { return [n] { g_view = "settings"; g_lyricsOpen = false; g_goSection = n; }; };
    for (auto& p : kSetPages) add(2, p.name, "", "Settings", p.more, [&](Hit& h) { h.icon = p.icon; h.go = go(p.name); });
    for (auto& o : kSetOpts) if (strcmp(o.name, o.page)) add(2, o.name, o.page, "Setting", o.more, [&](Hit& h) { h.icon = I_GEAR; h.go = go(o.name); });
    for (const Theme& t : kThemes) add(2, t.name, "", "Theme", "theme", [&](Hit& h) { h.dot = {t.acc[0], t.acc[1], t.acc[2], 1}; h.go = [t] { applyTheme(t); saveSettings(); }; });
    for (auto& m : g_myThemes) add(2, m.name, "", "Theme", "theme", [&](Hit& h) { h.dot = {m.t.acc[0], m.t.acc[1], m.t.acc[2], 1}; h.go = [m] { applyTheme(m.t); g_set.wall = m.wall; saveSettings(); }; });
    for (auto& a : libraryArtists()) add(0, a.name, "", "Artist", "", [&](Hit& h) { h.icon = I_NOTE; h.go = [n = a.name] { openLibArtist(n); }; });
    std::set<std::string> seen;
    for (auto& l : g_lists) if (!l.hidden) for (auto& t : l.tracks) if (!seen.count(t.uri))
        add(1, t.title, t.artist, "Song", "", [&](Hit& h) {
            seen.insert(t.uri);
            h.image = t.image; h.uri = t.uri;
            h.go = [list = l.uri, uri = t.uri] {
                if (List* x = findList(list)) for (int i = 0; i < (int)x->tracks.size(); i++) if (x->tracks[i].uri == uri) { play(list, i); return; }
            };
        });
    std::stable_sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) { return a.rank < b.rank; });
    if (out.size() > 40) out.resize(40);
    Hit all{99, "Search \"" + q + "\" everywhere", "", "Search", "", "", I_SEARCH, {0, 0, 0, 0}, nullptr};
    all.go = [q] { snprintf(g_searchBuf, sizeof g_searchBuf, "%s", q.c_str()); g_view = "search"; g_lyricsOpen = false; updateSearch(); };
    out.push_back(std::move(all));
}

static void quickSearch() {
    static char q[128];
    static std::vector<Hit> hits;
    static int sel = 0;
    if (g_openQuick) { g_openQuick = false; q[0] = 0; sel = 0; quickHits("", hits); ImGui::OpenPopup("##quick"); }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize({std::min(600 * S, vp->Size.x - 40 * S), 0});
    ImGui::SetNextWindowPos({vp->GetCenter().x, vp->Pos.y + vp->Size.y * 0.16f}, ImGuiCond_Always, {0.5f, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18 * S);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14 * S, 14 * S});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1, 1, 1, 0.1f});
    bool open = ImGui::BeginPopupModal("##quick", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (!open) return;
    glassSheen(18 * S);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::PushFont(nullptr, 19);
    ImGui::SetNextItemWidth(-1);
    bool moved = false;
    if (ImGui::InputTextWithHint("##qq", "Play a song, open a playlist, change theme, find a setting...", q, sizeof q)) { sel = 0; moved = true; quickHits(q, hits); }
    ImGui::PopFont();
    int n = (int)hits.size(), dir = ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -1 : 0;
    if (dir && n) { sel = (sel + dir + n) % n; moved = true; }
    std::function<void()> go;
    if (n && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) go = hits[sel].go;
    float rh = 46 * S, isz = 34 * S;
    ImGui::Dummy({0, 2 * S});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::BeginChild("##qr", {0, std::min({(float)n, 8.f, std::max(2.f, vp->Size.y * 0.6f / rh)}) * rh}, 0, ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool mouse = ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0;  // une souris immobile ne vole pas la sélection
    for (int i = 0; i < n; i++) {
        const Hit& h = hits[i];
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        if (ImGui::InvisibleButton("##h", {w, rh})) go = h.go;
        if (ImGui::IsItemHovered() && mouse) sel = i;
        if (i == sel && moved) ImGui::SetScrollHereY(0.5f);
        if (ImGui::IsItemVisible()) {
            if (i == sel) dl->AddRectFilled(p, p + ImVec2{w, rh}, ImGui::GetColorU32(ImVec4{acc().x, acc().y, acc().z, 0.28f}), 10 * S);
            ImVec2 ip = p + ImVec2{8 * S, (rh - isz) / 2}, c = ip + ImVec2{isz / 2, isz / 2};
            if (h.dot.w > 0) dl->AddCircleFilled(c, 9 * S, ImGui::GetColorU32(h.dot));
            else if (h.icon) iconAt(dl, c, h.icon, 17 * S, col(1, 1, 1, 0.8f));
            else coverAt(dl, h.image, h.uri, ip, isz, 6 * S);
            float kw = ImGui::CalcTextSize(h.kind.c_str()).x, tx = isz + 20 * S, tw = w - tx - kw - 26 * S, th = ImGui::GetFontSize();
            if (h.sub.empty()) textAt(dl, p + ImVec2{tx, (rh - th) / 2}, tw, col(1, 1, 1), h.title);
            else { textAt(dl, p + ImVec2{tx, rh / 2 - th}, tw, col(1, 1, 1), h.title); textAt(dl, p + ImVec2{tx, rh / 2 + 1 * S}, tw, col(1, 1, 1, 0.55f), h.sub); }
            dl->AddText(p + ImVec2{w - kw - 12 * S, (rh - th) / 2}, col(1, 1, 1, 0.45f), h.kind.c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    bool outside = ImGui::IsMouseClicked(0) && !ImGui::IsWindowAppearing() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (go || outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (!go) return;
    std::string view = g_view;
    bool lyr = g_lyricsOpen, full = g_full;
    go();
    if (full && g_full && (g_view != view || g_lyricsOpen != lyr)) toggleFull();  // la page demandée est derrière le plein écran
}

static void dialogs() {
    static char name[128];
    quickSearch();
    if (g_openPerso) { ImGui::OpenPopup("Customize"); g_openPerso = false; if (List* l = findList(g_editUri)) snprintf(name, sizeof name, "%s", l->name.c_str()); }
    if (g_openNew) { ImGui::OpenPopup("New playlist"); g_openNew = false; snprintf(name, sizeof name, "My playlist"); }
    if (g_openUpdate) { ImGui::OpenPopup("Update"); g_openUpdate = false; }
    if (g_openCover) { ImGui::OpenPopup("Song cover"); g_openCover = false; }
    if (g_openRestore) { ImGui::OpenPopup("Restore this backup?"); g_openRestore = false; }
    if (beginDialog("Restore this backup?", 460)) {
        ImGui::TextWrapped("Backup of %s. Your current settings, playlists and history are replaced by the ones in this file, then Glass restarts.", jstr(g_restore, "date").c_str());
        ImGui::Dummy({0, 4 * S});
        ImGui::TextDisabled("Your current files are kept in a \"before-restore\" folder.");
        ImGui::Dummy({0, 6 * S});
        if (int r = dialogButtons("Restore and restart", "Cancel")) {
            if (r == 1) { if (stageRestore(g_restore)) plat::restart(); else g_status = "Couldn't write the files of this backup"; }
            g_restore = {};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (beginDialog("Song cover", 520)) {
        Track& t = g_coverTrack;
        float cs = 132 * S;
        ImVec2 p = ImGui::GetCursorScreenPos();
        coverAt(ImGui::GetWindowDrawList(), t.image, "", p, cs, 14 * S);
        ImGui::Dummy({cs, cs});
        ImGui::SameLine(0, 18 * S);
        ImGui::BeginGroup();
        ImGui::PushFont(g_bold, 17); ImGui::TextUnformatted(t.title.c_str()); ImGui::PopFont();
        ImGui::TextDisabled("%s", t.artist.c_str());
        ImGui::Dummy({0, 4 * S});
        if (ImGui::Button("Choose an image...##tc")) { g_pick = 8; g_pickUri = t.uri; }
        ImGui::SameLine();
        if (ImGui::Button("Search on COV")) plat::openUrl(covUrl(firstArtist(t.artist), t.album.empty() ? t.title : t.album));
        static char link[1024];
        float okw = 52 * S;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - okw - ImGui::GetStyle().ItemSpacing.x);
        bool enter = ImGui::InputTextWithHint("##tlink", "or paste an image link", link, sizeof link, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("OK##tc", {okw, 0}) || enter) && link[0]) {
            if (std::string u = pastedLink(link); u.empty()) g_status = "Paste an image link (https://...)";
            else { g_over["cover:" + t.uri] = {"", u}; saveOverrides(); t.image = u; applyTrackCovers(true); link[0] = 0; }
        }
        ImGui::EndGroup();
        ImGui::Dummy({0, 4 * S});
        ImGui::TextDisabled("On COV: click a cover, copy its link, paste it here.");
        bool over = g_over.count("cover:" + t.uri) > 0;
        if (over) {  // à gauche du pied : revenir à l'original
            ImGui::Dummy({0, 6 * S});
            if (ImGui::Button("Original cover", {0, 36 * S})) { g_over.erase("cover:" + t.uri); saveOverrides(); g_status = "Original cover on next list load"; }
            ImGui::SameLine();
        }
        if (dialogButtons("Done", nullptr)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (g_openNews) { ImGui::OpenPopup("What's new"); g_openNews = false; }
    bool go;
    newsWindow("Update", "Update available", "Glass " + std::to_string(g_update.version) + " is ready (you have " + std::to_string(GLASS_VERSION) + "). Glass restarts by itself.",
               g_update.notes, g_update.busy ? "Installing..." : "Install & restart", "Later", go);
    if (go && !g_update.busy) installUpdate();
    newsWindow("What's new", "What's new in Glass", "Version " + std::to_string(g_newsVersion), g_newsText, "Got it", nullptr, go, g_newsVersion);
    if (beginDialog("Customize", 540)) {
        List* l = findList(g_editUri);
        if (!l) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        float cs = 132 * S;
        ImVec2 p = ImGui::GetCursorScreenPos();
        coverAt(ImGui::GetWindowDrawList(), l->image, l->uri, p, cs, 14 * S);
        ImGui::Dummy({cs, cs});
        ImGui::SameLine(0, 18 * S);
        ImGui::BeginGroup();
        ImGui::TextDisabled("Name");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##name", name, sizeof name);
        ImGui::Dummy({0, 2 * S});
        ImGui::TextDisabled("Cover");
        if (ImGui::Button("Choose an image...")) { g_pick = 3; g_pickUri = l->uri; }
        ImGui::SameLine();
        if (ImGui::Button("Search on COV")) plat::openUrl(covUrl(l->tracks.empty() ? "" : firstArtist(l->tracks[0].artist), l->name));
        static char link[1024];
        float okw = 52 * S;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - okw - ImGui::GetStyle().ItemSpacing.x);
        bool enter = ImGui::InputTextWithHint("##plink", "or paste an image link", link, sizeof link, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("OK##pl", {okw, 0}) || enter) && link[0]) {
            if (std::string u = pastedLink(link); u.empty()) g_status = "Paste an image link (https://...)";
            else { l->image = u; if (l->own) saveMine(); else { g_over[l->uri].second = u; saveOverrides(); } link[0] = 0; }
        }
        ImGui::EndGroup();
        ImGui::Dummy({0, 4 * S});
        if (!l->own) ImGui::TextDisabled("Only changed in Glass: the original playlist stays as it is.");
        int b = 0;
        if (!l->own) {  // à gauche du pied : retour au nom et à la pochette d'origine
            ImGui::Dummy({0, 6 * S});
            if (ImGui::Button("Reset", {0, 36 * S})) { g_over.erase(l->uri); saveOverrides(); l->requested = false; g_status = "Original name and cover on next load"; }
            ImGui::SameLine();
        }
        b = dialogButtons("Save", "Cancel");
        if (b == 1 && name[0]) {
            l->name = name;
            if (l->own) saveMine();
            else { g_over[l->uri].first = name; saveOverrides(); }
            ImGui::CloseCurrentPopup();
        }
        if (b == 2) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (beginDialog("New playlist", 400)) {
        ImGui::TextDisabled("Playlist name");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool ok = ImGui::InputText("##nn", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue);
        int b = dialogButtons("Create", "Cancel");
        if ((b == 1 || ok) && name[0]) {
            List l{"glass:" + std::to_string(nowId()), name, g_pendingAdd.empty() ? "" : g_pendingAdd[0].image, g_pendingAdd};
            l.own = l.loaded = true;
            g_lists.push_back(l); saveMine();
            g_view = l.uri; g_lyricsOpen = false; g_pendingAdd.clear();
            ImGui::CloseCurrentPopup();
        }
        if (b == 2) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// Panneau de verre : ombre douce, voile, reflet dégradé en haut et bord supérieur qui « prend la lumière ».
static void glassPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
    for (int i = 1; i <= 4; i++) dl->AddRectFilled(a + ImVec2{0, i * 2.f * S}, b + ImVec2{0, i * 3.f * S}, col(0, 0, 0, 0.05f), r + i * 2 * S);
    dl->AddRectFilled(a, b, col(1, 1, 1, g_set.glass), r);
    float sh = std::min(90 * S, (b.y - a.y) * 0.5f);
    for (int i = 1; i <= 6; i++) dl->AddRectFilled(a, {b.x, a.y + sh * i / 6}, col(1, 1, 1, 0.009f), r, ImDrawFlags_RoundCornersTop);  // dégradé : plus clair en haut
    dl->AddRect(a, b, col(1, 1, 1, 0.07f), r, 0, 1 * S);
    dl->PushClipRect(a - ImVec2{2, 2}, {b.x + 2, a.y + r + 14 * S}, true);
    dl->AddRect(a, b, col(1, 1, 1, 0.16f), r, 0, 1 * S);
    dl->PopClipRect();
}

// ---------- Wrapped : ton année en histoire animée, plein écran, diapo par diapo ----------
enum WrSlide { WR_INTRO, WR_MINUTES, WR_GENRE, WR_ARTIST, WR_ARTISTS, WR_SONG, WR_SONGS, WR_HABITS, WR_DISCOVER, WR_SUMMARY };
static bool g_wrapped = false;
static Recap g_wr;                 // chiffres de l'année, figés à l'ouverture
static std::string g_wrYear;
static std::vector<int> g_wrSlides;
static int g_wrAt = 0;
static double g_wrT = 0;           // début de la diapo en cours
static std::vector<int> g_wrTrack; // titre à lancer pour chaque diapo (index dans "stats:wrsound"), -1 : la musique continue
static bool g_wrMusic = true;
static bool g_wrKeep = false;     // ouvert pendant une musique : on la laisse jouer (bouton « My music »)
static std::string g_wrSeek;       // titre qu'on vient de lancer : on saute au refrain dès qu'il joue
static double g_wrSeekT = 0;
// La musique suit l'histoire : chaque diapo qui a son titre le lance (s'il ne joue pas déjà).
static void wrSound() {  // g_mx tenu
    if (!g_wrMusic || g_wrKeep || g_wrAt >= (int)g_wrTrack.size() || g_wrTrack[g_wrAt] < 0) return;
    List* l = findList("stats:wrsound");
    int i = g_wrTrack[g_wrAt];
    if (!l || i >= (int)l->tracks.size() || (g_has && g_cur.uri == l->tracks[i].uri)) return;
    play("stats:wrsound", i);
    g_wrSeek = l->tracks[i].uri; g_wrSeekT = now();
}
static void openWrapped() {  // g_mx tenu
    long long nowS = nowId() / 1000;
    g_wr = recapSince(yearStart(nowS), nowS);
    if (!g_wr.plays) { g_status = "Nothing listened to this year yet"; return; }
    g_wrYear = dayName(nowS, "%Y");
    g_wrSlides = {WR_INTRO, WR_MINUTES, WR_GENRE, WR_ARTIST};
    if (g_wr.arts.size() >= 3) g_wrSlides.push_back(WR_ARTISTS);
    g_wrSlides.push_back(WR_SONG);
    if (g_wr.songs.size() >= 3) g_wrSlides.push_back(WR_SONGS);
    g_wrSlides.push_back(WR_HABITS);
    if (g_wr.fresh > 0) g_wrSlides.push_back(WR_DISCOVER);
    g_wrSlides.push_back(WR_SUMMARY);
    // les titres de l'histoire, dans une liste cachée : à la fin de l'un, le suivant enchaîne
    List snd{"stats:wrsound", "Wrapped " + g_wrYear};
    snd.hidden = snd.loaded = snd.requested = true;
    auto add = [&](const Play& x) {
        for (int i = 0; i < (int)snd.tracks.size(); i++) if (snd.tracks[i].uri == x.uri) return i;
        snd.tracks.push_back(Track{x.uri, x.title, x.artist, "", x.image, 0});
        return (int)snd.tracks.size() - 1;
    };
    // un titre différent par diapo. Ton artiste n°1 : son titre le plus écouté ; si c'est aussi ton titre de l'année,
    // il continue simplement sur la diapo du titre (sans repartir de zéro). Les autres : le titre le plus écouté pas encore pris.
    std::set<std::string> used;
    auto pick = [&](const std::string& artist, size_t from) -> const Play* {
        for (size_t i = from; i < g_wr.songs.size(); i++) {
            const Play& x = g_wr.songs[i].second.last;
            if (!used.count(x.uri) && (artist.empty() || firstArtist(x.artist) == artist)) { used.insert(x.uri); return &x; }
        }
        return nullptr;
    };
    std::map<int, const Play*> chosen;
    for (int kind : {WR_ARTIST, WR_SONG, WR_SONGS, WR_ARTISTS, WR_INTRO})
        if (std::find(g_wrSlides.begin(), g_wrSlides.end(), kind) != g_wrSlides.end()) {
            if (kind == WR_SONG) { chosen[kind] = &g_wr.songs[0].second.last; used.insert(g_wr.songs[0].second.last.uri); continue; }  // même titre : il continue
            chosen[kind] = kind == WR_SONGS ? pick("", 1) : kind == WR_ARTIST ? pick(g_wr.arts[0].first, 0)
                         : kind == WR_ARTISTS ? pick(g_wr.arts[1].first, 0) : pick("", 2);
        }
    // artiste n°1 et titre de l'année identiques : « Top artists » (entre les deux) le laisse jouer, sans couper ni le relancer
    if (chosen[WR_ARTIST] && chosen[WR_SONG] && chosen[WR_ARTIST]->uri == chosen[WR_SONG]->uri) chosen.erase(WR_ARTISTS);
    g_wrTrack.assign(g_wrSlides.size(), -1);
    for (size_t k = 0; k < g_wrSlides.size(); k++)
        if (auto it = chosen.find(g_wrSlides[k]); it != chosen.end() && it->second) g_wrTrack[k] = add(*it->second);
    for (size_t i = 0; i < std::min<size_t>(30, g_wr.songs.size()); i++) add(g_wr.songs[i].second.last);  // ensuite : ton top de l'année
    if (List* old = findList(snd.uri)) *old = std::move(snd); else g_lists.push_back(std::move(snd));
    g_wrAt = 0; g_wrT = now(); g_wrapped = true;
    g_wrKeep = isPlaying() || g_loading;  // tu écoutais déjà quelque chose : le Wrapped ne le remplace pas
    wrSound();
}
static ImVec4 hueShift(ImVec4 c, float dh, float sat, float val) {
    float h, s, v, r, g, b;
    ImGui::ColorConvertRGBtoHSV(c.x, c.y, c.z, h, s, v);
    ImGui::ColorConvertHSVtoRGB(fmodf(h + dh + 10, 1), std::max(s, 0.45f) * sat, val, r, g, b);
    return {r, g, b, 1};
}
// Texte centré, rétréci s'il est trop large.
static void ctext(ImDrawList* dl, ImFont* f, float size, float cx, float y, ImU32 c, const std::string& s, float maxW) {
    ImVec2 d = f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str());
    if (d.x > maxW && d.x > 0) { size *= maxW / d.x; d = f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str()); }
    dl->AddText(f, size, {cx - d.x / 2, y}, c, s.c_str());
}
static std::string fmtNum(long long n) {  // 12345 -> "12,345"
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ",");
    return s;
}
static void wrappedView(ImGuiViewport* vp) {
    const float DUR = 7;  // secondes par diapo
    ImGui::SetNextWindowPos(vp->Pos); ImGui::SetNextWindowSize(vp->Size); ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::Begin("##wrapped", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 P = vp->Pos, Z = vp->Size;
    float t = (float)(now() - g_wrT), cx = P.x + Z.x / 2, cy = P.y + Z.y / 2, W = std::min(Z.x - 80 * S, 760 * S);
    int n = (int)g_wrSlides.size(), kind = g_wrSlides[g_wrAt];
    bool last = g_wrAt == n - 1;
    g_anim = true;
    auto E = [&](float delay, float len = 0.6f) { float x = std::clamp((t - delay) / len, 0.f, 1.f); return 1 - (1 - x) * (1 - x) * (1 - x); };  // arrivée en douceur
    auto W4 = [](float a) { return col(1, 1, 1, a); };
    ImVec4 a4 = acc();

    // fond : dégradé de la couleur du thème, qui tourne d'une diapo à l'autre, et deux halos qui flottent
    ImVec4 c1 = hueShift(a4, 0.07f * g_wrAt, 1.f, 0.42f), c2 = hueShift(a4, 0.07f * g_wrAt + 0.3f, 0.9f, 0.22f), c3 = hueShift(a4, 0.07f * g_wrAt - 0.15f, 1.f, 0.10f);
    dl->AddRectFilledMultiColor(P, P + Z, ImGui::GetColorU32(c1), ImGui::GetColorU32(c2), ImGui::GetColorU32(c3), ImGui::GetColorU32(c3));
    float T = (float)now();
    glow(dl, {P.x + Z.x * (0.25f + 0.1f * sinf(T * 0.4f)), P.y + Z.y * (0.3f + 0.08f * cosf(T * 0.5f))}, Z.y * 0.7f, hueShift(a4, 0.07f * g_wrAt + 0.5f, 1, 1), 0.25f);
    glow(dl, {P.x + Z.x * (0.75f + 0.08f * cosf(T * 0.3f)), P.y + Z.y * (0.7f + 0.1f * sinf(T * 0.45f))}, Z.y * 0.6f, hueShift(a4, 0.07f * g_wrAt - 0.2f, 1, 1), 0.22f);

    // navigation : clic à gauche = retour, ailleurs = suivante ; flèches ; Échap ferme ; défilement auto
    ImGui::SetCursorScreenPos(P);
    ImGui::SetNextItemAllowOverlap();
    int go = 0;
    if (ImGui::InvisibleButton("##wrnav", Z)) go = ImGui::GetIO().MousePos.x < P.x + Z.x / 3 ? -1 : last ? 0 : 1;
    ImGuiIO& io = ImGui::GetIO();
    if (!io.KeyCtrl && !io.KeyAlt) {
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) go = 1;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) go = -1;
    }
    if (!last && t > DUR) go = 1;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    // barres de progression en haut, une par diapo
    {
        float y = P.y + 18 * S, x0 = P.x + 24 * S, x1 = P.x + Z.x - 120 * S, g = 6 * S, sw = (x1 - x0 - g * (n - 1)) / n;
        for (int i = 0; i < n; i++) {
            float f = i < g_wrAt ? 1 : i > g_wrAt ? 0 : last ? 1 : std::min(t / DUR, 1.f);
            ImVec2 a{x0 + (sw + g) * i, y};
            dl->AddRectFilled(a, a + ImVec2{sw, 4 * S}, W4(0.25f), 2 * S);
            if (f > 0) dl->AddRectFilled(a, a + ImVec2{sw * f, 4 * S}, W4(0.95f), 2 * S);
        }
        ImGui::SetCursorScreenPos({P.x + Z.x - 96 * S, P.y + 6 * S});
        if (ImGui::Button("Close", {80 * S, 28 * S})) close = true;
        ImGui::SetCursorScreenPos({P.x + Z.x - 96 * S, P.y + 40 * S});
        if (ImGui::Button(g_wrKeep ? "My music" : g_wrMusic ? "Music on" : "Music off", {80 * S, 28 * S})) {
            if (g_wrKeep) g_wrKeep = false, g_wrMusic = true;  // passe à la musique du Wrapped
            else g_wrMusic = !g_wrMusic;
            if (g_wrMusic) { wrSound(); if (g_has && !g_loading && !isPlaying()) togglePlay(); }  // rallumée : le titre en pause reprend
        }
        // coupée : on remet en pause tout ce qui démarre (un titre encore en chargement au moment du clic partirait sinon)
        if (!g_wrMusic && !g_wrKeep && isPlaying()) pausePlayback();
        // au refrain : vers le tiers du titre, dès qu'il joue et qu'on connaît sa durée (abandon après 10 s)
        if (!g_wrSeek.empty()) {
            if (now() - g_wrSeekT > 10 || (g_has && !g_loading && g_cur.uri != g_wrSeek)) g_wrSeek.clear();
            else if (g_has && g_cur.uri == g_wrSeek && isPlaying() && durMs() > 60000 && posMs() < 15000) { seekMs(durMs() / 3); g_wrSeek.clear(); }
        }
    }
    // flèches retour / suivante sur les côtés, en grands ronds discrets
    {
        float r = 26 * S;
        auto arrow = [&](const char* id, const char* icon, float x, bool on) {
            ImVec2 c{x, cy};
            ImGui::SetCursorScreenPos(c - ImVec2{r, r});
            ImGui::BeginDisabled(!on);
            bool hit = ImGui::InvisibleButton(id, {r * 2, r * 2});
            ImGui::EndDisabled();
            float a = !on ? 0.12f : ImGui::IsItemHovered() ? 0.32f : 0.18f;
            dl->AddCircleFilled(c, r, col(1, 1, 1, a), 40);
            iconAt(dl, c, icon, 22 * S, col(1, 1, 1, on ? 0.95f : 0.35f));
            return hit;
        };
        if (arrow("##wrback", I_BACK, P.x + 44 * S, g_wrAt > 0)) go = -1;
        if (arrow("##wrnext", I_FWD, P.x + Z.x - 44 * S, !last)) go = 1;
    }

    auto rise = [&](float e) { return (1 - e) * 30 * S; };  // le texte monte en apparaissant
    ImFont* R = ImGui::GetFont();
    switch (kind) {
    case WR_INTRO: {
        float e0 = E(0.2f), e1 = E(0.5f, 1.2f), e2 = E(1.4f), e3 = E(2.6f);
        ctext(dl, g_bold, 22 * S, cx, cy - 150 * S + rise(e0), ImGui::GetColorU32(ImVec4{1, 1, 1, e0}), "GLASS WRAPPED", W);
        ctext(dl, g_bold, (110 + 60 * e1) * S, cx, cy - 110 * S + rise(e1), W4(e1), g_wrYear, W);
        ctext(dl, R, 30 * S, cx, cy + 90 * S + rise(e2), W4(e2), "Your year in music", W);
        ctext(dl, R, 17 * S, cx, P.y + Z.y - 70 * S, W4(0.55f * e3), "Click or press -> to start", W);
        break;
    }
    case WR_MINUTES: {
        float e0 = E(0.2f), ec = E(0.7f, 2.2f), e2 = E(1.2f), e3 = E(3.0f);
        long long mins = g_wr.total / 60000;
        ctext(dl, R, 30 * S, cx, cy - 150 * S + rise(e0), W4(e0), "This year you listened to", W);
        ctext(dl, g_bold, 130 * S, cx, cy - 100 * S, W4(std::min(1.f, ec * 3)), fmtNum((long long)(mins * ec)), W);
        ctext(dl, g_bold, 34 * S, cx, cy + 50 * S + rise(e2), W4(e2), "minutes of music", W);
        std::string more = mins >= 1440 ? "That's " + std::to_string(mins / 1440) + " full days, from " + fmtNum(g_wr.plays) + " plays."
                                        : "That's " + std::to_string(mins / 60) + " hours, from " + fmtNum(g_wr.plays) + " plays.";
        ctext(dl, R, 24 * S, cx, cy + 120 * S + rise(e3), W4(0.8f * e3), more, W);
        break;
    }
    case WR_GENRE: {
        std::string g = topGenre(g_wr);
        float e0 = E(0.2f), e1 = E(0.9f, 0.9f), e2 = E(2.2f);
        ctext(dl, R, 30 * S, cx, cy - 130 * S + rise(e0), W4(e0), "Your top genre was", W);
        ctext(dl, g_bold, (70 + 30 * e1) * S, cx, cy - 70 * S + rise(e1), W4(e1), g.empty() ? "..." : g, W);
        ctext(dl, R, 24 * S, cx, cy + 80 * S + rise(e2), W4(0.8f * e2), "across " + fmtNum(g_wr.arts.size()) + " artists and " + fmtNum(g_wr.songs.size()) + " different songs", W);
        break;
    }
    case WR_ARTIST: {
        auto& [name, ag] = g_wr.arts[0];
        float e0 = E(0.2f), e1 = E(0.6f, 1.1f), e2 = E(1.5f), e3 = E(2.2f), r = 120 * S * (0.6f + 0.4f * e1);
        ctext(dl, R, 28 * S, cx, cy - 250 * S + rise(e0), W4(e0), "Your #1 artist", W);
        ImVec2 c{cx, cy - 60 * S};
        glow(dl, c, r * 2.2f, a4, 0.5f * e1);
        if (ImTextureID tx = tex(artistPic(name), 300)) dl->AddImageRounded(tx, c - ImVec2{r, r}, c + ImVec2{r, r}, {0, 0}, {1, 1}, W4(e1), r);
        else dl->AddCircleFilled(c, r, W4(0.12f * e1), 64);
        ctext(dl, g_bold, 60 * S, cx, cy + 80 * S + rise(e2), W4(e2), name, W);
        ctext(dl, R, 24 * S, cx, cy + 160 * S + rise(e3), W4(0.8f * e3), fmtNum(ag.ms / 60000) + " minutes together · " + fmtNum(ag.plays) + " plays", W);
        break;
    }
    case WR_ARTISTS: case WR_SONGS: {
        bool songs = kind == WR_SONGS;
        auto& v = songs ? g_wr.songs : g_wr.arts;
        int m = std::min(5, (int)v.size());
        float e0 = E(0.2f), rh = 84 * S, y0 = cy - rh * m / 2 + 20 * S, x0 = cx - W / 2;
        ctext(dl, g_bold, 44 * S, cx, y0 - 90 * S + rise(e0), W4(e0), songs ? "Your top songs" : "Your top artists", W);
        for (int i = 0; i < m; i++) {
            float e = E(0.7f + 0.35f * i), dx = (1 - e) * -80 * S, y = y0 + rh * i;
            ImVec2 q{x0 + dx, y};
            char rk[4]; snprintf(rk, sizeof rk, "%d", i + 1);
            dl->AddText(g_bold, 44 * S, q + ImVec2{0, 10 * S}, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, e}), rk);
            float ps = 64 * S, tx = 60 * S + ps + 20 * S;
            const Play& pl = v[i].second.last;
            if (songs) coverAt(dl, pl.image, "", q + ImVec2{60 * S, 0}, ps, 10 * S);
            else if (ImTextureID im = tex(artistPic(v[i].first), 96)) dl->AddImageRounded(im, q + ImVec2{60 * S, 0}, q + ImVec2{60 * S + ps, ps}, {0, 0}, {1, 1}, W4(e), ps / 2);
            else dl->AddCircleFilled(q + ImVec2{60 * S + ps / 2, ps / 2}, ps / 2, W4(0.12f * e), 32);
            textAt(dl, q + ImVec2{tx, songs ? 6 * S : 14 * S}, W - tx - 20 * S, W4(e), songs ? pl.title : v[i].first, g_bold, 28);
            std::string sub = songs ? pl.artist + " · " + fmtNum(v[i].second.plays) + " plays" : fmtNum(v[i].second.ms / 60000) + " minutes";
            textAt(dl, q + ImVec2{tx, songs ? 40 * S : 46 * S}, W - tx - 20 * S, W4(0.65f * e), sub);
        }
        break;
    }
    case WR_SONG: {
        const Play& pl = g_wr.songs[0].second.last;
        float e0 = E(0.2f), e1 = E(0.6f, 1.1f), e2 = E(1.5f), e3 = E(1.9f), e4 = E(2.5f), cs = 240 * S * (0.7f + 0.3f * e1);
        ctext(dl, R, 28 * S, cx, cy - 270 * S + rise(e0), W4(e0), "Your song of the year", W);
        ImVec2 c{cx, cy - 70 * S};
        glow(dl, c, cs * 1.6f, a4, 0.5f * e1);
        for (int i = 1; i <= 4; i++) dl->AddRectFilled(c - ImVec2{cs / 2, cs / 2 - i * 3 * S}, c + ImVec2{cs / 2, cs / 2 + i * 3 * S}, col(0, 0, 0, 0.08f * e1), 18 * S);
        coverAt(dl, pl.image, "", c - ImVec2{cs / 2, cs / 2}, cs, 18 * S);
        ctext(dl, g_bold, 48 * S, cx, cy + 75 * S + rise(e2), W4(e2), pl.title, W);
        ctext(dl, R, 26 * S, cx, cy + 135 * S + rise(e3), W4(0.75f * e3), pl.artist, W);
        ctext(dl, R, 22 * S, cx, cy + 185 * S + rise(e4), W4(0.7f * e4), "played " + fmtNum(g_wr.songs[0].second.plays) + " times this year", W);
        break;
    }
    case WR_HABITS: {
        float e0 = E(0.2f);
        ctext(dl, g_bold, 44 * S, cx, cy - 210 * S + rise(e0), W4(e0), "How you listened", W);
        char hr[16]; snprintf(hr, sizeof hr, "%dh - %dh", g_wr.topHour, (g_wr.topHour + 1) % 24);
        std::string big[3] = {std::to_string(g_wr.streak) + (g_wr.streak > 1 ? " days" : " day"), dayName(g_wr.bestDay, "%B %d"), hr};
        std::string small[3] = {"your longest streak in a row", "your biggest day: " + fmtNum(g_wr.bestMs / 60000) + " minutes", "your favorite time to listen"};
        float cw = (W - 2 * 16 * S) / 3, ch = 170 * S, x0 = cx - W / 2, y = cy - 90 * S;
        for (int i = 0; i < 3; i++) {
            float e = E(0.8f + 0.45f * i);
            ImVec2 q{x0 + (cw + 16 * S) * i, y + (1 - e) * 60 * S};
            dl->AddRectFilled(q, q + ImVec2{cw, ch}, W4(0.10f * e), 20 * S);
            dl->AddRect(q, q + ImVec2{cw, ch}, W4(0.15f * e), 20 * S);
            textAt(dl, q + ImVec2{18 * S, 28 * S}, cw - 30 * S, W4(e), big[i], g_bold, 34);
            textAt(dl, q + ImVec2{18 * S, ch - 50 * S}, cw - 30 * S, W4(0.7f * e), small[i]);
        }
        break;
    }
    case WR_DISCOVER: {
        float e0 = E(0.2f), ec = E(0.7f, 1.6f), e2 = E(1.2f), e3 = E(2.4f);
        ctext(dl, R, 30 * S, cx, cy - 150 * S + rise(e0), W4(e0), "This year you discovered", W);
        ctext(dl, g_bold, 150 * S, cx, cy - 105 * S, W4(std::min(1.f, ec * 3)), fmtNum((long long)std::lround(g_wr.fresh * ec)), W);
        ctext(dl, g_bold, 34 * S, cx, cy + 65 * S + rise(e2), W4(e2), g_wr.fresh > 1 ? "new artists" : "new artist", W);
        ctext(dl, R, 22 * S, cx, cy + 125 * S + rise(e3), W4(0.75f * e3), "Keep exploring!", W);
        break;
    }
    case WR_SUMMARY: {
        float e0 = E(0.1f, 0.8f), cw = std::min(W, 640 * S), chh = 400 * S;
        ImVec2 q{cx - cw / 2, cy - chh / 2 - 40 * S + (1 - e0) * 50 * S};
        dl->AddRectFilled(q, q + ImVec2{cw, chh}, col(0, 0, 0, 0.35f * e0), 26 * S);
        dl->AddRect(q, q + ImVec2{cw, chh}, W4(0.18f * e0), 26 * S);
        dl->AddText(g_bold, 18 * S, q + ImVec2{28 * S, 24 * S}, ImGui::GetColorU32(ImVec4{a4.x, a4.y, a4.z, e0}), ("GLASS WRAPPED " + g_wrYear).c_str());
        float colW = (cw - 28 * S * 3) / 2;
        for (int c = 0; c < 2; c++) {
            bool songs = c == 1;
            auto& v = songs ? g_wr.songs : g_wr.arts;
            ImVec2 o = q + ImVec2{28 * S + (colW + 28 * S) * c, 64 * S};
            dl->AddText(R, 15 * S, o, W4(0.6f * e0), songs ? "Top songs" : "Top artists");
            for (int i = 0; i < std::min(5, (int)v.size()); i++) {
                float e = E(0.4f + 0.12f * (i + c * 5), 0.4f);
                std::string line = std::to_string(i + 1) + "  " + (songs ? v[i].second.last.title : v[i].first);
                textAt(dl, o + ImVec2{0, 26 * S + 32 * S * i}, colW, W4(e), line, g_bold, 19);
            }
        }
        std::string g = topGenre(g_wr);
        const std::string vals[2] = {fmtNum(g_wr.total / 60000), g.empty() ? "..." : g};
        const char* labs[2] = {"minutes listened", "top genre"};
        for (int i = 0; i < 2; i++) {
            ImVec2 o = q + ImVec2{28 * S + (colW + 28 * S) * i, chh - 110 * S};
            float e = E(1.4f + 0.2f * i);
            dl->AddText(R, 15 * S, o, W4(0.6f * e), labs[i]);
            textAt(dl, o + ImVec2{0, 24 * S}, colW, W4(e), vals[i], g_bold, 34);
        }
        // actions
        float e = E(1.8f);
        if (e > 0.5f) {
            float bw = 200 * S, bh = 44 * S, gx = 14 * S;
            ImGui::SetCursorScreenPos({cx - bw * 1.5f - gx, q.y + chh + 26 * S});
            ImGui::PushStyleColor(ImGuiCol_Button, a4); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0, 0, 0, 1});
            if (ImGui::Button("Play my top songs", {bw, bh})) {
                List l{"stats:wrapped", "Wrapped " + g_wrYear};
                for (size_t i = 0; i < std::min<size_t>(30, g_wr.songs.size()); i++) { const Play& x = g_wr.songs[i].second.last; l.tracks.push_back(Track{x.uri, x.title, x.artist, "", x.image, 0}); }
                l.hidden = l.loaded = l.requested = true;
                if (List* old = findList(l.uri)) *old = std::move(l); else g_lists.push_back(std::move(l));
                play("stats:wrapped", 0);
                close = true;
            }
            ImGui::PopStyleColor(2);
            ImGui::SameLine(0, gx);
            if (ImGui::Button("Save as a playlist", {bw, bh})) { savePlaylist("Wrapped " + g_wrYear, g_wr); close = true; }
            ImGui::SameLine(0, gx);
            if (ImGui::Button("Share", {bw, bh})) {  // image : ton artiste n°1 et tes chiffres de l'année
                std::string g = topGenre(g_wr);
                plat::ShareCard c = makeCard("MY " + g_wrYear + " WRAPPED", g_wr.arts[0].first, "my #1 artist", artistPic(g_wr.arts[0].first), true);
                c.rows = {{"Top song", g_wr.songs[0].second.last.title}, {"Minutes listened", fmtNum(g_wr.total / 60000)},
                          {"Top genre", g.empty() ? "-" : g}, {"Songs played", fmtNum(g_wr.plays)}};
                shareCard(c);
            }
        }
        break;
    }
    }
    ImGui::End();
    if (close) { g_wrapped = false; return; }
    if (go) { int to = std::clamp(g_wrAt + go, 0, n - 1); if (to != g_wrAt || go < 0) { g_wrAt = to; g_wrT = now(); wrSound(); } }
}

static void drawUI() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    applyExtras();
    applyTrackCovers();
    if (g_relogin) { g_relogin = false; plat::engineStop(); startEngine(); }
    if (!g_radioArtists.empty()) { g_pendingPlay = makeRadio("", g_radioArtists, ""); g_radioArtists.clear(); }
    if (!g_radioFrom.title.empty()) { g_pendingPlay = makeRadio(g_radioFrom.title, firstArtist(g_radioFrom.artist), ""); g_radioFrom = {}; }  // lancée dès qu'elle est prête
    if (!g_pendingPlay.empty()) {
        static std::string waitFor; static double since = 0;
        if (waitFor != g_pendingPlay) { waitFor = g_pendingPlay; since = now(); }
        List* l = findList(g_pendingPlay);
        // radio / mix : on attend un peu que le 1er titre soit retrouvé sur Spotify ou Apple Music, sinon il partirait sur YouTube
        bool waitMatch = (g_webOk || g_amAuth) && l && l->loaded && !l->tracks.empty() && l->tracks[0].uri.rfind("deezer:", 0) == 0 && now() - since < 4;
        if (waitMatch) g_anim = true;
        else if (!l || l->loaded) { if (l && !l->tracks.empty()) play(g_pendingPlay, 0); g_pendingPlay.clear(); }
    }
    updateAccent();
    drawBackground(vp);
    ImGui::SetNextWindowPos(vp->Pos); ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    bool wrapOn = g_wrapped && !g_mini;  // Wrapped ouvert : rien de ce qu'il y a derrière ne réagit
    if (wrapOn) ImGui::BeginDisabled();
    ImGui::PopStyleVar();
    if (g_mini) {
        if (g_set.neon > 0) neonRect(ImGui::GetBackgroundDrawList(), vp->Pos + ImVec2{3 * S, 3 * S}, vp->Pos + vp->Size - ImVec2{3 * S, 3 * S}, 10 * S, g_set.neon);
        miniPlayer(vp);
    } else if (g_full) {
        fullPlayer(vp);
        dialogs();
    } else {
        float tb = 42 * S, gap = 10 * S, barH = 100 * S, sideW = 290 * S;
        titleBar(vp, tb);
        float bodyH = vp->Size.y - tb - barH - gap * 2;
        if (g_set.neon > 0) {  // contours néon des panneaux, dessinés sous le verre
            ImDrawList* bg = ImGui::GetBackgroundDrawList();
            float r = g_set.rounding * S;
            ImVec2 o = vp->Pos;
            neonRect(bg, o + ImVec2{gap, tb}, o + ImVec2{gap + sideW, tb + bodyH}, r, g_set.neon * 0.6f);
            neonRect(bg, o + ImVec2{gap * 2 + sideW, tb}, o + ImVec2{vp->Size.x - gap, tb + bodyH}, r, g_set.neon * 0.6f);
            neonRect(bg, o + ImVec2{gap, tb + bodyH + gap}, o + ImVec2{vp->Size.x - gap, tb + bodyH + gap + barH}, r, g_set.neon);
        }
        {
            ImDrawList* bg = ImGui::GetBackgroundDrawList();
            float r = g_set.rounding * S;
            ImVec2 o = vp->Pos;
            glassPanel(bg, o + ImVec2{gap, tb}, o + ImVec2{gap + sideW, tb + bodyH}, r);
            glassPanel(bg, o + ImVec2{gap * 2 + sideW, tb}, o + ImVec2{vp->Size.x - gap, tb + bodyH}, r);
            glassPanel(bg, o + ImVec2{gap, tb + bodyH + gap}, o + ImVec2{vp->Size.x - gap, tb + bodyH + gap + barH}, r);
        }
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0, 0, 0, 0});  // le verre est dessiné ci-dessus
        ImGui::SetCursorPos({gap, tb});
        ImGui::BeginChild("side", {sideW, bodyH}, ImGuiChildFlags_AlwaysUseWindowPadding);
        sidebar();
        ImGui::EndChild();
        ImGui::SameLine(0, gap);
        ImGui::BeginChild("main", {vp->Size.x - sideW - gap * 3, bodyH}, ImGuiChildFlags_AlwaysUseWindowPadding);
        navArrows();
        static std::string lastView;
        static double viewT = 0;
        std::string key = g_view + (g_lyricsOpen ? "|paroles" : "");
        if (key != lastView) { lastView = key; viewT = ImGui::GetTime(); }
        float k = g_set.animations ? (float)std::min(1.0, (ImGui::GetTime() - viewT) / 0.22) : 1.f;
        if (k < 1) g_anim = true;
        k = 1 - (1 - k) * (1 - k);  // ralentit en fin de course
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.15f + 0.85f * k);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (1 - k) * 14 * S);
        mainView();
        if (!g_scrollUsed) pageScroll();  // pages sans tableau de titres (accueil, stats...) : c'est ce panneau qui défile
        g_scrollUsed = false;
        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::SetCursorPos({gap, tb + bodyH + gap});
        ImGui::BeginChild("bar", {vp->Size.x - gap * 2, barH}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        playerBar();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        dialogs();
    }
    if (wrapOn) ImGui::EndDisabled();
    ImGui::End();
    if (g_wrapped && !g_mini) wrappedView(vp);

    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) togglePlay();
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) undoLast();
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_RightArrow)) step(1);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_LeftArrow)) step(-1);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_L)) g_lyricsOpen = !g_lyricsOpen;
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Q)) { g_view = "queue"; g_lyricsOpen = false; }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_M)) toggleMini();
        if (ImGui::IsKeyPressed(ImGuiKey_F11, false) || (g_full && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) toggleFull();
        float dv = ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_UpArrow) ? 0.05f : ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_DownArrow) ? -0.05f : 0;
        if (dv) { g_set.vol = std::clamp(g_set.vol + dv, 0.f, 1.f); setVolume(); saveSettings(); }
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_K) && !g_wrapped && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) { if (g_mini) toggleMini(); g_openQuick = true; }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) { if (g_mini) toggleMini(); g_focusSearch = true; }
    // boutons latéraux de la souris et Alt+flèches, comme un navigateur
    if (ImGui::IsMouseClicked(3) || ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_LeftArrow)) histGo(-1);
    if (ImGui::IsMouseClicked(4) || ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_RightArrow)) histGo(1);
}

static void setupStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = {16, 16}; s.FramePadding = {12, 8}; s.ItemSpacing = {10, 8}; s.CellPadding = {10, 8};
    s.ScrollbarRounding = 8; s.ScrollbarSize = 8; s.WindowBorderSize = s.PopupBorderSize = 0; s.ChildBorderSize = 1;
    s.SelectableTextAlign = {0, 0.5f};
    ImVec4* c = s.Colors;
    auto W = [](float a) { return ImVec4{1, 1, 1, a}; };
    c[ImGuiCol_Text] = W(0.95f); c[ImGuiCol_TextDisabled] = W(0.5f);
    c[ImGuiCol_Border] = W(0.12f);  // panneaux en verre dépoli
    c[ImGuiCol_FrameBg] = W(0.09f); c[ImGuiCol_FrameBgHovered] = W(0.13f); c[ImGuiCol_FrameBgActive] = W(0.17f);
    c[ImGuiCol_Button] = W(0.10f); c[ImGuiCol_ButtonHovered] = W(0.18f); c[ImGuiCol_ButtonActive] = W(0.25f);
    c[ImGuiCol_Header] = W(0.12f); c[ImGuiCol_HeaderHovered] = W(0.07f); c[ImGuiCol_HeaderActive] = W(0.15f);
    c[ImGuiCol_TableHeaderBg] = W(0); c[ImGuiCol_TableRowBg] = W(0); c[ImGuiCol_TableRowBgAlt] = W(0);
    c[ImGuiCol_TableBorderLight] = W(0.06f); c[ImGuiCol_TableBorderStrong] = W(0.08f);
    c[ImGuiCol_ScrollbarBg] = W(0); c[ImGuiCol_ScrollbarGrab] = W(0.15f); c[ImGuiCol_ScrollbarGrabHovered] = W(0.25f); c[ImGuiCol_ScrollbarGrabActive] = W(0.35f);
    c[ImGuiCol_NavCursor] = W(0); c[ImGuiCol_Separator] = W(0.08f);
    c[ImGuiCol_SliderGrabActive] = W(1);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4{0, 0, 0, 0.5f};
}

// ---------- ce que le système appelle (win.cpp / mac.mm) ----------
void app::init() {
    std::error_code ec;
    fs::create_directories(g_dir / "cache", ec);
    g_wall = plat::wallpaper();
    finishRestore();
    loadSettings();    loadMyThemes();
    g_scToken = readFile(scTokenFile());
    while (!g_scToken.empty() && isspace((unsigned char)g_scToken.back())) g_scToken.pop_back();
    g_scRefresh = !g_scToken.empty();
    loadHistory();
    g_accLive = {g_set.accent[0], g_set.accent[1], g_set.accent[2], 1};
    plat::audioVolume(g_set.vol * g_set.vol);
    plat::setEq(g_set.eq, g_set.eqOn);
    loadSaved();
    for (auto& l : g_lists) if (isApple(l.uri) || isSoundcloud(l.uri) || isYoutube(l.uri)) requestTracks(l);  // pas besoin du compte Spotify
    updateYtdlp();
    startEngine();
    if (*kDiscordApp) for (int i = 0; i < 10; i++) std::thread(discordLoop, i).detach();
}

void app::initUI() {
    plat::loadFonts(&g_sysRegular, &g_sysBold, &g_icons);
    g_bold = g_sysBold;
    if (!g_set.font.empty()) chooseFont(g_set.font);  // télécharge si le fichier manque, appliquée à la 1re image
    setupStyle();
    ImGui::GetStyle().ScaleAllSizes(S); ImGui::GetStyle().FontScaleDpi = S;
    applyStyle();
    for (int i = 0; i < 2; i++) std::thread(texWorker).detach();
    makeGlowTexture();
    plat::setMediaKeys(g_set.mediaKeys);
    applyHotkeys();
    if (deskOn()) applyDesk();
    setTopmost();
    if (!g_set.logo.empty()) applyLogo();
    {  // période d'Halloween (15 oct. - 1er nov.) : le thème se met tout seul, une fois par an (on peut en changer)
        std::time_t tt = std::time(nullptr);
        std::tm d = *std::localtime(&tt);
        g_spooky = (d.tm_mon == 9 && d.tm_mday >= 15) || (d.tm_mon == 10 && d.tm_mday == 1);
        if (g_set.particles == 4 && g_set.bg == 2) applyTheme(kThemes[std::size(kThemes) - 1]);  // ancien thème Halloween -> nouveau
        if (g_spooky && g_set.halloween != d.tm_year + 1900) {
            g_set.halloween = d.tm_year + 1900;
            applyTheme(kThemes[std::size(kThemes) - 1]);
            saveSettings();
        }
    }
    if (GLASS_VERSION > 0 && g_set.seenVersion != GLASS_VERSION) {  // nouvelle version installée : on montre ce qui a changé
        if (g_set.seenVersion > 0) showNews(GLASS_VERSION);
        g_set.seenVersion = GLASS_VERSION;
        saveSettings();
    }
}

int app::timeoutMs(bool visible, bool front) {
    std::lock_guard lk(g_mx);
    if (g_playAt > 0 && !g_spPaused) return 30;
    if (visible && g_anim) return 15;     // animations : fluide, plafonné à ~60 images/s
    if (visible && g_animBg) return 33;   // fond animé, particules : ~30 images/s
    if (visible && g_animSlow) return 80; // pochette floue qui dérive : 12 images/s
    bool rpcLyr = g_set.discord && g_set.discordLyrics;  // paroles sur Discord : on suit les phrases même caché
    if (isPlaying()) return !visible ? (rpcLyr ? 400 : 1000) : g_lyricsOpen || (g_mini && g_miniLyrics) ? 80 : rpcLyr ? 400 : front ? 500 : 1000;  // progression, fin de titre
    if (g_sleepAt > 0) return 1000;       // minuterie
    if (!g_undoMsg.empty()) return 1000;  // message à enlever
    if (g_set.dayNight) return 30000;     // passage jour / nuit
    return -1;
}

// ---------- OBS : une page animée (source « Navigateur ») dans g_dir/obs. Glass n'écrit que state.js, quand quelque chose change ; la page avance seule entre deux ----------
static void inkColors(int mode, ImVec4& main, ImVec4& second);
static std::string g_obsSent, g_obsImage, g_obsCover;  // dernier état écrit ; pochette du titre, et son adresse pour la page
static void obsCover() {  // http : tel quel ; fichier ou pochette d'un fichier audio : copiée à côté de la page (OBS ne lit pas ailleurs)
    if (g_obsImage == g_cur.image) return;
    g_obsImage = g_cur.image;
    g_obsCover = g_obsImage.rfind("http", 0) == 0 ? g_obsImage : "";
    if (!g_obsCover.empty() || g_obsImage.empty()) return;
    std::thread([src = g_obsImage] {
        std::vector<uint8_t> px;
        int w = 0, h = 0;
        if (!plat::decodeImage(src, 300, px, w, h) || px.size() < (size_t)w * h * 4) return;
        for (size_t i = 0; i + 3 < px.size(); i += 4) std::swap(px[i], px[i + 2]);
        int32_t head[] = {54 + w * h * 4, 0, 54, 40, w, -h, 1 | 32 << 16, 0, w * h * 4, 0, 0, 0, 0};  // BMP, première ligne en haut
        std::lock_guard lk(g_mx);
        if (g_obsImage != src) return;
        writeFile(g_dir / "obs" / "cover.bmp", "BM" + std::string((char*)head, sizeof head) + std::string((char*)px.data(), (size_t)w * h * 4));
        g_obsCover = "cover.bmp?" + std::to_string(std::hash<std::string>{}(src));
        wake();
    }).detach();
}
static void updateObs(bool quit = false) {  // g_mx tenu
    static long long start = 0;
    static double last = -1;
    static bool was = false;
    bool on = g_set.obs && !quit, play = on && isPlaying();
    if (!on && g_obsSent.empty()) return;
    if (play && was && now() - last < 0.25) return;
    last = now(); was = play;
    if (on && g_obsSent.empty()) {
        std::error_code ec;
        fs::create_directories(g_dir / "obs", ec);
        if (fs::path f = g_dir / "obs" / "glass-obs.html"; readFile(f) != kObsPage) writeFile(f, kObsPage);
    }
    json j = json::object();  // vide : rien à montrer
    if (play) {
        double rate = g_sp ? 1 : g_set.speed;
        long long s = nowId() - (long long)(posMs() / rate);
        if (std::abs(s - start) > 300) start = s;  // ne change qu'après un saut dans le titre
        obsCover();
        ImVec4 ink, ink2;
        inkColors(g_set.obsColor, ink, ink2);
        auto hex = [](ImVec4 c) { char b[8]; auto v = [](float x) { return (int)(std::clamp(x, 0.f, 1.f) * 255 + 0.5f); }; snprintf(b, sizeof b, "#%02x%02x%02x", v(c.x), v(c.y), v(c.z)); return std::string(b); };
        json lines = json::array();
        if (g_set.obsShow != 1 && syncedLyrics()) for (auto& l : g_lyr) lines.push_back({l.t, l.w});
        auto off = g_lyrOff.find(g_cur.uri);
        j = {{"title", g_cur.title}, {"artist", g_cur.artist}, {"image", g_obsCover}, {"playing", true}, {"start", start}, {"rate", rate}, {"dur", (long long)durMs()},
             {"off", off == g_lyrOff.end() ? 0 : off->second}, {"lines", lines}, {"mode", g_set.obsShow}, {"style", g_set.lyricsStyle},
             {"acc", hex(g_set.obsColor ? ink : acc())}, {"ink", hex(ink)}, {"ink2", hex(ink2)}};
    }
    std::string want = "glass(" + j.dump(-1, ' ', false, json::error_handler_t::replace) + ")";
    if (want != g_obsSent) writeFile(g_dir / "obs" / "state.js", want);
    g_obsSent = on ? want : "";
}
void app::quit() { std::lock_guard lk(g_mx); updateObs(true); }

bool app::tick() {
    int pick;
    {
        std::lock_guard lk(g_mx);
        uploadTextures();
        if (!g_ready.empty()) { audioPlay(ustr(g_ready)); g_ready.clear(); g_status.clear(); }
        if (!g_sp && g_has && !g_loading && !g_failed && plat::audioFailed()) {
            g_failed = true; g_status = "Can't play this song";
            if (std::error_code ec; !g_cur.local) { fs::remove(cachePath(g_cur), ec); g_status += ", play it again to download it again"; }  // fichier abîmé : pas gardé
        }
        { static double last = now(); double n = now(); if (isPlaying()) g_listenMs += (n - last) * 1000; last = n; }  // temps écouté (Stats)
        crossfade();
        if (!g_sp && g_has && !g_loading && !g_failed && plat::audioEnded()) onTrackEnd();
        if (g_spEnded) { g_spEnded = false; onTrackEnd(); }
        if (g_playAt > 0 && !g_spPaused && now() >= g_playAt) { if (g_sp && !g_spApple) spPlay(); else g_playAt = 0; }
        partyTick();
        if (isPlaying() && (g_lyricsOpen || g_full || (g_mini && g_miniLyrics) || g_set.deskLyrics || (g_set.obs && g_set.obsShow != 1))) ensureLyrics(g_cur, false);  // même caché : déjà là quand on revient (Alt+Tab)
        if (g_sleepAt > 0 && now() >= g_sleepAt) { g_sleepAt = 0; pausePlayback(); g_status = "Sleep timer: playback stopped"; }
        {  // minuterie : les 30 dernières secondes, le son descend doucement (remis à son niveau une fois arrêté)
            float vm = g_sleepAt > 0 ? (float)std::clamp((g_sleepAt - now()) / 30.0, 0.0, 1.0) : 1.f;
            if (std::fabs(vm - g_volMul) > 0.01f) { g_volMul = vm; setVolume(); }
        }
        if (g_webOk && !spWebMode() && g_set.source != 2 && !g_wvStarted) startWebView();
        if (g_wvStarted && spWebMode()) stopWebView();  // lecteur officiel seulement s'il sert
        if (g_wvStarted && g_set.source == 2) stopWebView();
        if (g_set.apple && !g_amStarted) startApple();
        bool wantSw = spWebMode() && (g_webOk || g_spReady || g_swStarted) && g_set.source != 2;  // Spotify Free : le lecteur web caché
        if (wantSw && !g_swStarted) {
            g_swStarted = true;
            plat::webStart(3, "", "https://open.spotify.com/", kSpWebJs, g_set.vol * g_set.vol);
            if (g_swLogin) plat::webShow(3, true);
        }
        if (!wantSw && g_swStarted) { plat::webStop(3); g_swStarted = g_swAuth = false; if (g_spWeb) g_sp = g_spWeb = false; }
        if (!g_scToken.empty() && !g_scStarted && g_scNextRefresh > 0 && now() > g_scNextRefresh) g_scRefresh = true;
        if ((g_scLogin || g_scRefresh) && !g_scStarted) {
            g_scStarted = true; g_scStartT = now();
            plat::webStart(2, "", g_scLogin ? "https://soundcloud.com/signin" : "https://soundcloud.com/discover", kScJs, 0);
            if (g_scLogin) plat::webShow(2, true);
        }
        if (g_scRefresh && !g_scLogin && g_scStarted && now() - g_scStartT > 25) {  // pas de réponse de la page (hors ligne, déconnecté du site)
            g_scStop = true;
            g_scNextRefresh = now() + 10 * 60;
            if (!g_scId && !g_scToken.empty()) scConnect(false);
        }
        if (g_scStop) { g_scStop = g_scLogin = g_scRefresh = false; if (g_scStarted) { plat::webStop(2); g_scStarted = false; } }
        if (g_amStarted && !g_set.apple) stopApple();
        for (auto& [id, m] : g_wvOut) plat::webPost(id, m);
        g_wvOut.clear();
        if (g_has) plat::nowPlaying(g_cur.title, g_cur.artist, g_cur.image, isPlaying());
        if (g_logoDirty) { g_logoDirty = false; applyLogo(); saveSettings(); }  // logo téléchargé : appliqué depuis le fil de la fenêtre (Dock du Mac)
        if (g_fontDirty) { g_fontDirty = false; applyFont(); }  // avant NewFrame : ImGui peut changer de police ici
        updateDiscord();
        updateObs();
        if (now() - g_updT > 6 * 3600) { g_updT = now(); checkUpdate(); }
        checkReleases();
        dayNight();
        if (!g_undoMsg.empty() && now() - g_undoT > 8) { if (g_status == g_undoMsg) g_status.clear(); g_undoMsg.clear(); }
        pick = g_pick; g_pick = 0;
    }
    if (!pick) return false;
    auto paths = plat::pick(pick == 7 || pick == 9 ? 2 : pick);  // boîte modale : hors du verrou ; 7 = dossier où exporter un thème
    if (pick == 4) {  // logo
        std::lock_guard lk(g_mx);
        if (!paths.empty()) { g_set.logo = ustr(paths[0]); saveSettings(); applyLogo(); }
    } else if (pick == 6 || pick == 7) {  // thème : importer un fichier / exporter dans un dossier
        std::lock_guard lk(g_mx);
        if (!paths.empty()) {
            auto it = std::find_if(g_myThemes.begin(), g_myThemes.end(), [](const MyTheme& x) { return x.name == g_pickUri; });
            g_status = pick == 6 ? importTheme(paths[0]) : it != g_myThemes.end() ? exportTheme(*it, paths[0]) : "Theme not found";
        }
    } else if (pick == 9) {  // sauvegarde complète
        std::lock_guard lk(g_mx);
        if (!paths.empty()) g_status = backupTo(paths[0]);
    } else if (pick == 10) {  // restaurer : demande d'abord confirmation
        std::lock_guard lk(g_mx);
        if (!paths.empty()) {
            g_restore = json::parse(readFile(paths[0]), nullptr, false);
            if (g_restore.is_object() && g_restore.contains("glassBackup") && jget(g_restore, "files").is_object()) g_openRestore = true;
            else { g_restore = {}; g_status = "This file isn't a Glass backup"; }
        }
    } else if (pick == 8) {  // pochette d'un titre : image du PC
        std::lock_guard lk(g_mx);
        if (!paths.empty()) { g_over["cover:" + g_pickUri] = {"", ustr(paths[0])}; saveOverrides(); g_coverTrack.image = ustr(paths[0]); applyTrackCovers(true); }
    } else if (pick == 5) {  // fond Evangelion : ton image
        std::lock_guard lk(g_mx);
        if (!paths.empty()) { g_set.wall = ustr(paths[0]); saveSettings(); }
    } else if (pick == 3) {
        std::lock_guard lk(g_mx);
        if (!paths.empty()) if (List* l = findList(g_pickUri)) {
            l->image = ustr(paths[0]);
            if (l->own) saveMine(); else { g_over[l->uri].second = l->image; saveOverrides(); }
        }
    } else if (!paths.empty()) addLocal(paths);
    return true;
}

void app::frame() {
    std::lock_guard lk(g_mx);
    g_anim = false;
    g_frameT = now();
    drawUI();
}

void app::dropped(const std::vector<fs::path>& paths) {
    addLocal(paths);
    std::lock_guard lk(g_mx);
    g_view = "local"; g_lyricsOpen = false;
}

void app::onWeb(int id, const std::string& msg) {
    json j = json::parse(msg, nullptr, false);
    if (!j.is_object()) return;
    std::lock_guard lk(g_mx);
    if (id == 1) onApple(j); else if (id == 2) onSoundcloud(j); else if (id == 3) onSpWeb(j); else onPlayer(j);
}

void app::media(int cmd) {
    std::lock_guard lk(g_mx);
    if (cmd > 10) cmd -= 10;  // raccourcis personnalisés (11...) : mêmes actions, plus 4 like et 5 mini-lecteur
    if (cmd == 1) togglePlay(); else if (cmd == 2) step(1); else if (cmd == 3) step(-1);
    else if (cmd == 4 && g_has) toggleFav(g_cur);
    else if (cmd == 5) toggleMini();
}

static void deskWidget(ImDrawList* dl, ImVec4 m) {  // g_mx tenu : carte « aujourd'hui » en haut à droite de l'écran principal
    static double calcT = -100;
    static int mins = 0, streak = 0;
    static std::string top;
    if (now() - calcT > 20) {  // recalculée toutes les 20 s
        calcT = now();
        std::time_t tt = (std::time_t)(nowId() / 1000);
        std::tm d = *std::localtime(&tt);
        d.tm_hour = d.tm_min = d.tm_sec = 0;
        long long day0 = (long long)std::mktime(&d);
        std::map<std::string, double> byArt;
        std::map<long long, int> days;
        double ms = 0;
        for (auto& p : g_history) {
            if (p.t >= day0) { ms += p.ms; byArt[firstArtist(p.artist)] += p.ms; days[0] = 1; }
            else days[(day0 - p.t - 1) / 86400 + 1] = 1;
        }
        mins = (int)(ms / 60000);
        top.clear();
        double best = 0;
        for (auto& [a, v] : byArt) if (v > best) { best = v; top = a; }
        streak = 0;
        for (long long k = days.count(0) ? 0 : 1; days.count(k); k++) streak++;
    }
    float s = std::max(1.f, std::min(m.z, m.w) / 1080.f);
    float w = 330 * s, h = 172 * s, r = 22 * s;
    ImVec2 a{m.x + m.z - w - 36 * s, m.y + 48 * s}, b = a + ImVec2{w, h};
    ImVec4 clip{a.x, a.y, b.x - 18 * s, b.y};
    dl->AddRectFilled(a, b, IM_COL32(10, 10, 14, 195), r);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, 30), r, 0, 1 * s);
    dl->AddRectFilled(a + ImVec2{22 * s, 22 * s}, a + ImVec2{26 * s, 38 * s}, accU(), 2 * s);
    ImFont* f = ImGui::GetFont();
    dl->AddText(g_bold, 13 * s, a + ImVec2{34 * s, 23 * s}, IM_COL32(255, 255, 255, 140), "TODAY ON GLASS");
    dl->AddText(g_bold, 36 * s, a + ImVec2{22 * s, 44 * s}, IM_COL32_WHITE, (std::to_string(mins) + " min").c_str());
    std::string l1 = top.empty() ? "No music yet today" : "Top artist: " + top;
    std::string l2 = streak > 1 ? std::to_string(streak) + "-day streak" : streak == 1 ? "1-day streak, keep it going" : "Play a song to start a streak";
    dl->AddText(f, 16 * s, a + ImVec2{22 * s, 92 * s}, IM_COL32(255, 255, 255, 210), l1.c_str(), nullptr, 0, &clip);
    dl->AddText(f, 16 * s, a + ImVec2{22 * s, 116 * s}, accU(), l2.c_str(), nullptr, 0, &clip);
    if (g_has) {
        std::string np = std::string(u8"♪ ") + g_cur.title + " - " + g_cur.artist;
        dl->AddText(f, 14 * s, a + ImVec2{22 * s, 142 * s}, IM_COL32(255, 255, 255, 150), np.c_str(), nullptr, 0, &clip);
    }
}

// Couleurs du texte posé sur le bureau ou un jeu : blanc, accent du thème ou les deux teintes de la pochette, éclaircies pour rester lisibles.
static void inkColors(int mode, ImVec4& main, ImVec4& second) {
    main = second = {1, 1, 1, 1};
    if (!mode) return;
    main = second = acc();
    if (mode == 2) {
        tex(g_cur.image, 64, true);
        if (auto it = g_pal.find(g_cur.image); it != g_pal.end()) { main = it->second.duo[0]; second = it->second.duo[1]; }
    }
    for (ImVec4* c : {&main, &second}) {
        float m = std::max({c->x, c->y, c->z, 0.01f});
        *c = {0.25f + 0.75f * c->x / m, 0.25f + 0.75f * c->y / m, 0.25f + 0.75f * c->z / m, 1};
    }
}

struct TextRow { std::string s; float w; };
static std::vector<TextRow> wrapRows(const std::string& t, ImFont* f, float size, float maxW) {
    std::vector<TextRow> rows;
    for (const char *p = t.c_str(), *e = p + t.size(); p < e;) {
        const char* q = std::max(p + 1, f->CalcWordWrapPosition(size, p, e, maxW));
        std::string r(p, q);
        float w = f->CalcTextSizeA(size, FLT_MAX, 0, r.c_str()).x;
        rows.push_back({std::move(r), w});
        for (p = q; p < e && *p == ' ';) p++;
    }
    return rows;
}
// Lignes d'une phrase, à partir de p (align : 0 à gauche, 0,5 centrées). fill : part déjà chantée ; rest : opacité de ce qui ne l'est pas ; ls : animation ; u : échelle.
static void drawRows(ImDrawList* dl, const std::vector<TextRow>& rows, ImFont* f, float size, ImVec2 p, float align, float alpha, float fill, float rest, ImVec4 ink, int ls, int idx, float u) {
    auto tone = [&](ImVec4 c, float a) { c.w = std::clamp(a * alpha, 0.f, 1.f); return ImGui::ColorConvertFloat4ToU32(c); };
    float lh = size * 1.22f, sung = 0;
    for (auto& r : rows) sung += r.w * fill;
    for (auto& r : rows) {
        ImVec2 q{p.x - r.w * align, p.y};
        for (ImVec2 d : {ImVec2{0, 3}, ImVec2{2, 1}, ImVec2{-2, 1}}) dl->AddText(f, size, q + d * u, tone({0, 0, 0, 1}, ls == 1 ? 0.12f : 0.35f), r.s.c_str());  // ombre : lisible sur toutes les images
        if (ls) sungText(dl, f, size, q, r.s.c_str(), r.s.c_str() + r.s.size(), r.w, lh, std::clamp(sung, 0.f, r.w), ls, alpha, idx, u, g_set.deskLyrColor ? ink : acc(), ink, &r == &rows[0]);
        else {
            if (sung < r.w) dl->AddText(f, size, q, tone(ink, rest), r.s.c_str());
            if (sung > 0) {
                dl->PushClipRect(q, q + ImVec2{std::min(sung, r.w), lh}, true);
                dl->AddText(f, size, q, tone(ink, 1), r.s.c_str());
                dl->PopClipRect();
            }
        }
        sung -= r.w; p.y += lh;
    }
}
static std::string lyricText(int i) { return i < 0 || i >= (int)g_lyr.size() ? "" : g_lyr[i].w.find_first_not_of(' ') == std::string::npos ? u8"♪" : g_lyr[i].w; }
static float sungPart(int i, double pos) {  // part déjà chantée d'une phrase
    if (i < 0) return 0;
    float end = i + 1 < (int)g_lyr.size() ? (float)(g_lyr[i + 1].t - g_lyr[i].t) : 4000.f;
    return std::clamp((float)(pos - g_lyr[i].t) / std::clamp(end, 1.f, 8000.f), 0.f, 1.f);
}

// Bureau comme le lecteur plein écran : la pochette à gauche qui se fond dans son flou, le titre dessus, toutes les paroles à droite. m : écran principal. false : rien en lecture.
static bool deskScene(ImDrawList* dl, ImVec2 size, ImVec4 m, bool still) {
    if (!g_has) return false;
    ensureLyrics(g_cur, false);
    bool portrait = m.w > m.z * 1.1f;
    float s = std::max(1.f, std::min(m.z, m.w) / 1080.f), cs = portrait ? m.z : m.w, bot = m.y + m.w;
    coverBackdrop(dl, {0, 0}, size);
    dl->AddRectFilledMultiColor({0, 0}, size, IM_COL32(0, 0, 0, 140), IM_COL32(0, 0, 0, 115), IM_COL32(0, 0, 0, 158), IM_COL32(0, 0, 0, 184));
    float k;
    if (ImTextureID tx = coverHD(k)) imageFade(dl, tx, {m.x, m.y}, {m.x + cs, m.y + cs}, portrait ? 0.55f : 0.4f, k * (isPlaying() ? 1.f : 0.7f), portrait);
    dl->AddRectFilledMultiColor({m.x, bot - m.w * 0.45f}, {m.x + m.z, bot}, 0, 0, IM_COL32(0, 0, 0, 77), IM_COL32(0, 0, 0, 210));
    float x0 = m.x + 48 * s, cw = std::min(cs * 0.6f, 460 * s), ty = bot - 170 * s;
    ImVec4 clip{x0, m.y, x0 + cw, bot};
    dl->AddText(g_bold, 30 * s, {x0, ty}, IM_COL32_WHITE, g_cur.title.c_str(), nullptr, 0, &clip);
    dl->AddText(ImGui::GetFont(), 19 * s, {x0, ty + 38 * s}, IM_COL32(255, 255, 255, 180), g_cur.artist.c_str(), nullptr, 0, &clip);
    if (still || !syncedLyrics()) return true;

    // toutes les paroles : la phrase chantée reste vers le milieu, la liste glisse derrière elle
    float lx = portrait ? x0 : m.x + std::max(cs * 0.88f, m.z * 0.52f), lw = m.x + m.z - 60 * s - lx, top = portrait ? m.y + cs * 0.72f : m.y + (g_set.deskStats ? 240 : 60) * s, h = (portrait ? ty - 30 * s : bot - 90 * s) - top;
    float fs = 25 * s * g_set.deskLyrSize / 100.f, lh = fs * 1.22f, gap = fs * 0.55f;
    static std::vector<std::vector<TextRow>> rows;
    static std::string key;
    static float scroll = 0;
    static double last = 0;
    std::string id = g_lyrKey + "|" + std::to_string(g_lyr.size()) + "|" + std::to_string((int)lw) + "|" + std::to_string((int)(fs * 10)) + "|" + g_set.font;
    bool fresh = id != key;
    if (fresh) {
        key = id;
        rows.clear();
        for (int i = 0; i < (int)g_lyr.size(); i++) rows.push_back(wrapRows(lyricText(i), g_bold, fs, lw));
    }
    double pos;
    int cur = lyricAt(120, pos);
    float y = 0, target = 0;
    for (int i = 0; i < (int)rows.size(); y += rows[i].size() * lh + gap, i++) if (i == cur) target = y;
    float dt = (float)std::clamp(now() - last, 0.0, 0.2);
    last = now();
    scroll = fresh || !g_set.animations ? target : scroll + (target - scroll) * std::min(1.f, dt * 6);
    ImVec4 ink, ink2;
    inkColors(g_set.deskLyrColor, ink, ink2);
    y = top + h * 0.4f - scroll;
    for (int i = 0; i < (int)rows.size(); i++) {
        float bh = rows[i].size() * lh, edge = std::min(y - top, top + h - y - bh) / (90 * s);  // s'efface en haut et en bas
        if (edge > 0) {
            float a = std::min(1.f, edge) * (isPlaying() ? 1.f : 0.6f);
            if (i == cur) drawRows(dl, rows[i], g_bold, fs, {lx, y}, 0, a, sungPart(i, pos), 0.5f, ink, g_set.lyricsStyle, i, s);
            else for (size_t j = 0; j < rows[i].size(); j++) dl->AddText(g_bold, fs, {lx, y + j * lh}, ImGui::ColorConvertFloat4ToU32({ink2.x, ink2.y, ink2.z, a * (i < cur ? 0.3f : 0.45f)}), rows[i][j].s.c_str());
        }
        y += bh + gap;
    }
    return true;
}

static void deskLyrics(ImDrawList* dl, ImVec4 m) {  // g_mx tenu : phrase chantée en grand (karaoké) et la suivante, sur l'écran principal
    if (!g_has) return;
    ensureLyrics(g_cur, false);
    if (!syncedLyrics()) return;
    double pos;
    int n = (int)g_lyr.size(), cur = lyricAt(120, pos);
    float age = cur >= 0 ? (float)(pos - g_lyr[cur].t) : 1e6f;
    if (cur == n - 1 && age > 8000) return;  // paroles finies
    float s = std::max(1.f, std::min(m.z, m.w) / 1080.f) * g_set.deskLyrSize / 100.f, cx = m.x + m.z * 0.5f, maxW = m.z * 0.62f;
    float y = m.y + m.w * (g_set.deskLyrPos == 0 ? 0.76f : g_set.deskLyrPos == 1 ? 0.52f : 0.2f);  // bas de la phrase chantée
    ImVec4 ink, ink2;
    inkColors(g_set.deskLyrColor, ink, ink2);
    int style = g_set.lyricsStyle;  // comme dans la fenêtre : « Animations » ne le coupe pas
    float k = g_set.animations ? std::clamp(age / 350, 0.f, 1.f) : 1, on = isPlaying() ? 1.f : 0.5f;
    k = 1 - (1 - k) * (1 - k) * (1 - k);
    auto block = [&](int i, ImFont* f, float size, float y, bool up, float alpha, float fill, ImVec4 c4, int ls) {  // une phrase centrée, sur plusieurs lignes si besoin ; up : y = le bas du bloc
        if (alpha <= 0.01f) return;
        auto rows = wrapRows(lyricText(i), f, size, maxW);
        drawRows(dl, rows, f, size, {cx, up ? y - size * 1.22f * rows.size() : y}, 0.5f, alpha * on, fill, 0.5f, c4, ls, i, s);
    };
    if (g_glowTex) dl->AddImage(g_glowTex, {cx - maxW * 0.65f, y - 170 * s}, {cx + maxW * 0.65f, y + 110 * s}, {0, 0}, {1, 1}, IM_COL32(0, 0, 0, (int)(140 * on)));  // halo sombre derrière
    block(cur - 1, g_bold, 46 * s, y - 30 * s * k, true, 1 - k, 1, ink, 0);          // l'ancienne monte et s'efface
    block(cur, g_bold, 46 * s, y + 30 * s * (1 - k), true, k, sungPart(cur, pos), ink, style);          // la nouvelle arrive d'en dessous
    block(cur + 1, ImGui::GetFont(), 25 * s, y + 12 * s + 16 * s * (1 - k), false, k * 0.9f, 0, ink2, 0);
}

int app::desktopFps() { std::lock_guard lk(g_mx); return g_set.deskLyrics && isPlaying() && syncedLyrics() ? 30 : g_deskFps; }
bool app::gamePause() { std::lock_guard lk(g_mx); return g_set.gamePause; }

// ---------- overlay : le titre et la phrase chantée dans un coin, par-dessus un jeu ----------
static std::string g_ovKey;     // ce qui est affiché (titre, phrase) : on ne redessine que s'il change
static double g_ovT = -10;      // depuis quand
static std::string ovLine() {   // phrase chantée ; vide : pas de paroles, ou passage sans chant
    double pos;
    int cur = syncedLyrics() ? lyricAt(150, pos) : -1;
    if (cur < 0 || (cur + 1 == (int)g_lyr.size() && pos - g_lyr[cur].t > 8000)) return "";
    return g_lyr[cur].w.find_first_not_of(' ') == std::string::npos ? "" : g_lyr[cur].w;
}
app::Overlay app::overlay(bool game, bool front) {
    std::lock_guard lk(g_mx);
    Overlay o;
    if (!g_set.overlay || !g_has || !isPlaying() || front || (g_set.overlay == 1 && !game)) return o;
    ensureLyrics(g_cur, false);
    o.show = true; o.pos = g_set.ovPos; o.scale = g_set.ovSize / 100.f;
    std::string key = g_cur.uri + "\n" + ovLine();
    if (key != g_ovKey) { g_ovKey = key; g_ovT = now(); }
    double age = now() - g_ovT;
    o.waitMs = age < 0.3 ? 33 : 100;   // 100 : assez pour attraper chaque nouvelle phrase, sans rien redessiner entre deux
    o.draw = age < 0.4;
    return o;
}
void app::overlayFrame(ImDrawList* dl, ImVec2 size, float s) {
    std::lock_guard lk(g_mx);
    if (!g_has) return;
    std::string line = ovLine(), top = line.empty() ? g_cur.title : g_cur.title + u8" · " + g_cur.artist, big = line.empty() ? g_cur.artist : line;
    ImFont* f = ImGui::GetFont();
    float k = g_set.animations ? std::clamp((float)(now() - g_ovT) / 0.25f, 0.f, 1.f) : 1, pad = 10 * s, cs = size.y - 2 * pad, maxW = size.x - cs - 3 * pad;
    float fs = 22 * s;
    for (float z : {22.f, 18.f, 15.f}) { fs = z * s; if (g_bold->CalcTextSizeA(fs, FLT_MAX, 0, big.c_str()).x <= maxW) break; }  // phrase longue : plus petite
    float w = std::min(maxW, std::max(g_bold->CalcTextSizeA(fs, FLT_MAX, 0, big.c_str()).x, f->CalcTextSizeA(14 * s, FLT_MAX, 0, top.c_str()).x)), W = w + cs + 3 * pad;
    int side = g_set.ovPos % 3;  // collé au bord choisi
    ImVec2 a{side == 0 ? 0 : side == 1 ? (size.x - W) / 2 : size.x - W, 0}, b = a + ImVec2{W, size.y};
    dl->AddRectFilled(a, b, IM_COL32(10, 10, 14, 175), 14 * s);
    ImVec2 c = a + ImVec2{pad, pad};
    if (ImTextureID t = tex(g_cur.image, 96)) dl->AddImageRounded(t, c, c + ImVec2{cs, cs}, {0, 0}, {1, 1}, IM_COL32_WHITE, 8 * s);
    ImVec4 clip{a.x + cs + 2 * pad, a.y, b.x - pad * 0.5f, b.y};
    dl->AddText(f, 14 * s, {clip.x, a.y + 13 * s}, IM_COL32(255, 255, 255, 165), top.c_str(), nullptr, 0, &clip);
    dl->AddText(g_bold, fs, {clip.x, a.y + 47 * s - fs * 0.55f + 6 * s * (1 - k)}, IM_COL32(255, 255, 255, (int)(255 * k)), big.c_str(), nullptr, 0, &clip);
}

void app::desktopFrame(ImDrawList* dl, ImVec2 size, const std::vector<ImVec4>& screens, const std::vector<ImVec4>& seen, bool still, bool clear) {
    std::lock_guard lk(g_mx);
    bool wa = g_anim, wb = g_animBg, ws = g_animSlow;  // ceux de la fenêtre : le bureau a son propre rythme
    g_anim = g_animBg = g_animSlow = false;
    g_onDesk = true;
    g_artScreens = g_deskFps > 1 ? &seen : nullptr;  // fond immobile : tout dessiner, il ne sera pas refait tout de suite
    bool scene = g_set.deskLyrics && g_set.deskLyrMode == 1 && !screens.empty() && deskScene(dl, size, screens[0], still);
    if (scene) {}
    else if (g_set.deskBg && !screens.empty()) paintBg(dl, {0, 0}, size, screens);  // le même fond que dans Glass, étalé sur tous les écrans
    else if (!clear) {  // pas de transparence possible : l'image du bureau de Windows, remplie sur chaque écran comme le fait Windows
        std::string wall = plat::wallpaper();
        for (auto& m : screens) {
            ImVec2 p0{m.x, m.y}, p1{m.x + m.z, m.y + m.w};
            if (!fillImage(dl, p0, p1, wall, 2560)) dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 255));
        }
    }
    g_onDesk = false;
    g_artScreens = nullptr;
    g_deskFps = g_anim || g_animBg ? 30 : g_animSlow ? 12 : 1;
    if (g_set.deskStats && !screens.empty()) deskWidget(dl, screens[0]);
    if (g_set.deskLyrics && !scene && !still && !screens.empty()) deskLyrics(dl, screens[0]);
    g_anim = wa; g_animBg = wb; g_animSlow = ws;
}

bool app::caption(float x, float y, float w, float) {
    if (g_full) return false;  // plein écran : rien à déplacer
    if (g_mini) return x < 140 * S || y < 8 * S || y > 156 * S;  // pochette, bord haut, paroles = poignée
    if (x >= g_updRect.x && x < g_updRect.x + g_updRect.z && y >= g_updRect.y && y < g_updRect.y + g_updRect.w) return false;
#ifdef __APPLE__
    return y < 42 * S && x > 70 * S && x < w - 46 * S;  // boutons ronds du Mac à gauche, mini-lecteur à droite
#else
    return y < 42 * S && x < w - 4 * 46 * S;
#endif
}

bool app::mini() { return g_mini; }
bool app::trayOn() { return g_set.tray; }
