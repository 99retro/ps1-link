// PS1 Link: ESP32-S3 as USB host of a memory card emulator running sd2psXtd (PSXMemCard Gen2, sd2psx),
// while the card sits in the PlayStation. Talks to the card's USB serial console and offers it on a web
// interface, /api and MQTT. The card is powered by the console, so "card on the bus" = "console on".
// This board must not feed 5 V into the cable (USB-OTG pad open); power it from its COM port.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_wifi.h"
#include "mbedtls/platform.h"
#include "mqtt_client.h"
#include "usb/usb_host.h"

#include "card_text.h"
#include "cdc_find.h"
#include "link.h"
#include "link_core.h"
#include "live.h"
#include "ra.h"
#include "ui.h"

static const char *FW_VERSION = "0.16.0";

SET_LOOP_TASK_STACK_SIZE(16 * 1024);   // the web requests to RetroAchievements do a TLS handshake on the loop task
static const uint32_t POLL_MS = 8000;
static const char *CARDS_DIR = "MemoryCards/PS1";

static WebServer web(80);
static usb_host_client_handle_t client;
static usb_device_handle_t dev;
static usb_transfer_t *bin, *bout, *ctl;
static SemaphoreHandle_t xfer_done, card_lock, state_lock;
static QueueHandle_t new_devs;
static volatile bool gone, attached;
static CdcEndpoints ep;
static String device_id;

// What we know about the card (state_lock).
static bool card_present;
static String card_version, card_variant, card_mode, last_reply;
static bool card_link;           // the card runs the firmware with the link relay
static String selected_name;     // "" = the card has not told us (it cannot) and we have not chosen yet
static int selected_channel;
static volatile bool restart_soon;
// The card list is read by the poll task, never inside a web request: while a game is using the
// card its console answers late, and a request waiting on it froze the whole web interface.
static String cards_cache;       // JSON array, "" = never read
static uint32_t cards_at;        // millis() of the last good read
static volatile bool cards_wanted;
// The link relay's lines ("!L <hex>", one per video frame while a game with the agent runs) share the
// card's console with everything else: every read goes through the splitter, which hands them over
// as frames and leaves the console's own text.
static ps1link::Splitter splitter;
static QueueHandle_t link_frames;
static volatile uint32_t link_seen_ms, link_dropped;

// ---------------------------------------------------------------- USB host

static void xfer_cb(usb_transfer_t *) { xSemaphoreGive(xfer_done); }

// Submit a transfer and wait for it; a bulk transfer that times out is cancelled so its buffer can be reused.
static bool run(usb_transfer_t *t, bool control, uint32_t ms) {
    t->device_handle = dev;
    t->callback = xfer_cb;
    esp_err_t err = control ? usb_host_transfer_submit_control(client, t) : usb_host_transfer_submit(t);
    if (err != ESP_OK) return false;
    if (xSemaphoreTake(xfer_done, pdMS_TO_TICKS(ms))) return t->status == USB_TRANSFER_STATUS_COMPLETED;
    if (!control) {
        usb_host_endpoint_halt(dev, t->bEndpointAddress);
        usb_host_endpoint_flush(dev, t->bEndpointAddress);
        xSemaphoreTake(xfer_done, pdMS_TO_TICKS(1000));
        usb_host_endpoint_clear(dev, t->bEndpointAddress);
    }
    return false;
}

// CDC SET_CONTROL_LINE_STATE: the card only prints while a terminal holds DTR.
static bool set_dtr(bool on) {
    usb_setup_packet_t *setup = (usb_setup_packet_t *)ctl->data_buffer;
    setup->bmRequestType = 0x21;
    setup->bRequest = 0x22;
    setup->wValue = on ? 3 : 0;
    setup->wIndex = ep.control;
    setup->wLength = 0;
    ctl->num_bytes = sizeof(usb_setup_packet_t);
    ctl->bEndpointAddress = 0;
    return run(ctl, true, 1000);
}

static bool card_send(const std::string &text) {
    for (size_t at = 0; at < text.size(); at += 64) {
        size_t n = min((size_t)64, text.size() - at);
        memcpy(bout->data_buffer, text.data() + at, n);
        bout->num_bytes = n;
        bout->bEndpointAddress = ep.out;
        if (!run(bout, false, 500)) return false;
    }
    return true;
}

