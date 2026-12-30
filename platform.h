// Frontière entre Glass (main.cpp, commun) et le système : win.cpp (Windows) ou mac.mm (macOS).
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "imgui.h"

namespace fs = std::filesystem;

extern std::mutex g_mx;   // protège tout l'état partagé avec les threads
extern float S;           // échelle DPI (1 sur Mac : ImGui y travaille en points)
extern fs::path g_dir;    // données (réglages, cache, paroles...)
extern fs::path g_bin;    // programmes (glass-engine, outils fournis)

// Fourni par le système.
namespace plat {
void wake();  // réveille la boucle principale, depuis n'importe quel thread
std::string wallpaper();
std::string httpGet(const std::string& url, const std::string& headers = "");  // headers : "Nom: valeur\r\n..." (ex. une session de compte)
int httpSend(const std::string& method, const std::string& url, const std::string& headers);  // PUT / DELETE sans corps ; code HTTP (0 = pas de réseau)
std::string httpPost(const std::string& url, const std::string& body, const std::string& headers);  // POST avec un corps ; la réponse
void httpStream(const std::string& url, const std::function<bool(const std::string&)>& onLine);    // flux ligne par ligne ; s'arrête si onLine renvoie false ou si la connexion se coupe
bool download(const std::string& url, const fs::path& to, const std::function<void(int)>& progress);  // progress : %
fs::path findTool(const char* name);  // yt-dlp, ffmpeg, whisper-cli... ; vide si introuvable
bool run(const std::vector<std::string>& args, int timeoutMs, std::string* out = nullptr);  // caché, priorité basse ; true si code 0 ; out : ce que le programme a écrit (quelques lignes)
bool toWav(const fs::path& in, const fs::path& out);  // son -> WAV 16 kHz mono (pour l'IA des paroles), avec le décodeur du système
bool engineStart(const fs::path& exe, std::function<void(const std::string&)> onLine, std::function<void()> onExit);
void engineSend(const std::string& line);
void engineStop();
size_t memMB(bool engine);

// son des fichiers locaux et de YouTube
void audioPlay(const std::string& file);  // chemin UTF-8
void audioPause();
void audioResume();
bool audioPaused();
bool audioEnded();
bool audioFailed();
double audioPos();  // secondes
double audioDur();  // secondes, 0 si inconnue
void audioSeek(double s);
void audioVolume(float v);
void audioRate(float r);
void audioFade(double s);  // fondu enchaîné : le son en cours s'éteint en s secondes pendant que le prochain audioPlay monte

// Discord (statut « Écoute ») : connexion locale à l'application Discord
bool ipcOpen(int i);  // i : 0 à 9, un par Discord ouvert ; false s'il n'y en a pas à ce numéro
bool ipcWrite(int i, const void* p, size_t n);
bool ipcRead(int i, void* p, size_t n);  // n octets exactement
void ipcClose(int i);

// lecteurs officiels dans des pages web invisibles ; leurs messages vont à app::onWeb
// id 0 = Spotify (page locale html), id 1 = Apple Music (url + script injecté dans la page)
void webStart(int id, const std::string& html, const std::string& url, const std::string& inject, float vol);
void webStop(int id);
void webPost(int id, const std::string& json);  // thread de la fenêtre
void webShow(int id, bool show);                // fenêtre visible (connexion au compte) ou cachée

// images RGBA (côté le plus long = size) : http..., fichier, "thumb:<audio>", "icon:"
bool decodeImage(const std::string& src, int size, std::vector<uint8_t>& px, int& w, int& h);
ImTextureID makeTexture(const uint8_t* px, int w, int h);  // thread de la fenêtre
void freeTexture(ImTextureID id);                          // idem
void loadFonts(ImFont** regular, ImFont** bold, ImFont** icons);
ImFont* loadFont(const std::string& path);  // un fichier de police (UTF-8) + les polices de secours (CJK, symboles) ; nullptr si illisible

void readTags(const fs::path& file, std::string& title, std::string& artist, std::string& album, int& ms);
std::vector<fs::path> pick(int kind);  // 1 fichiers audio, 2 dossier, 3 image

bool maximized();
void minimize();
void toggleMaximize();
void setFullscreen(bool on);
void setEq(const float* gains, bool on);  // égaliseur 10 bandes (dB), pour le son joué par Glass (pas les lecteurs Spotify / Apple officiels)  // tout l'écran (lecteur plein écran), puis la taille d'avant
void close();
void setTopmost(bool on);
void enterMini(int w, int h);
void leaveMini();
void setMiniHeight(int h);  // grandit vers le haut
bool wallpaperUV(ImVec2& uv0, ImVec2& uv1);  // partie du fond d'écran derrière la fenêtre

void openUrl(const std::string& url);  // lien ou dossier
void setAppIcon(const uint8_t* px, int w, int h);  // icône de la fenêtre / barre des tâches / Dock (nullptr = d'origine)
void restart();                                    // ferme Glass et le relance
std::string installUpdate(const fs::path& zip);    // remplace Glass par la version du zip et relance ; "" si OK, sinon l'erreur
void setMediaKeys(bool on);
int setHotkeys(const int* hk, int n);  // n raccourcis globaux (modificateurs 1 Ctrl 2 Maj 4 Alt 8 Win, touche ImGuiKey) ; bits = ceux refusés (déjà pris)
void setDesktopBg(bool on, bool clear = false);  // fond animé sur le bureau, derrière les icônes (Windows) ; clear : posé sur le fond d'écran existant, sans le remplacer
void setStartup(bool on);
void nowPlaying(const std::string& title, const std::string& artist, const std::string& image, bool playing);  // image : pochette (http...)
void notify(const std::string& title, const std::string& artist, const std::string& album, const std::string& image, bool release = false);  // release : nouvelle sortie, montrée même si Glass est devant ; notification « nouveau titre » (image : pochette http...)
// Carte à partager (1080 x 1350) : dessinée, copiée dans le presse-papiers et enregistrée dans Images/Glass. Bloquant (thread à part).
struct ShareCard {
    std::string image;                  // pochette ou photo (http... ou fichier)
    bool round = false;                 // photo ronde (artiste)
    std::string kicker, title, sub;     // petit titre en haut, titre en gras, sous-titre
    std::vector<std::pair<std::string, std::string>> rows;  // chiffres (libellé, valeur) sous le titre
    float c1[3], c2[3];                 // dégradé du fond (couleurs du thème)
    std::string fontReg, fontBold;      // fichiers .ttf de la police de Glass ("" : celle du système)
};
bool shareCard(const ShareCard& c, std::string& savedTo);
// Le son qui sort du PC, en 16 bandes (graves -> aigus, 0..1). false : pas de capture (Mac) ou silence.
bool audioSpectrum(float* bands, int n);
}

