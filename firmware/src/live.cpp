// RetroAchievements while playing.
//
// The loader on the console names the game (hash of its boot file, the way RetroAchievements
// computes it); rc_client loads the set and, by reading memory through read_memory(), tells us which
// bytes it needs. Those go to the agent as a watch list, and what the agent reports keeps a mirror
// of them here. A frame is judged only when the mirror is exactly the console's memory as of that
// frame (ps1link::Mirror::frame), and never on a byte that has not arrived: such a frame is
// abandoned from inside read_memory, before any achievement is tested.
//
// Softcore only: the console cannot be held to hardcore rules from the outside, and frames in which
// more changed than the link carries are skipped.
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <freertos/idf_additions.h>
#include <setjmp.h>
#include <time.h>

#include "link.h"
#include "link_core.h"
#include "live.h"
#include "rc_client.h"

#include <PNGdec.h>
#include <esp_heap_caps.h>
#include <new>
#include <vector>

static const uint32_t SILENT_MS = 3000;     // no frame for this long: nobody is playing

static rc_client_t *rc;
static const char *version;
static ps1link::Mirror mirror;
static ps1link::Popups popups;              // only the live task touches it
// The language of the popup's headline and of the web page (web/lang/), or "" while nobody has
// chosen: the page of the first browser to come along then says which, and until then it is the
// Portuguese this was born with. Kept in the "live" preferences.
static char ui_lang[3] = "";
static const char *const UI_LANGS[] = {"pt", "en", "es", "fr", "de", "it", "ja", "zh"};
// The popup's font is 5x7 ASCII: no accents, and nothing for Japanese or Chinese, which get English.
static const char *popup_heading() {
    static const char *const HEADINGS[] = {"CONQUISTA DESBLOQUEADA", "ACHIEVEMENT UNLOCKED", "LOGRO DESBLOQUEADO", "SUCCES DEBLOQUE",
                                           "ERFOLG FREIGESCHALTET", "OBIETTIVO SBLOCCATO", "ACHIEVEMENT UNLOCKED", "ACHIEVEMENT UNLOCKED"};
    for (size_t i = 0; i < sizeof UI_LANGS / sizeof *UI_LANGS; i++)
        if (!strcmp(ui_lang, UI_LANGS[i])) return HEADINGS[i];
    return HEADINGS[0];
}
static bool in_frame;
static jmp_buf frame_abort;
static uint32_t judged, abandoned, seen_resets;

static SemaphoreHandle_t shown_lock;        // guards everything below, which web and MQTT read
static String shown_state = "starting", shown_phase = "starting", shown_user, shown_game, shown_file, shown_hash, shown_presence, shown_icon;
static String unlock_title, unlock_text, unlock_badge;
static String popup_request, popup_badge;   // a popup asked for on the web, to see what it looks like, and the image for its icon
// Unlocks whose popup is still to be made: the badge has to be fetched first. Only the live task touches it.
struct Wanted {
    std::string heading, title, image;
    uint32_t id;                            // of the achievement, 0 for a popup asked for on the web
};
static std::vector<Wanted> wanted;
static uint32_t shown_id, shown_unlocked, shown_total, shown_points, unlock_points, unlock_count;
static uint32_t stat_frames, stat_whole, stat_gaps, stat_resets, stat_watched, stat_judged, stat_abandoned, stat_sent, stat_agent, stat_unknown, stat_refused, stat_table, stat_capacity, stat_repacks;
static bool shown_playing, shown_full;
static volatile uint32_t stat_icon_ms, stat_icon_bytes, stat_icon_status;   // the last icon fetched: how long, how big, what the server said
static volatile bool stat_icon_ok;
static volatile uint32_t stat_popup_took;   // how long the last popup was on its way to the agent
// Where the time of handing commands to the card goes (totals since this board started; /api/live).
static volatile uint32_t stat_sends, stat_send_ms, stat_send_bytes, stat_send_failed, stat_down, stat_batch;
// A look at console memory the set does not read, to find out what a BIOS keeps where:
// /api/live/peek?a=<hex address>&n=<1..64>, asked twice (the bytes take a moment to arrive).
static uint32_t peek_at;
static uint8_t peek_count, peek_value[64];
static uint64_t peek_known;
static volatile bool account_changed = true;
static volatile uint32_t last_frame_ms;

// phase: what the web page translates; text: the same for the serial log and /api/live.
static void show_state(const char *phase, const String &text) {
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    shown_phase = phase;
    shown_state = text;
    xSemaphoreGive(shown_lock);
    Serial.printf("live: %s\n", text.c_str());
}

// ---------------------------------------------------------------- what was played