// Reads whatever the card has to say for up to ms, stopping early at its prompt.
static void card_read(std::string &raw, uint32_t ms, bool until_prompt) {
    for (uint32_t start = millis(); millis() - start < ms && attached && !gone;) {
        bin->num_bytes = ep.mps;
        bin->bEndpointAddress = ep.in;
        if (!run(bin, false, until_prompt ? 250 : 80)) {
            if (!until_prompt) return;
            continue;
        }
        splitter.feed((const char *)bin->data_buffer, bin->actual_num_bytes, raw, [](const uint8_t *bytes, size_t count) {
            LinkFrame frame;
            if (count > sizeof frame.data) return;
            frame.length = (uint8_t)count;
            memcpy(frame.data, bytes, count);
            link_seen_ms = millis();
            if (!xQueueSend(link_frames, &frame, 0)) link_dropped = link_dropped + 1;
        });
        if (raw.size() > 24000) return;
        if (until_prompt && card::at_prompt(raw)) return;
    }
}

// One command, one answer. Empty answer with ok=false when the card did not come back to its prompt.
static std::string card_command(const std::string &command, bool &ok, uint32_t ms = 3000) {
    ok = false;
    if (!attached || gone) return "";
    if (!xSemaphoreTake(card_lock, pdMS_TO_TICKS(8000))) return "";
    std::string raw, junk;
    card_read(junk, 120, false);                 // leftovers of an earlier, slower answer
    if (card_send(command + "\r")) {
        card_read(raw, ms, true);
        ok = card::at_prompt(raw);
    }
    xSemaphoreGive(card_lock);
    return ok ? card::reply(raw) : "";
}

// One command of the save manager (get, put, stage, adopt, retire): true and what followed "!F ", or false
// and the card's reason ("" when it did not answer, or does not know the command). No reading of
// leftovers first, which costs a tenth of a second: a card image is hundreds of these in a row, and
// the answer is found by its mark wherever it is.
static bool card_file(const std::string &command, std::string &text) {
    text.clear();
    if (!attached || gone || !xSemaphoreTake(card_lock, pdMS_TO_TICKS(8000))) return false;
    std::string raw;
    bool ok = false;
    if (card_send(command + "\r")) {
        card_read(raw, 3000, true);
        ok = card::file_answer(raw, text);
    }
    xSemaphoreGive(card_lock);
    return ok;
}

static void refresh_version() {
    bool ok, told;
    std::string text = card_command("version", ok);
    // Cards with the link firmware also say which folder and channel they are on.
    std::string status = ok ? card_command("status", told) : "";
    std::string folder = card::field(status, "Folder"), channel = card::field(status, "Channel");
    xSemaphoreTake(state_lock, portMAX_DELAY);
    card_present = ok && card::field(text, "Version").size();
    if (card_present) {
        card_version = card::field(text, "Version").c_str();
        card_variant = card::field(text, "HW Variant").c_str();
        card_mode = card::field(text, "Mode").c_str();
        card_link = card::field(status, "Link").size() > 0;
        if (folder.size() && channel.size()) {
            selected_name = folder.c_str();
            selected_channel = atoi(channel.c_str());
        }
    }
    xSemaphoreGive(state_lock);
}

// ---------------------------------------------------------------- link relay (see link.h)

bool link_take(LinkFrame &frame, uint32_t wait_ms) { return xQueueReceive(link_frames, &frame, pdMS_TO_TICKS(wait_ms)); }
bool link_card_present() { return attached && !gone; }
bool link_card_batches() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    bool yes = card_present && ps1link::card_takes_batches(card_version.c_str());
    xSemaphoreGive(state_lock);
    return yes;
}
uint32_t link_frames_dropped() { return link_dropped; }

static volatile uint32_t lock_waited_ms;
uint32_t link_lock_ms() { return lock_waited_ms; }

bool link_send(const std::string &bytes) {
    if (!attached || gone) return false;
    uint32_t asked = millis();
    bool free = xSemaphoreTake(card_lock, pdMS_TO_TICKS(1000));
    lock_waited_ms = lock_waited_ms + (millis() - asked);
    if (!free) return false;
    // One "link <hex>" line per USB packet; the answers are console text, which the next read drops.
    bool ok = true;
    for (size_t at = 0; ok && at < bytes.size(); at += ps1link::BATCH_BYTES)
        ok = card_send("link " + ps1link::hex(bytes.substr(at, ps1link::BATCH_BYTES)) + "\r");
    xSemaphoreGive(card_lock);
    return ok;
}

