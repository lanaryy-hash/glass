// glass-engine : bibliothèque Spotify (via librespot, ta session) + paroles, pour Glass (C++).
// + jeton et Web API (app développeur de l utilisateur) pour le lecteur web Spotify intégré à Glass.
// Protocole : une ligne JSON par message. stdin = commandes {"cmd":..}, stdout = événements {"ev":..}.
use std::{collections::{HashMap, HashSet}, future::Future, path::PathBuf, sync::{atomic::{AtomicU32, Ordering::Relaxed}, Arc}, time::{Duration, Instant}};

use futures::{stream, StreamExt};
use http::{header::{ACCEPT, CONTENT_TYPE}, HeaderMap, HeaderValue, Method};
use librespot_core::{
    authentication::Credentials, cache::Cache, config::SessionConfig, error::ErrorKind, session::Session, Error, SpotifyUri,
};
use librespot_metadata::{image::ImageSize, Album, Lyrics, Metadata, Playlist, Track};
use librespot_oauth::{OAuthClientBuilder, OAuthToken};
use librespot_protocol::{
    extended_metadata::{BatchedEntityRequest, BatchedExtensionResponse, EntityRequest, ExtensionQuery}, extension_kind::ExtensionKind,
    playlist4_external::SelectedListContent,
};
use protobuf::Message;
use serde_json::{json, Value};
use tokio::io::{AsyncBufReadExt, AsyncReadExt, AsyncWriteExt, BufReader};

const SCOPES: &[&str] = &[
    "streaming", "playlist-read", "playlist-read-private", "playlist-read-collaborative",
    "user-library-read", "user-read-private", "user-read-email",
];

