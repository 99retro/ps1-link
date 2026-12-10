// The ESP32's side of the link on a computer, against the patched emulator (emu/test/link): follows
// io/up.log, appends to io/down.bin, and runs the real rc_client on the mirror with a stand-in for
// the RetroAchievements server, so nothing touches a real account. Built by emu/test/link/run.sh.
//
//   live_host <io dir> <expected hash> <seconds>      exit 0 when both test achievements unlocked
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <chrono>

#include "link_core.h"
extern "C" {
#include "rc_client.h"
}

static ps1link::Mirror mirror;
static ps1link::Popups popups;
static uint32_t clock_ms;
static bool in_frame;
static jmp_buf frame_abort;
static unsigned judged, abandoned, unlocked, awards;
static uint32_t frames_at_unlock[2];

static uint32_t read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes, rc_client_t *) {
    bool missing = false;
    for (uint32_t i = 0; i < num_bytes; i++) {
        if (!mirror.want(address + i)) return 0;
        if (!mirror.read(address + i, buffer[i])) {
            buffer[i] = 0;
            missing = true;
        }
    }
    if (missing && in_frame) longjmp(frame_abort, 1);
    return num_bytes;
}

// Two achievements on the stand-in game (picostation-menu/link/testgame): its frame counter passing
// 900, and Cross held on the pad the BIOS polls.
static void server_call(const rc_api_request_t *request, rc_client_server_callback_t callback, void *data, rc_client_t *) {
    std::string what = std::string(request->url) + "&" + (request->post_data ? request->post_data : "");
    const char *body = "{\"Success\":true}";
    if (what.find("r=login2") != std::string::npos)
        body = "{\"Success\":true,\"User\":\"tester\",\"Token\":\"t\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
    else if (what.find("r=achievementsets") != std::string::npos)
        body = "{\"Success\":true,\"GameId\":999,\"Title\":\"PS1 Link test game\",\"ConsoleId\":12,\"ImageIconUrl\":\"\",\"RichPresenceGameId\":999,"
               "\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,\"GameId\":999,\"Title\":null,\"Type\":\"core\",\"ImageIconUrl\":\"\","
               "\"Achievements\":["
               "{\"ID\":1,\"Title\":\"Fifteen seconds\",\"Description\":\"Frame counter reaches 900\",\"Flags\":3,\"Points\":5,\"MemAddr\":\"0x 100000>=900\","
               "\"Author\":\"t\",\"BadgeName\":\"00000\",\"Created\":0,\"Modified\":0,\"Type\":null,\"Rarity\":1,\"RarityHardcore\":1,\"BadgeURL\":\"\",\"BadgeLockedURL\":\"\"},"
               "{\"ID\":2,\"Title\":\"Cross\",\"Description\":\"Hold Cross\",\"Flags\":3,\"Points\":5,\"MemAddr\":\"0xH100005=64_d0xH100005=0\","
               "\"Author\":\"t\",\"BadgeName\":\"00000\",\"Created\":0,\"Modified\":0,\"Type\":null,\"Rarity\":1,\"RarityHardcore\":1,\"BadgeURL\":\"\",\"BadgeLockedURL\":\"\"}"
               "],\"Leaderboards\":[]}]}";
    else if (what.find("r=startsession") != std::string::npos)
        body = "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[],\"ServerNow\":1700000000}";
    else if (what.find("r=awardachievement") != std::string::npos) {
        awards++;
        body = "{\"Success\":true,\"Score\":5,\"SoftcoreScore\":5,\"AchievementID\":0,\"AchievementsRemaining\":1}";
    }
    rc_api_server_response_t response = {};
    response.body = body;
    response.body_length = strlen(body);
    response.http_status_code = 200;
    callback(&response, data);
}

static void on_done(int result, const char *error, rc_client_t *, void *userdata) {
    *(int *)userdata = result;
    if (result != RC_OK) printf("rc_client: %s\n", error ? error : "failed");
}