// Keeps the card's output flowing while a game reports: sixty lines a second, read here whenever
// nobody else is talking to the card. Quiet otherwise (two looks a second).
static void pump_task(void *) {
    std::string text;
    for (;;) {
        bool busy = millis() - link_seen_ms < 1500;
        if (attached && !gone && xSemaphoreTake(card_lock, pdMS_TO_TICKS(50))) {
            text.clear();
            card_read(text, busy ? 40 : 20, false);
            xSemaphoreGive(card_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(busy ? 2 : 500));
    }
}

// The folders of MemoryCards/PS1 and the channels each one has.
static void refresh_cards() {
    bool ok;
    std::vector<card::Entry> folders;
    if (!card::listing(card_command(std::string("ls ") + CARDS_DIR, ok, 4000), folders) || !ok) return;
    String out = "[";
    int shown = 0;
    for (auto &folder : folders) {
        if (!folder.dir || folder.name.empty() || folder.name[0] == '.' || shown >= 30) continue;
        std::vector<card::Entry> files;
        if (!card::listing(card_command(std::string("ls ") + CARDS_DIR + "/" + folder.name, ok, 4000), files) || !ok) return;
        bool has[9] = {};
        for (auto &file : files) if (!file.dir) has[card::channel_of(folder.name, file.name)] = true;
        if (shown++) out += ',';
        String name = "\"";
        for (char c : folder.name) if (c != '"' && c != '\\' && (uint8_t)c >= 0x20) name += c;
        out += "{\"name\":" + name + "\",\"channels\":[";
        bool first = true;
        for (int n = 1; n <= 8; n++) if (has[n]) { out += String(first ? "" : ",") + n; first = false; }
        out += "]}";
    }
    out += "]";
    xSemaphoreTake(state_lock, portMAX_DELAY);
    cards_cache = out;
    cards_at = millis();
    xSemaphoreGive(state_lock);
}

static void attach(uint8_t addr) {
    usb_device_handle_t h;
    if (usb_host_device_open(client, addr, &h) != ESP_OK) return;
    const usb_config_desc_t *config;
    usb_host_get_active_config_descriptor(h, &config);
    if (!cdc_find((const uint8_t *)config, config->wTotalLength, ep) ||
        usb_host_interface_claim(client, h, ep.interface, 0) != ESP_OK) {
        Serial.println("usb: device without a usable CDC data interface, ignored");
        usb_host_device_close(client, h);
        return;
    }
    dev = h;
    gone = false;
    attached = true;
    Serial.printf("usb: card attached (data interface %d, control %d)\n", ep.interface, ep.control);
    if (!set_dtr(true)) Serial.println("usb: could not raise DTR");
    vTaskDelay(pdMS_TO_TICKS(300));
    bool ok;
    card_command("", ok, 800);                   // a bare Enter brings up the first prompt
    refresh_version();
    Serial.printf("card: %s %s, mode %s\n", card_variant.c_str(), card_version.c_str(), card_mode.c_str());
}

static void detach() {
    xSemaphoreTake(card_lock, portMAX_DELAY);
    usb_host_interface_release(client, dev, ep.interface);
    usb_host_device_close(client, dev);
    attached = false;
    gone = false;
    xSemaphoreGive(card_lock);
    xSemaphoreTake(state_lock, portMAX_DELAY);
    card_present = false;
    selected_name = "";
    cards_cache = "";
    xSemaphoreGive(state_lock);
    Serial.println("usb: card gone (console off?)");
}

static void client_cb(const usb_host_client_event_msg_t *msg, void *) {
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
        uint8_t addr = msg->new_dev.address;
        xQueueSend(new_devs, &addr, 0);
    } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE && msg->dev_gone.dev_hdl == dev) {
        gone = true;
    }
}

static void usb_lib_task(void *) {
    for (;;) usb_host_lib_handle_events(portMAX_DELAY, nullptr);
}

static void usb_client_task(void *) {
    for (;;) usb_host_client_handle_events(client, portMAX_DELAY);
}

static void poll_task(void *) {
    for (;;) {
        uint8_t addr;
        if (gone && attached) detach();
        if (!attached) {
            if (xQueueReceive(new_devs, &addr, pdMS_TO_TICKS(500))) attach(addr);
            continue;
        }
        // ponytail: only "version" is polled (no SD access); the card list is read when someone asks for it
        for (uint32_t waited = 0; waited < POLL_MS && attached && !gone; waited += 200) {
            vTaskDelay(pdMS_TO_TICKS(200));
            if (cards_wanted) {
                cards_wanted = false;
                refresh_cards();
            }
        }
        if (attached && !gone) refresh_version();
    }
}

// ---------------------------------------------------------------- JSON

static String json(const String &s) {
    String out = "\"";
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if ((uint8_t)c < 0x20) out += ' ';
        else out += c;
    }
    return out + "\"";
}