// Page de connexion dans le navigateur. Dans son propre thread : la bibliothèque attend la réponse en bloquant,
// ce qui figeait tout le moteur tant que la page n'était pas validée (ou si elle était fermée).
async fn sign_in(client_id: String, redirect: &'static str, scopes: &'static [&'static str], done: &'static str) -> Result<OAuthToken, String> {
    let (tx, rx) = tokio::sync::oneshot::channel();
    std::thread::spawn(move || {
        let r = OAuthClientBuilder::new(&client_id, redirect, scopes.to_vec()).open_in_browser().with_custom_message(done).build()
            .and_then(|c| c.get_access_token()).map_err(|e| e.to_string());
        let _ = tx.send(r);
    });
    rx.await.unwrap_or_else(|_| Err("interrupted".into()))
}

fn emit(v: Value) {
    println!("{v}");
}

fn image_url(covers: &[librespot_metadata::image::Image]) -> String {
    covers.iter().find(|i| i.size == ImageSize::DEFAULT).or(covers.first())
        .map(|i| format!("https://i.scdn.co/image/{}", i.id.to_base16().to_lowercase()))
        .unwrap_or_default()
}

// librespot refuse net au-delà de ~300 demandes en 30 s (et Spotify aussi, parfois) : on attend son tour au lieu de perdre des chansons.
async fn patient<T, F: Future<Output = Result<T, Error>>>(ask: impl Fn() -> F) -> Result<T, Error> {
    for _ in 0..15 {
        match ask().await {
            Err(e) if e.kind == ErrorKind::ResourceExhausted => tokio::time::sleep(Duration::from_secs(2)).await,
            r => return r,
        }
    }
    ask().await
}

const BATCH: usize = 100;  // chansons par demande : une par une, une grosse liste dépassait la limite et sortait coupée, ou vide
async fn songs(s: &Session, ids: &[SpotifyUri]) -> Result<Vec<Value>, Error> {
    let uris: HashSet<String> = ids.iter().map(|u| u.to_uri()).collect();
    let req = BatchedEntityRequest {
        entity_request: uris.into_iter().map(|entity_uri| EntityRequest {
            entity_uri, query: vec![ExtensionQuery { extension_kind: ExtensionKind::TRACK_V4.into(), ..Default::default() }], ..Default::default()
        }).collect(),
        ..Default::default()
    };
    Ok(in_order(ids, patient(|| s.spclient().get_extended_metadata(req.clone())).await?))
}

// La réponse arrive dans le désordre ; une chanson retirée de Spotify n'y est pas.
fn in_order(ids: &[SpotifyUri], res: BatchedExtensionResponse) -> Vec<Value> {
    let found: HashMap<String, Track> = res.extended_metadata.into_iter().flat_map(|a| a.extension_data).filter_map(|d| {
        let msg = <Track as Metadata>::Message::parse_from_bytes(&d.extension_data.as_ref()?.value).ok()?;
        Some((d.entity_uri, Track::try_from(&msg).ok()?))
    }).collect();
    ids.iter().filter_map(|id| {
        let uri = id.to_uri();
        let t = found.get(&uri)?;
        let artists: Vec<&str> = t.artists.iter().map(|a| a.name.as_str()).collect();
        Some(json!({
            "uri": uri, "title": t.name, "artist": artists.join(", "),
            "album": t.album.name, "ms": t.duration, "image": image_url(&t.album.covers),
        }))
    }).collect()
}

// Mini protobuf pour collection2v2 (non compilé dans librespot-protocol).
fn pb_str(out: &mut Vec<u8>, field: u8, s: &str) {
    out.push(field << 3 | 2);
    pb_varint(out, s.len() as u64);
    out.extend_from_slice(s.as_bytes());
}
fn pb_varint(out: &mut Vec<u8>, mut v: u64) {
    while v >= 0x80 { out.push(v as u8 | 0x80); v >>= 7; }
    out.push(v as u8);
}
fn pb_read_varint(b: &[u8], i: &mut usize) -> Option<u64> {
    let (mut v, mut sh) = (0u64, 0);
    loop {
        let c = *b.get(*i)?; *i += 1;
        v |= ((c & 0x7f) as u64) << sh;
        if c < 0x80 { return Some(v); }
        sh += 7;
        if sh > 63 { return None; }
    }
}
// Champs (numéro, valeur) d'un message : varint -> Err(n), bytes -> Ok(slice). Ignore les autres types.
fn pb_fields(b: &[u8]) -> Vec<(u64, Result<&[u8], u64>)> {
    let mut out = vec![];
    let mut i = 0;
    while i < b.len() {
        let Some(tag) = pb_read_varint(b, &mut i) else { break };
        match tag & 7 {
            0 => { let Some(v) = pb_read_varint(b, &mut i) else { break }; out.push((tag >> 3, Err(v))); }
            2 => {
                let Some(n) = pb_read_varint(b, &mut i) else { break };
                let Some(s) = b.get(i..i + n as usize) else { break };
                i += n as usize;
                out.push((tag >> 3, Ok(s)));
            }
            1 => i += 8,
            5 => i += 4,
            _ => break,
        }
    }
    out
}

// Collection (titres likés + albums sauvegardés) : même requête que l'app Spotify, par pages.
async fn collection(s: &Session) -> Result<Vec<SpotifyUri>, String> {
    let mut out = vec![];
    let mut token = String::new();
    let mut headers = HeaderMap::new();
    headers.insert(CONTENT_TYPE, HeaderValue::from_static("application/vnd.collection-v2.spotify.proto"));
    headers.insert(ACCEPT, HeaderValue::from_static("application/vnd.collection-v2.spotify.proto"));
    for _ in 0..200 {
        let mut body = vec![];  // PageRequest { username=1, set=2, pagination_token=3, limit=4 }
        pb_str(&mut body, 1, &s.username());
        pb_str(&mut body, 2, "collection");
        if !token.is_empty() { pb_str(&mut body, 3, &token); }
        body.push(4 << 3);
        pb_varint(&mut body, 300);
        let res = patient(|| s.spclient().request(&Method::POST, "/collection/v2/paging", Some(headers.clone()), Some(&body))).await.map_err(|e| e.to_string())?;
        token.clear();
        for (f, v) in pb_fields(&res) {  // PageResponse { items=1 (uri=1, is_removed=3), next_page_token=2 }
            match (f, v) {
                (1, Ok(item)) => {
                    let fields = pb_fields(item);
                    let removed = fields.iter().any(|(f, v)| *f == 3 && matches!(v, Err(1)));
                    let uri = fields.iter().find_map(|(f, v)| if *f == 1 { v.ok() } else { None }).map(|u| String::from_utf8_lossy(u).to_string());
                    if let (false, Some(u)) = (removed, uri) {
                        if let Ok(id) = SpotifyUri::from_uri(&u) { out.push(id); }
                    }
                }
                (2, Ok(t)) => token = String::from_utf8_lossy(t).to_string(),
                _ => {}
            }
        }
        if token.is_empty() { break; }
    }
    Ok(out)
}

async fn load_tracks(s: Session, uri: String) {
    let res: Result<(String, Vec<SpotifyUri>), String> = async {
        if uri == "spotify:collection" {
            let all = collection(&s).await?;
            return Ok(("Liked Songs".into(), all.into_iter().filter(|u| matches!(u, SpotifyUri::Track { .. })).collect()));
        }
        let id = SpotifyUri::from_uri(&uri).map_err(|e| e.to_string())?;
        match id {
            SpotifyUri::Album { .. } => {
                let a = patient(|| Album::get(&s, &id)).await.map_err(|e| e.to_string())?;
                Ok((a.name.clone(), a.tracks().cloned().collect()))
            }
            _ => {
                let p = patient(|| Playlist::get(&s, &id)).await.map_err(|e| e.to_string())?;
                Ok((p.name().to_string(), p.tracks().filter(|t| matches!(t, SpotifyUri::Track { .. })).cloned().collect()))
            }
        }
    }.await;
    match res {
        Ok((name, ids)) => {
            let asks: Vec<_> = ids.chunks(BATCH).map(|c| songs(&s, c)).collect();
            let parts: Vec<_> = stream::iter(asks).buffered(4).collect().await;
            let (mut items, mut failed) = (vec![], None);
            for p in parts { match p { Ok(v) => items.extend(v), Err(e) => failed = Some(e.to_string()) } }
            if let Some(e) = failed {  // jamais une liste vide ou coupée sans le dire
                if items.is_empty() { return emit(json!({"ev": "tracks", "uri": uri, "name": name, "error": e, "items": []})); }
                emit(json!({"ev": "status", "msg": format!("Some songs of \"{name}\" didn't load: {e}")}));
            }
            emit(json!({"ev": "tracks", "uri": uri, "name": name, "items": items}));
        }
        Err(e) => emit(json!({"ev": "tracks", "uri": uri, "error": e, "items": []})),
    }
}

async fn load_library(s: Session) {
    let mut items = vec![json!({"uri": "spotify:collection", "name": "Liked Songs", "image": ""})];
    let mut root = s.spclient().get_rootlist(0, Some(500)).await;
    for _ in 0..2 {  // raté (réseau, Spotify occupé) : deux autres essais
        if root.is_ok() { break; }
        tokio::time::sleep(Duration::from_secs(5)).await;
        root = s.spclient().get_rootlist(0, Some(500)).await;
    }
    if let Err(e) = &root { emit(json!({"ev": "status", "msg": format!("Couldn't load your Spotify playlists: {e}")})); }
    if let Ok(bytes) = root {
        if let Ok(root) = SelectedListContent::parse_from_bytes(&bytes) {
            let uris: Vec<String> = root.contents.items.iter().map(|i| i.uri().to_string())
                .filter(|u| u.starts_with("spotify:playlist:")).collect();
            let lists: Vec<Value> = stream::iter(uris).map(|u| {
                let s = s.clone();
                async move {
                    let id = SpotifyUri::from_uri(&u).ok()?;
                    let p = patient(|| Playlist::get(&s, &id)).await.ok()?;
                    let mut image = if p.attributes.picture.is_empty() { String::new() } else {
                        format!("https://i.scdn.co/image/{}", p.attributes.picture.iter().map(|b| format!("{b:02x}")).collect::<String>())
                    };
                    if image.is_empty() {  // playlists auto : on prend la pochette du 1er titre
                        if let Some(first) = p.tracks().find(|t| matches!(t, SpotifyUri::Track { .. })) {
                            if let Some(t) = songs(&s, std::slice::from_ref(first)).await.ok().and_then(|v| v.into_iter().next()) { image = t["image"].as_str().unwrap_or("").into(); }
                        }
                    }
                    Some(json!({"uri": u, "name": p.name(), "image": image, "edit": p.capabilities.can_edit_items}))
                }
            }).buffered(8).filter_map(|v| async { v }).collect().await;
            items.extend(lists);
        }
    }
    let albums: Vec<SpotifyUri> = collection(&s).await.unwrap_or_default().into_iter().filter(|u| matches!(u, SpotifyUri::Album { .. })).collect();
    let albums: Vec<Value> = stream::iter(albums).map(|id| {
        let s = s.clone();
        async move {
            let a = patient(|| Album::get(&s, &id)).await.ok()?;
            Some(json!({"uri": id.to_uri(), "name": a.name, "image": image_url(&a.covers)}))
        }
    }).buffered(8).filter_map(|v| async { v }).collect().await;
    items.extend(albums);
    emit(json!({"ev": "library", "items": items}));
}

fn web_track(t: &Value) -> Value {
    let artists: Vec<&str> = t["artists"].as_array().map(|a| a.iter().filter_map(|x| x["name"].as_str()).collect()).unwrap_or_default();
    let imgs = t["album"]["images"].as_array().cloned().unwrap_or_default();
    let image = imgs.iter().find(|i| i["width"].as_i64().unwrap_or(0) <= 320).or(imgs.first()).and_then(|i| i["url"].as_str()).unwrap_or("");
    json!({"uri": t["uri"], "title": t["name"], "artist": artists.join(", "), "album": t["album"]["name"], "ms": t["duration_ms"], "image": image})
}

fn urlencode(s: &str) -> String {
    s.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect()
}

fn parse_lrc(lrc: &str, scale: f64) -> Vec<Value> {
    lrc.lines().filter_map(|l| {  // "[mm:ss.xx] paroles"
        let (tag, w) = l.strip_prefix('[')?.split_once(']')?;
        let (m, sec) = tag.split_once(':')?;
        let t = (m.parse::<f64>().ok()? * 60.0 + sec.parse::<f64>().ok()?) * 1000.0 * scale;
        Some(json!({"t": t as i64, "w": w.trim()}))
    }).collect()
}

// Titre sans " - Slowed & Reverb", "(sped up)"... : les paroles de l'original servent pour ces versions.
fn base_title(t: &str) -> String {
    let t = t.split(" - ").next().unwrap_or(t);
    let mut out = String::new();
    let mut depth = 0;
    for c in t.chars() {
        match c { '(' | '[' => depth += 1, ')' | ']' => depth -= 1, _ if depth <= 0 => out.push(c), _ => {} }
    }
    out.trim().to_string()
}

async fn lrclib(http: &reqwest::Client, path: &str, q: &[(&str, String)]) -> Value {
    let Ok(r) = http.get(format!("https://lrclib.net/api/{path}")).query(q).header("User-Agent", "Glass music player").send().await else { return Value::Null };
    serde_json::from_str(&r.text().await.unwrap_or_default()).unwrap_or(Value::Null)
}

// Paroles : Spotify d'abord (synchronisées), sinon LRCLIB (gratuit, marche aussi pour les fichiers locaux).
async fn lyrics(s: Session, http: reqwest::Client, v: Value) {
    let key = v["key"].clone();
    if let Ok(SpotifyUri::Track { id }) = SpotifyUri::from_uri(v["uri"].as_str().unwrap_or("")) {
        if let Ok(l) = Lyrics::get(&s, &id).await {
            let lines: Vec<Value> = l.lyrics.lines.iter()
                .map(|x| json!({"t": x.start_time_ms.parse::<i64>().unwrap_or(0), "w": x.words})).collect();
            let synced = lines.iter().any(|x| x["t"].as_i64().unwrap_or(0) > 0);
            if !lines.is_empty() { return emit(json!({"ev": "lyrics", "key": key, "synced": synced, "lines": lines, "src": l.lyrics.provider_display_name})); }
        }
    }
    let artist = v["artist"].as_str().unwrap_or("").split(',').next().unwrap_or("").trim().to_string();
    let title = v["title"].as_str().unwrap_or("").to_string();
    let ms = v["ms"].as_f64().unwrap_or(0.0);
    let exact = lrclib(&http, "get", &[("artist_name", artist.clone()), ("track_name", title.clone()), ("duration", ((ms / 1000.0) as i64).to_string())]).await;
    let mut found = vec![exact];
    let base = base_title(&title);
    if !found[0]["syncedLyrics"].is_string() && !found[0]["plainLyrics"].is_string() {
        for q in [vec![("track_name", base.clone()), ("artist_name", artist.clone())], vec![("q", format!("{artist} {base}"))]] {
            let r = lrclib(&http, "search", &q).await;
            found = r.as_array().cloned().unwrap_or_default();
            if !found.is_empty() { break; }
        }
    }
    // Préfère des paroles synchronisées. Version accélérée/ralentie : on étire les temps selon la durée.
    let pick = found.iter().find(|d| d["syncedLyrics"].as_str().is_some_and(|x| !x.is_empty()))
        .or(found.iter().find(|d| d["plainLyrics"].as_str().is_some_and(|x| !x.is_empty())));
    if let Some(d) = pick {
        let dur = d["duration"].as_f64().unwrap_or(0.0) * 1000.0;
        let scale = if dur > 0.0 && ms > 0.0 && ((ms / dur) - 1.0).abs() > 0.04 { ms / dur } else { 1.0 };
        let src = if scale == 1.0 { "LRCLIB".to_string() } else { format!("LRCLIB (original version, tempo adjusted x{:.2})", scale) };
        if let Some(lrc) = d["syncedLyrics"].as_str().filter(|x| !x.is_empty()) {
            return emit(json!({"ev": "lyrics", "key": key, "synced": true, "lines": parse_lrc(lrc, scale), "src": src}));
        }
        let plain = d["plainLyrics"].as_str().unwrap_or("");
        let lines: Vec<Value> = plain.lines().map(|w| json!({"t": 0, "w": w})).collect();
        return emit(json!({"ev": "lyrics", "key": key, "synced": false, "lines": lines, "src": "LRCLIB"}));
    }
    emit(json!({"ev": "lyrics", "key": key, "synced": false, "lines": []}));
}

// ---------- Web API (app développeur de l'utilisateur) : pilote le lecteur Spotify intégré à Glass ----------
const WEB_REDIRECT: &str = "http://127.0.0.1:5589/callback";
const WEB_SCOPES: &[&str] = &[
    "streaming", "user-read-email", "user-read-private", "user-read-playback-state", "user-modify-playback-state",
    "playlist-modify-public", "playlist-modify-private", "user-library-modify",  // tes playlists et tes titres likés
];

struct Auth { client_id: String, refresh: String, access: String, expires: Instant, edit: bool }  // edit : a le droit de modifier playlists et likes

fn can_edit(t: &OAuthToken) -> bool {
    ["playlist-modify-public", "playlist-modify-private", "user-library-modify"].iter().all(|s| t.scopes.iter().any(|x| x == s))
}

#[derive(Clone)]
struct Web { auth: Arc<tokio::sync::Mutex<Option<Auth>>>, http: reqwest::Client, dir: PathBuf, api: String, turn: Arc<tokio::sync::Mutex<Instant>>, hold: Arc<std::sync::Mutex<Instant>>, signing: Arc<AtomicU32> }  // signing : numéro de la page de connexion ouverte, 0 = aucune

const GAP: Duration = Duration::from_millis(350);  // entre deux recherches en série (radios, copie de playlist) : Spotify compte les demandes sur 30 s

impl Web {
    // Attend son tour : après la pause demandée par Spotify (hold) et, pour une recherche en série, GAP après la précédente.
    async fn wait_turn(&self, slow: bool) {
        let mut turn = if slow { Some(self.turn.lock().await) } else { None };
        let mut at = *self.hold.lock().unwrap();
        if let Some(t) = &turn { at = at.max(**t); }
        tokio::time::sleep(at.saturating_duration_since(Instant::now())).await;
        if let Some(t) = turn.as_mut() { **t = Instant::now() + GAP; }
    }

    fn save(&self, a: &Auth) {
        let _ = std::fs::write(self.dir.join("webapi.json"), json!({"client_id": a.client_id, "refresh_token": a.refresh}).to_string());
    }

    async fn refresh(&self, cid: &str, rt: &str) -> Result<Auth, String> {
        let c = OAuthClientBuilder::new(cid, WEB_REDIRECT, WEB_SCOPES.to_vec()).build().map_err(|e| e.to_string())?;
        let t = c.refresh_token_async(rt).await.map_err(|e| e.to_string())?;
        let edit = can_edit(&t);
        let refresh = if t.refresh_token.is_empty() { rt.to_string() } else { t.refresh_token };
        Ok(Auth { client_id: cid.into(), refresh, access: t.access_token, expires: t.expires_at, edit })
    }

    // Client ID et jeton gardés ; après « Log out » il ne reste que le Client ID, pour ne pas avoir à le recoller.
    fn saved(&self) -> (String, String) {
        let v: Value = std::fs::read_to_string(self.dir.join("webapi.json")).ok().and_then(|t| serde_json::from_str(&t).ok()).unwrap_or(Value::Null);
        (v["client_id"].as_str().unwrap_or("").into(), v["refresh_token"].as_str().unwrap_or("").into())
    }

    async fn connected(&self, a: Auth) {
        self.save(&a);
        let edit = a.edit;
        *self.auth.lock().await = Some(a);
        emit(json!({"ev": "web", "ok": true, "known": true, "edit": edit}));
    }

    async fn sign_in(&self, cid: String) {
        static NEXT: AtomicU32 = AtomicU32::new(1);
        let me = NEXT.fetch_add(1, Relaxed);
        if self.signing.swap(me, Relaxed) != 0 {  // une page attend déjà (fermée sans répondre ?) : on libère son port
            if let Ok(mut s) = tokio::net::TcpStream::connect("127.0.0.1:5589").await {
                let _ = s.write_all(b"GET / HTTP/1.1\r\n\r\n").await;
                let _ = tokio::time::timeout(Duration::from_secs(2), s.read_to_end(&mut Vec::new())).await;
            }
            tokio::time::sleep(Duration::from_millis(150)).await;
        }
        let r = sign_in(cid.clone(), WEB_REDIRECT, WEB_SCOPES, "Glass is connected to Spotify! You can close this page.").await;
        if self.signing.compare_exchange(me, 0, Relaxed, Relaxed).is_err() { return; }  // remplacée par une page plus récente
        match r {
            Ok(t) => { let edit = can_edit(&t); self.connected(Auth { client_id: cid, refresh: t.refresh_token, access: t.access_token, expires: t.expires_at, edit }).await }
            Err(e) => emit(json!({"ev": "web", "ok": self.auth.lock().await.is_some(), "known": !self.saved().0.is_empty(), "msg": format!("Sign-in refused: {e}")})),
        }
    }

    async fn token(&self) -> Result<String, String> {
        let mut g = self.auth.lock().await;
        let (cid, rt) = match g.as_ref() {
            None => return Err("Official Spotify not set up".into()),
            Some(a) if a.expires > Instant::now() + Duration::from_secs(60) => return Ok(a.access.clone()),
            Some(a) => (a.client_id.clone(), a.refresh.clone()),
        };
        let n = self.refresh(&cid, &rt).await?;
        self.save(&n);
        let tok = n.access.clone();
        *g = Some(n);
        Ok(tok)
    }

    // 429 (« trop de demandes ») : on attend le temps indiqué par Spotify puis on réessaie, 2 fois au plus.
    // Sauf pour la lecture : la réponse part tout de suite, Glass passe à YouTube.
    async fn call(&self, method: &str, path: &str, body: &Value, slow: bool) -> Result<(u16, Value), String> {
        let player = path.starts_with("/v1/me/player/");
        let m = reqwest::Method::from_bytes(method.as_bytes()).map_err(|e| e.to_string())?;
        let mut tries = 0;
        loop {
            if !player {
                let left = self.hold.lock().unwrap().saturating_duration_since(Instant::now()).as_secs();
                if left > 60 { return Ok((429, json!({"error": {"message": format!("too many requests, try again in {} min", left / 60 + 1)}}))); }
                self.wait_turn(slow).await;
            }
            let tok = self.token().await?;
            let mut req = self.http.request(m.clone(), format!("{}{path}", self.api)).bearer_auth(tok);
            req = if body.is_null() { req.header("Content-Length", "0") } else { req.header("Content-Type", "application/json").body(body.to_string()) };
            let r = req.send().await.map_err(|e| e.to_string())?;
            let st = r.status().as_u16();
            if st == 429 && !player {
                let secs = r.headers().get("retry-after").and_then(|v| v.to_str().ok()).and_then(|v| v.parse().ok()).unwrap_or(5);
                *self.hold.lock().unwrap() = Instant::now() + Duration::from_secs(secs);
                tries += 1;
                if tries < 3 { continue; }
            }
            let text = r.text().await.unwrap_or_default();
            return Ok((st, serde_json::from_str(&text).unwrap_or(Value::Null)));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::AtomicBool;

    #[test]
    fn songs_keep_the_order_of_the_list() {
        use librespot_protocol::{entity_extension_data::EntityExtensionData, extended_metadata::EntityExtensionDataArray, metadata};
        let id = |n: u8| SpotifyUri::from_uri(&format!("spotify:track:{n:022}")).unwrap();
        let data = |n: u8| {
            let mut t = metadata::Track::new();
            t.set_gid(vec![n; 16]);
            t.set_name(format!("song {n}"));
            t.album = Some(metadata::Album { gid: Some(vec![1; 16]), ..Default::default() }).into();
            let mut d = EntityExtensionData { entity_uri: id(n).to_uri(), ..Default::default() };
            d.extension_data.mut_or_insert_default().value = t.write_to_bytes().unwrap();
            d
        };
        let res = BatchedExtensionResponse { extended_metadata: vec![EntityExtensionDataArray { extension_data: vec![data(3), data(1)], ..Default::default() }], ..Default::default() };
        let names: Vec<_> = in_order(&[id(1), id(2), id(3), id(1)], res).iter().map(|v| v["title"].as_str().unwrap().to_string()).collect();
        assert_eq!(names, ["song 1", "song 3", "song 1"]);  // 2 : retirée de Spotify ; 1 : deux fois dans la liste
    }

    #[tokio::test(start_paused = true)]
    async fn a_refused_request_waits_for_its_turn() {
        let n = AtomicU32::new(0);
        let r = patient(|| async { if n.fetch_add(1, Relaxed) < 3 { Err(Error::resource_exhausted("limit")) } else { Ok(7) } }).await;
        assert_eq!((r.unwrap(), n.load(Relaxed)), (7, 4));
        let n = AtomicU32::new(0);
        assert!(patient(|| async { n.fetch_add(1, Relaxed); Err::<(), _>(Error::not_found("gone")) }).await.is_err());
        assert_eq!(n.load(Relaxed), 1);  // une vraie erreur n'attend pas
    }

    // Faux Spotify : note l'heure de chaque demande ; « limité » répond 429 (Retry-After: 1) la première fois.
    async fn fake(limited: bool) -> (Web, Arc<std::sync::Mutex<Vec<Instant>>>) {
        let l = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let api = format!("http://{}", l.local_addr().unwrap());
        let (seen, first) = (Arc::new(std::sync::Mutex::new(vec![])), Arc::new(AtomicBool::new(limited)));
        let log = seen.clone();
        tokio::spawn(async move {
            while let Ok((mut s, _)) = l.accept().await {
                log.lock().unwrap().push(Instant::now());
                let mut b = [0u8; 4096];
                let _ = s.read(&mut b).await;
                let r = if first.swap(false, Relaxed) { "HTTP/1.1 429 X\r\nRetry-After: 1\r\nConnection: close\r\nContent-Length: 2\r\n\r\n{}" }
                        else { "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\n{}" };
                let _ = s.write_all(r.as_bytes()).await;
            }
        });
        let auth = Auth { client_id: String::new(), refresh: String::new(), access: "x".into(), expires: Instant::now() + Duration::from_secs(3600), edit: false };
        let now = Instant::now();
        (Web { auth: Arc::new(tokio::sync::Mutex::new(Some(auth))), http: reqwest::Client::new(), dir: PathBuf::new(), api,
               turn: Arc::new(tokio::sync::Mutex::new(now)), hold: Arc::new(std::sync::Mutex::new(now)), signing: Default::default() }, seen)
    }

    #[tokio::test]
    async fn series_are_spaced_and_never_delay_the_player() {
        let (w, seen) = fake(false).await;
        let t0 = Instant::now();
        let slow: Vec<_> = (0..4).map(|_| { let w = w.clone(); tokio::spawn(async move { w.call("GET", "/v1/search", &Value::Null, true).await }) }).collect();
        tokio::time::sleep(Duration::from_millis(50)).await;
        assert_eq!(w.call("PUT", "/v1/me/player/play", &json!({}), false).await.unwrap().0, 200);
        assert!(t0.elapsed() < Duration::from_millis(330), "la lecture n'attend pas la série");
        for s in slow { assert_eq!(s.await.unwrap().unwrap().0, 200); }
        assert!(t0.elapsed() >= GAP * 3);
        assert_eq!(seen.lock().unwrap().len(), 5);
    }

    #[tokio::test]
    async fn waits_as_long_as_spotify_asks_then_tries_again() {
        let (w, seen) = fake(true).await;
        assert_eq!(w.call("GET", "/v1/search", &Value::Null, false).await.unwrap().0, 200);
        let v = seen.lock().unwrap().clone();
        assert_eq!(v.len(), 2);
        assert!(v[1] - v[0] >= Duration::from_millis(950));
    }

    #[tokio::test]
    async fn player_gets_the_refusal_at_once() {
        let (w, seen) = fake(true).await;
        let t0 = Instant::now();
        assert_eq!(w.call("PUT", "/v1/me/player/play", &json!({}), false).await.unwrap().0, 429);
        assert!(t0.elapsed() < Duration::from_millis(500));
        assert_eq!(seen.lock().unwrap().len(), 1);
    }

    #[tokio::test]
    async fn long_limit_answers_without_asking() {
        let (w, seen) = fake(false).await;
        *w.hold.lock().unwrap() = Instant::now() + Duration::from_secs(600);
        assert_eq!(w.call("GET", "/v1/search", &Value::Null, true).await.unwrap().0, 429);
        assert!(seen.lock().unwrap().is_empty());
    }
}

#[tokio::main(flavor = "current_thread")]  // un seul thread : le moteur dort quand il n'a rien à faire
async fn main() {
    env_logger::Builder::from_env(env_logger::Env::default().default_filter_or("off")).target(env_logger::Target::Stderr).init();
    // Données à côté de l'exe (Windows) ou dans le dossier donné par Glass (Mac : l'app elle-même est en lecture seule)
    let data = std::env::var_os("GLASS_DATA").map(PathBuf::from).unwrap_or_else(|| std::env::current_exe().unwrap().parent().unwrap().to_path_buf());
    let dir: PathBuf = data.join("spotify-cache");
    let cache = Cache::new(Some(&dir), None, None, None).ok();
    let config = SessionConfig::default();

    // Commandes lues dès le début : Glass fermé (ou déconnecté) pendant la page de connexion arrête aussi le moteur
    let (tx, mut cmds) = tokio::sync::mpsc::unbounded_channel::<String>();
    tokio::spawn(async move {
        let mut lines = BufReader::new(tokio::io::stdin()).lines();
        while let Ok(Some(l)) = lines.next_line().await { let _ = tx.send(l); }
        std::process::exit(0);  // stdin fermé = Glass s'est fermé
    });

    let mut fresh = false;  // connexion faite à l'instant dans le navigateur
    let mut creds = cache.as_ref().and_then(Cache::credentials);
    let session = loop {
        let c = match creds.take() {
            Some(c) => c,
            None => {
                emit(json!({"ev": "status", "msg": "Sign in to Spotify in the page that just opened", "login": true}));
                match sign_in(config.client_id.clone(), "http://127.0.0.1:5588/login", SCOPES, "Connected! You can close this page and go back to Glass.").await {
                    Ok(t) => { fresh = true; Credentials::with_access_token(t.access_token) }
                    Err(e) => { emit(json!({"ev": "error", "msg": format!("Sign-in refused: {e}")})); std::process::exit(1); }
                }
            }
        };
        emit(json!({"ev": "status", "msg": "Connecting to Spotify..."}));
        let s = Session::new(config.clone(), cache.clone());
        match s.connect(c, true).await {
            Ok(()) => {
                // librespot arrête tout le programme (exit) quand Spotify annonce un compte sans Premium. Cette connexion n'a servi qu'à s'identifier :
                // elle est fermée ici, avant l'annonce (un seul thread et pas d'await : rien n'a encore été lu). La bibliothèque et les paroles passent par le web.
                let web = Session::new(config.clone(), cache.clone());
                web.set_username(&s.username());
                web.set_auth_data(&s.auth_data());
                break web;
            }
            Err(e) => emit(json!({"ev": "status", "msg": format!("Session expired ({e}), reconnecting...")})),
        }
    };
    emit(json!({"ev": "ready", "user": session.username()}));
    tokio::spawn(load_library(session.clone()));

    let http = reqwest::Client::new();
    let web = Web { auth: Default::default(), http: http.clone(), dir: dir.clone(), api: "https://api.spotify.com".into(),
                    turn: Arc::new(tokio::sync::Mutex::new(Instant::now())), hold: Arc::new(std::sync::Mutex::new(Instant::now())), signing: Default::default() };
    {
        let web = web.clone();
        tokio::spawn(async move {
            let (cid, rt) = web.saved();
            let mut msg = Value::Null;
            if !rt.is_empty() {
                match web.refresh(&cid, &rt).await {
                    Ok(a) => return web.connected(a).await,
                    Err(e) => msg = format!("Spotify reconnect: {e}").into(),
                }
            }
            let mut ev = json!({"ev": "web", "ok": false, "known": !cid.is_empty()});
            if fresh && !cid.is_empty() {  // tu viens de te connecter : la 2e autorisation (lecteur, modifications) s'enchaîne toute seule
                emit(ev);
                return web.sign_in(cid).await;
            }
            if !msg.is_null() { ev["msg"] = msg; }
            emit(ev);
        });
    }

    while let Some(line) = cmds.recv().await {
        let Ok(v) = serde_json::from_str::<Value>(&line) else { continue };
        let s = |k: &str| v[k].as_str().unwrap_or("").to_string();
        match v["cmd"].as_str().unwrap_or("") {
            "library" => { tokio::spawn(load_library(session.clone())); }
            "tracks" => { tokio::spawn(load_tracks(session.clone(), s("uri"))); }
            "lyrics" => { tokio::spawn(lyrics(session.clone(), http.clone(), v)); }
            "search" => {  // catalogue Spotify (Web API, app développeur)
                let (web, q) = (web.clone(), s("q"));
                tokio::spawn(async move {
                    let items: Vec<Value> = match web.call("GET", &format!("/v1/search?type=track&limit=10&q={}", urlencode(&q)), &Value::Null, false).await {
                        Ok((200, d)) => d["tracks"]["items"].as_array().cloned().unwrap_or_default().iter().map(web_track).collect(),
                        _ => vec![],
                    };
                    emit(json!({"ev": "search", "q": q, "items": items}));
                });
            }
            "token" => {  // jeton pour le lecteur web Spotify intégré
                let web = web.clone();
                tokio::spawn(async move {
                    match web.token().await {
                        Ok(t) => emit(json!({"ev": "token", "token": t})),
                        Err(e) => emit(json!({"ev": "status", "msg": e})),
                    }
                });
            }
            "api" => {  // lancer un titre, aléatoire, répétition...
                let (web, method, path, body, id) = (web.clone(), s("method"), s("path"), v["body"].clone(), v["id"].clone());
                tokio::spawn(async move {
                    let (st, msg, data) = match web.call(&method, &path, &body, false).await {
                        Ok((st, d)) => (st, d["error"]["message"].as_str().unwrap_or("").to_string(), d),
                        Err(e) => (0, e, Value::Null),
                    };
                    emit(json!({"ev": "api", "id": id, "status": st, "msg": msg, "data": data}));  // data : ex. la playlist créée
                });
            }
            "get" => {  // lecture dans la Web API (artistes, albums...) : la réponse complète revient à Glass
                let (web, path, id, slow) = (web.clone(), s("path"), v["id"].clone(), v["slow"] == true);  // slow : recherches en série, espacées
                tokio::spawn(async move {
                    match web.call("GET", &path, &Value::Null, slow).await {
                        Ok((st, d)) => emit(json!({"ev": "get", "id": id, "status": st, "data": d})),
                        Err(e) => emit(json!({"ev": "get", "id": id, "status": 0, "msg": e})),
                    }
                });
            }
            "webauth" => {
                let (web, mut cid) = (web.clone(), s("client_id"));
                if cid.is_empty() { cid = web.saved().0; }  // l'app déjà enregistrée
                tokio::spawn(async move { web.sign_in(cid).await });
            }
            _ => {}
        }
    }
}