static void on_event(const rc_client_event_t *event, rc_client_t *) {
    if (event->type != RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED) return;
    printf("UNLOCKED %s (%s) on frame %u of the link\n", event->achievement->title, event->achievement->description, mirror.frames);
    if (unlocked < 2) frames_at_unlock[unlocked] = mirror.frames;
    unlocked++;
    // The badge: PS1LINK_BADGE names a file of 64 x 64 pixels, three bytes each (red, green, blue).
    std::string icon;
    if (const char *path = getenv("PS1LINK_BADGE")) {
        if (FILE *file = fopen(path, "rb")) {
            static uint8_t image[64 * 64 * 3];
            if (fread(image, 1, sizeof image, file) == sizeof image) icon = ps1link::popup_icon(image, 64, 64);
            fclose(file);
        }
    }
    popups.add("CONQUISTA DESBLOQUEADA +" + std::to_string(event->achievement->points), event->achievement->title, icon, clock_ms);
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    setvbuf(stdout, nullptr, _IOLBF, 0);         // whoever runs this may stop it before it is done
    std::string dir = argv[1], expected = argv[2];
    auto start = std::chrono::steady_clock::now();
    auto now_ms = [&] { return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count(); };

    rc_client_t *rc = rc_client_create(read_memory, server_call);
    rc_client_set_hardcore_enabled(rc, 0);
    rc_client_set_event_handler(rc, on_event);
    int result = RC_NO_RESPONSE;
    rc_client_begin_login_with_token(rc, "tester", "t", on_done, &result);
    if (result != RC_OK) return 3;

    ps1link::Splitter splitter;
    std::string text;
    long offset = 0;
    bool loaded = false;
    uint32_t last_whole = 0;
    while (now_ms() < (uint32_t)atoi(argv[3]) * 1000 && (unlocked < 2 || !popups.idle())) {
        clock_ms = now_ms();
        char buffer[4096];
        size_t got = 0;
        if (FILE *up = fopen((dir + "/up.log").c_str(), "rb")) {
            fseek(up, offset, SEEK_SET);
            got = fread(buffer, 1, sizeof buffer, up);
            fclose(up);
            offset += got;
        }
        if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        splitter.feed(buffer, got, text, [&](const uint8_t *frame, size_t length) {
            if (frame[0] >= ps1link::FRAME_GAME_V1 && frame[0] <= ps1link::FRAME_GAME && length >= 18) {
                std::string hash;
                for (int i = 1; i <= 16; i++) { char pair[3]; snprintf(pair, sizeof pair, "%02x", frame[i]); hash += pair; }
                printf("game frame: %.*s hash %s (%s)\n", (int)(length - 17), (const char *)&frame[17], hash.c_str(), hash == expected ? "as expected" : "WRONG");
                if (hash != expected) exit(4);
                mirror.clear(frame[0] != ps1link::FRAME_GAME_V1, frame[0] >= ps1link::FRAME_GAME_V3, frame[0] >= ps1link::FRAME_GAME ? 16 : 8);
                int load = RC_NO_RESPONSE;
                rc_client_begin_load_game(rc, hash.c_str(), on_done, &load);
                if (load != RC_OK) exit(5);
                loaded = true;
                printf("set loaded, rc_client asked for %zu bytes\n", mirror.watched());
            } else if (loaded && frame[0] < 0x80) {
                popups.frame(mirror.down);
                if (mirror.frame(frame, length, now_ms())) {
                    in_frame = true;
                    if (setjmp(frame_abort) == 0) { rc_client_do_frame(rc); judged++; } else abandoned++;
                    in_frame = false;
                    last_whole = mirror.frames;
                }
            }
        });
        if (loaded) {
            std::string commands = mirror.commands(now_ms());
            if (commands.empty()) commands = popups.commands(now_ms(), mirror);
            if (!commands.empty()) {
                FILE *down = fopen((dir + "/down.bin").c_str(), "ab");
                fwrite(commands.data(), 1, commands.size(), down);
                fclose(down);
            }
        }
    }
    printf("link frames %u, whole %u, judged %u, abandoned %u, gaps %u, resets %u, watched %zu, awards sent %u, last whole frame %u\n",
           mirror.frames, mirror.whole, judged, abandoned, mirror.gaps, mirror.resets, mirror.watched(), awards, last_whole);
    if (unlocked < 2) { puts("FAILED: not every achievement unlocked"); return 1; }
    puts("OK: both achievements unlocked from the console's memory");
    return 0;
}