// {"console":"on"|"off","card":{...},"selected":{...}|null}: the part that also goes to MQTT
static String state_json() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    String out = String("{\"console\":\"") + (card_present ? "on" : "off") + "\",\"card\":{\"present\":" + (card_present ? "true" : "false") +
                 ",\"version\":" + json(card_present ? card_version : String("")) + ",\"variant\":" + json(card_present ? card_variant : String("")) +
                 ",\"mode\":" + json(card_present ? card_mode : String("")) + ",\"link\":" + (card_present && card_link ? "true" : "false") + "},\"selected\":" +
                 (selected_name.length() ? "{\"name\":" + json(selected_name) + ",\"channel\":" + selected_channel + "}" : String("null"));
    xSemaphoreGive(state_lock);
    return out + ",\"ra\":" + live_brief_json() + "}";
}

// ---------------------------------------------------------------- MQTT

static esp_mqtt_client_handle_t mqtt;
static String mqtt_host, mqtt_user, mqtt_pass, mqtt_uri, mqtt_will, mqtt_client_id, mqtt_published;
static uint16_t mqtt_port = 1883;
static volatile bool mqtt_up, mqtt_announce;
static const char *BASE = "ps1link";

static void mqtt_publish(const String &topic, const String &payload, bool retain) {
    esp_mqtt_client_publish(mqtt, topic.c_str(), payload.c_str(), payload.length(), 1, retain);
}

static void mqtt_event(void *, esp_event_base_t, int32_t id, void *) {
    if (id == MQTT_EVENT_CONNECTED) mqtt_up = mqtt_announce = true;
    if (id == MQTT_EVENT_DISCONNECTED) mqtt_up = false;
}

// Same preferences as the SC64 Link firmware ("mqtt": on, host, port, user, pass), so a board that
// ran it keeps its broker; its topic base is not reused.
static void mqtt_start() {
    Preferences prefs;
    prefs.begin("mqtt", true);
    bool on = prefs.getBool("on", true);
    mqtt_host = prefs.getString("host", "");
    mqtt_port = prefs.getUShort("port", 1883);
    mqtt_user = prefs.getString("user", "");
    mqtt_pass = prefs.getString("pass", "");
    prefs.end();
    if (!on || !mqtt_host.length()) return;
    mqtt_uri = "mqtt://" + mqtt_host + ":" + mqtt_port;
    mqtt_will = String(BASE) + "/availability";
    mqtt_client_id = "ps1link-" + device_id;
    esp_mqtt_client_config_t config = {};
    config.broker.address.uri = mqtt_uri.c_str();
    config.credentials.client_id = mqtt_client_id.c_str();
    if (mqtt_user.length()) config.credentials.username = mqtt_user.c_str();
    if (mqtt_pass.length()) config.credentials.authentication.password = mqtt_pass.c_str();
    config.session.last_will.topic = mqtt_will.c_str();
    config.session.last_will.msg = "offline";
    config.session.last_will.retain = 1;
    mqtt = esp_mqtt_client_init(&config);
    esp_mqtt_client_register_event(mqtt, MQTT_EVENT_ANY, mqtt_event, nullptr);
    esp_mqtt_client_start(mqtt);
}

// Home Assistant device discovery: three entities reading <base>/state.
static String discovery_payload() {
    String uid = "ps1link_" + device_id, state = String(BASE) + "/state";
    auto part = [&](const char *key, const char *platform, const char *name, const char *tpl, const char *extra) {
        return String("\"") + key + "\":{\"p\":\"" + platform + "\",\"name\":\"" + name + "\",\"uniq_id\":\"" + uid + "_" + key +
               "\",\"stat_t\":\"" + state + "\",\"val_tpl\":\"" + tpl + "\"" + extra + "}";
    };
    return "{\"dev\":{\"ids\":[\"" + uid + "\"],\"name\":\"PS1 Link\",\"mf\":\"PS1 Link\",\"mdl\":\"ESP32-S3 + sd2psXtd\",\"sw\":\"" + FW_VERSION +
           "\"},\"o\":{\"name\":\"ps1-link\",\"sw\":\"" + FW_VERSION + "\"},\"avty_t\":\"" + mqtt_will + "\",\"cmps\":{" +
           part("console", "binary_sensor", "Console", "{{ 'ON' if value_json.console == 'on' else 'OFF' }}", ",\"dev_cla\":\"power\"") + "," +
           part("card_fw", "sensor", "Firmware do cartão", "{{ value_json.card.version }}", ",\"ic\":\"mdi:chip\"") + "," +
           part("card", "sensor", "Cartão em uso", "{{ value_json.selected.name ~ ' canal ' ~ value_json.selected.channel if value_json.selected else 'desconhecido' }}",
                ",\"ic\":\"mdi:sd\"") + "," +
           part("game", "sensor", "Jogo", "{{ value_json.ra.game if value_json.ra.game else 'nenhum' }}", ",\"ic\":\"mdi:gamepad-variant\"") + "," +
           part("unlocked", "sensor", "Conquistas do jogo", "{{ value_json.ra.unlocked ~ ' de ' ~ value_json.ra.total if value_json.ra.total else 'sem jogo' }}",
                ",\"ic\":\"mdi:trophy-outline\"") + "," +
           part("last_unlock", "sensor", "Última conquista", "{{ value_json.ra.last if value_json.ra.last else 'nenhuma' }}", ",\"ic\":\"mdi:trophy\"") +
           "}}";
}

