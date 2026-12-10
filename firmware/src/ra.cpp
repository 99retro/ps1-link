#include "ra.h"
#include "live.h"

#include <Preferences.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"

static const char *URL = "https://retroachievements.org/dorequest.php";
static const int PLAYSTATION = 12;   // RetroAchievements console id

static WebServer *web;
static String agent, user, token;
static String profile;               // cached answer of /api/ra
static uint32_t profile_at;
static String *sink;                 // where the answer goes: a String, or straight to the browser when null

static String quoted(const String &s) {
    String out = "\"";
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if ((uint8_t)c < 0x20) out += ' ';
        else out += c;
    }
    return out + "\"";
}

static String urlencoded(const String &s) {
    String out;
    char hex[4];
    for (size_t i = 0; i < s.length(); i++) {
        uint8_t c = s[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') out += (char)c;
        else { snprintf(hex, sizeof hex, "%%%02X", c); out += hex; }
    }
    return out;
}

// "Key":"value" and "Key":123 in a flat JSON answer (the login one). Enough for the three fields read here.
static String field(const String &body, const char *key) {
    String k = String("\"") + key + "\":";
    int at = body.indexOf(k);
    if (at < 0) return "";
    at += k.length();
    if (body[at] != '"') {
        int end = at;
        while (end < (int)body.length() && (isdigit(body[end]) || body[end] == '-')) end++;
        return body.substring(at, end);
    }
    String out;
    for (at++; at < (int)body.length() && body[at] != '"'; at++) {
        if (body[at] == '\\' && at + 1 < (int)body.length()) at++;
        out += body[at];
    }
    return out;
}

static esp_err_t on_data(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    if (sink) {
        if (sink->length() + event->data_len > 16000) return ESP_FAIL;   // the answers kept in memory are small
        sink->concat((const char *)event->data, event->data_len);
    } else {
        web->sendContent((const char *)event->data, event->data_len);
    }
    return ESP_OK;
}

// One POST to the site (certificate checked against the built-in bundle). With into == nullptr the
// answer is streamed to the browser as it arrives: the game list is ~90 KB and a set can pass 100 KB.
// ponytail: runs inside the web request, so the interface waits 1 to 3 s while the site answers.
static bool request(const String &form, String *into) {
    sink = into;
    esp_http_client_config_t config = {};
    config.url = URL;
    config.user_agent = agent.c_str();
    config.timeout_ms = 20000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_data;
    esp_http_client_handle_t http = esp_http_client_init(&config);
    esp_http_client_set_method(http, HTTP_METHOD_POST);
    esp_http_client_set_header(http, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(http, form.c_str(), form.length());
    bool ok = esp_http_client_perform(http) == ESP_OK && esp_http_client_get_status_code(http) == 200;
    esp_http_client_cleanup(http);
    return ok;
}

static String credentials() { return "&u=" + urlencoded(user) + "&t=" + urlencoded(token); }

static void send_json(const String &body) { web->send(200, "application/json; charset=utf-8", body); }

static void stream(const String &form) {
    if (!token.length()) return send_json("{\"Success\":false,\"Error\":\"sem conta\"}");
    web->setContentLength(CONTENT_LENGTH_UNKNOWN);
    web->send(200, "application/json; charset=utf-8", "");
    request(form + credentials(), nullptr);   // on failure the browser gets a cut answer and says the site did not answer
    web->sendContent("");
}

static void api_profile() {
    if (!token.length()) return send_json("{\"ok\":true,\"linked\":false}");
    if (!profile.length() || millis() - profile_at > 600000) {
        String body;
        if (!request("r=login2" + credentials(), &body)) return send_json("{\"ok\":true,\"linked\":false,\"error\":\"O RetroAchievements não respondeu.\"}");
        if (field(body, "Token").isEmpty())
            return send_json("{\"ok\":true,\"linked\":false,\"error\":\"O RetroAchievements recusou a conta salva. Entre de novo.\"}");
        profile = "{\"ok\":true,\"linked\":true,\"user\":" + quoted(field(body, "User")) + ",\"hardcore\":" + String(field(body, "Score").toInt()) +
                  ",\"softcore\":" + String(field(body, "SoftcoreScore").toInt()) + "}";
        profile_at = millis();
    }
    send_json(profile);
}

static void api_login() {
    String name = web->arg("user"), pass = web->arg("pass");
    if (!name.length() || name.length() > 32 || !pass.length() || pass.length() > 64) return send_json("{\"ok\":false,\"error\":\"Usuário ou senha inválidos.\"}");
    String body;
    if (!request("r=login2&u=" + urlencoded(name) + "&p=" + urlencoded(pass), &body)) return send_json("{\"ok\":false,\"error\":\"O RetroAchievements não respondeu.\"}");
    String got = field(body, "Token");
    if (got.isEmpty()) return send_json("{\"ok\":false,\"error\":\"Usuário ou senha não aceitos.\"}");
    user = field(body, "User");
    token = got;
    profile = "";
    Preferences prefs;                 // same place the SC64 Link firmware keeps them
    prefs.begin("ra");
    prefs.putString("user", user);
    prefs.putString("token", token);
    live_account_changed();
    send_json("{\"ok\":true}");
}

static void api_logout() {
    Preferences prefs;
    prefs.begin("ra");
    prefs.remove("user");
    prefs.remove("token");
    user = token = profile = "";
    live_account_changed();
    send_json("{\"ok\":true}");
}

static bool game_id(String &id) {
    id = web->arg("id");
    if (id.length() < 1 || id.length() > 7) return false;
    for (size_t i = 0; i < id.length(); i++) if (!isdigit(id[i])) return false;
    return true;
}

void ra_begin(WebServer &server, const char *version) {
    web = &server;
    agent = String("PS1Link/") + version + " (ESP32-S3; sd2psXtd)";
    Preferences prefs;
    prefs.begin("ra", true);
    user = prefs.getString("user", "");
    token = prefs.getString("token", "");
    prefs.end();
    server.on("/api/ra", HTTP_GET, api_profile);
    server.on("/api/ra/login", HTTP_POST, api_login);
    server.on("/api/ra/logout", HTTP_POST, api_logout);
    server.on("/api/ra/games", HTTP_GET, []() { stream(String("r=gameslist&c=") + PLAYSTATION); });
    server.on("/api/ra/game", HTTP_GET, []() {
        String id;
        if (!game_id(id)) return send_json("{\"Success\":false,\"Error\":\"jogo inválido\"}");
        stream("r=patch&g=" + id);
    });
    server.on("/api/ra/unlocks", HTTP_GET, []() {
        String id;
        if (!game_id(id)) return send_json("{\"Success\":false,\"Error\":\"jogo inválido\"}");
        stream("r=unlocks&h=0&g=" + id);
    });
}