// One line per game the console announced, newest first, kept across restarts: enough to tell,
// after an evening of playing, which games the agent started in and which were recognised.
struct Played {
    uint32_t started;                   // seconds since 1970; 0 when the clock was not set yet
    uint32_t game;                      // RetroAchievements id, 0 when it does not know the disc
    uint16_t minutes, before, after, total, unlocks, popups;
    uint8_t status, flags;
    char file[20], title[44];
};
enum { PLAYED_ANNOUNCED, PLAYED_UNKNOWN, PLAYED_FAILED, PLAYED_LOADED };   // status: how far the set got
enum { PLAYED_AGENT = 1, PLAYED_FULL = 2, PLAYED_NO_POPUP = 4 };          // flags
static const int PLAYED_MAX = 24;
static Played played[PLAYED_MAX];       // guarded by shown_lock, like everything the web reads
static int played_count;
static bool played_open, played_dirty, played_counted;
static uint32_t played_saved_ms, played_ms, played_quiet_ms, played_popups;

static void history_save() {
    if (!played_dirty) return;
    Preferences prefs;
    prefs.begin("played");
    prefs.putBytes("list", played, sizeof(Played) * played_count);
    played_dirty = false;
    played_saved_ms = millis();
}

static void history_load() {
    Preferences prefs;
    prefs.begin("played", true);
    size_t size = prefs.getBytesLength("list");
    if (size && size % sizeof(Played) == 0 && size <= sizeof played) {
        prefs.getBytes("list", played, size);
        played_count = size / sizeof(Played);
    }
}

static void history_end() {
    if (!played_open) return;
    played_open = false;
    history_save();
}

// The console said which game it is starting (or the agent turned up with one already running).
static void history_begin(const String &file) {
    history_end();
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    if (played_count == PLAYED_MAX) played_count--;
    memmove(&played[1], &played[0], sizeof(Played) * played_count);
    played_count++;
    played[0] = Played();
    time_t clock = time(nullptr);
    played[0].started = clock > 1700000000 ? (uint32_t)clock : 0;
    strlcpy(played[0].file, file.c_str(), sizeof played[0].file);
    xSemaphoreGive(shown_lock);
    played_open = played_dirty = true;
    played_counted = false;
    played_ms = played_quiet_ms = 0;
    played_popups = popups.done;
}

// Once a second: what the line of the game being played says by now.
static void history_touch(bool playing, uint32_t unlocked, uint32_t total) {
    if (!played_open) return;
    Played now = played[0];
    const rc_client_game_t *game = rc_client_get_game_info(rc);
    if (game) {
        now.status = PLAYED_LOADED;
        now.game = game->id;
        strlcpy(now.title, game->title, sizeof now.title);
        now.total = total;
        now.after = unlocked;
        if (!played_counted) {
            now.before = unlocked;
            played_counted = true;
        }
    }
    if (playing) {
        now.flags |= PLAYED_AGENT;
        played_ms += 1000;
        played_quiet_ms = 0;
        if (mirror.full) now.flags |= PLAYED_FULL;
        bool no_room = mirror.complete() && mirror.table_used + ps1link::POPUP_TABLE_BYTES > mirror.capacity();
        now.flags = no_room || !mirror.popups ? now.flags | PLAYED_NO_POPUP : now.flags & ~PLAYED_NO_POPUP;
    } else {
        played_quiet_ms += 1000;
    }
    now.minutes = played_ms / 60000;
    now.popups = popups.done - played_popups;
    if (memcmp(&now, &played[0], sizeof now)) {
        xSemaphoreTake(shown_lock, portMAX_DELAY);
        played[0] = now;
        xSemaphoreGive(shown_lock);
        played_dirty = true;
    }
    if (played_quiet_ms >= 60000) history_end();                       // switched off, or back at the menu
    else if (millis() - played_saved_ms >= 300000) history_save();     // flash is written rarely
}

String live_history_json() {
    if (!shown_lock) return "[]";
    String out = "[";
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    for (int i = 0; i < played_count; i++) {
        const Played &p = played[i];
        String title, file;
        for (const char *c = p.title; *c; c++) { if (*c == '"' || *c == '\\') title += '\\'; title += (uint8_t)*c < 0x20 ? ' ' : *c; }
        for (const char *c = p.file; *c; c++) { if (*c == '"' || *c == '\\') file += '\\'; file += (uint8_t)*c < 0x20 ? ' ' : *c; }
        out += String(i ? "," : "") + "{\"started\":" + p.started + ",\"minutes\":" + p.minutes + ",\"status\":" + p.status + ",\"id\":" + p.game +
               ",\"title\":\"" + title + "\",\"file\":\"" + file + "\",\"before\":" + p.before + ",\"after\":" + p.after + ",\"total\":" + p.total +
               ",\"unlocks\":" + p.unlocks + ",\"popups\":" + p.popups + ",\"agent\":" + (p.flags & PLAYED_AGENT ? "true" : "false") +
               ",\"full\":" + (p.flags & PLAYED_FULL ? "true" : "false") + ",\"no_popup\":" + (p.flags & PLAYED_NO_POPUP ? "true" : "false") +
               ",\"open\":" + (i == 0 && played_open ? "true" : "false") + "}";
    }
    xSemaphoreGive(shown_lock);
    return out + "]";
}