static void mqtt_loop() {
    static uint32_t last_online;
    if (!mqtt || !mqtt_up) return;
    // Said again every minute: a stale session of this board (reboot, another client id) can deliver
    // its "offline" will after our first "online" and nothing else would ever correct it.
    if (millis() - last_online > 60000) {
        last_online = millis();
        mqtt_publish(mqtt_will, "online", true);
    }
    if (mqtt_announce) {
        mqtt_announce = false;
        mqtt_publish("homeassistant/device/ps1link_" + device_id + "/config", discovery_payload(), true);
        mqtt_publish(mqtt_will, "online", true);
        mqtt_published = "";
    }
    String state = state_json();
    if (state != mqtt_published) {
        mqtt_published = state;
        mqtt_publish(String(BASE) + "/state", state, true);
    }
}

// ---------------------------------------------------------------- web

static void send_json(const String &body) { web.send(200, "application/json; charset=utf-8", body); }
static void fail(const char *why) { send_json(String("{\"ok\":false,\"error\":") + json(why) + "}"); }

// Why the board last started: the difference between "it crashed" and "someone reset it".
static const char *reset_reason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "ligada na energia";
        case ESP_RST_SW: return "reinício pedido";
        case ESP_RST_PANIC: return "pane";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "travou (watchdog)";
        case ESP_RST_BROWNOUT: return "queda de energia";
        case ESP_RST_USB: case ESP_RST_EXT: return "reset pelo cabo";
        default: return "outro";
    }
}

static void api_status() {
    String body = state_json();
    body.remove(body.length() - 1);
    bool sta = WiFi.status() == WL_CONNECTED;
    body += String(",\"lang\":\"") + live_lang() + "\",\"link\":\"" + FW_VERSION + "\",\"id\":\"" + device_id + "\",\"uptime\":" + (millis() / 1000) + ",\"reset\":\"" + reset_reason() + "\",\"heap\":" + (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024) +
            ",\"heap_min\":" + (heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024) + ",\"psram\":" + (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024) + ",\"mqtt\":\"" +
            (!mqtt ? "desligado" : mqtt_up ? "conectado" : "sem conexão") + "\",\"wifi\":{\"ssid\":" + json(sta ? WiFi.SSID() : String("")) +
            ",\"ip\":" + json(sta ? WiFi.localIP().toString() : WiFi.softAPIP().toString()) + ",\"rssi\":" + (sta ? WiFi.RSSI() : 0) +
            ",\"bssid\":" + json(sta ? WiFi.BSSIDstr() : String("")) + ",\"channel\":" + (sta ? WiFi.channel() : 0) + "}}";
    send_json(body);
}

// Answers at once with the last list read and asks the poll task for a new one when it is not recent.
static void api_cards() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    String list = cards_cache;
    bool present = card_present;
    uint32_t age = millis() - cards_at;
    xSemaphoreGive(state_lock);
    if (!present) return fail("Cartão não conectado (console desligado?).");
    bool fresh = list.length() && age < 4000;
    if (!fresh) cards_wanted = true;
    if (!list.length()) return send_json("{\"ok\":false,\"pending\":true,\"error\":\"Lendo o cartão...\"}");
    send_json("{\"ok\":true,\"fresh\":" + String(fresh ? "true" : "false") + ",\"cards\":" + list + "}");
}

static void api_card() {
    std::string name = web.arg("name").c_str();
    int channel = web.arg("channel").toInt();
    std::string command = card::select_command(name), then = card::channel_command(channel);
    if (command.empty() || then.empty()) return fail("Esse cartão só troca pelos botões do próprio cartão.");
    bool ok, told;
    std::string text = card_command(command, ok, 2500);
    if (!ok) return fail("O cartão está ocupado e não respondeu. Tente de novo.");
    if (text.find("Invalid") != std::string::npos) return fail("O cartão recusou esse nome.");
    // The card takes one change at a time: the channel goes once the folder is the one asked for
    // (a card without the link firmware does not say where it is: it gets a moment instead).
    bool there = false, tells = false;
    for (int tries = 0; tries < 12 && !there; tries++) {
        delay(250);
        std::string status = card_command("status", told, 1500);
        std::string folder = card::field(status, "Folder");
        tells = tells || folder.size();
        there = folder == name;
        if (!tells && tries >= 5) break;
    }
    // (a game's folder may be spelt another way than its ID was typed, so only CardN is held to it)
    if (tells && !there && name.compare(0, 4, "Card") == 0) return fail("O cartão não trocou. Tente de novo.");
    card_command(then, ok, 2500);
    if (!ok) return fail("O cartão está ocupado e não respondeu. Tente de novo.");
    xSemaphoreTake(state_lock, portMAX_DELAY);
    selected_name = name.c_str();
    selected_channel = channel;
    last_reply = text.c_str();
    xSemaphoreGive(state_lock);
    cards_wanted = true;         // a channel that did not exist was just created
    send_json("{\"ok\":true}");
}

