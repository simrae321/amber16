/* Synth step 36 / player step 48 on a PC: switcher.c, against a pretend flash and settings store.
 * From test\switcher:  gcc -O1 -Istub -I../../main switcher_test.c ../../main/switcher.c -o sw && ./sw */
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include "switcher.h"
#include "esp_ota_ops.h"
#include "nvs.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* the flash: three app slots, what's in each, its boot state, and which one boots */
static esp_partition_t P[3] = { { 0, 0x10, 0x20000, 7 << 20, "synth" }, { 0, 0x11, 0x720000, 7 << 20, "player_a" },
                                { 0, 0x12, 0xE20000, 7 << 20, "player_b" } };
static const char *s_app[3]; static const char *s_ver[3]; static esp_ota_img_states_t s_state[3];
static bool s_bad_image[3]; static int s_running, s_boot, s_valid_marks;
static jmp_buf s_restart;
const esp_partition_t *esp_partition_find_first(esp_partition_type_t t, int st, const char *label)
{ (void)st; if (t != ESP_PARTITION_TYPE_APP) return NULL; for (int i = 0; i < 3; i++) if (!label || !strcmp(P[i].label, label)) return &P[i]; return NULL; }
static int idx(const esp_partition_t *p) { return (int)(p - P); }
const esp_partition_t *esp_ota_get_running_partition(void) { return &P[s_running]; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *p) { (void)p; return &P[(s_running + 1) % 3]; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t *p, esp_app_desc_t *d)
{ int i = idx(p); if (!s_app[i]) return ESP_ERR_NOT_FOUND; memset(d, 0, sizeof(*d)); strcpy(d->project_name, s_app[i]); strcpy(d->version, s_ver[i] ? s_ver[i] : "?"); return ESP_OK; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *s) { *s = s_state[idx(p)]; return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { int i = idx(p); if (s_bad_image[i]) return ESP_FAIL; s_boot = i; s_state[i] = ESP_OTA_IMG_NEW; return ESP_OK; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { s_state[s_running] = ESP_OTA_IMG_VALID; s_valid_marks++; return ESP_OK; }
void esp_restart(void) { longjmp(s_restart, 1); }
/* the bootloader: what it starts, with rollback on (NEW becomes PENDING_VERIFY) */
static void boot(void) { s_running = s_boot; if (s_state[s_running] == ESP_OTA_IMG_NEW) s_state[s_running] = ESP_OTA_IMG_PENDING_VERIFY; }

/* NVS: just the "switch" namespace */
static char s_player[17]; static int s_go = -1;
esp_err_t nvs_open(const char *ns, int m, nvs_handle_t *h) { (void)m; *h = 1; return strcmp(ns, "switch") ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; if (strcmp(k, "go") || s_go < 0) return ESP_ERR_NOT_FOUND; *v = (uint8_t)s_go; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; if (!strcmp(k, "go")) s_go = v; return ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { (void)h; if (strcmp(k, "player") || !s_player[0]) return ESP_ERR_NOT_FOUND; strncpy(v, s_player, *n); return ESP_OK; }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; if (!strcmp(k, "player")) strcpy(s_player, v); return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; if (!strcmp(k, "go")) s_go = -1; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }

static bool do_switch(void) { if (setjmp(s_restart)) return true; sw_switch(); return false; }

int main(void)
{
    char ver[32];
    /* 1. only the synth flashed (idf.py flash): no player to switch to */
    s_app[0] = "synth"; s_ver[0] = "36"; s_running = 0; s_state[0] = ESP_OTA_IMG_UNDEFINED;
    sw_boot(SW_SYNTH);
    printf("1. synth only: player installed %d\n", sw_other_installed(ver, sizeof ver));
    CHECK(!sw_other_installed(NULL, 0) && sw_switch() == ESP_ERR_NOT_FOUND);

    /* 2. the player written to player_a (flash_player.bat): the synth offers it, and switches */
    s_app[1] = "lvgl_demo_v9"; s_ver[1] = "4.20";
    CHECK(sw_other_installed(ver, sizeof ver) && !strcmp(ver, "4.20"));
    CHECK(do_switch());
    boot();
    printf("2. synth -> player: running %s, state pending %d, 'go' left %d\n", P[s_running].label,
           s_state[s_running] == ESP_OTA_IMG_PENDING_VERIFY, s_go);
    CHECK(s_running == 1 && s_go == 1);
    sw_boot(SW_PLAYER);
    printf("   player starts: kept (valid %d), remembers %s, 'go' cleared %d\n", s_state[1] == ESP_OTA_IMG_VALID, s_player, s_go < 0);
    CHECK(s_state[1] == ESP_OTA_IMG_VALID && !strcmp(s_player, "player_a") && s_go < 0);

    /* 3. the player's web update goes to player_b, never the synth; after it, the player is on trial */
    const esp_partition_t *u = sw_player_update_slot();
    printf("3. update slot from player_a: %s;", u->label);
    CHECK(u == &P[2]);
    s_app[2] = "lvgl_demo_v9"; s_ver[2] = "4.21";
    esp_ota_set_boot_partition(&P[2]); boot();
    int marks = s_valid_marks;
    sw_boot(SW_PLAYER);
    printf(" after it: running %s, still on trial %d (not kept by the switcher), remembers %s\n", P[s_running].label,
           s_state[2] == ESP_OTA_IMG_PENDING_VERIFY, s_player);
    CHECK(s_state[2] == ESP_OTA_IMG_PENDING_VERIFY && s_valid_marks == marks && !strcmp(s_player, "player_b"));
    s_state[2] = ESP_OTA_IMG_VALID;                              /* (its trial passes) */
    u = sw_player_update_slot();
    printf("   update slot from player_b: %s (not the synth's)\n", u->label);
    CHECK(u == &P[1]);

    /* 4. player -> synth: the synth confirms itself */
    CHECK(sw_other_installed(ver, sizeof ver) && !strcmp(ver, "36"));
    CHECK(do_switch()); boot();
    sw_boot(SW_SYNTH);
    printf("4. player -> synth: running %s, kept %d\n", P[s_running].label, s_state[0] == ESP_OTA_IMG_VALID);
    CHECK(s_running == 0 && s_state[0] == ESP_OTA_IMG_VALID);

    /* 5. synth -> player starts the newer one (player_b), as remembered */
    CHECK(do_switch()); boot();
    printf("5. synth -> player: starts %s\n", P[s_running].label);
    CHECK(s_running == 2);
    sw_boot(SW_PLAYER);

    /* 6. a player version rolled back from isn't offered; the other player slot is */
    s_state[2] = ESP_OTA_IMG_INVALID;
    s_running = 0; sw_boot(SW_SYNTH);
    CHECK(sw_other_installed(ver, sizeof ver) && !strcmp(ver, "4.20"));
    printf("6. player_b rolled back from: the synth offers %s (player_a)\n", ver);

    /* 7. a damaged image: the player's other slot is used instead; both damaged: refused, no restart */
    s_state[2] = ESP_OTA_IMG_VALID; s_bad_image[2] = true;
    bool restarted = do_switch();
    printf("7. player_b damaged: restarted %d into %s;", restarted, P[s_boot].label);
    CHECK(restarted && s_boot == 1);
    s_bad_image[1] = true;
    int before = s_boot;
    restarted = do_switch();
    printf(" both damaged: restarted %d, boot slot unchanged %d\n", restarted, s_boot == before);
    CHECK(!restarted && s_boot == before);
    s_bad_image[1] = false;

    /* 8. the synth started by idf.py flash (no 'go', nothing pending): nothing to do */
    s_bad_image[2] = false; s_running = 0; s_state[0] = ESP_OTA_IMG_UNDEFINED; marks = s_valid_marks;
    sw_boot(SW_SYNTH);
    CHECK(s_valid_marks == marks);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