// ---------------------------------------------------------------- memory for rc_client

static uint32_t read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes, rc_client_t *) {
    bool missing = false;
    for (uint32_t i = 0; i < num_bytes; i++) {
        if (!mirror.want(address + i)) return 0;        // not console memory, or the table is full
        if (!mirror.read(address + i, buffer[i])) {
            buffer[i] = 0;
            missing = true;
        }
    }
    if (missing && in_frame) longjmp(frame_abort, 1);
    return num_bytes;
}

// ---------------------------------------------------------------- server calls

struct Body {
    char *data;
    size_t length;
};

static esp_err_t on_http(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    Body *body = (Body *)event->user_data;
    char *grown = (char *)realloc(body->data, body->length + event->data_len + 1);
    if (!grown) return ESP_FAIL;
    memcpy(grown + body->length, event->data, event->data_len);
    body->data = grown;
    body->length += event->data_len;
    body->data[body->length] = 0;
    return ESP_OK;
}

// Blocking HTTPS request, certificates checked against the built-in bundle. rc_client is only ever
// driven from the live task, so blocking it here is fine.
static SemaphoreHandle_t http_lock;         // one request at a time: icons are fetched from another task

static void server_call(const rc_api_request_t *request, rc_client_server_callback_t callback, void *callback_data,
                        rc_client_t *client) {
    xSemaphoreTake(http_lock, portMAX_DELAY);
    char agent[160];
    int n = snprintf(agent, sizeof agent, "PS1Link/%s (ESP32-S3; sd2psXtd) ", version);
    rc_client_get_user_agent_clause(client, agent + n, sizeof agent - n);
    Body body = {};
    esp_http_client_config_t config = {};
    config.url = request->url;
    config.user_agent = agent;
    config.timeout_ms = 30000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_http;
    config.user_data = &body;
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (request->post_data) {
        esp_http_client_set_method(http, HTTP_METHOD_POST);
        esp_http_client_set_header(http, "Content-Type",
                                   request->content_type ? request->content_type : "application/x-www-form-urlencoded");
        esp_http_client_set_post_field(http, request->post_data, strlen(request->post_data));
    }
    rc_api_server_response_t response = {};
    response.http_status_code = esp_http_client_perform(http) == ESP_OK ? esp_http_client_get_status_code(http)
                                                                        : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
    response.body = body.data ? body.data : "";
    response.body_length = body.length;
    esp_http_client_cleanup(http);
    xSemaphoreGive(http_lock);                   // the answer may start the next request
    callback(&response, callback_data);
    free(body.data);
}

// ---------------------------------------------------------------- the popup's icon

// A PNG from the web (an achievement's badge, a game's icon) as the agent's icon; "" when it cannot
// be had. Blocks the live task for the time of one request, as the server calls do.
static std::string fetch_icon_locked(const std::string &url);

static std::string fetch_icon(const std::string &url) {
    if (url.empty() || WiFi.status() != WL_CONNECTED) return std::string();
    xSemaphoreTake(http_lock, portMAX_DELAY);    // also keeps the one PNG decoder to one user
    std::string icon = fetch_icon_locked(url);
    xSemaphoreGive(http_lock);
    return icon;
}

static std::string fetch_icon_locked(const std::string &url) {
    Body body = {};
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = 6000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_http;
    config.user_data = &body;
    uint32_t started = millis();
    esp_http_client_handle_t http = esp_http_client_init(&config);
    bool ok = esp_http_client_perform(http) == ESP_OK;
    stat_icon_status = esp_http_client_get_status_code(http);
    ok = ok && stat_icon_status == 200 && body.length > 64 && body.length < 200000;
    esp_http_client_cleanup(http);
    stat_icon_ms = millis() - started;
    stat_icon_bytes = body.length;
    std::string icon;
    static PNG *png;                                                                 // some 48 KB, and only ever one at a time
    if (!png) {
        void *room = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM);
        if (room) png = new (room) PNG;
    }
    ok = ok && png;
    static uint16_t *pixels;                                                         // the line being decoded
    struct Decode {
        uint8_t *rgb;
        int width, height;
    };
    static Decode decode;
    if (ok && png->openRAM((uint8_t *)body.data, body.length, [](PNGDRAW *draw) -> int {
            if (draw->y >= decode.height || draw->iWidth != decode.width) return 0;
            png->getLineAsRGB565(draw, pixels, PNG_RGB565_LITTLE_ENDIAN, 0x00501810);   // see-through shows the popup's own colour (00BBGGRR)
            for (int x = 0; x < decode.width; x++) {
                uint8_t *to = &decode.rgb[(draw->y * decode.width + x) * 3];
                to[0] = (pixels[x] >> 11) << 3;
                to[1] = (pixels[x] >> 5 & 0x3F) << 2;
                to[2] = (pixels[x] & 0x1F) << 3;
            }
            return 1;
        }) == PNG_SUCCESS) {
        decode.width = png->getWidth();
        decode.height = png->getHeight();
        if (decode.width >= 16 && decode.width <= 256 && decode.height >= 16 && decode.height <= 256) {
            decode.rgb = (uint8_t *)heap_caps_calloc(decode.width * decode.height, 3, MALLOC_CAP_SPIRAM);
            pixels = (uint16_t *)heap_caps_malloc(decode.width * 2, MALLOC_CAP_SPIRAM);
            if (decode.rgb && pixels && png->decode(nullptr, 0) == PNG_SUCCESS) icon = ps1link::popup_icon(decode.rgb, decode.width, decode.height);
            free(decode.rgb);
            free(pixels);
        }
        png->close();
    }
    free(body.data);
    stat_icon_ok = !icon.empty();
    Serial.printf("live: icon %s: %s\n", url.c_str(), icon.empty() ? "not available" : "ok");
    return icon;
}