static void api_step() {
    String dir = web.arg("dir");
    if (dir != "up" && dir != "down") return fail("direção inválida");
    bool ok;
    card_command(std::string("card ") + dir.c_str(), ok, 2500);
    if (!ok) return fail("O cartão está ocupado e não respondeu. Tente de novo.");
    xSemaphoreTake(state_lock, portMAX_DELAY);
    selected_name = "";          // the card does not say where it landed
    xSemaphoreGive(state_lock);
    send_json("{\"ok\":true}");
}

// ponytail: no password on the web interface (home network device); add one before exposing it anywhere else.
// ---- the save manager: a card image is read and sent in pieces, by the page, which is where the
// memory card's format is understood. path=<folder>/<file>.mcd.

static bool save_path(std::string &path) {
    path = card::save_path(web.arg("path").c_str());
    if (path.empty()) fail("Cartão inválido.");
    return !path.empty();
}

// Changing a card under a running game is how saves are lost.
static bool save_idle() {
    if (live_playing()) fail("Há um jogo rodando. Feche o jogo antes de mexer nos saves.");
    return !live_playing();
}

static void save_failed(const std::string &why) {
    // (the page asks again by itself when it reads "busy")
    if (why == "busy") return send_json(String("{\"ok\":false,\"busy\":true,\"error\":") + json("O console acabou de gravar neste cartão. Tente de novo em instantes.") + "}");
    if (why == "not found") return fail("Este cartão ainda não existe.");
    if (why.empty()) return fail("O cartão não respondeu, ou o firmware dele não gerencia saves (precisa do 1.5.2-link3).");
    fail((std::string("O cartão recusou: ") + why).c_str());
}

// GET /api/save/read?path=&off=&n= : up to 2048 bytes of a card image, as they are.
static void api_save_read() {
    std::string path, text, bytes;
    if (!save_path(path)) return;
    uint32_t offset = strtoul(web.arg("off").c_str(), nullptr, 10), count = strtoul(web.arg("n").c_str(), nullptr, 10);
    if (count < 1 || count > 2048 || offset > 131072 || count > 131072 - offset) return fail("Trecho inválido.");
    while (bytes.size() < count) {
        uint32_t want = min((uint32_t)512, count - (uint32_t)bytes.size());
        if (!card_file("get " + path + " " + std::to_string(offset + bytes.size()) + " " + std::to_string(want), text)) return save_failed(text);
        size_t space = text.find(' ');
        std::string hex = space == std::string::npos ? "" : text.substr(space + 1);
        if (hex.size() != 2 * want) return save_failed("short answer");
        for (size_t at = 0; at < hex.size(); at += 2) bytes += (char)strtoul(hex.substr(at, 2).c_str(), nullptr, 16);
    }
    web.send_P(200, "application/octet-stream", bytes.data(), bytes.size());
}

// POST /api/save/write path=&off=&data=<hex, up to 2048 bytes> : the next piece of an upload, which
// goes to the card image's .new until /api/save/adopt.
static void api_save_write() {
    std::string path, text, hex = web.arg("data").c_str();
    if (!save_path(path) || !save_idle()) return;
    uint32_t offset = strtoul(web.arg("off").c_str(), nullptr, 10);
    if (hex.empty() || hex.size() % 2 || hex.size() > 4096 || offset > 131072 || hex.size() / 2 > 131072 - offset) return fail("Trecho inválido.");
    for (size_t at = 0; at < hex.size(); at += 256)
        if (!card_file("put " + path + ".new " + std::to_string(offset + at / 2) + " " + hex.substr(at, 256), text)) return save_failed(text);
    send_json("{\"ok\":true}");
}

// POST /api/save/stage path= : the upload starts as a copy of the card, for a change to some of it.
// POST /api/save/adopt path= : the upload takes the card's place (the old image stays as .bak).
// POST /api/save/retire path= : the card image goes to its .bak.
static void api_save_swap(const char *verb) {
    std::string path, text;
    if (!save_path(path) || !save_idle()) return;
    if (!card_file(std::string(verb) + " " + path, text)) return save_failed(text);
    cards_wanted = true;
    send_json(String("{\"ok\":true,\"queued\":") + (text == "queued" ? "true" : "false") + "}");
}