// Fourni par Glass au système.
namespace app {
void init();      // réglages, bibliothèque, moteur (avant la fenêtre)
void initUI();    // polices, style (après la fenêtre et le rendu)
int timeoutMs(bool visible, bool front);  // délai avant la prochaine image, -1 = rien à faire
bool tick();      // travail de la boucle (lecture, fin de titre...) ; true si une boîte de dialogue a été ouverte
void frame();     // construit l'interface (entre NewFrame et Render)
void dropped(const std::vector<fs::path>& paths);
void onWeb(int id, const std::string& msg);  // msg {"t":"hidden"} : l'utilisateur a fermé la fenêtre de connexion
void media(int cmd);
void quit();      // Glass se ferme (OBS cache la chanson)
void desktopFrame(ImDrawList* dl, ImVec2 size, const std::vector<ImVec4>& screens, const std::vector<ImVec4>& seen, bool still, bool clear);  // dessine le bureau ; screens : écrans (x, y, w, h), le principal d'abord  ; seen : parties pas cachées par une fenêtre ; still : image gardée figée, sans paroles
int desktopFps();  // images par seconde voulues pour le bureau
bool gamePause();  // figer le bureau pendant un jeu en plein écran ?
struct Overlay { bool show = false, draw = false; int pos = 0, waitMs = 1000; float scale = 1; };  // pos : 0 à 5, haut puis bas, gauche / centre / droite
Overlay overlay(bool game, bool front);  // que faire du bandeau par-dessus les jeux
void overlayFrame(ImDrawList* dl, ImVec2 size, float s);
bool caption(float x, float y, float w, float h);  // zone qui déplace la fenêtre
bool mini();
bool trayOn();
}