// The badges of the achievements still locked are fetched as soon as a game is loaded, one every
// second or so, so that the popup of an unlock does not have to wait for its icon.
struct IconJob {
    uint32_t id;
    char badge[12];
};
struct IconSlot {
    uint32_t id;
    uint8_t data[ps1link::POPUP_ICON_BYTES];
};
static const unsigned ICONS_MAX = 256;
static QueueHandle_t icon_jobs;
static SemaphoreHandle_t icon_lock;
static IconSlot *icon_slots;                // in PSRAM
static volatile unsigned icon_count, icon_round;   // icon_round changes with the game: older answers are dropped

static std::string icon_ready(uint32_t id) {
    std::string icon;
    xSemaphoreTake(icon_lock, portMAX_DELAY);
    for (unsigned i = 0; i < icon_count && icon.empty(); i++)
        if (icon_slots[i].id == id) icon.assign((const char *)icon_slots[i].data, sizeof icon_slots[i].data);
    xSemaphoreGive(icon_lock);
    return icon;
}

static void icon_task(void *) {
    for (;;) {
        IconJob job;
        if (!xQueueReceive(icon_jobs, &job, portMAX_DELAY)) continue;
        unsigned round = icon_round;
        std::string icon = fetch_icon(std::string("https://media.retroachievements.org/Badge/") + job.badge + ".png");
        xSemaphoreTake(icon_lock, portMAX_DELAY);
        if (icon.size() == sizeof icon_slots[0].data && round == icon_round && icon_count < ICONS_MAX) {
            icon_slots[icon_count].id = job.id;
            memcpy(icon_slots[icon_count].data, icon.data(), icon.size());
            icon_count = icon_count + 1;
        }
        xSemaphoreGive(icon_lock);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// A game was loaded: forget the last one's icons and line up this one's.
static void icons_wanted() {
    xSemaphoreTake(icon_lock, portMAX_DELAY);
    icon_round = icon_round + 1;
    icon_count = 0;
    xSemaphoreGive(icon_lock);
    xQueueReset(icon_jobs);
    rc_client_achievement_list_t *list = rc_client_create_achievement_list(rc, RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    if (!list) return;
    for (uint32_t b = 0; b < list->num_buckets; b++)
        for (uint32_t a = 0; a < list->buckets[b].num_achievements; a++) {
            const rc_client_achievement_t *achievement = list->buckets[b].achievements[a];
            if (achievement->unlocked || !achievement->badge_name[0]) continue;
            IconJob job = {};
            job.id = achievement->id;
            strlcpy(job.badge, achievement->badge_name, sizeof job.badge);
            xQueueSend(icon_jobs, &job, 0);          // more than the queue holds: fetched when they unlock
        }
    rc_client_destroy_achievement_list(list);
}

static void on_done(int result, const char *error_message, rc_client_t *, void *userdata) {
    *(int *)userdata = result;
    if (result != RC_OK) Serial.printf("live: %s\n", error_message ? error_message : "request failed");
}

static void on_event(const rc_client_event_t *event, rc_client_t *) {
    if (event->type == RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED) {
        char image[160] = "";
        rc_client_achievement_get_image_url(event->achievement, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, image, sizeof image);
        xSemaphoreTake(shown_lock, portMAX_DELAY);
        unlock_title = event->achievement->title;
        unlock_text = event->achievement->description;
        unlock_badge = image;
        unlock_points = event->achievement->points;
        unlock_count++;
        if (played_open) {
            played[0].unlocks++;
            played_dirty = true;
        }
        xSemaphoreGive(shown_lock);
        if (wanted.size() < 4)
            wanted.push_back({std::string(popup_heading()) + " +" + std::to_string(event->achievement->points), event->achievement->title, image, event->achievement->id});
        Serial.printf("live: UNLOCKED %s (%lu)\n", event->achievement->title, (unsigned long)event->achievement->points);
    } else if (event->type == RC_CLIENT_EVENT_SERVER_ERROR) {
        Serial.printf("live: server error in %s: %s\n", event->server_error->api, event->server_error->error_message);
    }
}

// ---------------------------------------------------------------- game

static bool logged_in() { return rc_client_get_user_info(rc) != nullptr; }
static bool game_loaded() { return rc_client_get_game_info(rc) != nullptr; }

static void login() {
    Preferences prefs;
    prefs.begin("ra", true);
    String user = prefs.getString("user", ""), token = prefs.getString("token", "");
    prefs.end();
    if (logged_in()) {
        rc_client_unload_game(rc);
        rc_client_logout(rc);
    }
    if (!user.length() || !token.length()) return show_state("no_account", "no account: sign in on the Conquistas screen");
    int result = RC_NO_RESPONSE;
    rc_client_begin_login_with_token(rc, user.c_str(), token.c_str(), on_done, &result);
    if (result != RC_OK) return show_state("login_failed", "RetroAchievements did not accept the saved login");
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    shown_user = rc_client_get_user_info(rc)->display_name;
    xSemaphoreGive(shown_lock);
    show_state("idle", "signed in, waiting for a game");
}

// hash: 32 hex digits. The set is loaded with nothing watched yet; rc_client's first reads fill the list.
static bool start_game(const String &hash, const String &file, uint8_t agent) {
    rc_client_unload_game(rc);
    mirror.clear(agent != ps1link::FRAME_GAME_V1, agent >= ps1link::FRAME_GAME_V3, agent >= ps1link::FRAME_GAME ? 16 : 8);
    seen_resets = judged = abandoned = 0;
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    shown_game = shown_presence = shown_icon = "";
    shown_id = shown_unlocked = shown_total = 0;
    shown_file = file;
    shown_hash = hash;
    xSemaphoreGive(shown_lock);
    show_state("loading", "loading " + file);
    int result = RC_NO_RESPONSE;
    rc_client_begin_load_game(rc, hash.c_str(), on_done, &result);
    if (result != RC_OK) {
        if (result == RC_NO_GAME_LOADED) show_state("unknown_disc", "RetroAchievements does not know this disc: " + file);
        else show_state("load_failed", "could not load the set of " + file);
        if (played_open) {
            xSemaphoreTake(shown_lock, portMAX_DELAY);
            played[0].status = result == RC_NO_GAME_LOADED ? PLAYED_UNKNOWN : PLAYED_FAILED;
            xSemaphoreGive(shown_lock);
            played_dirty = true;
        }
        return false;
    }
    icons_wanted();
    rc_client_user_game_summary_t summary;
    rc_client_get_user_game_summary(rc, &summary);
    show_state("following", String("following ") + rc_client_get_game_info(rc)->title + ": " + summary.num_unlocked_achievements + " of " +
               summary.num_promoted_achievements + " unlocked, " + (unsigned)mirror.watched() + " bytes watched");
    return true;
}

static void describe() {
    char presence[256] = "", icon[160] = "";
    rc_client_user_game_summary_t summary = {};
    const rc_client_game_t *game = rc_client_get_game_info(rc);
    if (game) {
        rc_client_get_user_game_summary(rc, &summary);
        rc_client_get_rich_presence_message(rc, presence, sizeof presence);
        rc_client_game_get_image_url(game, icon, sizeof icon);
    }
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    uint32_t look_at = peek_at;
    uint8_t look_count = peek_count;
    xSemaphoreGive(shown_lock);
    uint8_t looked[64] = {};
    uint64_t looked_known = 0;
    for (int i = 0; game && i < look_count; i++)
        if (mirror.want(look_at + i) && mirror.read(look_at + i, looked[i])) looked_known |= 1ull << i;
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    if (look_at == peek_at && look_count == peek_count) {
        memcpy(peek_value, looked, sizeof looked);
        peek_known = looked_known;
    }
    if (game) {
        shown_game = game->title;
        shown_id = game->id;
        shown_unlocked = summary.num_unlocked_achievements;
        shown_total = summary.num_promoted_achievements;
        shown_points = summary.points_unlocked;
        shown_presence = presence;
        shown_icon = icon;
    }
    shown_playing = millis() - last_frame_ms < SILENT_MS && last_frame_ms;
    bool playing_now = shown_playing;
    uint32_t unlocked_now = summary.num_unlocked_achievements, total_now = summary.num_promoted_achievements;
    shown_full = mirror.full;
    stat_frames = mirror.frames;
    stat_whole = mirror.whole;
    stat_gaps = mirror.gaps;
    stat_resets = mirror.resets;
    stat_watched = mirror.watched();
    stat_table = mirror.table_used;
    stat_capacity = mirror.capacity();
    stat_repacks = mirror.repacks;
    stat_sent = mirror.sent;
    stat_agent = mirror.agent_count;
    stat_unknown = mirror.unknown;
    stat_refused = mirror.refused.size();
    stat_judged = judged;
    stat_abandoned = abandoned;
    xSemaphoreGive(shown_lock);
    history_touch(playing_now, unlocked_now, total_now);
}

static void judge() {
    in_frame = true;
    if (setjmp(frame_abort) == 0) {
        rc_client_do_frame(rc);
        judged++;
    } else {
        abandoned++;                        // rc_client reached for a byte we do not have yet: nothing was tested
    }
    in_frame = false;
}

// ---------------------------------------------------------------- task

static void task(void *) {
    uint32_t next_login = 0, next_describe = 0, next_idle = 0, next_load = 0;
    String want_hash, want_file;
    uint8_t want_agent = ps1link::FRAME_GAME_V1;   // which agent the disc installs (see link_core.h)
    {
        Preferences prefs;                  // the game being played when this board last restarted
        prefs.begin("live", true);
        want_hash = prefs.getString("hash", "");
        want_file = prefs.getString("file", "");
        want_agent = prefs.getUChar("agent", prefs.getBool("ranged", false) ? ps1link::FRAME_GAME_V2 : ps1link::FRAME_GAME_V1);
    }
    bool want_load = false;
    std::string pending;
    for (;;) {
        LinkFrame frame;
        bool got = link_take(frame, 20);
        uint32_t now = millis();
        if (WiFi.status() == WL_CONNECTED && (account_changed || (!logged_in() && (int32_t)(now - next_login) >= 0))) {
            account_changed = false;
            next_login = now + 30000;
            login();
            want_load = want_load || game_loaded();
        }
        if (got && frame.data[0] >= ps1link::FRAME_GAME_V1 && frame.data[0] <= ps1link::FRAME_GAME && frame.length >= 18) {
            want_agent = frame.data[0];
            want_hash = "";
            for (int i = 1; i <= 16; i++) {
                char pair[3];
                snprintf(pair, sizeof pair, "%02x", frame.data[i]);
                want_hash += pair;
            }
            want_file = String((const char *)&frame.data[17], frame.length - 17);
            Preferences prefs;
            prefs.begin("live");
            prefs.putString("hash", want_hash);
            prefs.putString("file", want_file);
            prefs.putUChar("agent", want_agent);
            history_begin(want_file);
            want_load = true;
            next_load = now;
        } else if (got && frame.data[0] < 0x80) {
            last_frame_ms = now ? now : 1;
            if (!played_open && want_file.length()) history_begin(want_file);   // this board restarted in the middle of a game
            popups.frame(mirror.down);
            // The agent is running and we follow nothing: this board restarted in the middle of a game.
            if (!game_loaded() && !want_load && want_hash.length() && (int32_t)(now - next_load) >= 0) want_load = true;
            if (game_loaded()) {
                if (mirror.frame(frame.data, frame.length, now)) judge();
                mirror.make_room(ps1link::POPUP_TABLE_BYTES);   // keeps the end of the table free for popups when it can
                if (mirror.resets != seen_resets) {       // the game started over: so do hit counts
                    seen_resets = mirror.resets;
                    rc_client_reset(rc);
                }
            }
        }
        if (want_load && logged_in() && (int32_t)(now - next_load) >= 0) {
            want_load = false;
            next_load = now + 15000;
            start_game(want_hash, want_file, want_agent);
        }
        // Commands the mirror hands out count as sent, so a batch the card could not take just now
        // (someone else was talking to it) is kept and offered again, never dropped.
        if (xSemaphoreTake(shown_lock, 0)) {
            if (popup_request.length()) {
                if (wanted.size() < 4) wanted.push_back({std::string(popup_heading()) + " +5", popup_request.c_str(), popup_badge.c_str(), 0});
                popup_request = "";
            }
            xSemaphoreGive(shown_lock);
        }
        // One popup to make per turn: its badge is a request to the server, and the agent only
        // gets them one after the other anyway.
        if (!wanted.empty() && game_loaded() && mirror.popups) {
            Wanted next = wanted.front();
            wanted.erase(wanted.begin());
            std::string icon = next.id ? icon_ready(next.id) : std::string();
            popups.add(next.heading, next.title, icon.empty() ? fetch_icon(next.image) : icon, millis());
        } else if (!wanted.empty() && !game_loaded()) {
            wanted.clear();
        }
        if (game_loaded() && link_card_present() && now - last_frame_ms < SILENT_MS) {
            if (pending.empty()) pending = mirror.commands(now);
            popups.batch = link_card_batches() ? ps1link::POPUP_BATCH_FAST : ps1link::POPUP_BATCH;
            if (pending.empty()) pending = popups.commands(now, mirror);
            stat_popup_took = popups.took;
            stat_down = mirror.down;
            stat_batch = popups.batch;
            if (!pending.empty()) {
                uint32_t began = millis();
                bool sent = link_send(pending);
                stat_send_ms = stat_send_ms + (millis() - began);
                stat_sends = stat_sends + 1;
                if (sent) {
                    stat_send_bytes = stat_send_bytes + pending.size();
                    pending.clear();
                } else {
                    stat_send_failed = stat_send_failed + 1;
                }
            }
        } else {
            pending.clear();
        }
        if (game_loaded() && now - last_frame_ms >= SILENT_MS && (int32_t)(now - next_idle) >= 0) {
            next_idle = now + 1000;
            rc_client_idle(rc);             // paused at the menu, reset or switched off: keep the session alive
        }
        if ((int32_t)(now - next_describe) >= 0) {
            next_describe = now + 1000;
            describe();
        }
    }
}

// ---------------------------------------------------------------- public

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

String live_json() {
    if (!shown_lock) return "{\"state\":\"off\"}";
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    String out = "{\"phase\":" + quoted(shown_phase) + ",\"state\":" + quoted(shown_state) + ",\"user\":" + quoted(shown_user) + ",\"playing\":" + (shown_playing ? "true" : "false") +
                 ",\"game\":" + (shown_game.length() ? "{\"id\":" + String(shown_id) + ",\"title\":" + quoted(shown_game) + ",\"icon\":" + quoted(shown_icon) +
                                                           ",\"unlocked\":" + shown_unlocked + ",\"total\":" + shown_total + ",\"points\":" + shown_points +
                                                           ",\"presence\":" + quoted(shown_presence) + "}"
                                                     : String("null")) +
                 ",\"disc\":{\"file\":" + quoted(shown_file) + ",\"hash\":" + quoted(shown_hash) + "}" +
                 ",\"unlock\":" + (unlock_count ? "{\"count\":" + String(unlock_count) + ",\"title\":" + quoted(unlock_title) + ",\"text\":" + quoted(unlock_text) +
                                                      ",\"points\":" + unlock_points + ",\"badge\":" + quoted(unlock_badge) + "}"
                                                : String("null")) +
                 ",\"link\":{\"frames\":" + stat_frames + ",\"whole\":" + stat_whole + ",\"judged\":" + stat_judged + ",\"abandoned\":" + stat_abandoned +
                 ",\"gaps\":" + stat_gaps + ",\"resets\":" + stat_resets + ",\"watched\":" + stat_watched + ",\"sent\":" + stat_sent + ",\"agent\":" + stat_agent + ",\"unknown\":" + stat_unknown + ",\"refused\":" + stat_refused + ",\"table\":" + stat_table + ",\"capacity\":" + stat_capacity + ",\"repacks\":" + stat_repacks + ",\"full\":" + (shown_full ? "true" : "false") + ",\"popup\":{\"icons\":" + String((unsigned)icon_count) + ",\"stream_ms\":" + String((uint32_t)stat_popup_took) + ",\"down\":" + String((uint32_t)stat_down) + ",\"batch\":" + String((uint32_t)stat_batch) + ",\"sends\":" + String((uint32_t)stat_sends) + ",\"send_ms\":" + String((uint32_t)stat_send_ms) + ",\"send_bytes\":" + String((uint32_t)stat_send_bytes) + ",\"send_failed\":" + String((uint32_t)stat_send_failed) + ",\"lock_ms\":" + String(link_lock_ms()) + ",\"icon_ms\":" + String((uint32_t)stat_icon_ms) + ",\"icon_bytes\":" + String((uint32_t)stat_icon_bytes) + ",\"icon_http\":" + String((uint32_t)stat_icon_status) + ",\"icon_ok\":" + (stat_icon_ok ? "true" : "false") + "}" +
                 ",\"dropped\":" + link_frames_dropped() + "}}";
    xSemaphoreGive(shown_lock);
    return out;
}

// The part Home Assistant gets (inside the Link's MQTT state).
String live_brief_json() {
    if (!shown_lock) return "{\"playing\":false,\"game\":\"\",\"unlocked\":0,\"total\":0,\"last\":\"\"}";
    xSemaphoreTake(shown_lock, portMAX_DELAY);
    String out = String("{\"playing\":") + (shown_playing ? "true" : "false") + ",\"game\":" + quoted(shown_playing ? shown_game : String("")) +
                 ",\"unlocked\":" + shown_unlocked + ",\"total\":" + shown_total + ",\"last\":" + quoted(unlock_title) + "}";
    xSemaphoreGive(shown_lock);
    return out;
}

uint32_t live_unlock_count() { return unlock_count; }
bool live_playing() { return shown_playing; }
const char *live_lang() { return ui_lang; }
void live_account_changed() { account_changed = true; }

void live_begin(WebServer &web, const char *fw_version) {
    {
        Preferences prefs;
        prefs.begin("live", true);
        prefs.getString("lang", "").toCharArray(ui_lang, sizeof ui_lang);
    }
    // The page says which language it is shown in: lang=pt, en, es, fr, de, it, ja or zh.
    web.on("/api/lang", HTTP_POST, [&web]() {
        String lang = web.arg("lang");
        bool known = false;
        for (const char *one : UI_LANGS) known = known || lang == one;
        if (!known) return web.send(400, "application/json", "{\"ok\":false}");
        lang.toCharArray(ui_lang, sizeof ui_lang);
        Preferences prefs;
        prefs.begin("live");
        prefs.putString("lang", lang);
        web.send(200, "application/json", "{\"ok\":true}");
    });
    version = fw_version;
    shown_lock = xSemaphoreCreateMutex();
    http_lock = xSemaphoreCreateMutex();
    icon_lock = xSemaphoreCreateMutex();
    icon_jobs = xQueueCreateWithCaps(ICONS_MAX, sizeof(IconJob), MALLOC_CAP_SPIRAM);   // internal memory is scarce: 40 KB free
    icon_slots = (IconSlot *)heap_caps_calloc(ICONS_MAX, sizeof(IconSlot), MALLOC_CAP_SPIRAM);
    history_load();
    configTime(0, 0, "pool.ntp.org", "time.google.com");   // the history wants the date; it comes once Wi-Fi is up
    rc = rc_client_create(read_memory, server_call);
    rc_client_set_hardcore_enabled(rc, 0);
    rc_client_set_event_handler(rc, on_event);
    rc_client_set_get_time_millisecs_function(rc, [](const rc_client_t *) -> rc_clock_t { return millis(); });
    rc_client_enable_logging(rc, RC_CLIENT_LOG_LEVEL_WARN,
                             [](const char *message, const rc_client_t *) { Serial.printf("live: %s\n", message); });
    web.on("/api/live", [&web]() { web.send(200, "application/json; charset=utf-8", live_json()); });
    web.on("/api/history", [&web]() { web.send(200, "application/json; charset=utf-8", live_history_json()); });
    web.on("/api/live/peek", [&web]() {
        uint32_t at = strtoul(web.arg("a").c_str(), nullptr, 16);
        int count = web.arg("n").toInt();
        if (count < 1 || count > 64) count = 64;
        xSemaphoreTake(shown_lock, portMAX_DELAY);
        if (at != peek_at || count != peek_count) {
            peek_at = at;
            peek_count = count;
            peek_known = 0;
        }
        String bytes;
        for (int i = 0; i < count; i++) {
            char pair[3] = "??";
            if (peek_known >> i & 1) snprintf(pair, sizeof pair, "%02x", peek_value[i]);
            bytes += pair;
        }
        xSemaphoreGive(shown_lock);
        web.send(200, "application/json; charset=utf-8", "{\"a\":" + String(at) + ",\"bytes\":\"" + bytes + "\"}");
    });
    // Shows the unlock popup on the console with any text, without unlocking anything: /api/live/popup?title=...
    web.on("/api/live/popup", [&web]() {
        // badge: the number of a RetroAchievements badge, or the address of any PNG; the game's own icon otherwise.
        String title = web.hasArg("title") ? web.arg("title") : String("Teste do balao");
        String badge = web.arg("badge");
        if (badge.length() && !badge.startsWith("http")) badge = "https://media.retroachievements.org/Badge/" + badge + ".png";
        xSemaphoreTake(shown_lock, portMAX_DELAY);
        popup_request = title;
        popup_badge = badge.length() ? badge : shown_icon;
        bool playing = shown_playing;
        xSemaphoreGive(shown_lock);
        web.send(200, "application/json; charset=utf-8", String("{\"queued\":true,\"playing\":") + (playing ? "true" : "false") + "}");
    });
    // Which bytes the set in use reads, and which did not fit: for sizing the agent's table. Read
    // without a lock while the live task may be adding to them, so only good enough to look at.
    web.on("/api/live/memory", [&web]() {
        String out = "{\"watched\":[";
        size_t count = mirror.address.size();
        for (size_t i = 0; i < count; i++) out += (i ? "," : "") + String(mirror.address[i]);
        out += "],\"refused\":[";
        bool first = true;
        for (uint32_t a : mirror.refused) { out += (first ? "" : ",") + String(a); first = false; }
        web.send(200, "application/json; charset=utf-8", out + "]}");
    });
    xTaskCreate(task, "live", 32768, nullptr, 1, nullptr);
    // Its stack goes in PSRAM too; it never writes flash, which a task with such a stack must not do.
    if (icon_slots && icon_jobs) xTaskCreateWithCaps(icon_task, "icons", 16384, nullptr, 1, nullptr, MALLOC_CAP_SPIRAM);
}