static void api_wifi() {
    String ssid = web.arg("ssid"), pass = web.arg("pass");
    if (!ssid.length() || ssid.length() > 32 || pass.length() > 64) return fail("Rede inválida.");
    send_json("{\"ok\":true}");
    delay(300);
    Preferences prefs;               // another network: the access point of the old one means nothing there
    prefs.begin("wifi", false);
    prefs.remove("ap");
    prefs.end();
    WiFi.persistent(true);
    WiFi.begin(ssid.c_str(), pass.c_str());
    delay(1500);
    ESP.restart();
}

static void api_mqtt() {
    String host = web.arg("host");
    long port = web.arg("port").toInt();
    if (host.length() > 64 || web.arg("user").length() > 64 || web.arg("pass").length() > 64 || port < 1 || port > 65535) return fail("Broker inválido.");
    Preferences prefs;
    prefs.begin("mqtt", false);
    prefs.putBool("on", host.length() > 0);
    prefs.putString("host", host);
    prefs.putUShort("port", (uint16_t)port);
    prefs.putString("user", web.arg("user"));
    if (web.arg("pass").length() || !host.length()) prefs.putString("pass", web.arg("pass"));   // empty keeps the stored one
    prefs.end();
    send_json("{\"ok\":true}");
    restart_soon = true;
}

// The other application slot keeps whatever firmware ran before this one was installed over Wi-Fi
// (the SC64 Link, on a board borrowed from the Nintendo 64). GET describes it, POST boots it.
static void api_other() {
    const esp_partition_t *other = esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t desc;
    if (!other || esp_ota_get_partition_description(other, &desc) != ESP_OK) return fail("Não há outro firmware gravado nesta placa.");
    if (web.method() == HTTP_POST) {
        if (esp_ota_set_boot_partition(other) != ESP_OK) return fail("O outro firmware não é válido.");
        send_json("{\"ok\":true}");
        restart_soon = true;
        return;
    }
    send_json(String("{\"ok\":true,\"slot\":") + json(other->label) + ",\"built\":" + json(String(desc.date) + " " + desc.time) + "}");
}

// ---------------------------------------------------------------- setup

// ---------------------------------------------------------------- Wi-Fi: back to the same access point
// A network with several access points under one name (a mesh) takes about three minutes to notice
// that this board came back on another of them, and until then nothing reaches it: it looks dead
// after every restart. Seen on hardware: same access point, it answers in 4 s; the other one, in
// 189 s. So the board asks for the one it was on (kept in the preferences), and takes any of them
// only when that one does not answer, at start or later.
static bool wifi_pinned = false;
static uint32_t wifi_lost_at = 0;

static void wifi_pin(const uint8_t *bssid) {
    wifi_config_t conf;
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return;
    conf.sta.bssid_set = bssid != nullptr;
    if (bssid) memcpy(conf.sta.bssid, bssid, 6);
    esp_wifi_set_config(WIFI_IF_STA, &conf);
    wifi_pinned = bssid != nullptr;
}

static bool wifi_join() {
    Preferences prefs;
    uint8_t last[6];
    bool known = prefs.begin("wifi", true) && prefs.getBytes("ap", last, 6) == 6;
    prefs.end();
    if (known) {
        wifi_pin(last);
        WiFi.begin();
        for (int i = 0; i < 16 && WiFi.status() != WL_CONNECTED; i++) delay(500);
        if (WiFi.status() != WL_CONNECTED) {
            WiFi.disconnect();
            wifi_pin(nullptr);
        }
    }
    if (WiFi.status() != WL_CONNECTED) {
        WiFi.begin();   // the network this board already knows (saved by /api/wifi or by the SC64 Link firmware)
        for (int i = 0; i < 30 && WiFi.status() != WL_CONNECTED; i++) delay(500);
    }
    if (WiFi.status() != WL_CONNECTED) return false;
    if (!known || memcmp(last, WiFi.BSSID(), 6)) {
        prefs.begin("wifi", false);
        prefs.putBytes("ap", WiFi.BSSID(), 6);
        prefs.end();
    }
    return true;
}

// The access point it was held to went away while it ran: any of them will do.
static void wifi_loop() {
    if (!wifi_pinned) return;
    if (WiFi.status() == WL_CONNECTED) {
        wifi_lost_at = 0;
    } else if (!wifi_lost_at) {
        wifi_lost_at = millis() | 1;
    } else if (millis() - wifi_lost_at > 20000) {
        wifi_pin(nullptr);
        WiFi.reconnect();
    }
}

void setup() {
    Serial.begin(115200);
    // Internal RAM is scarce (Wi-Fi, USB host, TLS and the task stacks share ~300 KiB) while nearly
    // all of the 8 MiB of PSRAM is free: send every allocation that is not tiny there, TLS included
    // (the core keeps it internal whatever its size). Loading a 105-achievement set without this ran
    // internal RAM down to nothing.
    heap_caps_malloc_extmem_enable(256);
    mbedtls_platform_set_calloc_free(
        [](size_t count, size_t size) {
            return heap_caps_calloc_prefer(count, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        },
        free);
    xfer_done = xSemaphoreCreateBinary();
    card_lock = xSemaphoreCreateMutex();
    state_lock = xSemaphoreCreateMutex();
    new_devs = xQueueCreate(8, sizeof(uint8_t));
    link_frames = xQueueCreate(600, sizeof(LinkFrame));   // ten seconds of them: live.cpp stops for that long on a slow answer from the server
    // The factory MAC from the chip, not WiFi.macAddress(): before the radio starts that one leaves
    // the buffer untouched, which gave this board a different (garbage) id on every boot.
    uint64_t mac = ESP.getEfuseMac();
    char id[7];
    snprintf(id, sizeof id, "%02x%02x%02x", (unsigned)(mac >> 24) & 0xff, (unsigned)(mac >> 32) & 0xff, (unsigned)(mac >> 40) & 0xff);
    device_id = id;
    Serial.printf("PS1 Link %s (%s)\n", FW_VERSION, id);

    usb_host_config_t host_config = {};
    host_config.intr_flags = ESP_INTR_FLAG_LEVEL1;
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    usb_host_client_config_t client_config = {};
    client_config.max_num_event_msg = 5;
    client_config.async.client_event_callback = client_cb;
    ESP_ERROR_CHECK(usb_host_client_register(&client_config, &client));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(512, 0, &bin));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(64, 0, &bout));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(sizeof(usb_setup_packet_t), 0, &ctl));
    xTaskCreate(usb_lib_task, "usb_lib", 4096, nullptr, 6, nullptr);
    xTaskCreate(usb_client_task, "usb_client", 4096, nullptr, 5, nullptr);
    xTaskCreate(poll_task, "poll", 8192, nullptr, 4, nullptr);
    xTaskCreate(pump_task, "pump", 6144, nullptr, 3, nullptr);

    WiFi.mode(WIFI_STA);
    WiFi.setHostname("ps1link");
    WiFi.setSleep(false);   // modem sleep made every request wait for the next beacon (pings of 150 to 650 ms)
    if (!wifi_join()) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP("PS1-Link");
        Serial.println("wifi: no network, access point PS1-Link at http://192.168.4.1");
    } else {
        Serial.printf("wifi: http://%s  http://ps1link.local  (access point %s, channel %d, %d dBm)\n", WiFi.localIP().toString().c_str(), WiFi.BSSIDstr().c_str(), WiFi.channel(), WiFi.RSSI());
        MDNS.begin("ps1link");
        MDNS.addService("http", "tcp", 80);
        mqtt_start();
    }
    web.on("/", []() {
        web.sendHeader("Content-Encoding", "gzip");
        web.send_P(200, "text/html; charset=utf-8", (const char *)UI, UI_SIZE);
    });
    web.on("/api/status", api_status);
    web.on("/api/cards", api_cards);
    web.on("/api/save/read", api_save_read);
    web.on("/api/save/write", HTTP_POST, api_save_write);
    web.on("/api/save/stage", HTTP_POST, []() { api_save_swap("stage"); });
    web.on("/api/save/adopt", HTTP_POST, []() { api_save_swap("adopt"); });
    web.on("/api/save/retire", HTTP_POST, []() { api_save_swap("retire"); });
    web.on("/api/card", HTTP_POST, api_card);
    web.on("/api/step", HTTP_POST, api_step);
    web.on("/api/wifi", HTTP_POST, api_wifi);
    web.on("/api/mqtt", HTTP_POST, api_mqtt);
    web.on("/api/other", api_other);
    web.on("/api/restart", HTTP_POST, []() { send_json("{\"ok\":true}"); restart_soon = true; });
    ra_begin(web, FW_VERSION);
    live_begin(web, FW_VERSION);
    web.begin();
    ArduinoOTA.setHostname("ps1link");
    ArduinoOTA.begin();
}

void loop() {
    web.handleClient();
    ArduinoOTA.handle();
    mqtt_loop();
    wifi_loop();
    if (restart_soon) {
        delay(600);
        ESP.restart();
    }
    delay(5);
}
