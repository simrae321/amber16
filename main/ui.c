/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The screen: see ui.h. 1024 x 600.
 *
 * Step 3: the front panel, with patches, and touch.
 *   - Top: the patch (◀ ▶, the Patches list, Save), and the Main / Play / Osc / FX pages (step 29b: were Panel and More).
 *   - Main: the KeyLab's 9 knobs as dials and 9 faders as sliders; Play: the six settings with no
 *     control of their own; Osc (step 6): waves, sub, noise, filter type; FX (step 5): chorus, delay, reverb.
 *     Drag up or down on any of them to change it; the one moved last is lit.
 *   - Below: the keys held, the wheels and pedal, the keyboard's state, and how the sound is doing.
 * Everything here runs on the screen's (LVGL's) task. */
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "board.h"
#include "usb_midi.h"
#include "audio_out.h"
#include "synth.h"
#include "patch.h"
#include "scope.h"
#include "arp.h"
#include "sd.h"
#include "seq.h"
#include "smf.h"
#include "demos.h"
#include "steps.h"
#include "chord.h"
#include "random.h"
#include "rec.h"
#include "play.h"
#include "drums.h"
#include "switcher.h"
static void refresh_steps_page(void);
#ifdef ESP_PLATFORM
#include "esp_app_desc.h"
#define APP_VERSION() (esp_app_get_description()->version)
#else
#define APP_VERSION() "1.0"
#endif
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK()   taskENTER_CRITICAL(&s_mux)
#define UNLOCK() taskEXIT_CRITICAL(&s_mux)
/* step 27b: a watchdog for the screen. If its task stops running (no refresh for 4 s), another task
 * writes every task's state and CPU use to the log, so a frozen screen says what it's waiting for. */
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
static volatile uint32_t s_ui_beat;
static void ui_watch_task(void *arg)
{
    (void)arg;
    uint32_t last = 0;
    int still = 0;
    bool told = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        uint32_t b = s_ui_beat;
        if (b != last) {
            if (told) ESP_LOGW("ui", "the screen is running again");
            last = b; still = 0; told = false;
            continue;
        }
        if (++still < 4 || told) continue;
        told = true;
        ESP_LOGE("ui", "the screen has stopped (no refresh for %d s); the tasks:", still);
        char *buf = heap_caps_malloc(3072, MALLOC_CAP_SPIRAM);
        if (buf) {
            vTaskList(buf);
            printf("Name          State Prio Stack  # Core\n%s\n", buf);
            vTaskGetRunTimeStats(buf);
            printf("Task            Run time     %%\n%s\n", buf);
            heap_caps_free(buf);
        }
        ESP_LOGE("ui", "internal RAM free %u KB, largest DMA block %u KB",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) / 1024));
    }
}
#define UI_BEAT() (s_ui_beat++)
#else
#define LOCK()
#define UNLOCK()
#define UI_BEAT()
#endif

#define KEY_LO 36                               /* C2 ... */
#define KEY_HI 96                               /* ... C7: the KeyLab 49's range, with an octave to spare */
#define KNOBS  9
#define MORE   P_MORE_COUNT                     /* the settings on the Play page (was More) */

/* ------------------------------------------------------------ what the keyboard has sent */
typedef struct {
    uint8_t vel[128];                           /* held notes' velocities, 0 = up */
    int bend;                                   /* -8192 .. 8191 */
    uint8_t mod, pedal, press;                  /* press: aftertouch, the last channel or key value */
    int program;                                /* a program change waiting for the screen, -1 none */
    uint8_t last_on;                            /* the last key pressed, and a count of presses (step 17: */
    unsigned ons;                               /*   "press a key" for the split point) */
    unsigned changes;                           /* goes up with every message */
    int pad_drum;                               /* step 34: the drum the last pad hit plays, */
    unsigned pad_hits;                          /*   and a count of pad hits */
} mon_t;

static mon_t s_m;                               /* written by the USB task, under the lock */

static const char *note_name(int n, char *buf, size_t cap)
{
    static const char *names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    snprintf(buf, cap, "%s%d", names[n % 12], n / 12 - 1);      /* MIDI 60 = C4 */
    return buf;
}

void ui_midi(const midi_msg_t *m)
{
    if (m->status >= 0xF8) return;              /* clock: the arpeggiator's business, shown on its page */
    if (SYNTH_PAD_DRUMS && m->cable == 0 && MIDI_CHAN(m) == DRUM_CHANNEL) {
        uint8_t t = MIDI_TYPE(m);               /* step 34: the pads are the drums', not keys: they */
        if (t == MIDI_NOTE_ON || t == MIDI_NOTE_OFF || t == MIDI_POLY_PRESS || t == MIDI_CHAN_PRESS) {
            if (t == MIDI_NOTE_ON && m->d2) {   /* don't light keys, learn chords or set the split */
                LOCK();
                s_m.pad_drum = drum_for_note(m->d1);
                s_m.pad_hits++;
                s_m.changes++;
                UNLOCK();
            }
            return;
        }
    }
    LOCK();
    switch (MIDI_TYPE(m)) {
    case MIDI_NOTE_ON:
        if (m->d2) { s_m.vel[m->d1] = m->d2; s_m.last_on = m->d1; s_m.ons++; break; }
        __attribute__((fallthrough));
    case MIDI_NOTE_OFF:
        s_m.vel[m->d1] = 0;
        break;
    case MIDI_CC:
        if (m->d1 == 1) s_m.mod = m->d2;
        else if (m->d1 == 64) s_m.pedal = m->d2;
        else if (m->d1 == 120 || m->d1 == 123) memset(s_m.vel, 0, sizeof(s_m.vel));
        break;
    case MIDI_BEND:
        s_m.bend = ((m->d2 << 7) | m->d1) - 8192;
        break;
    case MIDI_CHAN_PRESS: s_m.press = m->d1; break;
    case MIDI_POLY_PRESS: s_m.press = m->d2; break;
    case MIDI_PROGRAM:
        if (m->cable == 0) s_m.program = m->d1;  /* the keyboard's main port: choose a patch */
        break;
    }
    s_m.changes++;
    UNLOCK();
}

/* ------------------------------------------------------------ building blocks */
#define C_BG      0x101418
#define C_PANEL   0x1A2026
#define C_LINE    0x2C343C
#define C_KEY     0x262D34
#define C_TEXT    0xE6EAEE
#define C_DIM     0x8A949E
#define C_ACCENT  0xFFAD2B                     /* the player's amber */
#define C_OK      0x4CD08A
#define C_BLUE    0x6AB7FF                     /* also Part B's colour (step 17) */

static uint32_t part_colour(int part) { return part ? C_BLUE : C_ACCENT; }
/* step 30: the graphs and the lit tile follow the part being changed: amber for A, blue for B */
static int s_col_part;                                       /* the part the graphs are drawn for */
static uint32_t pc_line(void)  { return part_colour(s_col_part); }
static uint32_t pc_dim(void)   { return s_col_part ? 0x497EB0 : 0xB07A1E; }   /* the curve outside the live stage */
static uint32_t pc_fill(void)  { return s_col_part ? 0x0C1D2A : 0x2A1F0C; }   /* under the curve */
static uint32_t pc_fill0(void) { return s_col_part ? 0x0C1A22 : 0x221A0C; }
static uint32_t pc_fill2(void) { return s_col_part ? 0x10263A : 0x3A2A10; }   /* under the live stage */
static lv_obj_t *s_parts_panel;                 /* the Parts dialog, while it's open (step 17) */

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *layer(lv_obj_t *parent, int x, int y, int w, int h)   /* an invisible container */
{
    lv_obj_t *o = box(parent, x, y, w, h, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, const lv_font_t *f, uint32_t col, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_obj_t *centred(lv_obj_t *parent, int y, int w, const lv_font_t *f, uint32_t col, const char *s)
{
    lv_obj_t *l = text(parent, 0, y, f, col, s);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static lv_obj_t *bar(lv_obj_t *parent, int x, int y, int w, int h, int lo, int hi, uint32_t col)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, lo, hi);
    lv_obj_set_style_radius(b, 3, 0);
    lv_obj_set_style_radius(b, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(b, 0, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    return b;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, const char *label, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_KEY), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_LINE), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_TEXT), 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    return b;
}

static void button_lit(lv_obj_t *b, bool on)
{
    lv_obj_set_style_border_width(b, on ? 2 : 0, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(on ? C_ACCENT : C_TEXT), 0);
}

/* ------------------------------------------------------------ the keyboard picture */
static lv_obj_t *s_key[128];
static uint8_t s_shown_vel[128];

static bool is_black(int n) { int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

static int s_kb_split = -1;                     /* step 17: Part B's keys (below this) tinted, in Split */
static void key_colour(int n, uint8_t vel)
{
    if (!s_key[n]) return;
    bool b = n < s_kb_split;
    uint32_t c = vel ? (b ? C_BLUE : C_ACCENT) : is_black(n) ? (b ? 0x14202C : 0x15181B) : (b ? 0xCFE3F7 : 0xF2F2EE);
    lv_obj_set_style_bg_color(s_key[n], lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(s_key[n], vel ? (lv_opa_t)(130 + vel) : LV_OPA_COVER, 0);   /* brighter for harder */
}

static lv_obj_t *s_kbd;                         /* the keys, all in one, so they can make way for the scope */

/* step 39: the keyboard guide: the chord held, named, over the scope; a scale's notes dotted on the keys */
static lv_obj_t *s_dot[128];                    /* each key's dot, hidden when it isn't in the scale */
static lv_obj_t *s_gd_chord, *s_gd_scale_lbl;   /* in the scope's corner */
static void open_guide(lv_event_t *e);
static lv_obj_t *key_dot(lv_obj_t *key, int x, int y)
{
    lv_obj_t *d = box(key, x, y, 6, 6, 0);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(d, lv_color_hex(0x101418), 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
    return d;
}

static void build_keyboard(lv_obj_t *scr, int x, int y0, int w, int h)   /* (step 29: any width) */
{
    int whites = 0;
    for (int n = KEY_LO; n <= KEY_HI; n++) whites += !is_black(n);
    const int kw = (w - 4) / whites, left = x + (w - kw * whites) / 2, bw = kw * 6 / 10, bh = h * 6 / 10;
    s_kbd = layer(scr, left - 2, y0 - 2, kw * whites + 4, h + 4);
    lv_obj_t *back = box(s_kbd, 0, 0, kw * whites + 4, h + 4, 0x000000);
    lv_obj_remove_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_kbd, LV_OBJ_FLAG_CLICKABLE);  /* step 39: a tap opens the keyboard guide */
    lv_obj_add_event_cb(s_kbd, open_guide, LV_EVENT_CLICKED, NULL);
    const int x0 = 2;                               /* (inside the strip) */
    y0 = 2;                                         /* from here on, inside the strip */
    int wx = 0;
    for (int n = KEY_LO; n <= KEY_HI; n++)          /* white keys first, so the black ones sit on top */
        if (!is_black(n)) {
            s_key[n] = box(s_kbd, x0 + wx * kw, y0, kw - 2, h, 0xF2F2EE);
            lv_obj_set_style_radius(s_key[n], 3, 0);
            lv_obj_remove_flag(s_key[n], LV_OBJ_FLAG_CLICKABLE);
            s_dot[n] = key_dot(s_key[n], (kw - 2 - 6) / 2, bh + 1);  /* step 39: just below the black keys */
            if (n % 12 == 0) {                          /* C labels (step 39: 2 lower, to make room for the dot) */
                char nn[8];
                centred(s_key[n], h - 14, kw - 2, &lv_font_montserrat_12, 0x60666C, note_name(n, nn, sizeof(nn)));
            }
            wx++;
        }
    wx = 0;
    for (int n = KEY_LO; n <= KEY_HI; n++) {
        if (!is_black(n)) { wx++; continue; }
        s_key[n] = box(s_kbd, x0 + wx * kw - bw / 2 - 1, y0, bw, bh, 0x15181B);
        lv_obj_set_style_radius(s_key[n], 2, 0);
        lv_obj_remove_flag(s_key[n], LV_OBJ_FLAG_CLICKABLE);
        s_dot[n] = key_dot(s_key[n], (bw - 6) / 2, bh - 10);
    }
}

/* ------------------------------------------------------------ the oscilloscope (step 4)
 * In the keyboard's place: tap the strip to swap. Like a real scope it's triggered: each frame
 * starts where the wave rises through zero, so a held note stands still. It shows about three
 * cycles of the lowest note held, and scales itself to the height. */
#define SCOPE_W   316                     /* step 29: beside the keys, always showing */
static lv_obj_t *s_scope, *s_scope_canvas, *s_scope_lbl;
/* Step 4c: the trace is drawn straight into a picture (a canvas), one column at a time, like a real
 * scope, and only the picture is shown: a 500-point anti-aliased line cost so much to draw that the
 * screen managed 4-5 frames a second. */
static lv_draw_buf_t *s_scope_buf;
static uint8_t *s_scope_bg;                     /* the empty screen with its graticule, copied in each frame */
static int s_px;                                /* bytes per pixel: 2, 3 or 4, as the display uses */
static bool s_scope_on;                         /* (step 29: always, beside the keys) */
static int s_scope_h;
static float s_scope_gain = 4.0f;

/* the screen's real pace (step 4c): redraws a second, and how long each takes from start to
 * finish (drawing, and handing it to the display) */
static int s_fps;
static float s_frame_ms;
static int64_t now_us(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    return (int64_t)lv_tick_get() * 1000;
#endif
}
static void display_event(lv_event_t *e)
{
    static int64_t t0, window0, busy;
    static bool drew;
    static int frames;
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_REFR_START) { t0 = now_us(); drew = false; }
    else if (c == LV_EVENT_RENDER_START) drew = true;
    else if (c == LV_EVENT_REFR_READY && drew) {
        int64_t now = now_us();
        frames++;
        busy += now - t0;
        if (now - window0 >= 1000000) {
            s_fps = (int)((int64_t)frames * 1000000 / (now - window0));
            s_frame_ms = frames ? (float)busy / frames / 1000.0f : 0;
            frames = 0;
            busy = 0;
            window0 = now;
        }
    }
}

static void build_scope(lv_obj_t *scr, int x, int y0, int h)
{
    lv_display_add_event_cb(lv_display_get_default(), display_event, LV_EVENT_ALL, NULL);
    s_scope_h = h;
    s_scope = box(scr, x - 2, y0 - 2, SCOPE_W + 4, h + 4, 0x0A0E11);
    lv_obj_set_style_radius(s_scope, 6, 0);
    lv_obj_remove_flag(s_scope, LV_OBJ_FLAG_CLICKABLE);
    lv_color_format_t cf = lv_display_get_color_format(NULL);
    s_scope_buf = lv_draw_buf_create(SCOPE_W, h, cf, LV_STRIDE_AUTO);
    s_px = lv_color_format_get_size(cf);
    s_scope_bg = s_scope_buf ? lv_malloc(s_scope_buf->header.stride * h) : NULL;
    if (s_scope_buf && s_scope_bg) {
        s_scope_canvas = lv_canvas_create(s_scope);
        lv_obj_set_pos(s_scope_canvas, 2, 2);
        lv_canvas_set_draw_buf(s_scope_canvas, s_scope_buf);
        /* the empty screen: dark, a graticule every tenth, a brighter centre line */
        for (int y = 0; y < h; y++)
            for (int x = 0; x < SCOPE_W; x++) {
                uint32_t c = (y == h / 2) ? 0x26323A : (x % (SCOPE_W / 10) == 0 && x) ? 0x1A2228 : 0x0A0E11;
                lv_canvas_set_px(s_scope_canvas, x, y, lv_color_hex(c), LV_OPA_COVER);
            }
        memcpy(s_scope_bg, s_scope_buf->data, s_scope_buf->header.stride * h);
    }
    s_scope_lbl = text(s_scope, 6, 2, &lv_font_montserrat_12, C_DIM, "");
    /* step 39: the chord held, and the scale on the keys, in the corner; a tap opens the guide */
    s_gd_chord = text(s_scope, SCOPE_W + 4 - 6 - 220, 1, &lv_font_montserrat_22, C_ACCENT, "");
    lv_obj_set_width(s_gd_chord, 220);
    lv_obj_set_style_text_align(s_gd_chord, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_gd_chord, LV_LABEL_LONG_CLIP);
    s_gd_scale_lbl = text(s_scope, SCOPE_W + 4 - 6 - 300, h + 4 - 17, &lv_font_montserrat_12, C_DIM, "");
    lv_obj_set_width(s_gd_scale_lbl, 300);
    lv_obj_set_style_text_align(s_gd_scale_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_gd_scale_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_add_flag(s_scope, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_scope, open_guide, LV_EVENT_CLICKED, NULL);
    s_scope_on = true;
}

static void draw_scope(const uint8_t vel[128], int bend)
{
    static float x[SCOPE_LEN];
    int low = -1;
    for (int n = 0; n < 128 && low < 0; n++) if (vel[n]) low = n;
    float semis = low >= 0 ? (float)low - 69.0f + bend * (1 + engine_param_value(P_BEND_RANGE) * 11 / 127) / 8192.0f : 0;
    float period = low >= 0 ? (float)AUDIO_RATE / (440.0f * powf(2.0f, semis / 12.0f)) : 0;
    int win = low >= 0 ? (int)(3.0f * period) : AUDIO_RATE / 50;        /* 3 cycles; 20 ms with no note */
    if (win < 96) win = 96;
    if (win > SCOPE_LEN / 2) win = SCOPE_LEN / 2;
    scope_read(x, SCOPE_LEN);

    /* trigger: the newest rising zero crossing that leaves a whole window after it, coming up from
     * a real trough (so noise and small wiggles don't trip it) */
    float peak = 0;
    for (int i = SCOPE_LEN / 2 - win; i < SCOPE_LEN; i++) if (fabsf(x[i]) > peak) peak = fabsf(x[i]);
    float lo = -0.1f * peak;
    int start = SCOPE_LEN - win, armed_at = -1;
    for (int i = SCOPE_LEN / 2 - win + 1; i < SCOPE_LEN - win; i++) {     /* (win <= SCOPE_LEN / 2: i >= 1) */
        if (x[i] < lo) armed_at = i;
        else if (armed_at >= 0 && x[i - 1] < 0 && x[i] >= 0) { start = i; armed_at = -1; }
    }

    /* scale: follow the level, quickly up, slowly down, so quiet sounds still fill the screen */
    float want = peak > 0.005f ? 0.9f / peak : 50.0f;
    if (want > 50.0f) want = 50.0f;
    s_scope_gain += (want < s_scope_gain ? 0.6f : 0.08f) * (want - s_scope_gain);
    if (s_scope_canvas) {
        const int h = s_scope_h, stride = s_scope_buf->header.stride;
        uint8_t *px = s_scope_buf->data;
        memcpy(px, s_scope_bg, (size_t)stride * h);      /* start from the empty screen */
        lv_color_t col = lv_color_hex(C_ACCENT);
        uint16_t c16 = lv_color_to_u16(col);
        uint32_t c32 = lv_color_to_u32(col);
        float half = h / 2.0f;
        int prev = -1;
        for (int c = 0; c < SCOPE_W; c++) {
            float v = x[start + (int)((long)c * (win - 1) / (SCOPE_W - 1))] * s_scope_gain;
            if (v > 1) v = 1;
            if (v < -1) v = -1;
            int y = (int)(half - v * (half - 2) + 0.5f);
            int y0 = prev < 0 ? y : (prev < y ? prev : y), y1 = prev < 0 ? y : (prev > y ? prev : y);
            prev = y;
            y1++;                                         /* two pixels thick */
            if (y0 < 0) y0 = 0;
            if (y1 > h - 1) y1 = h - 1;
            for (int r = y0; r <= y1; r++) {              /* the column from the last point to this one */
                uint8_t *p = px + r * stride + c * s_px;
                if (s_px == 2) memcpy(p, &c16, 2);
                else if (s_px == 4) memcpy(p, &c32, 4);
                else { p[0] = col.blue; p[1] = col.green; p[2] = col.red; }
            }
        }
        lv_obj_invalidate(s_scope_canvas);
    }

    char buf[128], nn[8];
    int n = 0;
    if (low >= 0)
        n = snprintf(buf, sizeof(buf), "%s  %.1f Hz", note_name(low, nn, sizeof(nn)), (double)(AUDIO_RATE / period));
    else buf[0] = 0;
    (void)n;
    lv_label_set_text(s_scope_lbl, buf);
}

/* ------------------------------------------------------------ the keyboard guide (step 39)
 * Over the scope, the name of the chord held (dimmed when let go, gone after a few seconds); on
 * the keys, a dot on each note of a scale, an amber one on its home note. The scale is chosen in
 * the guide (tap the keys or the scope), or follows the Seq page's pattern: its key is guessed from
 * the pattern's notes, and moves with it when it's transposed. */
static patch_guide_t s_gd;                      /* the settings (kept by patch.c) */
static int s_gd_root, s_gd_scale = SC_OFF;      /* the scale on the keys now */
static bool s_gd_have;                          /* following: the pattern has notes to go on */

static bool guide_from_pattern(int *root, int *scale)    /* the selected pattern's key, transposed */
{
    const pattern_t *p = steps_pattern(steps_selected());
    int w[12] = { 0 }, first = -1, t = steps_transpose();
    for (int i = 0; i < p->len && i < STEPS_MAX; i++)
        if (p->s[i].flags & ST_ON) {
            int pc = ((p->s[i].note + t) % 12 + 12) % 12;
            w[pc] += (p->s[i].flags & ST_ACCENT) ? 2 : 1;
            if (first < 0) first = pc;
        }
    return scale_guess(w, first, root, scale);
}

static void guide_update(bool force)            /* the scale shown, and its dots */
{
    static unsigned seen_changes = ~0u;
    static int seen_sel = -1, seen_t = 1000, seen_follow = -1;
    int root = s_gd.root, scale = s_gd.scale;
    if (s_gd.follow) {
        unsigned ch = steps_changes();
        int sel = steps_selected(), t = steps_transpose();
        if (!force && ch == seen_changes && sel == seen_sel && t == seen_t && seen_follow == 1) return;
        seen_changes = ch; seen_sel = sel; seen_t = t;
        s_gd_have = guide_from_pattern(&root, &scale);
        if (!s_gd_have) scale = SC_OFF;
    } else if (!force && seen_follow == 0 && root == s_gd_root && scale == s_gd_scale) return;
    seen_follow = s_gd.follow;
    s_gd_root = root;
    s_gd_scale = scale;
    uint16_t m = scale_mask(root, scale);
    for (int n = KEY_LO; n <= KEY_HI; n++) {
        if (!s_dot[n]) continue;
        int pc = n % 12;
        if (!(m & (1u << pc))) { lv_obj_add_flag(s_dot[n], LV_OBJ_FLAG_HIDDEN); continue; }
        bool home = pc == root;
        lv_obj_set_style_bg_color(s_dot[n], lv_color_hex(home ? C_ACCENT : is_black(n) ? 0xC8D0D8 : 0x4A5560), 0);
        lv_obj_set_style_border_width(s_dot[n], home ? 1 : 0, 0);
        lv_obj_remove_flag(s_dot[n], LV_OBJ_FLAG_HIDDEN);
    }
    char buf[64];
    if (s_gd.follow) {
        if (s_gd_have) snprintf(buf, sizeof(buf), "Pattern %d: %s %s", steps_selected() + 1, chord_note(root), scale_name(scale));
        else snprintf(buf, sizeof(buf), "Pattern %d: no notes yet", steps_selected() + 1);
    } else if (scale != SC_OFF) snprintf(buf, sizeof(buf), "%s %s", chord_note(root), scale_name(scale));
    else snprintf(buf, sizeof(buf), "Scale: off");
    lv_label_set_text(s_gd_scale_lbl, buf);
}

static void guide_refresh(const uint8_t vel[128])   /* the chord's name, as keys go down and up */
{
    static uint8_t last[128];
    static uint32_t let_go;                     /* when the last key came up, 0 = some held */
    static bool shown;
    bool pressed = false, any = false;
    for (int n = 0; n < 128; n++) {
        if (vel[n] && !last[n]) pressed = true;
        if (vel[n]) any = true;
    }
    if (memcmp(last, vel, sizeof(last))) {
        memcpy(last, vel, sizeof(last));
        char buf[24];
        if (pressed) {                          /* named again only as keys go down, so letting go */
            bool ok = s_gd.chords && chord_identify(vel, buf, sizeof(buf));   /* of a chord doesn't flicker */
            lv_label_set_text(s_gd_chord, ok ? buf : "");
            lv_obj_set_style_text_color(s_gd_chord, lv_color_hex(C_ACCENT), 0);
            shown = ok;
        } else if (shown)
            lv_obj_set_style_text_color(s_gd_chord, lv_color_hex(C_DIM), 0);
        let_go = any ? 0 : lv_tick_get() | 1;
    }
    if (shown && let_go && lv_tick_get() - let_go > 4000) { lv_label_set_text(s_gd_chord, ""); shown = false; }
    guide_update(false);
}

/* ------------------------------------------------------------ the controls, and dragging them */
#define TILE_W 106
#define TILE_H 150
static lv_obj_t *s_tile[P_COUNT], *s_ctl[P_COUNT], *s_val[P_COUNT];
static bool s_is_knob[P_COUNT];
/* step 21: faders for every level (with a handle, and from the middle for settings either side of
 * none), and tumblers for settings that are a choice from a list */
static lv_obj_t *s_handle[P_COUNT];
static bool s_bipolar[P_COUNT];
typedef struct { uint8_t n, start[16], raw[16]; } choice_t;
static choice_t *s_choice[P_COUNT];
static const uint8_t s_choice_params[] = {
    P_OSC1_WAVE, P_OSC2_WAVE, P_FILTER_TYPE, P_LFO_SHAPE, P_VOICE_MODE, P_UNISON, P_OSC2_OCT, P_BEND_RANGE,
    P_ARP, P_ARP_DIV, P_ARP_OCT, P_ARP_LATCH, P_ARP_SYNC, P_LFO2_SHAPE, P_LFO2_SYNC, P_SYNC, P_DRIVE_TYPE,
};
#define FADER_TOP 30                            /* the fader's track, in the tile */
#define FADER_H   82
#define HANDLE_H  12
static int s_shown_param[P_COUNT];
static int s_shown_last = -2;

static int s_drag_y0, s_drag_v0, s_drag_sent;

static void tile_touched(lv_event_t *e)
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        s_drag_y0 = pt.y;
        s_drag_v0 = engine_param_value(p);
        s_drag_sent = s_drag_v0;
        synth_set_param(p, s_drag_v0);              /* light it as the one being changed */
        return;
    }
    int v = s_drag_v0 + (s_drag_y0 - pt.y) * 127 / 200;   /* 200 pixels of drag: the whole range */
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    if (v != s_drag_sent) { synth_set_param(p, v); s_drag_sent = v; }
}

static bool is_choice(int p)
{
    for (unsigned i = 0; i < sizeof(s_choice_params); i++) if (s_choice_params[i] == p) return true;
    return false;
}
/* the choices, found by reading the setting's text across 0..127: each run of one text is one choice */
static choice_t *find_choices(int p)
{
    static choice_t pool[24];
    static int used;
    if (used >= 24) return NULL;
    choice_t *c = &pool[used];
    char prev[48] = "", t[48];
    int n = 0;
    for (int r = 0; r <= 128; r++) {
        if (r < 128) engine_param_text_for(p, r, t, sizeof t);
        if (r == 128 || (r && strcmp(t, prev))) {   /* the run that just ended: its middle is its value */
            c->raw[n - 1] = (uint8_t)((c->start[n - 1] + r - 1 + 1) / 2);
            if (r == 128) break;
        }
        if (!r || strcmp(t, prev)) { if (n >= 16) return NULL; c->start[n++] = (uint8_t)r; }
        snprintf(prev, sizeof prev, "%s", t);
    }
    c->n = (uint8_t)n;
    used++;
    return c;
}
static int choice_of(const choice_t *c, int v)
{
    int i = 0;
    while (i + 1 < c->n && v >= c->start[i + 1]) i++;
    return i;
}
static void roller_cb(lv_event_t *e)
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    const choice_t *c = s_choice[p];
    if (!c) return;
    int i = (int)lv_roller_get_selected(lv_event_get_target(e));
    if (i < c->n && choice_of(c, engine_param_value(p)) != i) synth_set_param(p, c->raw[i]);
}
static void roller_pressed(lv_event_t *e)        /* touching it lights it as the one being changed */
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    synth_set_param(p, engine_param_value(p));
}
static void place_handle(int p, int v)
{
    if (!s_handle[p]) return;
    lv_obj_set_y(s_handle[p], FADER_TOP + (127 - v) * (FADER_H - 2) / 127 - HANDLE_H / 2 + 1);
}

/* one control: a fader, or a tumbler for a choice (step 21; dials until then) */
static void build_tile(lv_obj_t *parent, int p, int x, int y, bool knob)
{
    (void)knob;
    if (is_choice(p)) s_choice[p] = find_choices(p);
    if (s_choice[p]) {
        lv_obj_t *t = box(parent, x, y, TILE_W, TILE_H, C_PANEL);
        lv_obj_set_style_radius(t, 8, 0);
        lv_obj_set_style_border_color(t, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_border_width(t, 0, 0);
        s_tile[p] = t;
        centred(t, 8, TILE_W, &lv_font_montserrat_12, C_DIM, engine_param_name(p));
        const choice_t *c = s_choice[p];
        char opts[16 * 24] = "", t2[48];
        for (int i = 0; i < c->n; i++) {
            engine_param_text_for(p, c->raw[i], t2, sizeof t2);
            if (i) strcat(opts, "\n");
            strncat(opts, t2, sizeof(opts) - strlen(opts) - 1);
        }
        lv_obj_t *r = lv_roller_create(t);
        lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);
        lv_roller_set_visible_row_count(r, 3);
        lv_obj_set_width(r, TILE_W - 10);
        lv_obj_set_pos(r, 5, 28);
        lv_obj_set_style_text_font(r, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_line_space(r, 10, 0);
        lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_BG), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(r, lv_color_hex(C_DIM), 0);
        lv_obj_set_style_border_width(r, 0, 0);
        lv_obj_set_style_radius(r, 6, 0);
        lv_obj_set_style_pad_hor(r, 2, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_LINE), LV_PART_SELECTED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
        lv_obj_set_style_text_color(r, lv_color_hex(C_ACCENT), LV_PART_SELECTED);
        lv_obj_set_style_text_font(r, &lv_font_montserrat_14, LV_PART_SELECTED);
        lv_obj_set_style_anim_duration(r, 150, 0);
        lv_obj_add_event_cb(r, roller_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)p);
        lv_obj_add_event_cb(r, roller_pressed, LV_EVENT_PRESSED, (void *)(intptr_t)p);
        s_ctl[p] = r;
        s_val[p] = centred(t, 124, TILE_W, &lv_font_montserrat_12, C_DIM, "");   /* (hidden: the tumbler shows it) */
        lv_obj_add_flag(s_val[p], LV_OBJ_FLAG_HIDDEN);
        s_shown_param[p] = -1;
        return;
    }
    if (p != P_VOLUME) {                            /* settings either side of none fill from the middle */
        char t0[48];
        engine_param_text_for(p, 0, t0, sizeof t0);
        s_bipolar[p] = t0[0] == '-';
    }
    lv_obj_t *t = box(parent, x, y, TILE_W, TILE_H, C_PANEL);
    lv_obj_set_style_radius(t, 8, 0);
    lv_obj_set_style_border_color(t, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_width(t, 0, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, tile_touched, LV_EVENT_PRESSED, (void *)(intptr_t)p);
    lv_obj_add_event_cb(t, tile_touched, LV_EVENT_PRESSING, (void *)(intptr_t)p);
    s_tile[p] = t;
    s_is_knob[p] = false;
    centred(t, 8, TILE_W, &lv_font_montserrat_12, C_DIM, engine_param_name(p));
    for (int k = 0; k <= 4; k++) {                  /* a scale beside the track */
        lv_obj_t *m = box(t, TILE_W / 2 - 22, FADER_TOP + k * (FADER_H - 2) / 4, k == 2 && s_bipolar[p] ? 12 : 8, 2, C_LINE);
        (void)m;
        m = box(t, TILE_W / 2 + (k == 2 && s_bipolar[p] ? 10 : 14), FADER_TOP + k * (FADER_H - 2) / 4, k == 2 && s_bipolar[p] ? 12 : 8, 2, C_LINE);
    }
    lv_obj_t *b = bar(t, (TILE_W - 8) / 2, FADER_TOP, 8, FADER_H, s_bipolar[p] ? -64 : 0, s_bipolar[p] ? 63 : 127, C_ACCENT);
    if (s_bipolar[p]) lv_bar_set_mode(b, LV_BAR_MODE_SYMMETRICAL);
    s_ctl[p] = b;
    lv_obj_t *h = box(t, (TILE_W - 40) / 2, FADER_TOP, 40, HANDLE_H, 0xD8D8D2);   /* the handle */
    lv_obj_set_style_radius(h, 3, 0);
    lv_obj_t *g = box(h, 6, HANDLE_H / 2 - 1, 28, 2, 0x50545A);                   /* its grip line */
    (void)g;
    s_handle[p] = h;
    s_val[p] = centred(t, 120, TILE_W, &lv_font_montserrat_16, C_TEXT, "");
    s_shown_param[p] = -1;
}

/* ------------------------------------------------------------ graphs (step 14)
 * Pictures drawn straight into a canvas, as the scope is: the filter's response on Main, and
 * the two envelopes on the Env page. Each keeps its empty background (grid) to copy in per frame. */
typedef struct {
    lv_obj_t *frame, *canvas;
    lv_draw_buf_t *buf;
    uint8_t *bg;
    int w, h;
} plot_t;

static void plot_create(plot_t *g, lv_obj_t *parent, int x, int y, int w, int h)
{
    g->w = w; g->h = h;
    g->frame = box(parent, x, y, w + 4, h + 4, 0x0A0E11);
    lv_obj_set_style_radius(g->frame, 8, 0);
    lv_color_format_t cf = lv_display_get_color_format(NULL);
    g->buf = lv_draw_buf_create(w, h, cf, LV_STRIDE_AUTO);
    g->bg = g->buf ? lv_malloc(g->buf->header.stride * h) : NULL;
    g->canvas = NULL;
    if (!g->buf || !g->bg) return;
    if (!s_px) s_px = lv_color_format_get_size(cf);
    g->canvas = lv_canvas_create(g->frame);
    lv_obj_set_pos(g->canvas, 2, 2);
    lv_canvas_set_draw_buf(g->canvas, g->buf);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++) lv_canvas_set_px(g->canvas, xx, yy, lv_color_hex(0x0A0E11), LV_OPA_COVER);
}
static void plot_grid_done(plot_t *g) { if (g->bg) memcpy(g->bg, g->buf->data, g->buf->header.stride * g->h); }
static inline void plot_px(plot_t *g, int x, int y, uint32_t rgb)
{
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return;
    lv_color_t c = lv_color_hex(rgb);
    uint8_t *p = g->buf->data + y * g->buf->header.stride + x * s_px;
    if (s_px == 2) { uint16_t v = lv_color_to_u16(c); memcpy(p, &v, 2); }
    else if (s_px == 4) { uint32_t v = lv_color_to_u32(c); memcpy(p, &v, 4); }
    else { p[0] = c.blue; p[1] = c.green; p[2] = c.red; }
}
static void plot_vline(plot_t *g, int x, int y0, int y1, uint32_t rgb)   /* the colour converted once */
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (y0 < 0) y0 = 0;
    if (y1 > g->h - 1) y1 = g->h - 1;
    if (x < 0 || x >= g->w || y0 > y1) return;
    lv_color_t c = lv_color_hex(rgb);
    const int stride = g->buf->header.stride;
    uint8_t *p = g->buf->data + y0 * stride + x * s_px;
    if (s_px == 2) { uint16_t v = lv_color_to_u16(c); for (int y = y0; y <= y1; y++, p += stride) memcpy(p, &v, 2); }
    else if (s_px == 4) { uint32_t v = lv_color_to_u32(c); for (int y = y0; y <= y1; y++, p += stride) memcpy(p, &v, 4); }
    else for (int y = y0; y <= y1; y++, p += stride) { p[0] = c.blue; p[1] = c.green; p[2] = c.red; }
}
static void plot_hline(plot_t *g, int x0, int x1, int y, uint32_t rgb) { for (int x = x0; x <= x1; x++) plot_px(g, x, y, rgb); }
static void plot_begin(plot_t *g) { memcpy(g->buf->data, g->bg, g->buf->header.stride * g->h); }
static void plot_end(plot_t *g) { lv_obj_invalidate(g->canvas); }
/* a curve given one y per column, with the area under it lightly filled */
static void plot_curve(plot_t *g, const int16_t *ys, uint32_t line, uint32_t fill, int x0, int x1)
{
    int prev = ys[x0];
    for (int x = x0; x <= x1; x++) {
        int y = ys[x];
        if (fill) plot_vline(g, x, y + 2, g->h - 1, fill);
        plot_vline(g, x, prev, y, line);
        plot_vline(g, x, y + 1, y + 1, line);              /* two pixels thick */
        prev = y;
    }
}
static void plot_dot(plot_t *g, int cx, int cy, int r, uint32_t rgb)
{
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r) plot_px(g, cx + x, cy + y, rgb);
}

/* ---- the filter's response, on Main: 20 Hz - 20 kHz across, +24 to -48 dB down */
#define FG_W 880
#define FG_H 146
#define FG_TOP_DB 24.0f
#define FG_BOT_DB (-48.0f)
static plot_t s_fg;
static lv_obj_t *s_fg_lbl;
static float s_fg_shown_fc = -1, s_fg_shown_base = -1;
static int s_fg_shown_k = -1;
static float fg_hz(int x) { return 20.0f * powf(1000.0f, (float)x / (FG_W - 1)); }
static float s_fg_hz[FG_W];                     /* each column's frequency, worked out once */
static int fg_x(float hz) { return (int)((FG_W - 1) * log10f(hz / 20.0f) / 3.0f + 0.5f); }
static int fg_y(float db)
{
    if (db > FG_TOP_DB) db = FG_TOP_DB;
    if (db < FG_BOT_DB) db = FG_BOT_DB;
    return (int)((FG_TOP_DB - db) / (FG_TOP_DB - FG_BOT_DB) * (FG_H - 3) + 1);
}
static void fg_touch(lv_event_t *e)             /* across: the cutoff; up and down: the resonance */
{
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    lv_area_t a;
    lv_obj_get_coords(s_fg.frame, &a);
    float x = (float)(pt.x - a.x1 - 2), y = (float)(pt.y - a.y1 - 2);
    if (x < 0) x = 0;
    if (x > FG_W - 1) x = FG_W - 1;
    float hz = fg_hz((int)x);
    int c = (int)(127.0f * logf(hz / 40.0f) / logf(400.0f) + 0.5f);   /* the Cutoff knob's scale: 40 Hz - 16 kHz */
    int r = (int)(127.0f * (1.0f - y / (FG_H - 1)) + 0.5f);
    synth_set_param(P_CUTOFF, c < 0 ? 0 : c > 127 ? 127 : c);
    if (lv_event_get_code(e) == LV_EVENT_PRESSING || lv_event_get_code(e) == LV_EVENT_PRESSED)
        synth_set_param(P_RESO, r < 0 ? 0 : r > 127 ? 127 : r);
}
static void build_filter_graph(lv_obj_t *parent, int x, int y)
{
    plot_create(&s_fg, parent, x, y, FG_W, FG_H);
    if (!s_fg.canvas) return;
    for (int i = 0; i < FG_W; i++) s_fg_hz[i] = fg_hz(i);
    static const int lines[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        int gx = fg_x((float)lines[i]);
        bool big = lines[i] == 100 || lines[i] == 1000 || lines[i] == 10000;
        plot_vline(&s_fg, gx, 0, FG_H - 1, big ? 0x1E282F : 0x141B20);
    }
    for (int db = 12; db >= -36; db -= 12) plot_hline(&s_fg, 0, FG_W - 1, fg_y((float)db), db == 0 ? 0x26323A : 0x141B20);
    plot_grid_done(&s_fg);
    static const char *const names[] = { "100", "1k", "10k" };
    static const float at[] = { 100, 1000, 10000 };
    for (int i = 0; i < 3; i++) text(s_fg.frame, fg_x(at[i]) + 6, FG_H - 16, &lv_font_montserrat_12, C_DIM, names[i]);
    text(s_fg.frame, 6, fg_y(0) - 16, &lv_font_montserrat_12, C_DIM, "0 dB");
    s_fg_lbl = text(s_fg.frame, 10, 6, &lv_font_montserrat_16, C_TEXT, "");
    lv_obj_add_flag(s_fg.frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_fg.frame, fg_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_fg.frame, fg_touch, LV_EVENT_PRESSING, NULL);
}
static void draw_filter_graph(void)
{
    if (!s_fg.canvas) return;
    engine_live_t lv;
    engine_live(&lv);
    float base = engine_base_cutoff();
    int key = engine_param_value(P_RESO) | engine_param_value(P_FILTER_TYPE) << 8;
    if (fabsf(lv.fc - s_fg_shown_fc) < 0.002f * (lv.fc + 1) && base == s_fg_shown_base && key == s_fg_shown_k) return;
    s_fg_shown_fc = lv.fc; s_fg_shown_base = base; s_fg_shown_k = key;
    static int16_t ys[FG_W];
    plot_begin(&s_fg);
    /* the knob's setting, always; and while a note plays, where the filter actually is */
    for (int x = 0; x < FG_W; x++) ys[x] = (int16_t)fg_y(engine_filter_db(s_fg_hz[x], base));
    plot_curve(&s_fg, ys, lv.fc > 0 ? 0x4A5862 : pc_line(), lv.fc > 0 ? 0 : pc_fill(), 0, FG_W - 1);
    plot_vline(&s_fg, fg_x(base), 0, FG_H - 1, 0x4A5862);
    if (lv.fc > 0) {
        for (int x = 0; x < FG_W; x++) ys[x] = (int16_t)fg_y(engine_filter_db(s_fg_hz[x], lv.fc));
        plot_curve(&s_fg, ys, pc_line(), pc_fill(), 0, FG_W - 1);
        plot_vline(&s_fg, fg_x(lv.fc), 0, FG_H - 1, pc_line());
    }
    plot_end(&s_fg);
    char b[120], t1[24], t2[24];
    engine_param_text(P_FILTER_TYPE, t1, sizeof(t1));
    engine_param_text(P_RESO, t2, sizeof(t2));
    int n = snprintf(b, sizeof(b), "%s     cutoff %s%.0f Hz     resonance %s", t1, base >= 1000 ? "" : "", (double)base, t2);
    if (base >= 1000) n = snprintf(b, sizeof(b), "%s     cutoff %.2f kHz     resonance %s", t1, (double)(base / 1000), t2);
    if (lv.fc > 0) snprintf(b + n, sizeof(b) - n, lv.fc >= 1000 ? "     now %.2f kHz" : "     now %.0f Hz",
                            (double)(lv.fc >= 1000 ? lv.fc / 1000 : lv.fc));
    lv_label_set_text(s_fg_lbl, b);
}

/* ---- the envelopes, on the Env page: drag the corners */
#define EG_W 482
#define EG_H 138
typedef struct {
    plot_t g;
    int pa, pd, ps, pr;                         /* its four settings */
    int drag;                                   /* the corner being dragged: 0 none, 1 attack, 2 decay/sustain, 3 release */
    int shown[4], shown_stage;
    float shown_level;
    lv_obj_t *lbl;
} envg_t;
static envg_t s_eg[2];                          /* amp, filter */
#define EG_L 10
#define EG_TOP 26
#define EG_BOT (EG_H - 8)
#define EG_Q ((EG_W - EG_L - 12) / 3.4f)        /* one stage at its longest; sustain is shown 0.4 of that */
static void eg_points(const envg_t *e, int *xa, int *xd, int *xs, int *xr, int *ys)
{
    float q = EG_Q;
    *xa = EG_L + (int)(engine_param_value(e->pa) / 127.0f * q + 2);
    *xd = *xa + (int)(engine_param_value(e->pd) / 127.0f * q + 2);
    *xs = *xd + (int)(0.4f * q);
    *xr = *xs + (int)(engine_param_value(e->pr) / 127.0f * q + 2);
    *ys = EG_BOT - (int)(engine_param_value(e->ps) / 127.0f * (EG_BOT - EG_TOP));
}
static void eg_touch(lv_event_t *ev)
{
    envg_t *e = lv_event_get_user_data(ev);
    lv_event_code_t c = lv_event_get_code(ev);
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) { e->drag = 0; return; }
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    lv_area_t a;
    lv_obj_get_coords(e->g.frame, &a);
    int x = pt.x - a.x1 - 2, y = pt.y - a.y1 - 2;
    int xa, xd, xs, xr, ys;
    eg_points(e, &xa, &xd, &xs, &xr, &ys);
    if (c == LV_EVENT_PRESSED) {                /* the nearest corner */
        int da = abs(x - xa) + abs(y - EG_TOP), dd = abs(x - xd) + abs(y - ys), dr = abs(x - xr) + abs(y - EG_BOT);
        e->drag = da <= dd && da <= dr ? 1 : dd <= dr ? 2 : 3;
    }
    float q = EG_Q;
    int v;
    switch (e->drag) {
    case 1: v = (int)((x - EG_L - 2) / q * 127.0f + 0.5f); synth_set_param(e->pa, v < 0 ? 0 : v > 127 ? 127 : v); break;
    case 2:
        v = (int)((x - xa - 2) / q * 127.0f + 0.5f); synth_set_param(e->pd, v < 0 ? 0 : v > 127 ? 127 : v);
        v = (int)((float)(EG_BOT - y) / (EG_BOT - EG_TOP) * 127.0f + 0.5f); synth_set_param(e->ps, v < 0 ? 0 : v > 127 ? 127 : v);
        break;
    case 3: v = (int)((x - xs - 2) / q * 127.0f + 0.5f); synth_set_param(e->pr, v < 0 ? 0 : v > 127 ? 127 : v); break;
    }
}
static void build_env_graph(envg_t *e, lv_obj_t *parent, int x, int y, int pa, const char *title)
{
    e->pa = pa; e->pd = pa + 1; e->ps = pa + 2; e->pr = pa + 3;
    e->shown[0] = -1;
    plot_create(&e->g, parent, x, y, EG_W, EG_H);
    if (!e->g.canvas) return;
    plot_hline(&e->g, 0, EG_W - 1, EG_TOP, 0x141B20);
    plot_hline(&e->g, 0, EG_W - 1, EG_BOT, 0x26323A);
    plot_grid_done(&e->g);
    e->lbl = text(e->g.frame, 10, 4, &lv_font_montserrat_16, C_TEXT, title);
    lv_obj_add_flag(e->g.frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(e->g.frame, eg_touch, LV_EVENT_PRESSED, e);
    lv_obj_add_event_cb(e->g.frame, eg_touch, LV_EVENT_PRESSING, e);
    lv_obj_add_event_cb(e->g.frame, eg_touch, LV_EVENT_RELEASED, e);
    lv_obj_add_event_cb(e->g.frame, eg_touch, LV_EVENT_PRESS_LOST, e);
}
static void draw_env_graph(envg_t *e, float level, int stage)
{
    if (!e->g.canvas) return;
    int v[4] = { engine_param_value(e->pa), engine_param_value(e->pd), engine_param_value(e->ps), engine_param_value(e->pr) };
    if (!memcmp(v, e->shown, sizeof(v)) && stage == e->shown_stage && fabsf(level - e->shown_level) < 0.01f) return;
    memcpy(e->shown, v, sizeof(v)); e->shown_stage = stage; e->shown_level = level;
    int xa, xd, xs, xr, ys;
    eg_points(e, &xa, &xd, &xs, &xr, &ys);
    static int16_t y[EG_W];
    float s = v[2] / 127.0f, span = (float)(EG_BOT - EG_TOP);
    for (int x = 0; x < EG_W; x++) {
        float l;
        if (x <= EG_L) l = 0;
        else if (x <= xa) l = (float)(x - EG_L) / (xa - EG_L);                           /* attack: a straight rise */
        else if (x <= xd) l = s + (1 - s) * expf(-5.0f * (x - xa) / (float)(xd - xa));    /* decay: eases to the sustain */
        else if (x <= xs) l = s;
        else if (x <= xr) l = s * expf(-5.0f * (x - xs) / (float)(xr - xs));              /* release: dies away */
        else l = 0;
        y[x] = (int16_t)(EG_BOT - l * span);
    }
    plot_begin(&e->g);
    /* the stage the newest note is in, brighter */
    int seg0[5] = { 0, EG_L, xa, xd, xs }, seg1[5] = { 0, xa, xd, xs, xr };
    plot_curve(&e->g, y, pc_dim(), pc_fill0(), 0, EG_W - 1);
    if (stage >= 1 && stage <= 4) plot_curve(&e->g, y, pc_line(), pc_fill2(), seg0[stage], seg1[stage]);
    plot_vline(&e->g, xs, EG_TOP, EG_BOT, 0x1E282F);         /* the key let go */
    plot_dot(&e->g, xa, EG_TOP, 6, C_TEXT);                    /* the corners to drag */
    plot_dot(&e->g, xd, ys, 6, C_TEXT);
    plot_dot(&e->g, xr, EG_BOT, 6, C_TEXT);
    if (stage) plot_hline(&e->g, 0, 8, (int)(EG_BOT - level * span), pc_line());   /* the level now */
    plot_end(&e->g);
}

/* ------------------------------------------------------------ pages, patches and dialogs */
#define PAGES 9
static lv_obj_t *s_page[PAGES];  /* Main, Play, Osc, FX, Arp, Env (step 14), Seq (step 16), Mod (step 18) */
static int s_page_now;
static lv_obj_t *s_arp_lbl;                     /* what the arpeggiator is playing (step 8) */
static lv_obj_t *s_clk_lbl;                     /* the MIDI clock, if any (step 9) */
static int s_shown_clk = -1, s_shown_ext = -1, s_shown_sync = -1;

/* Tap tempo (step 9): the average of the last few taps sets the patch's own tempo */
static void tap_cb(lv_event_t *e)
{
    (void)e;
    static uint32_t last, gaps[4];
    static int n;
    uint32_t now = lv_tick_get(), gap = now - last;
    last = now;
    if (gap > 2000 || gap < 150) { n = 0; return; }       /* a first tap, or a slip */
    gaps[n % 4] = gap;
    n++;
    int k = n < 4 ? n : 4;
    uint32_t sum = 0;
    for (int i = 0; i < k; i++) sum += gaps[i];
    float bpm = 60000.0f * (float)k / (float)sum;
    int raw = (int)((bpm - 40.0f) * 127.0f / 200.0f + 0.5f);
    synth_set_param(P_ARP_TEMPO, raw < 0 ? 0 : raw > 127 ? 127 : raw);
}
static int s_shown_arp = -2, s_shown_arp_step = -1, s_shown_arp_len = -1;
static lv_obj_t *s_patch_lbl;
static lv_obj_t *s_status, *s_status2;
/* step 30c: the stats line as four labels at fixed places, so one number changing width doesn't shift the rest */
enum { ST_VOICES, ST_QUEUE, ST_AUDIO, ST_LATE, ST_N };
static const int16_t s_stat_x[ST_N] = { 454, 574, 718, 944 }, s_stat_w[ST_N] = { 96, 120, 204, 76 };
static lv_obj_t *s_stat[ST_N];
static lv_obj_t *s_bend, *s_mod, *s_pedal, *s_bend_v, *s_mod_v, *s_press, *s_press_v;
static lv_obj_t *s_oct_lbl, *s_chord_btn, *s_chord_lbl;   /* step 20 */
static void octave_cb(lv_event_t *e);
static void chord_cb(lv_event_t *e);
static unsigned s_shown_changes = ~0u;
static int s_shown_patch = -1;
static int s_shown_edited = -1;
static unsigned s_patch_names_ver, s_shown_names_ver = ~0u;   /* the list needs redrawing */

/* step 29: the pages' tabs have a row of their own, one tap each (step 28's grid took two) */
static lv_obj_t *s_tab[PAGES];
static const char *const s_page_name[PAGES] = { "Main", "Play", "Osc", "FX", "Arp", "Env", "Seq", "Mod", "XY" };
static const uint8_t s_page_order[PAGES] = { 0, 5, 1, 2, 7, 8, 3, 4, 6 };   /* Main Env Play Osc Mod XY FX Arp Seq (step 29b: Panel and More renamed) */
static void show_page(int page)
{
    s_page_now = page;
    for (int i = 0; i < PAGES; i++) {
        if (i == page) lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        if (s_tab[i]) button_lit(s_tab[i], i == page);
    }
    if (s_tab[page]) {                              /* step 30b: the lit tab in the part's colour */
        lv_obj_set_style_border_color(s_tab[page], lv_color_hex(part_colour(s_col_part)), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_tab[page], 0), lv_color_hex(part_colour(s_col_part)), 0);
    }
}
static void tab_cb(lv_event_t *e) { show_page((int)(intptr_t)lv_event_get_user_data(e)); }

static void step_patch(lv_event_t *e)             /* to the next (or last) slot with a sound in it (step 20) */
{
    int d = (int)(intptr_t)lv_event_get_user_data(e), i = patch_current();
    for (int k = 0; k < PATCH_SLOTS; k++) {
        i = (i + d + PATCH_SLOTS) % PATCH_SLOTS;
        if (patch_used(i)) break;
    }
    patch_load(i);
}

/* a full-screen veil, with a panel on it */
static lv_obj_t *s_veil;
static lv_obj_t *s_card_lbl;                    /* the Patches dialog's card message (step 11) */
static lv_obj_t *s_demo_status;                 /* the Demos dialog's message (step 12) */
static int s_demo_on;                           /* 0 no demo, 1 a built-in piece, 2 a file */
static lv_obj_t *s_rnd_msg, *s_rnd_keep_btn, *s_rnd_undo;   /* the Random dialog (step 26) */
static lv_obj_t *s_pl_list, *s_pl_name, *s_pl_pos, *s_pl_bar, *s_pl_msg, *s_pl_level, *s_pl_del;   /* the Recordings dialog (step 31) */
static lv_obj_t *s_gd_dlg;                      /* the keyboard guide's dialog (step 39) */
static void close_veil(void)
{
    /* later, not now: this is often called from inside one of its own buttons' handlers */
    if (s_veil) { lv_obj_delete_async(s_veil); s_veil = NULL; }
    s_parts_panel = NULL;
    s_card_lbl = NULL;
    s_demo_status = NULL;
    s_rnd_msg = s_rnd_keep_btn = s_rnd_undo = NULL;
    s_pl_list = s_pl_name = s_pl_pos = s_pl_bar = s_pl_msg = s_pl_level = s_pl_del = NULL;   /* step 31 */
    s_gd_dlg = NULL;                                                                             /* step 39 */
}
static void close_cb(lv_event_t *e) { (void)e; close_veil(); }

static lv_obj_t *open_veil(int w, int h, const char *title)
{
    close_veil();
    s_veil = box(lv_layer_top(), 0, 0, 1024, 600, 0x000000);
    lv_obj_set_style_bg_opa(s_veil, LV_OPA_70, 0);
    lv_obj_add_flag(s_veil, LV_OBJ_FLAG_CLICKABLE);         /* nothing behind it can be touched */
    lv_obj_t *p = box(s_veil, (1024 - w) / 2, (600 - h) / 2, w, h, C_PANEL);
    lv_obj_set_style_radius(p, 12, 0);
    text(p, 20, 14, &lv_font_montserrat_22, C_TEXT, title);
    return p;
}

/* the keyboard guide (step 39): chord names on or off, a scale and its key, or the pattern's */
static lv_obj_t *s_gd_on, *s_gd_off, *s_gd_sc[SC_COUNT], *s_gd_key[12], *s_gd_follow, *s_gd_msg;
static void guide_dialog_refresh(void)
{
    if (!s_gd_dlg) return;
    guide_update(true);
    button_lit(s_gd_on, s_gd.chords);
    button_lit(s_gd_off, !s_gd.chords);
    for (int i = 0; i < SC_COUNT; i++) button_lit(s_gd_sc[i], i == s_gd_scale && (i != SC_OFF || !s_gd.follow));
    for (int i = 0; i < 12; i++) button_lit(s_gd_key[i], s_gd_scale != SC_OFF && i == s_gd_root);
    button_lit(s_gd_follow, s_gd.follow);
    char buf[96];
    if (s_gd.follow && s_gd_have)
        snprintf(buf, sizeof(buf), "Pattern %d sounds like %s %s.", steps_selected() + 1, chord_note(s_gd_root), scale_name(s_gd_scale));
    else if (s_gd.follow) snprintf(buf, sizeof(buf), "Pattern %d has no notes yet.", steps_selected() + 1);
    else buf[0] = 0;
    lv_label_set_text(s_gd_msg, buf);
}
static void guide_changed(void) { patch_set_guide(&s_gd); guide_dialog_refresh(); }
static void gd_chords_cb(lv_event_t *e)
{
    s_gd.chords = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    if (!s_gd.chords) lv_label_set_text(s_gd_chord, "");
    guide_changed();
}
static void gd_scale_cb(lv_event_t *e)         /* a scale: on the key shown (the pattern's, if following) */
{
    int sc = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_gd.follow) s_gd.root = (uint8_t)s_gd_root;
    s_gd.follow = 0;
    s_gd.scale = (uint8_t)sc;
    guide_changed();
}
static void gd_key_cb(lv_event_t *e)
{
    if (s_gd.follow) s_gd.scale = (uint8_t)s_gd_scale;
    s_gd.follow = 0;
    s_gd.root = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    if (s_gd.scale == SC_OFF) s_gd.scale = SC_MAJOR;  /* a key alone: its major scale */
    guide_changed();
}
static void gd_follow_cb(lv_event_t *e)
{
    (void)e;
    s_gd.follow = !s_gd.follow;
    if (!s_gd.follow && s_gd_scale != SC_OFF) { s_gd.root = (uint8_t)s_gd_root; s_gd.scale = (uint8_t)s_gd_scale; }  /* keep what was shown */
    guide_changed();
}
static void open_guide(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = open_veil(940, 440, "Keyboard guide");
    s_gd_dlg = p;
    text(p, 20, 70, &lv_font_montserrat_16, C_DIM, "Chord names");
    s_gd_on = button(p, 150, 60, 84, 40, "On", gd_chords_cb, (void *)1);
    s_gd_off = button(p, 238, 60, 84, 40, "Off", gd_chords_cb, (void *)0);
    text(p, 20, 130, &lv_font_montserrat_16, C_DIM, "Scale");
    for (int i = 0; i < SC_COUNT; i++)
        s_gd_sc[i] = button(p, 150 + i * 86, 120, 82, 40, scale_short(i), gd_scale_cb, (void *)(intptr_t)i);
    text(p, 20, 190, &lv_font_montserrat_16, C_DIM, "Key");
    for (int i = 0; i < 12; i++)
        s_gd_key[i] = button(p, 150 + i * 64, 180, 60, 40, chord_note(i), gd_key_cb, (void *)(intptr_t)i);
    s_gd_follow = button(p, 150, 240, 256, 40, LV_SYMBOL_LOOP "  Follow the Seq pattern", gd_follow_cb, NULL);
    s_gd_msg = text(p, 420, 250, &lv_font_montserrat_16, C_TEXT, "");
    lv_obj_t *t = text(p, 20, 304, &lv_font_montserrat_14, C_DIM,
        "Dots on the keys mark the scale's notes: the amber dot is its home note. Follow takes the key\n"
        "from the pattern on the Seq page, and moves it when you transpose. Chord names appear over\n"
        "the scope as you play, and fade when you let go.");
    (void)t;
    button(p, 940 - 20 - 140, 440 - 20 - 44, 140, 44, "Done", close_cb, NULL);
    guide_dialog_refresh();
}

/* the list: 32 slots, tap one to play it */
static void list_pick(lv_event_t *e)
{
    patch_load((int)(intptr_t)lv_event_get_user_data(e));
    close_veil();
}

/* backup to the microSD card (step 11) */
#define BACKUP_FILE SD_DIR "/patches.txt"
#define BACKUP_OLD  SD_DIR "/patches.bak"      /* 8.3 names: the card may not have long ones */
#define BACKUP_NEW  SD_DIR "/patches.new"
static char s_card_msg[96];
static uint32_t s_restore_armed;                /* when Restore was first tapped: a second tap within 4 s */
static void open_list(lv_event_t *e);

static void card_say(const char *m, bool ok)
{
    snprintf(s_card_msg, sizeof(s_card_msg), "%s", m);
    if (s_card_lbl) {
        lv_label_set_text(s_card_lbl, m);
        lv_obj_set_style_text_color(s_card_lbl, lv_color_hex(ok ? C_OK : C_ACCENT), 0);
    }
}
static void backup_cb(lv_event_t *e)
{
    (void)e;
    char msg[96];
    s_restore_armed = 0;
    if (!sd_mount(msg, sizeof(msg))) { card_say(msg, false); return; }
    int n = patch_export(BACKUP_NEW, msg, sizeof(msg));
    if (n >= 0) {                                   /* only now replace the old backup, keeping one before it */
        remove(BACKUP_OLD);
        rename(BACKUP_FILE, BACKUP_OLD);
        if (rename(BACKUP_NEW, BACKUP_FILE) != 0) { n = -1; snprintf(msg, sizeof(msg), "Couldn't finish the backup"); }
    } else remove(BACKUP_NEW);
    sd_unmount();
    if (n >= 0) {
        char m2[96];
        snprintf(m2, sizeof(m2), "%s to synth/patches.txt", msg);
        card_say(m2, true);
    } else card_say(msg, false);
}
static void restore_cb(lv_event_t *e)
{
    (void)e;
    uint32_t now = lv_tick_get();
    if (!s_restore_armed || now - s_restore_armed > 4000) {
        s_restore_armed = now ? now : 1;
        card_say("Tap Restore again to replace those slots with the card's", false);
        return;
    }
    s_restore_armed = 0;
    char msg[96];
    if (!sd_mount(msg, sizeof(msg))) { card_say(msg, false); return; }
    int n = patch_import(BACKUP_FILE, msg, sizeof(msg));
    sd_unmount();
    snprintf(s_card_msg, sizeof(s_card_msg), "%s", msg);
    if (n > 0) {                                    /* show the restored names */
        open_list(NULL);                            /* (replaces this dialog) */
    } else card_say(msg, false);
}

/* 64 slots from step 20: two pages of 32 */
static int s_list_page;
static void open_list_page(void);
static void list_page_cb(lv_event_t *e) { s_list_page = (int)(intptr_t)lv_event_get_user_data(e); open_list_page(); }
static void open_list(lv_event_t *e)
{
    (void)e;
    s_list_page = patch_current() / 32;
    open_list_page();
}
static void open_list_page(void)
{
    synth_parts_t sp;
    synth_get_parts(&sp);
    bool two = sp.mode != PARTS_SINGLE || synth_edit_part();
    lv_obj_t *p = open_veil(980, 560, two ? (synth_edit_part() ? "Patches: Part B" : "Patches: Part A") : "Patches");
    if (two) lv_obj_set_style_text_color(lv_obj_get_child(p, 0), lv_color_hex(part_colour(synth_edit_part())), 0);
    char buf[40];
    for (int pg = 0; pg < PATCH_SLOTS / 32; pg++) {
        snprintf(buf, sizeof(buf), "%d - %d", pg * 32 + 1, pg * 32 + 32);
        button_lit(button(p, 300 + pg * 130, 10, 120, 40, buf, list_page_cb, (void *)(intptr_t)pg), pg == s_list_page);
    }
    for (int k = 0; k < 32; k++) {
        int i = s_list_page * 32 + k;
        snprintf(buf, sizeof(buf), "%02d  %s", i + 1, patch_used(i) ? patch_name(i) : "-");
        lv_obj_t *b = button(p, 20 + (k / 8) * 237, 56 + (k % 8) * 56, 225, 48, buf, list_pick, (void *)(intptr_t)i);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
        if (!patch_used(i)) lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
        if (i == patch_current()) button_lit(b, true);
    }
    button(p, 980 - 140, 10, 120, 40, "Close", close_cb, NULL);
    /* the microSD card (step 11) */
    button(p, 20, 506, 225, 44, LV_SYMBOL_SD_CARD "  Back up to card", backup_cb, NULL);
    button(p, 257, 506, 225, 44, LV_SYMBOL_DOWNLOAD "  Restore from card", restore_cb, NULL);
    s_card_lbl = text(p, 498, 518, &lv_font_montserrat_16, C_OK, s_card_msg);
    lv_obj_set_width(s_card_lbl, 980 - 498 - 16);
    lv_label_set_long_mode(s_card_lbl, LV_LABEL_LONG_DOT);
    s_restore_armed = 0;
    s_card_msg[0] = 0;                              /* shown once (after a restore), then gone */
}

/* saving: choose the slot, type the name */
static int s_save_slot;
static lv_obj_t *s_save_ta, *s_save_slot_lbl, *s_save_factory;

static void save_show_slot(void)
{
    char buf[64];
    if (patch_used(s_save_slot))
        snprintf(buf, sizeof(buf), "Slot %02d  (now: %s)", s_save_slot + 1, patch_name(s_save_slot));
    else snprintf(buf, sizeof(buf), "Slot %02d  (empty)", s_save_slot + 1);
    lv_label_set_text(s_save_slot_lbl, buf);
    bool can_restore = patch_has_factory(s_save_slot) && !patch_factory(s_save_slot);
    if (can_restore) lv_obj_remove_flag(s_save_factory, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_save_factory, LV_OBJ_FLAG_HIDDEN);
}

static void save_step(lv_event_t *e)
{
    s_save_slot = (s_save_slot + (int)(intptr_t)lv_event_get_user_data(e) + PATCH_SLOTS) % PATCH_SLOTS;
    save_show_slot();
}

static void save_do(lv_event_t *e)
{
    (void)e;
    patch_save(s_save_slot, lv_textarea_get_text(s_save_ta));
    s_patch_names_ver++;
    close_veil();
}

static void save_restore(lv_event_t *e)
{
    (void)e;
    patch_factory_restore(s_save_slot);
    if (s_save_slot == patch_current()) patch_load(s_save_slot);
    s_patch_names_ver++;
    close_veil();
}

static void kb_event(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) save_do(e);         /* the keyboard's tick */
    else if (lv_event_get_code(e) == LV_EVENT_CANCEL) close_veil();
}

static void open_save(lv_event_t *e)
{
    (void)e;
    synth_parts_t sp;
    synth_get_parts(&sp);
    bool two = sp.mode != PARTS_SINGLE || synth_edit_part();
    lv_obj_t *p = open_veil(980, 580, two ? (synth_edit_part() ? "Save Part B's sound as" : "Save Part A's sound as") : "Save the sound as");
    s_save_slot = patch_current();
    button(p, 20, 60, 50, 44, LV_SYMBOL_LEFT, save_step, (void *)(intptr_t)-1);
    s_save_slot_lbl = text(p, 84, 70, &lv_font_montserrat_22, C_TEXT, "");
    button(p, 470, 60, 50, 44, LV_SYMBOL_RIGHT, save_step, (void *)(intptr_t)1);
    s_save_factory = button(p, 540, 60, 200, 44, "Factory sound", save_restore, NULL);
    button(p, 980 - 260, 10, 110, 40, "Cancel", close_cb, NULL);
    lv_obj_t *sv = button(p, 980 - 140, 10, 120, 40, LV_SYMBOL_SAVE "  Save", save_do, NULL);
    button_lit(sv, true);

    s_save_ta = lv_textarea_create(p);
    lv_obj_set_pos(s_save_ta, 20, 118);
    lv_obj_set_size(s_save_ta, 940, 52);
    lv_textarea_set_one_line(s_save_ta, true);
    lv_textarea_set_max_length(s_save_ta, PATCH_NAME);
    lv_textarea_set_placeholder_text(s_save_ta, "Name");
    lv_obj_set_style_text_font(s_save_ta, &lv_font_montserrat_22, 0);
    lv_obj_set_style_bg_color(s_save_ta, lv_color_hex(C_BG), 0);
    lv_obj_set_style_text_color(s_save_ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_border_color(s_save_ta, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_color(s_save_ta, lv_color_hex(C_ACCENT), LV_PART_CURSOR);
    const char *wn = patch_working_name();          /* a random sound: its own name (step 26) */
    const char *cur = wn[0] ? wn : patch_name(patch_current());
    lv_textarea_set_text(s_save_ta, cur[0] ? cur : "");

    lv_obj_t *kb = lv_keyboard_create(p);
    lv_obj_set_size(kb, 960, 388);
    lv_obj_align(kb, LV_ALIGN_TOP_LEFT, 10, 182);           /* it anchors itself to the bottom otherwise */
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_border_width(kb, 0, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_KEY), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_LINE), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_ACCENT), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, lv_color_hex(C_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(C_TEXT), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_22, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 0, LV_PART_ITEMS);
    lv_keyboard_set_textarea(kb, s_save_ta);
    lv_obj_add_event_cb(kb, kb_event, LV_EVENT_ALL, NULL);
    save_show_slot();
}


/* ------------------------------------------------------------ random sounds (step 26)
 * The shuffle button: a new sound of a family, or this one nudged or shaken. Each is tried in the part
 * being edited without saving (it shows by its own name); Undo steps back through the last few, Back
 * to saved reloads the slot, and Save keeps it. */
#define RND_HIST 12
static uint8_t s_rnd_hist[RND_HIST][P_COUNT];
static char s_rnd_hist_name[RND_HIST][PATCH_NAME + 1];
static int s_rnd_hist_n;
static bool s_rnd_keep_fx;
static unsigned s_rnd_count;

static uint32_t rnd_seed(void) { return lv_tick_get() * 2654435761u ^ (++s_rnd_count * 7919u); }
static void rnd_current(uint8_t v[P_COUNT]) { for (int p = 0; p < P_COUNT; p++) v[p] = (uint8_t)engine_param_value_part(synth_edit_part(), p); }
static void rnd_say(const char *m) { if (s_rnd_msg) lv_label_set_text(s_rnd_msg, m); }
static void rnd_show_undo(void) { if (s_rnd_undo) lv_obj_set_style_opa(s_rnd_undo, s_rnd_hist_n ? LV_OPA_COVER : LV_OPA_40, 0); }

static bool rnd_apply(const uint8_t v[P_COUNT], const char *name)
{
    if (!synth_settled()) return false;                     /* the last one still on its way: one at a time */
    if (s_rnd_hist_n == RND_HIST) {                         /* full: forget the oldest */
        memmove(s_rnd_hist[0], s_rnd_hist[1], sizeof(s_rnd_hist[0]) * (RND_HIST - 1));
        memmove(s_rnd_hist_name[0], s_rnd_hist_name[1], sizeof(s_rnd_hist_name[0]) * (RND_HIST - 1));
        s_rnd_hist_n--;
    }
    rnd_current(s_rnd_hist[s_rnd_hist_n]);
    snprintf(s_rnd_hist_name[s_rnd_hist_n], sizeof(s_rnd_hist_name[0]), "%s", patch_working_name());
    s_rnd_hist_n++;
    patch_try(v, name);
    rnd_show_undo();
    return true;
}

static void rnd_new_cb(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);
    uint8_t cur[P_COUNT], v[P_COUNT];
    rnd_current(cur);
    int got = rnd_new(f, cur, s_rnd_keep_fx, rnd_seed(), v);
    char name[PATCH_NAME + 1], m[96];
    snprintf(name, sizeof name, "Random %s", rnd_family_name(got));
    if (!rnd_apply(v, name)) return;
    snprintf(m, sizeof m, "A new %s sound: play it. Again for another, Save to keep it.", rnd_family_name(got));
    for (char *c = m + 6; *c && *c != ' '; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);   /* "a new bass sound" */
    rnd_say(m);
}

static void rnd_mutate_cb(lv_event_t *e)
{
    int s = (int)(intptr_t)lv_event_get_user_data(e);
    uint8_t v[P_COUNT];
    rnd_current(v);
    rnd_mutate(v, s, s_rnd_keep_fx, rnd_seed());
    const char *wn = patch_working_name();
    const char *base = wn[0] ? wn : patch_used(patch_current()) ? patch_name(patch_current()) : "Untitled";
    char name[PATCH_NAME + 1];
    snprintf(name, sizeof name, "%s", base);                /* (the shuffle mark says it's a variation) */
    if (!rnd_apply(v, name)) return;
    rnd_say(s == 1 ? "Nudged: a few settings moved a little." : "Shaken: more settings, further.");
}

static void rnd_undo_cb(lv_event_t *e)
{
    (void)e;
    if (!s_rnd_hist_n || !synth_settled()) return;
    s_rnd_hist_n--;
    patch_try(s_rnd_hist[s_rnd_hist_n], s_rnd_hist_name[s_rnd_hist_n]);
    rnd_show_undo();
    rnd_say(s_rnd_hist_n ? "Back one." : "Back to where you started.");
}

static void rnd_saved_cb(lv_event_t *e)
{
    (void)e;
    patch_load(patch_current());
    s_rnd_hist_n = 0;
    rnd_show_undo();
    rnd_say("Back to the saved sound.");
}

static void rnd_keep_cb(lv_event_t *e)
{
    (void)e;
    s_rnd_keep_fx = !s_rnd_keep_fx;
    button_lit(s_rnd_keep_btn, s_rnd_keep_fx);
}

static void rnd_save_cb(lv_event_t *e) { close_veil(); open_save(e); }

static void open_random(lv_event_t *e)
{
    (void)e;
    synth_parts_t sp;
    synth_get_parts(&sp);
    bool two = sp.mode != PARTS_SINGLE || synth_edit_part();
    lv_obj_t *p = open_veil(980, 400, two ? (synth_edit_part() ? "Random sound: Part B" : "Random sound: Part A") : "Random sound");
    button(p, 980 - 140, 10, 120, 40, "Close", close_cb, NULL);
    lv_obj_t *sv = button(p, 980 - 270, 10, 120, 40, LV_SYMBOL_SAVE "  Save", rnd_save_cb, NULL);
    button_lit(sv, true);

    text(p, 20, 66, &lv_font_montserrat_12, C_DIM, "A NEW SOUND");
    for (int f = 0; f < RND_FAMILIES; f++) {
        lv_obj_t *b = button(p, 20 + f * 134, 84, 126, 64, rnd_family_name(f), rnd_new_cb, (void *)(intptr_t)f);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &lv_font_montserrat_22, 0);
    }
    text(p, 20, 168, &lv_font_montserrat_12, C_DIM, "CHANGE THIS ONE");
    button(p, 20, 186, 260, 56, "Nudge: a little", rnd_mutate_cb, (void *)1);
    button(p, 288, 186, 260, 56, "Shake: more", rnd_mutate_cb, (void *)2);
    s_rnd_keep_btn = button(p, 690, 186, 270, 56, "Keep the effects", rnd_keep_cb, NULL);
    button_lit(s_rnd_keep_btn, s_rnd_keep_fx);

    s_rnd_undo = button(p, 20, 262, 260, 56, LV_SYMBOL_LEFT "  Undo", rnd_undo_cb, NULL);
    button(p, 288, 262, 260, 56, "Back to saved", rnd_saved_cb, NULL);
    rnd_show_undo();
    s_rnd_msg = text(p, 20, 340, &lv_font_montserrat_16, C_TEXT,
                     "Tap a family for a new sound, as often as you like, and play it.");
    lv_obj_set_width(s_rnd_msg, 940);
}


/* ------------------------------------------------------------ the two parts (step 17)
 * Single: Part A on the whole keyboard, as before. Split: Part B below the split point (with the
 * arpeggiator and step sequencer), Part A above. Layer: both on every key. The A | B button by the
 * patch name says which part the screen and the KeyLab's knobs are changing. */
static lv_obj_t *s_ab_btn, *s_ab_lbl, *s_parts_btn;
static bool s_split_listen;                     /* the next key pressed sets the split point */
static unsigned s_listen_ons;
static int s_perf_save_armed;                   /* "Save to..." tapped: the next performance tapped is saved over */
static void open_parts(lv_event_t *e);

static void parts_set(const synth_parts_t *p)
{
    synth_set_parts(p);
    patch_parts_changed();
}
static void parts_reopen(void) { if (s_parts_panel) open_parts(NULL); }

static void mode_cb(lv_event_t *e)
{
    synth_parts_t p;
    synth_get_parts(&p);
    p.mode = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    parts_set(&p);
    if (p.mode == PARTS_SINGLE) synth_set_edit_part(0);
    parts_reopen();
}
static void oct_cb(lv_event_t *e)               /* user data: part * 4 + (0 down, 1 up) */
{
    int u = (int)(intptr_t)lv_event_get_user_data(e), part = u / 4, d = (u & 1) ? 1 : -1;
    synth_parts_t p;
    synth_get_parts(&p);
    int o = p.oct[part] + d;
    if (o < -2 || o > 2) return;
    p.oct[part] = (int8_t)o;
    parts_set(&p);
    parts_reopen();
}
static void pan_cb(lv_event_t *e)               /* user data: part * 4 + (0 left, 1 right) (step 22) */
{
    int u = (int)(intptr_t)lv_event_get_user_data(e), part = u / 4, d = (u & 1) ? 10 : -10;
    synth_parts_t p;
    synth_get_parts(&p);
    int v = p.pan[part] + d;
    if (v < -100 || v > 100) return;
    p.pan[part] = (int8_t)v;
    parts_set(&p);
    parts_reopen();
}
static void split_cb(lv_event_t *e)
{
    synth_parts_t p;
    synth_get_parts(&p);
    int s = p.split + (int)(intptr_t)lv_event_get_user_data(e);
    if (s < 24 || s > 108) return;
    p.split = (uint8_t)s;
    parts_set(&p);
    parts_reopen();
}
static void listen_cb(lv_event_t *e)
{
    (void)e;
    s_split_listen = !s_split_listen;
    LOCK();
    s_listen_ons = s_m.ons;
    UNLOCK();
    parts_reopen();
}
static void balance_cb(lv_event_t *e)
{
    synth_parts_t p;
    synth_get_parts(&p);
    int b = p.balance + (int)(intptr_t)lv_event_get_user_data(e);
    if (b < -12 || b > 12) return;
    p.balance = (int8_t)b;
    parts_set(&p);
    parts_reopen();
}
static void choose_cb(lv_event_t *e)            /* that part's patch, from the list */
{
    synth_set_edit_part((int)(intptr_t)lv_event_get_user_data(e));
    open_list(NULL);
}
static void edit_cb(lv_event_t *e)              /* back to the panel, changing that part */
{
    synth_set_edit_part((int)(intptr_t)lv_event_get_user_data(e));
    close_veil();
}
static void perf_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_perf_save_armed) {
        s_perf_save_armed = 0;
        perf_save(i);
    } else if (perf_used(i)) {
        perf_recall(i);
        synth_parts_t p = *perf_parts(i);
        if (p.mode == PARTS_SINGLE) synth_set_edit_part(0);
    }
    s_patch_names_ver++;
    parts_reopen();
}
static void perf_save_cb(lv_event_t *e)
{
    (void)e;
    s_perf_save_armed = !s_perf_save_armed;
    parts_reopen();
}
static void parts_close_cb(lv_event_t *e)
{
    (void)e;
    s_split_listen = false;
    s_perf_save_armed = 0;
    close_veil();
}

static void part_box(lv_obj_t *p, int part, const synth_parts_t *sp, int x, int y)
{
    lv_obj_t *b = box(p, x, y, 460, 176, C_BG);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(part_colour(part)), 0);
    lv_obj_set_style_border_width(b, synth_edit_part() == part ? 2 : 0, 0);
    static const char *const where[2][3] = {
        { "the whole keyboard", "from the split point up", "every key" },
        { "not playing in Single", "below the split point, with the arpeggiator and steps", "every key, with the arpeggiator and steps" } };
    char buf[96];
    snprintf(buf, sizeof(buf), "PART %c", 'A' + part);
    text(b, 16, 12, &lv_font_montserrat_16, part_colour(part), buf);
    lv_obj_t *w = text(b, 96, 14, &lv_font_montserrat_12, C_DIM, where[part][sp->mode <= PARTS_LAYER ? sp->mode : 0]);
    lv_obj_set_width(w, 350);
    lv_label_set_long_mode(w, LV_LABEL_LONG_DOT);
    int slot = patch_current_part(part);
    snprintf(buf, sizeof(buf), "%02d  %s%s", slot + 1, patch_used(slot) ? patch_name(slot) : "(empty)", patch_edited_part(part) ? " *" : "");
    lv_obj_t *n = text(b, 16, 44, &lv_font_montserrat_22, (sp->mode == PARTS_SINGLE && part) ? C_DIM : C_TEXT, buf);
    lv_obj_set_size(n, 266, 28);
    lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
    /* step 22: where it sits, left to right */
    text(b, 290, 38, &lv_font_montserrat_12, C_DIM, "PAN");
    button(b, 290, 54, 44, 40, LV_SYMBOL_LEFT, pan_cb, (void *)(intptr_t)(part * 4));
    int pn = sp->pan[part];
    if (pn) snprintf(buf, sizeof(buf), "%c %d", pn < 0 ? 'L' : 'R', pn < 0 ? -pn : pn);
    else snprintf(buf, sizeof(buf), "C");
    lv_obj_t *pl = text(b, 336, 62, &lv_font_montserrat_22, pn ? part_colour(part) : C_TEXT, buf);
    lv_obj_set_width(pl, 58);
    lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
    button(b, 396, 54, 44, 40, LV_SYMBOL_RIGHT, pan_cb, (void *)(intptr_t)(part * 4 + 1));
    button(b, 16, 116, 160, 44, LV_SYMBOL_LIST "  Choose", choose_cb, (void *)(intptr_t)part);
    button(b, 184, 116, 84, 44, LV_SYMBOL_EDIT " Edit", edit_cb, (void *)(intptr_t)part);
    text(b, 290, 100, &lv_font_montserrat_12, C_DIM, "OCTAVE");
    button(b, 290, 116, 44, 44, LV_SYMBOL_LEFT, oct_cb, (void *)(intptr_t)(part * 4));
    snprintf(buf, sizeof(buf), "%+d", sp->oct[part]);
    if (!sp->oct[part]) snprintf(buf, sizeof(buf), "0");
    lv_obj_t *ol = text(b, 338, 126, &lv_font_montserrat_22, C_TEXT, buf);
    lv_obj_set_width(ol, 54);
    lv_obj_set_style_text_align(ol, LV_TEXT_ALIGN_CENTER, 0);
    button(b, 396, 116, 44, 44, LV_SYMBOL_RIGHT, oct_cb, (void *)(intptr_t)(part * 4 + 1));
}

static void open_parts(lv_event_t *e)
{
    if (e) { s_split_listen = false; s_perf_save_armed = 0; }   /* opened afresh, not redrawn */
    synth_parts_t sp;
    synth_get_parts(&sp);
    lv_obj_t *p = open_veil(980, 560, "Parts");
    s_parts_panel = p;
    char buf[64], nb[8];
    /* the mode */
    static const char *const modes[3] = { "Single", "Split", "Layer" };
    for (int i = 0; i < 3; i++) button_lit(button(p, 120 + i * 128, 8, 120, 44, modes[i], mode_cb, (void *)(intptr_t)i), sp.mode == i);
    /* the balance */
    text(p, 534, 22, &lv_font_montserrat_12, C_DIM, "BALANCE");
    button(p, 600, 8, 44, 44, LV_SYMBOL_LEFT, balance_cb, (void *)(intptr_t)-1);
    if (sp.balance > 0) snprintf(buf, sizeof(buf), "A -%d dB", sp.balance);
    else if (sp.balance < 0) snprintf(buf, sizeof(buf), "B -%d dB", -sp.balance);
    else snprintf(buf, sizeof(buf), "Even");
    lv_obj_t *bl = text(p, 648, 18, &lv_font_montserrat_22, sp.balance > 0 ? C_BLUE : sp.balance < 0 ? C_ACCENT : C_TEXT, buf);
    lv_obj_set_width(bl, 110);
    lv_obj_set_style_text_align(bl, LV_TEXT_ALIGN_CENTER, 0);
    button(p, 762, 8, 44, 44, LV_SYMBOL_RIGHT, balance_cb, (void *)(intptr_t)1);
    button(p, 980 - 140, 8, 120, 44, "Close", parts_close_cb, NULL);

    /* the parts */
    part_box(p, 0, &sp, 20, 64);
    part_box(p, 1, &sp, 500, 64);

    /* the split point */
    text(p, 22, 262, &lv_font_montserrat_12, C_DIM, "SPLIT POINT");
    button(p, 120, 250, 44, 44, LV_SYMBOL_LEFT, split_cb, (void *)(intptr_t)-1);
    lv_obj_t *sl = text(p, 168, 258, &lv_font_montserrat_22, sp.mode == PARTS_SPLIT ? C_TEXT : C_DIM, note_name(sp.split, nb, sizeof nb));
    lv_obj_set_width(sl, 64);
    lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_CENTER, 0);
    button(p, 236, 250, 44, 44, LV_SYMBOL_RIGHT, split_cb, (void *)(intptr_t)1);
    lv_obj_t *lb = button(p, 292, 250, 170, 44, s_split_listen ? "Press a key..." : "Set from a key", listen_cb, NULL);
    button_lit(lb, s_split_listen);

    /* the performances */
    text(p, 22, 322, &lv_font_montserrat_16, C_DIM, "PERFORMANCES: both parts' patches, the mode, split, octaves, balance and pans");
    lv_obj_t *sv = button(p, 980 - 200, 312, 180, 44, s_perf_save_armed ? "Tap a slot to save" : LV_SYMBOL_SAVE "  Save to...", perf_save_cb, NULL);
    button_lit(sv, s_perf_save_armed);
    for (int i = 0; i < PERFS; i++) {
        if (perf_used(i)) snprintf(buf, sizeof(buf), "%d  %s", i + 1, perf_name(i));
        else snprintf(buf, sizeof(buf), "%d  -", i + 1);
        lv_obj_t *b = button(p, 20 + (i % 4) * 237, 368 + (i / 4) * 88, 228, 80, buf, perf_cb, (void *)(intptr_t)i);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_width(l, 212);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 2, 0);
        if (!perf_used(i)) lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
        if (s_perf_save_armed) lv_obj_set_style_bg_color(b, lv_color_hex(C_LINE), 0);
        else if (i == perf_current()) button_lit(b, true);
    }
}

/* the A | B button: which part is being changed */
static void ab_cb(lv_event_t *e)
{
    synth_parts_t sp;
    synth_get_parts(&sp);
    if (sp.mode == PARTS_SINGLE && synth_edit_part() == 0) { open_parts(e); return; }   /* nothing to swap to yet */
    synth_set_edit_part(!synth_edit_part());
}


/* a row of tiles in groups (step 21): GROUP leaves a wider gap; returns where the row ends */
#define GROUP   (-1)
#define ROW_END (-2)
#define GROUP_GAP 18
static int tile_row(lv_obj_t *parent, int y, const int16_t *list)
{
    int x = 12;
    bool first = true;
    for (; *list != ROW_END; list++) {
        if (*list == GROUP) { x += GROUP_GAP - 6; continue; }
        if (!first) x += 6;
        build_tile(parent, *list, x, y, true);
        x += TILE_W;
        first = false;
    }
    return x;
}

/* ------------------------------------------------------------ the Mod page (step 18)
 * LFO 2's four settings as tiles, and the matrix: six rows, each "from" (a source), "to" (a
 * destination) and an amount dragged left or right of the middle. Tap the amount twice for none. */
#define MOD_X 244                               /* where the matrix starts */
static lv_obj_t *s_mod_from[MOD_SLOTS], *s_mod_to[MOD_SLOTS], *s_mod_amt[MOD_SLOTS], *s_mod_amt_v[MOD_SLOTS];
static lv_obj_t *s_mod_box[MOD_SLOTS];
static int s_mod_shown[MOD_SLOTS][3], s_mod_shown_ep = -1;
static int s_amt_x0, s_amt_v0, s_amt_sent, s_amt_tap_px;
static uint32_t s_amt_tap_ms[MOD_SLOTS];

static void mod_pick_cb(lv_event_t *e)          /* user data: slot * 64 + (dst ? 32 : 0) + choice */
{
    int u = (int)(intptr_t)lv_event_get_user_data(e), slot = u / 64, dst = (u / 32) & 1, c = u & 31;
    synth_set_param(dst ? P_MOD_DST(slot) : P_MOD_SRC(slot), c);
    if (c && engine_param_value(P_MOD_AMT(slot)) == 64) synth_set_param(P_MOD_AMT(slot), 96);   /* a new route: some amount to hear */
    close_veil();
}
static void mod_open_picker(lv_event_t *e)      /* user data: slot * 2 + (dst ? 1 : 0) */
{
    int u = (int)(intptr_t)lv_event_get_user_data(e), slot = u / 2, dst = u & 1;
    char title[40];
    snprintf(title, sizeof(title), dst ? "Mod %d: to" : "Mod %d: from", slot + 1);
    int n = dst ? MD_COUNT : MS_COUNT, cur = engine_param_value(dst ? P_MOD_DST(slot) : P_MOD_SRC(slot));
    lv_obj_t *p = open_veil(980, 64 + ((n + 3) / 4) * 92 + 12, title);
    for (int i = 0; i < n; i++) {
        int x = 20 + (i % 4) * 237, y = 64 + (i / 4) * 92;
        lv_obj_t *b = button(p, x, y, 228, 84, dst ? engine_mod_dst_name(i) : engine_mod_src_name(i),
                             mod_pick_cb, (void *)(intptr_t)(slot * 64 + dst * 32 + i));
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        if (!dst) {                                         /* what each source is, under its name */
            lv_obj_align(l, LV_ALIGN_TOP_LEFT, 2, 4);
            lv_obj_t *h = lv_label_create(b);
            lv_label_set_text(h, engine_mod_src_help(i));
            lv_obj_set_style_text_font(h, &lv_font_montserrat_12, 0);
            lv_obj_set_style_text_color(h, lv_color_hex(C_DIM), 0);
            lv_obj_set_width(h, 210);
            lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
            lv_obj_align(h, LV_ALIGN_BOTTOM_LEFT, 2, -2);
        }
        button_lit(b, i == cur);
    }
    button(p, 980 - 140, 8, 120, 44, "Close", close_cb, NULL);
}
static void mod_amt_cb(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e), p = P_MOD_AMT(slot);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_amt_x0 = pt.x;
        s_amt_v0 = engine_param_value(p);
        s_amt_sent = s_amt_v0;
        s_amt_tap_px = 0;
        synth_set_param(p, s_amt_v0);
        return;
    }
    if (code == LV_EVENT_RELEASED) {                    /* two taps without dragging: back to none */
        uint32_t now = lv_tick_get();
        if (s_amt_tap_px < 8) {
            if (now - s_amt_tap_ms[slot] < 400) { synth_set_param(p, 64); s_amt_tap_ms[slot] = 0; }
            else s_amt_tap_ms[slot] = now;
        } else s_amt_tap_ms[slot] = 0;
        return;
    }
    int dx = pt.x - s_amt_x0;
    if (abs(dx) > s_amt_tap_px) s_amt_tap_px = abs(dx);
    int v = s_amt_v0 + dx * 127 / 320;                  /* 320 pixels: the whole range */
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    if (v != s_amt_sent) { synth_set_param(p, v); s_amt_sent = v; }
}

/* ------------------------------------------------------------ the XY pad (step 25)
 * One finger plays two things at once. Pad X and Pad Y are sources in the mod matrix (-1..1, the
 * centre 0), so what they do, and how much, is saved with each patch. Spring back: let go and it
 * glides home to the centre (the sound as saved); Hold: it stays where it's left. */
#define PAD_W 600
#define PAD_H 300
#define PAD_DOT 34
static lv_obj_t *s_pad, *s_pad_dot, *s_pad_xl, *s_pad_yl, *s_pad_hold, *s_pad_spring, *s_pad_routes[2], *s_pad_msg;
static bool s_pad_holding;                      /* Hold (true) or Spring back */
static bool s_pad_down;
static float s_pad_sx, s_pad_sy;                /* where the dot is shown (glides home on a spring) */
static unsigned s_pad_shown_routes = ~0u;

static void pad_place_dot(float x, float y)
{
    lv_obj_set_pos(s_pad_dot, (int32_t)((x + 1.0f) * 0.5f * (PAD_W - PAD_DOT)), (int32_t)((1.0f - y) * 0.5f * (PAD_H - PAD_DOT)));
    char b[24];
    snprintf(b, sizeof b, "X %+d %%", (int)lrintf(x * 100.0f));
    lv_label_set_text(s_pad_xl, b);
    snprintf(b, sizeof b, "Y %+d %%", (int)lrintf(y * 100.0f));
    lv_label_set_text(s_pad_yl, b);
}

static void pad_touch(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING) {
        lv_point_t pt;
        lv_indev_get_point(lv_indev_active(), &pt);
        lv_area_t a;
        lv_obj_get_coords(s_pad, &a);
        float x = ((float)(pt.x - a.x1) - PAD_DOT / 2) / (float)(PAD_W - PAD_DOT) * 2.0f - 1.0f;
        float y = 1.0f - ((float)(pt.y - a.y1) - PAD_DOT / 2) / (float)(PAD_H - PAD_DOT) * 2.0f;
        x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
        y = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
        if (fabsf(x) < 0.04f) x = 0.0f;                    /* a little catch at the centre lines */
        if (fabsf(y) < 0.04f) y = 0.0f;
        s_pad_down = true;
        s_pad_sx = x; s_pad_sy = y;
        synth_set_pad(x, y);
        pad_place_dot(x, y);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        s_pad_down = false;                                 /* (a spring: refresh_pad takes it home) */
    }
}

static void pad_refresh(void)                   /* from refresh(), while the page shows */
{
    if (!s_pad_down && !s_pad_holding && (s_pad_sx != 0.0f || s_pad_sy != 0.0f)) {
        s_pad_sx *= 0.80f;                                  /* home in ~150 ms, heard as well as seen */
        s_pad_sy *= 0.80f;
        if (fabsf(s_pad_sx) < 0.01f) s_pad_sx = 0.0f;
        if (fabsf(s_pad_sy) < 0.01f) s_pad_sy = 0.0f;
        synth_set_pad(s_pad_sx, s_pad_sy);
        pad_place_dot(s_pad_sx, s_pad_sy);
    }
    /* what X and Y are wired to, in the part being changed */
    unsigned h = (unsigned)synth_edit_part();
    for (int i = 0; i < MOD_SLOTS; i++)
        h = h * 131u + (unsigned)engine_param_value(P_MOD_SRC(i)) * 17u + (unsigned)engine_param_value(P_MOD_DST(i)) * 7u
            + (unsigned)engine_param_value(P_MOD_AMT(i));
    if (h == s_pad_shown_routes) return;
    s_pad_shown_routes = h;
    for (int axis = 0; axis < 2; axis++) {
        char b[200] = "";
        int n = 0;
        for (int i = 0; i < MOD_SLOTS; i++) {
            if (engine_param_value(P_MOD_SRC(i)) != (axis ? MS_PAD_Y : MS_PAD_X)) continue;
            int d = engine_param_value(P_MOD_DST(i));
            if (!d) continue;
            char amt[24];
            engine_param_text(P_MOD_AMT(i), amt, sizeof amt);
            size_t l = strlen(b);
            snprintf(b + l, sizeof(b) - l, "%s%s  %s", n ? "\n" : "", engine_mod_dst_name(d), amt);
            n++;
        }
        if (!n) snprintf(b, sizeof b, "nothing yet");
        lv_label_set_text(s_pad_routes[axis], b);
    }
}

static void pad_mode_cb(lv_event_t *e)
{
    s_pad_holding = (int)(intptr_t)lv_event_get_user_data(e) != 0;
    button_lit(s_pad_hold, s_pad_holding);
    button_lit(s_pad_spring, !s_pad_holding);
}

/* the quick set-ups: replace whatever the pad was doing in this part, using free slots */
typedef struct { uint8_t src, dst, amt; } pad_route_t;
static const pad_route_t s_pad_sets[][3] = {
    { { MS_PAD_X, MD_CUTOFF, 108 }, { MS_PAD_Y, MD_RESO, 106 }, { 0, 0, 0 } },        /* ±3 octaves, ±45 % */
    { { MS_PAD_X, MD_OSC2, 118 }, { MS_PAD_Y, MD_DRIVE, 110 }, { 0, 0, 0 } },         /* ±9 semitones; drive */
    { { MS_PAD_X, MD_MIX, 110 }, { MS_PAD_Y, MD_PW, 104 }, { MS_PAD_Y, MD_NOISE, 84 } },
    { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } },                                         /* clear */
};
static void pad_set_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int src[MOD_SLOTS], dst[MOD_SLOTS];
    for (int i = 0; i < MOD_SLOTS; i++) { src[i] = engine_param_value(P_MOD_SRC(i)); dst[i] = engine_param_value(P_MOD_DST(i)); }
    for (int i = 0; i < MOD_SLOTS; i++)                      /* the pad's old routes go */
        if (src[i] == MS_PAD_X || src[i] == MS_PAD_Y) { synth_set_param(P_MOD_SRC(i), MS_OFF); src[i] = MS_OFF; }
    int placed = 0, wanted = 0;
    for (int r = 0; r < 3; r++) {
        const pad_route_t *pr = &s_pad_sets[k][r];
        if (!pr->src) continue;
        wanted++;
        for (int i = 0; i < MOD_SLOTS; i++) {
            if (src[i] != MS_OFF && dst[i] != MD_OFF) continue;   /* in use */
            synth_set_param(P_MOD_SRC(i), pr->src);
            synth_set_param(P_MOD_DST(i), pr->dst);
            synth_set_param(P_MOD_AMT(i), pr->amt);
            src[i] = pr->src; dst[i] = pr->dst;
            placed++;
            break;
        }
    }
    if (placed < wanted) lv_label_set_text(s_pad_msg, "The matrix is full: free a slot on the Mod page.");
    else lv_label_set_text(s_pad_msg, k == 3 ? "The pad does nothing now." : "Set: the routes are on the Mod page too.");
    s_pad_shown_routes = ~0u;
}

static void build_pad_page(lv_obj_t *pg)
{
    s_pad = box(pg, 12, 0, PAD_W, PAD_H, C_BG);
    lv_obj_set_style_radius(s_pad, 10, 0);
    lv_obj_set_style_border_color(s_pad, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_border_width(s_pad, 2, 0);
    lv_obj_add_flag(s_pad, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_pad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_pad, pad_touch, LV_EVENT_ALL, NULL);
    for (int i = 1; i < 4; i++) {                            /* a light grid, the centre lines stronger */
        box(s_pad, i * PAD_W / 4 - 1, 0, i == 2 ? 2 : 1, PAD_H - 4, i == 2 ? C_LINE : 0x1C2228);
        box(s_pad, 0, i * PAD_H / 4 - 1, PAD_W - 4, i == 2 ? 2 : 1, i == 2 ? C_LINE : 0x1C2228);
    }
    for (int i = 0; i < 4; i++) lv_obj_remove_flag(lv_obj_get_child(s_pad, i), LV_OBJ_FLAG_CLICKABLE);
    s_pad_xl = text(s_pad, PAD_W - 96, PAD_H - 26, &lv_font_montserrat_14, C_DIM, "");
    s_pad_yl = text(s_pad, 8, 6, &lv_font_montserrat_14, C_DIM, "");
    s_pad_dot = box(s_pad, 0, 0, PAD_DOT, PAD_DOT, C_ACCENT);
    lv_obj_set_style_radius(s_pad_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(s_pad_dot, 18, 0);
    lv_obj_set_style_shadow_color(s_pad_dot, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_shadow_opa(s_pad_dot, LV_OPA_50, 0);
    lv_obj_remove_flag(s_pad_dot, LV_OBJ_FLAG_CLICKABLE);
    pad_place_dot(0.0f, 0.0f);

    const int x0 = 12 + PAD_W + 16, w = 1024 - x0 - 12;
    text(pg, x0, 0, &lv_font_montserrat_12, C_DIM, "LET GO AND IT...");
    s_pad_spring = button(pg, x0, 18, (w - 8) / 2, 38, "Springs back", pad_mode_cb, (void *)0);
    s_pad_hold = button(pg, x0 + (w - 8) / 2 + 8, 18, (w - 8) / 2, 38, "Holds", pad_mode_cb, (void *)1);
    button_lit(s_pad_spring, true);
    text(pg, x0, 66, &lv_font_montserrat_12, C_DIM, "X (LEFT - RIGHT) MOVES");
    s_pad_routes[0] = text(pg, x0, 82, &lv_font_montserrat_14, C_TEXT, "");
    text(pg, x0 + w / 2 + 4, 66, &lv_font_montserrat_12, C_DIM, "Y (DOWN - UP) MOVES");
    s_pad_routes[1] = text(pg, x0 + w / 2 + 4, 82, &lv_font_montserrat_14, C_TEXT, "");
    lv_obj_set_width(s_pad_routes[0], w / 2 - 4);
    lv_obj_set_width(s_pad_routes[1], w / 2 - 4);
    text(pg, x0, 150, &lv_font_montserrat_12, C_DIM, "QUICK SET-UP (THIS PART)");
    static const char *const names[] = { "Cutoff / Resonance", "Osc 2 / Drive", "Mix / Width + noise", "Clear" };
    for (int k = 0; k < 4; k++)
        button(pg, x0 + (k % 2) * ((w - 8) / 2 + 8), 168 + (k / 2) * 46, (w - 8) / 2, 40, names[k], pad_set_cb, (void *)(intptr_t)k);
    s_pad_msg = text(pg, x0, 262, &lv_font_montserrat_12, C_DIM, "");   /* (the quick set-ups say what they did) */
    lv_obj_set_width(s_pad_msg, w);
}

static void build_mod_page(lv_obj_t *pg)
{
    static const int lfo2[4] = { P_LFO2_SHAPE, P_LFO2_SYNC, P_LFO2_RATE, P_LFO2_FADE };   /* the choices above (step 21) */
    for (int i = 0; i < 4; i++)
        build_tile(pg, lfo2[i], 12 + (i % 2) * (TILE_W + 6), (i / 2) * (TILE_H + 8), true);
    text(pg, MOD_X, 0, &lv_font_montserrat_12, C_DIM, "MOD MATRIX     from                                       to");
    text(pg, MOD_X + 430, 0, &lv_font_montserrat_12, C_DIM, "amount: drag left or right, tap twice for none");
    for (int i = 0; i < MOD_SLOTS; i++) {
        int y = 18 + i * 48;
        char nb[4];
        snprintf(nb, sizeof nb, "%d", i + 1);
        text(pg, MOD_X, y + 12, &lv_font_montserrat_16, C_DIM, nb);
        s_mod_from[i] = button(pg, MOD_X + 20, y, 180, 44, "", mod_open_picker, (void *)(intptr_t)(i * 2));
        text(pg, MOD_X + 206, y + 12, &lv_font_montserrat_16, C_DIM, LV_SYMBOL_RIGHT);
        s_mod_to[i] = button(pg, MOD_X + 228, y, 180, 44, "", mod_open_picker, (void *)(intptr_t)(i * 2 + 1));
        lv_obj_t *b = box(pg, MOD_X + 418, y, 350, 44, C_PANEL);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, mod_amt_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, mod_amt_cb, LV_EVENT_PRESSING, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, mod_amt_cb, LV_EVENT_RELEASED, (void *)(intptr_t)i);
        s_mod_box[i] = b;
        s_mod_amt[i] = bar(b, 10, 16, 200, 12, -64, 63, C_ACCENT);
        lv_bar_set_mode(s_mod_amt[i], LV_BAR_MODE_SYMMETRICAL);
        lv_obj_t *mid = box(b, 10 + 100, 12, 2, 20, C_DIM);   /* the middle: none */
        (void)mid;
        s_mod_amt_v[i] = text(b, 220, 12, &lv_font_montserrat_16, C_TEXT, "");
        lv_obj_set_width(s_mod_amt_v[i], 122);
        lv_obj_set_style_text_align(s_mod_amt_v[i], LV_TEXT_ALIGN_RIGHT, 0);
        s_mod_shown[i][0] = s_mod_shown[i][1] = s_mod_shown[i][2] = -1;
    }
}

static void refresh_mod_page(int ep)
{
    char buf[40];
    bool recolour = ep != s_mod_shown_ep;
    s_mod_shown_ep = ep;
    static int shown_last = -2;
    int last = engine_last_param();
    bool relight = last != shown_last;
    shown_last = last;
    for (int i = 0; i < MOD_SLOTS; i++) {
        int sr = engine_param_value(P_MOD_SRC(i)), d = engine_param_value(P_MOD_DST(i)), a = engine_param_value(P_MOD_AMT(i));
        bool live = sr && d && a != 64;
        if (sr != s_mod_shown[i][0]) {
            engine_param_text(P_MOD_SRC(i), buf, sizeof buf);
            lv_label_set_text(lv_obj_get_child(s_mod_from[i], 0), buf);
            lv_obj_set_style_text_color(lv_obj_get_child(s_mod_from[i], 0), lv_color_hex(sr ? C_TEXT : C_DIM), 0);
        }
        if (d != s_mod_shown[i][1]) {
            engine_param_text(P_MOD_DST(i), buf, sizeof buf);
            lv_label_set_text(lv_obj_get_child(s_mod_to[i], 0), buf);
            lv_obj_set_style_text_color(lv_obj_get_child(s_mod_to[i], 0), lv_color_hex(d ? C_TEXT : C_DIM), 0);
        }
        if (sr != s_mod_shown[i][0] || d != s_mod_shown[i][1] || a != s_mod_shown[i][2] || recolour) {
            lv_bar_set_value(s_mod_amt[i], a - 64, LV_ANIM_OFF);
            engine_param_text(P_MOD_AMT(i), buf, sizeof buf);
            lv_label_set_text(s_mod_amt_v[i], buf);
            lv_obj_set_style_text_color(s_mod_amt_v[i], lv_color_hex(live ? C_TEXT : C_DIM), 0);
            lv_obj_set_style_bg_color(s_mod_amt[i], lv_color_hex(live ? part_colour(ep) : C_DIM), LV_PART_INDICATOR);
        }
        s_mod_shown[i][0] = sr; s_mod_shown[i][1] = d; s_mod_shown[i][2] = a;
        if (relight) lv_obj_set_style_border_width(s_mod_box[i], last == P_MOD_AMT(i) ? 2 : 0, 0);
    }
}

static void volume_changed_cb(lv_event_t *e)
{
    audio_out_volume((int)lv_slider_get_value(lv_event_get_target_obj(e)));
}

/* ------------------------------------------------------------ keeping it up to date */
/* the fast one: the scope, the keys, the controls and the patch, about 60 times a second (step 4b:
 * was 20). Only what has changed is redrawn. */
/* ------------------------------------------------------------ octave buttons and chord memory (step 20) */
static void octave_cb(lv_event_t *e)
{
    synth_set_octave(synth_octave() + (int)(intptr_t)lv_event_get_user_data(e));
}

/* a name for a chord's shape, from its notes above the lowest; "" if it isn't a common one */
static const char *chord_name(const int8_t *iv, int n)
{
    static const struct { uint16_t mask; const char *name; } k[] = {
        { 0x091, "maj" }, { 0x089, "m" }, { 0x049, "dim" }, { 0x111, "aug" }, { 0x085, "sus2" }, { 0x0A1, "sus4" },
        { 0x081, "5" }, { 0x491, "7" }, { 0x891, "maj7" }, { 0x489, "m7" }, { 0x449, "m7b5" }, { 0x249, "dim7" },
        { 0x291, "6" }, { 0x289, "m6" }, { 0x095, "add9" }, { 0x495, "9" }, { 0x48D, "m9" }, { 0x895, "maj9" },
        { 0x4A1, "7sus4" }, { 0x889, "m(maj7)" },
    };
    uint16_t m = 0;
    for (int i = 0; i < n; i++) m |= (uint16_t)(1u << (((iv[i] % 12) + 12) % 12));
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) if (k[i].mask == m) return k[i].name;
    return "";
}

/* Chord: holding two or more keys, it learns them (as steps above the lowest) and turns on; then
 * every key plays that chord. With no keys down it turns the chord off and on again. */
static void chord_cb(lv_event_t *e)
{
    (void)e;
    int8_t iv[SYNTH_CHORD_MAX];
    int n = 0, low = -1;
    LOCK();
    for (int k = 0; k < 128 && n < SYNTH_CHORD_MAX; k++)
        if (s_m.vel[k]) { if (low < 0) low = k; iv[n++] = (int8_t)(k - low); }
    UNLOCK();
    if (n >= 2) { synth_set_chord(iv, n, true); return; }
    bool on;
    int have = synth_chord(NULL, &on);
    if (have) synth_set_chord(NULL, 0, !on);
}

static void refresh_keyboard_ctls(void)
{
    static int shown_oct = 99, shown_n = -1, shown_on = -1;
    static int8_t shown_iv[SYNTH_CHORD_MAX];
    int oct = synth_octave();
    if (oct != shown_oct) {
        char b[8];
        snprintf(b, sizeof b, oct ? "%+d" : "0", oct);
        lv_label_set_text(s_oct_lbl, b);
        lv_obj_set_style_text_color(s_oct_lbl, lv_color_hex(oct ? C_ACCENT : C_TEXT), 0);
        shown_oct = oct;
    }
    int8_t iv[SYNTH_CHORD_MAX];
    bool on;
    int n = synth_chord(iv, &on);
    if (n != shown_n || (int)on != shown_on || memcmp(iv, shown_iv, sizeof iv)) {
        char b[24];
        const char *nm = chord_name(iv, n);
        if (!n) snprintf(b, sizeof b, "Hold + tap");
        else if (nm[0]) snprintf(b, sizeof b, "%s %s", nm, on ? "on" : "off");
        else snprintf(b, sizeof b, "%d notes %s", n, on ? "on" : "off");
        lv_label_set_text(s_chord_lbl, b);
        lv_obj_set_style_text_color(s_chord_lbl, lv_color_hex(!n ? C_DIM : on ? C_ACCENT : C_TEXT), 0);
        button_lit(s_chord_btn, on);
        shown_n = n; shown_on = on;
        memcpy(shown_iv, iv, sizeof iv);
    }
}

static void refresh(lv_timer_t *t)
{
    (void)t;
    UI_BEAT();
    static mon_t m;                                 /* a copy, so the lock is held only briefly */
    LOCK();
    unsigned changes = s_m.changes;
    if (changes != s_shown_changes) m = s_m;
    int prog = s_m.program;
    s_m.program = -1;
    UNLOCK();
    if (prog >= 0) patch_load(prog % PATCH_SLOTS);   /* the keyboard chose a patch */

    /* the arpeggiator's note (step 8) */
    int an = arp_note(), as = arp_step(), al = arp_length();
    synth_parts_t ap_sp;
    synth_get_parts(&ap_sp);
    const int ap = ap_sp.mode == PARTS_SINGLE ? 0 : 1;          /* the part it plays (step 17) */
    if (engine_param_value_part(ap, P_ARP) * ARP_MODES / 128 == ARP_OFF) an = -2, al = -1;
    if (ap != synth_edit_part()) an = -4;                       /* these settings aren't the ones it follows */
    if (an != s_shown_arp || as != s_shown_arp_step || al != s_shown_arp_len) {
        char ab[64], nb[8];
        if (an == -4) snprintf(ab, sizeof(ab), "Plays Part B:\nswitch to B");
        else if (al < 0) snprintf(ab, sizeof(ab), "Off");
        else if (al == 0) snprintf(ab, sizeof(ab), "Hold a chord");
        else if (an < 0) snprintf(ab, sizeof(ab), "Starting");
        else snprintf(ab, sizeof(ab), "%s   step %d of %d", note_name(an, nb, sizeof(nb)), as, al);
        lv_label_set_text(s_arp_lbl, ab);
        s_shown_arp = an; s_shown_arp_step = as; s_shown_arp_len = al;
    }
    /* and its clock (step 9) */
    int clk = arp_clock_bpm10(), ext = arp_following_clock(), sync = engine_param_value_part(ap, P_ARP_SYNC) >= 64;
    if (clk != s_shown_clk || ext != s_shown_ext || sync != s_shown_sync) {
        char cb[48];
        if (ext) snprintf(cb, sizeof(cb), "Following clock\n%d.%d BPM", clk / 10, clk % 10);
        else if (clk) snprintf(cb, sizeof(cb), "Clock %d.%d BPM\n(not followed)", clk / 10, clk % 10);
        else snprintf(cb, sizeof(cb), sync ? "No clock:\nown tempo" : "Own tempo");
        lv_label_set_text(s_clk_lbl, cb);
        s_shown_clk = clk; s_shown_ext = ext; s_shown_sync = sync;
    }

    char buf[160];
    /* the two parts (step 17): which is being changed; Parts lit when B plays; a key for the split */
    synth_parts_t sp;
    synth_get_parts(&sp);
    int ep = synth_edit_part();
    static int shown_ep = -1, shown_mode = -1, shown_split = -1;
    if (ep != shown_ep || sp.mode != shown_mode) {
        lv_label_set_text(s_ab_lbl, ep ? "B" : "A");
        lv_obj_set_style_text_color(s_ab_lbl, lv_color_hex(sp.mode == PARTS_SINGLE && !ep ? C_DIM : part_colour(ep)), 0);
        lv_obj_set_style_border_color(s_ab_btn, lv_color_hex(part_colour(ep)), 0);
        lv_obj_set_style_border_width(s_ab_btn, sp.mode == PARTS_SINGLE && !ep ? 0 : 2, 0);
        lv_obj_set_style_text_color(s_patch_lbl, lv_color_hex(part_colour(ep)), 0);
        button_lit(s_parts_btn, sp.mode != PARTS_SINGLE);
        lv_label_set_text(lv_obj_get_child(s_parts_btn, 0), sp.mode == PARTS_SPLIT ? "Split" : sp.mode == PARTS_LAYER ? "Layer" : "Parts");
        for (int i = 0; i < P_COUNT; i++) {          /* the controls: the other part's, in its colour */
            s_shown_param[i] = -1;
            if (!s_ctl[i] || i == P_VOLUME) continue;   /* (the master volume is both parts') */
            int owner = engine_param_shared(i) ? 0 : ep;  /* step 24: the reverb's time and tone are Part A's */
            if (engine_param_shared(i) && s_tile[i]) {
                char cap[40];
                snprintf(cap, sizeof cap, ep ? "%s (A)" : "%s", engine_param_name(i));
                lv_label_set_text(lv_obj_get_child(s_tile[i], 0), cap);
            }
            if (s_choice[i]) lv_obj_set_style_text_color(s_ctl[i], lv_color_hex(part_colour(owner)), LV_PART_SELECTED);
            else if (s_is_knob[i]) lv_obj_set_style_arc_color(s_ctl[i], lv_color_hex(part_colour(owner)), LV_PART_INDICATOR);
            else lv_obj_set_style_bg_color(s_ctl[i], lv_color_hex(part_colour(owner)), LV_PART_INDICATOR);
            if (s_tile[i]) lv_obj_set_style_border_color(s_tile[i], lv_color_hex(part_colour(owner)), 0);   /* step 30 */
        }
        s_col_part = ep;                            /* step 30: redraw the graphs in this part's colour */
        s_eg[0].shown[0] = s_eg[1].shown[0] = -1;
        show_page(s_page_now);                      /* step 30b: and the lit tab */
        s_fg_shown_fc = -1;
        s_shown_patch = -1;
        s_shown_arp = -3;
        shown_ep = ep;
        shown_mode = sp.mode;
    }
    int kb_split = sp.mode == PARTS_SPLIT ? sp.split : -1;
    if (kb_split != shown_split) {                  /* Part B's keys tinted */
        s_kb_split = kb_split;
        for (int n = KEY_LO; n <= KEY_HI; n++) key_colour(n, s_shown_vel[n]);
        shown_split = kb_split;
    }
    if (s_split_listen && s_parts_panel) {
        LOCK();
        unsigned ons = s_m.ons;
        int last = s_m.last_on;
        UNLOCK();
        if (ons != s_listen_ons) {
            s_split_listen = false;
            sp.split = (uint8_t)last;
            parts_set(&sp);
            parts_reopen();
        }
    }
    /* the patch's name, with * once it's been changed */
    int cur = patch_current();
    int edited = patch_edited();
    static char shown_wn[PATCH_NAME + 1];
    const char *wn = patch_working_name();
    if (cur != s_shown_patch || edited != s_shown_edited || s_patch_names_ver != s_shown_names_ver || strcmp(wn, shown_wn)) {
        s_shown_patch = cur;
        s_shown_edited = edited;
        s_shown_names_ver = s_patch_names_ver;
        snprintf(shown_wn, sizeof shown_wn, "%s", wn);
        if (wn[0]) snprintf(buf, sizeof(buf), LV_SYMBOL_SHUFFLE " %s", wn);   /* a sound being tried (step 26): unsaved */
        else snprintf(buf, sizeof(buf), "%02d  %s%s", cur + 1, patch_used(cur) ? patch_name(cur) : "(empty)", edited ? " *" : "");
        lv_label_set_text(s_patch_lbl, buf);
    }

    /* the controls, as the engine has them */
    for (int p = 0; p < P_COUNT; p++) {
        int v = engine_param_value(p);
        if (v == s_shown_param[p] || !s_ctl[p]) continue;   /* (the matrix has its own: refresh_mod_page) */
        s_shown_param[p] = v;
        if (s_choice[p]) {                          /* a tumbler: not while a finger is turning it */
            if (!lv_obj_has_state(s_ctl[p], LV_STATE_PRESSED)) lv_roller_set_selected(s_ctl[p], (uint32_t)choice_of(s_choice[p], v), LV_ANIM_ON);
        } else if (s_is_knob[p]) lv_arc_set_value(s_ctl[p], v);
        else {
            lv_bar_set_value(s_ctl[p], s_bipolar[p] ? v - 64 : v, LV_ANIM_OFF);
            place_handle(p, v);
        }
        engine_param_text(p, buf, sizeof(buf));
        lv_label_set_text(s_val[p], buf);
    }
    refresh_mod_page(ep);                           /* step 18 */
    int last = engine_last_param();
    if (last != s_shown_last) {                     /* light the one moved last */
        if (s_shown_last >= 0 && s_tile[s_shown_last]) lv_obj_set_style_border_width(s_tile[s_shown_last], 0, 0);
        if (last >= 0 && s_tile[last]) lv_obj_set_style_border_width(s_tile[last], 2, 0);
        s_shown_last = last;
    }

    /* the graphs (step 14), on the page showing */
    static unsigned frame;
    frame++;
    if (s_page_now == 0 && !(frame & 1)) draw_filter_graph();   /* 30 times a second is plenty */
    else if (s_page_now == 5 && !(frame & 1)) {
        engine_live_t lv;
        engine_live(&lv);
        draw_env_graph(&s_eg[0], lv.amp, lv.amp_stage);
        draw_env_graph(&s_eg[1], lv.flt, lv.flt_stage);
    }
    /* the keys held: the keyboard's, and a demo's (step 12) */
    static uint8_t held[128];
    memcpy(held, m.vel, sizeof(held));
    if (s_demo_on)
        for (int n = 0; n < 128; n++) if (!held[n]) held[n] = seq_key(n);
    if (steps_playing())                            /* and the step sequencer's (step 16) */
        for (int n = 0; n < 128; n++) if (!held[n]) held[n] = steps_key(n);
    if (s_page_now == 6) refresh_steps_page();
    if (s_page_now == 8 || (!s_pad_holding && (s_pad_sx != 0.0f || s_pad_sy != 0.0f))) pad_refresh();   /* (a spring finishes off-page) */
    static unsigned scope_tick;
    if (s_scope_on && (++scope_tick & 1)) draw_scope(held, m.bend);   /* 30 times a second is plenty */
    for (int n = KEY_LO; n <= KEY_HI; n++)
        if (held[n] != s_shown_vel[n]) { key_colour(n, held[n]); s_shown_vel[n] = held[n]; }
    guide_refresh(m.vel);                           /* step 39: the keyboard's keys only */

    if (changes != s_shown_changes) {
        s_shown_changes = changes;
        lv_bar_set_value(s_bend, m.bend, LV_ANIM_OFF);
        lv_bar_set_value(s_mod, m.mod, LV_ANIM_OFF);
        snprintf(buf, sizeof(buf), "%+.2f", m.bend * (1 + engine_param_value(P_BEND_RANGE) * 11 / 127) / 8192.0);
        lv_label_set_text(s_bend_v, buf);
        snprintf(buf, sizeof(buf), "%d %%", (m.mod * 100 + 63) / 127);
        lv_label_set_text(s_mod_v, buf);
        lv_bar_set_value(s_press, m.press, LV_ANIM_OFF);
        snprintf(buf, sizeof(buf), "%d %%", (m.press * 100 + 63) / 127);
        lv_label_set_text(s_press_v, buf);
        lv_obj_set_style_bg_color(s_pedal, lv_color_hex(m.pedal >= 64 ? C_ACCENT : C_LINE), 0);
    }
    refresh_keyboard_ctls();                        /* step 20 */

}

/* the slow one: the keyboard's state and the figures along the bottom, 5 times a second (step 4b) */
/* ------------------------------------------------------------ demos (step 12) */
#define MIDI_DIR SD_DIR "/midi"
#define MAX_FILES 40
static lv_obj_t *s_demo_btn, *s_demo_lbl;
static int s_demo_prev = -1;                    /* the patch to go back to after a built-in piece */
static int s_demo_prev_b = -1;                  /* and Part B's, when the piece used it (step 18) */
static char s_demo_title[48];
static seq_event_t *s_file_ev;                  /* a file's notes (ours to free once stopped) */
static char s_files[MAX_FILES][96];             /* long names are fine (the card is read with them) */
static int s_nfiles;
static char s_file_msg[64];

static void demo_button_text(void)
{
    lv_label_set_text(s_demo_lbl, s_demo_on ? LV_SYMBOL_STOP : LV_SYMBOL_AUDIO);   /* tap to stop it */
    button_lit(s_demo_btn, s_demo_on != 0);
}

/* stop, and wait (briefly) until the player has let go of the list */
static void demo_halt(void)
{
    if (seq_playing()) {
        seq_stop();
        for (int i = 0; i < 50 && seq_playing(); i++) {
#ifdef ESP_PLATFORM
            vTaskDelay(1);
#else
            break;
#endif
        }
    }
}

/* A demo plays on Part A alone (step 17): the parts as they were come back afterwards */
static bool s_demo_parts_saved;
static synth_parts_t s_demo_parts;
static int s_demo_edit;
static void demo_single(void)
{
    if (s_demo_parts_saved) return;
    synth_get_parts(&s_demo_parts);
    s_demo_edit = synth_edit_part();
    s_demo_parts_saved = true;
    synth_parts_t p = s_demo_parts;
    p.mode = PARTS_SINGLE;
    p.oct[0] = 0;
    p.balance = 0;
    synth_set_parts(&p);                            /* (not remembered: patch_parts_changed isn't called) */
    synth_set_edit_part(0);
}
static void demo_unsingle(void)
{
    if (!s_demo_parts_saved) return;
    synth_set_parts(&s_demo_parts);
    synth_set_edit_part(s_demo_edit);
    s_demo_parts_saved = false;
}

static void demo_finished(void)                 /* stopped or at its end: put things back */
{
    if (s_demo_on == 1 && s_demo_prev >= 0) patch_load_part(0, s_demo_prev);
    if (s_demo_on == 1 && s_demo_prev_b >= 0) patch_load_part(1, s_demo_prev_b);
    demo_unsingle();
    s_demo_on = 0;
    s_demo_prev = s_demo_prev_b = -1;
    demo_button_text();
}

static void play_builtin(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    demo_halt();
    demo_single();
    int prev = s_demo_on == 1 ? s_demo_prev : patch_current_part(0);   /* back to what was there before any demo */
    int prev_b = s_demo_on == 1 ? s_demo_prev_b : -1;
    const demo_t *d = &g_demos[i];
    if (d->mode != PARTS_SINGLE) {                  /* a piece for two parts (step 18) */
        synth_parts_t sp = { (uint8_t)d->mode, (uint8_t)d->split, { (int8_t)d->oct_a, (int8_t)d->oct_b }, (int8_t)d->balance, { 0, 0 } };
        synth_set_parts(&sp);                       /* (not remembered: yours come back afterwards) */
        if (prev_b < 0) prev_b = patch_current_part(1);
        patch_load_part(1, d->slot_b);
        synth_set_edit_part(1);
        for (const demo_set_t *x = d->sets_b; x->param >= 0; x++) synth_set_param(x->param, x->value);
        synth_set_edit_part(0);
    } else if (prev_b >= 0) {                       /* after a two-part piece: Part B back now */
        patch_load_part(1, prev_b);
        prev_b = -1;
    }
    patch_load_part(0, d->slot);
    for (const demo_set_t *x = d->sets; x->param >= 0; x++) synth_set_param(x->param, x->value);
    seq_play(d->ev, d->n);
    s_demo_on = 1;
    s_demo_prev = prev;
    s_demo_prev_b = prev_b;
    snprintf(s_demo_title, sizeof(s_demo_title), "%s", d->title);
    close_veil();
    demo_button_text();
}

static void play_file(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char path[160], msg[64];
    demo_halt();
    if (s_demo_on == 1 && s_demo_prev >= 0) patch_load_part(0, s_demo_prev);   /* files play on the patch you chose */
    if (s_demo_on == 1 && s_demo_prev_b >= 0) patch_load_part(1, s_demo_prev_b);
    s_demo_prev_b = -1;
    s_demo_on = 0;
    s_demo_prev = -1;
    free(s_file_ev);
    s_file_ev = NULL;
    snprintf(path, sizeof(path), MIDI_DIR "/%s", s_files[i]);
    int n = -1;
    if (sd_mount(msg, sizeof(msg))) {
        FILE *f = fopen(path, "rb");
        if (!f) snprintf(msg, sizeof(msg), "Couldn't open %s", s_files[i]);
        else {
            fseek(f, 0, SEEK_END);
            long len = ftell(f);
            fseek(f, 0, SEEK_SET);
            uint8_t *buf = len > 0 && len <= 512 * 1024 ? malloc((size_t)len) : NULL;
            if (!buf) snprintf(msg, sizeof(msg), len > 512 * 1024 ? "That file is too big" : "Not enough memory");
            else if (fread(buf, 1, (size_t)len, f) != (size_t)len) snprintf(msg, sizeof(msg), "Couldn't read %s", s_files[i]);
            else n = smf_parse(buf, (size_t)len, &s_file_ev, msg, sizeof(msg));
            free(buf);
            fclose(f);
        }
        sd_unmount();
    }
    if (n <= 0) {                                   /* say why, in the dialog */
        snprintf(s_file_msg, sizeof(s_file_msg), "%s", msg);
        if (s_demo_status) lv_label_set_text(s_demo_status, s_file_msg);
        demo_unsingle();
        demo_button_text();
        return;
    }
    demo_single();                                  /* on Part A's patch (step 17) */
    seq_play(s_file_ev, n);
    s_demo_on = 2;
    snprintf(s_demo_title, sizeof(s_demo_title), "%s", s_files[i]);
    close_veil();
    demo_button_text();
}

static void scan_card(void)
{
    char msg[64];
    s_nfiles = 0;
    if (!sd_mount(msg, sizeof(msg))) { snprintf(s_file_msg, sizeof(s_file_msg), "%s", msg); return; }
    mkdir(MIDI_DIR, 0777);
    DIR *d = opendir(MIDI_DIR);
    struct dirent *de;
    int others = 0, more = 0;
    while (d && (de = readdir(d))) {
        size_t l = strlen(de->d_name);
        if (de->d_name[0] == '.') continue;          /* hidden, and a Mac's "._" shadow files */
        const char *x = l >= 4 ? de->d_name + l - 4 : "";
        bool mid = l >= 5 && (!strcasecmp(x, ".mid") || !strcasecmp(x, ".smf") || (l >= 6 && !strcasecmp(de->d_name + l - 5, ".midi")));
        if (!mid) { others++; continue; }
        if (l >= sizeof(s_files[0]) || s_nfiles >= MAX_FILES) { more++; continue; }
        snprintf(s_files[s_nfiles++], sizeof(s_files[0]), "%s", de->d_name);
    }
    if (d) closedir(d);
    sd_unmount();
    qsort(s_files, (size_t)s_nfiles, sizeof(s_files[0]), (int (*)(const void *, const void *))strcasecmp);
    if (!d) snprintf(s_file_msg, sizeof(s_file_msg), "No synth/midi folder on the card");
    else if (s_nfiles) snprintf(s_file_msg, sizeof(s_file_msg), more ? "Played on your patch (%d more not shown)" :
                                "Played on the patch you've chosen", more);
    else if (others) snprintf(s_file_msg, sizeof(s_file_msg), "%d file%s in synth/midi, but none ending .mid", others, others == 1 ? "" : "s");
    else snprintf(s_file_msg, sizeof(s_file_msg), "None yet: put .mid files in synth/midi on the card");
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    demo_halt();
    demo_finished();
    close_veil();
}

/* step 36: the media player, if it's in the flash too: twice within 4 s to switch (switcher.h) */
static uint32_t s_sw_armed;
static lv_obj_t *s_sw_btn;
static void switch_cb(lv_event_t *e)
{
    (void)e;
    uint32_t now = lv_tick_get();
    if (!s_sw_armed || now - s_sw_armed > 4000) {
        s_sw_armed = now ? now : 1;
        lv_label_set_text(lv_obj_get_child(s_sw_btn, 0), "Tap again to switch");
        return;
    }
    lv_label_set_text(lv_obj_get_child(s_sw_btn, 0), "Switching...");
    lv_refr_now(NULL);
    steps_play(false);                               /* the sequencer stopped, then everything saved */
    patch_flush();
    esp_err_t r = sw_switch();                       /* restarts into the player if it works */
    s_sw_armed = 0;
    lv_label_set_text(lv_obj_get_child(s_sw_btn, 0), LV_SYMBOL_LOOP "  Media player");
    if (s_demo_status) lv_label_set_text(s_demo_status, r == ESP_ERR_NOT_FOUND ? "The media player isn't installed"
                                                                         : "The media player's firmware didn't check out");
}

static void open_demos(lv_event_t *e)
{
    (void)e;
    if (s_demo_on) { demo_halt(); demo_finished(); return; }      /* the button is a Stop while one plays */
    scan_card();
    lv_obj_t *p = open_veil(980, 560, "Amber 16 demos");
    char buf[96];
    text(p, 22, 58, &lv_font_montserrat_16, C_DIM, "BUILT IN: on their own patches, yours put back afterwards");
    lv_obj_t *blist = box(p, 20, 84, 476, 408, C_BG);  /* scrolls (step 18: ten of them) */
    lv_obj_add_flag(blist, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(blist, LV_DIR_VER);
    for (int i = 0; i < g_demo_count; i++) {
        const demo_t *d = &g_demos[i];
        unsigned secs = d->ev[d->n - 1].ms / 1000;
        if (d->mode == PARTS_SINGLE)
            snprintf(buf, sizeof(buf), "%s\n%s   |   %02d %s   |   %u:%02u", d->title, d->by, d->slot + 1,
                     patch_name(d->slot), secs / 60, secs % 60);
        else                                        /* two parts: left hand first */
            snprintf(buf, sizeof(buf), "%s   |   %u:%02u\n%s   |   %s %s %s", d->title, secs / 60, secs % 60, d->by,
                     patch_name(d->slot_b), d->mode == PARTS_SPLIT ? "/" : "+", patch_name(d->slot));
        lv_obj_t *b = button(blist, 0, i * 66, 456, 60, buf, play_builtin, (void *)(intptr_t)i);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_width(l, 440);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
    }
    text(p, 512, 58, &lv_font_montserrat_16, C_DIM, "ON THE CARD: synth/midi");
    lv_obj_t *list = box(p, 510, 84, 456, 408, C_PANEL);   /* scrolls when there are more than fit */
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    for (int i = 0; i < s_nfiles; i++) {
        lv_obj_t *b = button(list, 0, i * 50, 440, 44, s_files[i], play_file, (void *)(intptr_t)i);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_width(l, 424);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
    }
    s_demo_status = text(p, 512, 500, &lv_font_montserrat_16, C_ACCENT, s_file_msg);
    lv_obj_set_width(s_demo_status, 450);
    button(p, 980 - 140, 10, 120, 40, "Close", close_cb, NULL);
    s_sw_armed = 0;
    s_sw_btn = NULL;
    char ver[32];
    if (sw_other_installed(ver, sizeof ver))         /* step 36: only when it's there to switch to */
        s_sw_btn = button(p, 980 - 140 - 250, 10, 240, 40, LV_SYMBOL_LOOP "  Media player", switch_cb, NULL);
}

/* ------------------------------------------------------------ recording to the card (step 27) */
static lv_obj_t *s_rec_btn, *s_rec_lbl, *s_rec_dot;
static char s_rec_msg[96];
static uint32_t s_rec_msg_until;
static void rec_say(const char *m) { snprintf(s_rec_msg, sizeof s_rec_msg, "%s", m); s_rec_msg_until = lv_tick_get() + 8000; }
static void rec_cb(lv_event_t *e)
{
    (void)e;
    rec_status_t st;
    char msg[96] = "";
    rec_poll(&st, msg, sizeof msg);
    if (st.state == REC_ON) { rec_stop(); return; }
    if (st.state == REC_FINISHING) return;
    if (!rec_start(msg, sizeof msg)) rec_say(msg);
    else s_rec_msg_until = 0;
}
static void rec_refresh(void)                   /* from refresh_slow: the button, and a finished file */
{
    rec_status_t st;
    char msg[96] = "", b[32];
    if (rec_poll(&st, msg, sizeof msg)) rec_say(msg);
    static int shown = -1;
    static unsigned shown_s = ~0u;
    if ((int)st.state == shown && st.seconds == shown_s) return;
    shown = (int)st.state;
    shown_s = st.seconds;
    if (st.state == REC_ON) {
        snprintf(b, sizeof b, "%u:%02u", st.seconds / 60, st.seconds % 60);
        lv_label_set_text(s_rec_lbl, b);
        lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(0x5A1F22), 0);
        lv_obj_set_style_radius(s_rec_dot, 2, 0);                   /* a square: tap to stop */
        lv_obj_set_style_bg_opa(s_rec_dot, (st.seconds & 1) ? LV_OPA_60 : LV_OPA_COVER, 0);
    } else {
        lv_label_set_text(s_rec_lbl, st.state == REC_FINISHING ? "Saving..." : "Record");
        lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(C_KEY), 0);
        lv_obj_set_style_radius(s_rec_dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s_rec_dot, LV_OPA_COVER, 0);
    }
}

/* ------------------------------------------------------------ playing recordings back (step 31) */
static lv_obj_t *s_play_btn;
static play_file_t s_pl_files[PLAY_MAX_FILES];
static int s_pl_n, s_pl_sel = -1;
static uint32_t s_pl_del_armed;                 /* when Delete was first tapped: a second tap within 4 s */
static void pl_say(const char *m, bool ok)
{
    if (!s_pl_msg) return;
    lv_label_set_text(s_pl_msg, m);
    lv_obj_set_style_text_color(s_pl_msg, lv_color_hex(ok ? C_OK : C_ACCENT), 0);
}
static void pl_fill(void);
static void pl_show(void)                       /* the right-hand side: the chosen one, and how far it's got */
{
    if (!s_pl_name) return;
    play_status_t st;
    char b[48];
    play_status(&st);                           /* (a finished file is reported by play_refresh) */
    const char *name = st.playing ? st.file : s_pl_sel >= 0 ? s_pl_files[s_pl_sel].name : "";
    lv_label_set_text(s_pl_name, name[0] ? name : "Choose a recording");
    unsigned len = st.playing ? st.len_s : s_pl_sel >= 0 ? s_pl_files[s_pl_sel].seconds : 0, pos = st.playing ? st.pos_s : 0;
    snprintf(b, sizeof b, "%u:%02u / %u:%02u", pos / 60, pos % 60, len / 60, len % 60);
    lv_label_set_text(s_pl_pos, b);
    lv_bar_set_range(s_pl_bar, 0, len ? (int32_t)len : 1);
    lv_bar_set_value(s_pl_bar, (int32_t)pos, LV_ANIM_OFF);
    for (int i = 0; i < s_pl_n; i++) {          /* light the one playing (or chosen) */
        lv_obj_t *btn = lv_obj_get_child(s_pl_list, i);
        if (btn) button_lit(btn, !strcmp(s_pl_files[i].name, name));
    }
}
static void pl_play(int i)
{
    char m[96];
    if (i < 0 || i >= s_pl_n) return;
    s_pl_sel = i;
    s_pl_del_armed = 0;
    if (s_pl_del) lv_label_set_text(lv_obj_get_child(s_pl_del, 0), LV_SYMBOL_TRASH "  Delete");
    if (!s_pl_files[i].playable) { pl_say("That one won't play: only 48 kHz 16-bit WAVs", false); pl_show(); return; }
    bool ok = play_start(s_pl_files[i].name, m, sizeof m);
    pl_say(ok ? "" : m, ok);
    pl_show();
}
static void pl_pick_cb(lv_event_t *e) { pl_play((int)(intptr_t)lv_event_get_user_data(e)); }
static void pl_play_cb(lv_event_t *e) { (void)e; pl_play(s_pl_sel >= 0 ? s_pl_sel : 0); }
static void pl_stop_cb(lv_event_t *e) { (void)e; play_stop(); }
static void pl_level_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    play_set_level((int)lv_slider_get_value(sl));
}
static void pl_delete_cb(lv_event_t *e)
{
    (void)e;
    if (s_pl_sel < 0) { pl_say("Choose a recording first", false); return; }
    const char *name = s_pl_files[s_pl_sel].name;
    if (!s_pl_del_armed || lv_tick_get() - s_pl_del_armed > 4000) {   /* first tap: ask */
        s_pl_del_armed = lv_tick_get();
        lv_label_set_text(lv_obj_get_child(s_pl_del, 0), "Tap again");
        char m[64];
        snprintf(m, sizeof m, "Delete %s? Tap again to delete it", name);
        pl_say(m, false);
        return;
    }
    s_pl_del_armed = 0;
    lv_label_set_text(lv_obj_get_child(s_pl_del, 0), LV_SYMBOL_TRASH "  Delete");
    play_status_t st;
    char m[96] = "";
    play_status(&st);
    if (st.playing && !strcmp(st.file, name)) play_stop_wait();   /* stop it, and wait for it to let go of the file */
    bool ok = play_delete(name, m, sizeof m);
    pl_say(m, ok);
    if (ok) { s_pl_sel = -1; pl_fill(); }
}
static void pl_fill(void)                       /* the list, from the card */
{
    if (!s_pl_list) return;
    lv_obj_clean(s_pl_list);
    char m[96] = "";
    s_pl_n = play_list(s_pl_files, PLAY_MAX_FILES, m, sizeof m);
    if (s_pl_n < 0) { s_pl_n = 0; pl_say(m, false); }
    else if (!s_pl_n) pl_say(m[0] ? m : "No recordings on the card yet: tap Record to make one", false);
    if (s_pl_sel >= s_pl_n) s_pl_sel = -1;
    for (int i = 0; i < s_pl_n; i++) {
        char b[48];
        unsigned sec = s_pl_files[i].seconds;
        if (s_pl_files[i].playable) snprintf(b, sizeof b, "%s", s_pl_files[i].name);
        else snprintf(b, sizeof b, "%s   (won't play)", s_pl_files[i].name);
        lv_obj_t *btn = button(s_pl_list, 0, i * 54, 520, 48, b, pl_pick_cb, (void *)(intptr_t)i);
        lv_obj_t *l = lv_obj_get_child(btn, 0);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        if (!s_pl_files[i].playable) lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
        if (s_pl_files[i].playable) {
            snprintf(b, sizeof b, "%u:%02u", sec / 60, sec % 60);
            lv_obj_t *t = lv_label_create(btn);
            lv_label_set_text(t, b);
            lv_obj_set_style_text_font(t, &lv_font_montserrat_22, 0);
            lv_obj_set_style_text_color(t, lv_color_hex(C_DIM), 0);
            lv_obj_align(t, LV_ALIGN_RIGHT_MID, -12, 0);
        }
    }
    pl_show();
}
static void open_recordings(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = open_veil(980, 560, "Recordings");
    text(p, 22, 58, &lv_font_montserrat_16, C_DIM, "ON THE CARD: synth   (newest first; tap one to play it)");
    s_pl_list = box(p, 20, 84, 540, 456, C_PANEL);          /* scrolls when there are more than fit */
    lv_obj_add_flag(s_pl_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_pl_list, LV_DIR_VER);
    const int x = 590, w = 370;
    s_pl_name = text(p, x, 80, &lv_font_montserrat_28, C_ACCENT, "");
    lv_obj_set_width(s_pl_name, w);
    lv_label_set_long_mode(s_pl_name, LV_LABEL_LONG_DOT);
    s_pl_pos = text(p, x, 122, &lv_font_montserrat_22, C_TEXT, "");
    s_pl_bar = bar(p, x, 160, w, 10, 0, 1, C_ACCENT);
    button(p, x, 190, 180, 56, LV_SYMBOL_PLAY "  From the start", pl_play_cb, NULL);
    button(p, x + 190, 190, 180, 56, LV_SYMBOL_STOP "  Stop", pl_stop_cb, NULL);
    text(p, x, 276, &lv_font_montserrat_12, C_DIM, "PLAYBACK LEVEL (the synth's own level is untouched)");
    s_pl_level = lv_slider_create(p);
    lv_obj_set_pos(s_pl_level, x + 8, 304);
    lv_obj_set_size(s_pl_level, w - 16, 16);
    lv_slider_set_range(s_pl_level, 0, 100);
    lv_slider_set_value(s_pl_level, play_level(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_pl_level, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_bg_color(s_pl_level, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_pl_level, lv_color_hex(C_TEXT), LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_pl_level, 16);
    lv_obj_add_event_cb(s_pl_level, pl_level_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_pl_del = button(p, x, 346, 180, 48, LV_SYMBOL_TRASH "  Delete", pl_delete_cb, NULL);
    s_pl_msg = text(p, x, 410, &lv_font_montserrat_16, C_ACCENT, "");
    lv_obj_set_width(s_pl_msg, w);
    lv_obj_t *hint = text(p, x, 470, &lv_font_montserrat_14, C_DIM,
                          "Keep playing along while it plays. Record while one plays and the new take has both.");
    lv_obj_set_width(hint, w);
    button(p, 980 - 140, 10, 120, 40, "Close", close_cb, NULL);
    s_pl_del_armed = 0;
    pl_fill();
}
static void play_refresh(void)                  /* from refresh_slow: the button, the dialog, a finished file */
{
    play_status_t st;
    char m[96] = "";
    if (play_poll(&st, m, sizeof m)) { rec_say(m); pl_say(m, true); }
    static int shown = -1;
    if ((int)st.playing != shown) { button_lit(s_play_btn, st.playing); shown = st.playing; }
    if (s_pl_name) pl_show();
}

static void refresh_slow(lv_timer_t *t)
{
    (void)t;
    char buf[160];
    patch_volume_watch();                           /* the master volume, remembered (step 13) */
    rec_refresh();                                  /* step 27 */
    play_refresh();                                 /* step 31 */
    patch_steps_watch();                            /* and the sequencer's patterns (step 16) */
    /* a demo: its end, and how far through */
    if (s_demo_on && !seq_playing()) demo_finished();
    /* the keyboard */
    usb_midi_status_t st;
    usb_midi_status(&st);
    if (st.connected) {
        lv_label_set_text(s_status, st.name);
        lv_obj_set_style_text_color(s_status, lv_color_hex(C_OK), 0);
        snprintf(buf, sizeof(buf), "%s speed, %u port%s, %lu messages", st.high_speed ? "High" : "Full",
                 st.cables, st.cables == 1 ? "" : "s", st.packets);
    } else {
        lv_label_set_text(s_status, "Plug in the keyboard");
        lv_obj_set_style_text_color(s_status, lv_color_hex(C_ACCENT), 0);
        snprintf(buf, sizeof(buf), "%s", st.problem[0] ? st.problem : "the USB-A port");
    }
    lv_label_set_text(s_status2, buf);
    if (s_demo_on) {                                /* while a demo plays, the second line follows it */
        unsigned p = seq_pos_ms() / 1000, l = seq_len_ms() / 1000;
        snprintf(buf, sizeof(buf), LV_SYMBOL_PLAY " %s  %u:%02u / %u:%02u", s_demo_title, p / 60, p % 60, l / 60, l % 60);
        lv_label_set_text(s_status2, buf);
    }
    play_status_t pst;                              /* step 31: while a recording plays, the second line follows it */
    play_status(&pst);
    if (pst.playing && !s_demo_on) {
        snprintf(buf, sizeof(buf), LV_SYMBOL_PLAY " %s  %u:%02u / %u:%02u", pst.file, pst.pos_s / 60, pst.pos_s % 60, pst.len_s / 60, pst.len_s % 60);
        lv_label_set_text(s_status2, buf);
    }
    if (s_rec_msg_until && (int32_t)(lv_tick_get() - s_rec_msg_until) < 0) lv_label_set_text(s_status2, s_rec_msg);   /* step 27 */

    audio_stats_t a;
    audio_out_stats(&a);
    char sb[ST_N][40];
    snprintf(sb[ST_VOICES], sizeof sb[0], "Voices %d/%d", synth_active_voices(), SYNTH_VOICES);
    snprintf(sb[ST_QUEUE], sizeof sb[0], "Queue %.1f ms", (double)a.latency_ms);
    snprintf(sb[ST_AUDIO], sizeof sb[0], "Audio %d %% (peak %d %%)", (int)(a.load * 100 + 0.5f), (int)(a.load_peak * 100 + 0.5f));
    snprintf(sb[ST_LATE], sizeof sb[0], "Late %lu", (unsigned long)a.late);
    for (int i = 0; i < ST_N; i++)
        if (strcmp(lv_label_get_text(s_stat[i]), sb[i])) lv_label_set_text(s_stat[i], sb[i]);   /* only what changed */
}


/* ------------------------------------------------------------ the step sequencer's page (step 16) */
static lv_obj_t *s_cell[STEPS_MAX], *s_cell_num[STEPS_MAX], *s_cell_note[STEPS_MAX], *s_cell_flag[STEPS_MAX];
static lv_obj_t *s_sq_play, *s_sq_rec, *s_sq_trans, *s_sq_pat[STEPS_PATTERNS], *s_sq_clear;
/* step 34: the drum part, shown one drum at a time in the same 16 cells (as on a TR-808) */
static bool s_sq_drums;                         /* the cells show the drums, not the notes */
static int s_sq_drum = DRUM_KICK;               /* the drum shown */
static lv_obj_t *s_sq_tick;                     /* step 35: the metronome */
static lv_obj_t *s_sq_drums_btn, *s_sq_ed[7], *s_sq_dr_row, *s_sq_dr_name, *s_sq_dr_hint, *s_sq_dr_clear;
static uint32_t s_dr_clear_armed;
static unsigned s_sq_pad_seen;                  /* pad hits already taken up */
static int s_sq_dr_shown = -1;                  /* the mode and drum last drawn */
static lv_obj_t *s_dial_val[4];
static unsigned s_sq_shown = ~0u;
static int s_sq_shown_pos = -2;
static uint32_t s_clear_armed;

enum { DIAL_BPM, DIAL_LEN, DIAL_GATE, DIAL_SWING };
static int dial_get(int d)
{
    const pattern_t *p = steps_pattern(steps_selected());
    return d == DIAL_BPM ? p->bpm : d == DIAL_LEN ? p->len : d == DIAL_GATE ? p->gate : p->swing;
}
static void dial_set(int d, int v)
{
    static const int lo[4] = { 40, 1, 10, 50 }, hi[4] = { 240, 16, 100, 75 };
    v = v < lo[d] ? lo[d] : v > hi[d] ? hi[d] : v;
    pattern_t *p = steps_pattern(steps_selected());
    uint8_t *f = d == DIAL_BPM ? &p->bpm : d == DIAL_LEN ? &p->len : d == DIAL_GATE ? &p->gate : &p->swing;
    if (*f != v) { *f = (uint8_t)v; steps_edited(steps_selected()); }
}
static void dial_touch(lv_event_t *e)          /* drag up or down */
{
    static int y0, v0;
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) { y0 = pt.y; v0 = dial_get(d); return; }
    static const int px[4] = { 2, 8, 2, 4 };                /* pixels a unit */
    dial_set(d, v0 + (y0 - pt.y) / px[d]);
}
static void cell_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    steps_set_cursor(i);
    if (!s_sq_drums) return;
    int sel = steps_selected();                 /* step 34: a tap puts the drum shown on this step, or takes it off */
    pattern_t *p = steps_pattern(sel);
    if (i >= p->len) return;
    uint16_t bit = (uint16_t)(1u << s_sq_drum);
    p->drums[i] ^= bit;
    p->drum_acc[i] &= p->drums[i];
    steps_edited(sel);
}
static void sq_play_cb(lv_event_t *e) { (void)e; steps_play(!steps_playing()); }
static void sq_rec_cb(lv_event_t *e) { (void)e; steps_record(!steps_recording()); }
static void sq_trans_cb(lv_event_t *e) { (void)e; steps_transpose_mode(!steps_transposing()); }
static void sq_pat_cb(lv_event_t *e) { steps_select((int)(intptr_t)lv_event_get_user_data(e)); }
static void sq_tick_cb(lv_event_t *e) { (void)e; steps_metronome(!steps_metronome_on()); }   /* step 35 */
static void sq_edit_cb(lv_event_t *e)          /* the step at the cursor */
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    int i = steps_cursor(), sel = steps_selected();
    step_t *st = &steps_pattern(sel)->s[i];
    int n = st->note;
    switch (what) {
    case 0: st->flags ^= ST_ON; break;                                        /* note / rest */
    case 1: st->flags ^= ST_ACCENT; st->flags |= ST_ON; break;
    case 2: st->flags ^= ST_SLIDE; st->flags |= ST_ON; break;
    case 3: n -= 1; break;
    case 4: n += 1; break;
    case 5: n -= 12; break;
    case 6: n += 12; break;
    }
    if (what >= 3) { st->note = (uint8_t)(n < 12 ? 12 : n > 108 ? 108 : n); st->flags |= ST_ON; }
    steps_edited(sel);
}
/* step 34: the drum row: choose the drum, accent the cursor's step, clear the drum's part */
static void sq_drum_step(lv_event_t *e)
{
    int d = s_sq_drum + (int)(intptr_t)lv_event_get_user_data(e);
    s_sq_drum = (d + DRUM_COUNT) % DRUM_COUNT;
    s_dr_clear_armed = 0;
    lv_label_set_text(lv_obj_get_child(s_sq_dr_clear, 0), "Clear drum");
}
static void sq_drum_acc(lv_event_t *e)
{
    (void)e;
    int i = steps_cursor(), sel = steps_selected();
    pattern_t *p = steps_pattern(sel);
    if (i >= p->len) return;
    uint16_t bit = (uint16_t)(1u << s_sq_drum);
    if (!(p->drums[i] & bit)) { p->drums[i] |= bit; p->drum_acc[i] |= bit; }   /* not there: put it in, accented */
    else p->drum_acc[i] ^= bit;
    steps_edited(sel);
}
static void sq_drum_clear(lv_event_t *e)        /* twice within 3 s: this drum off every step */
{
    (void)e;
    uint32_t now = lv_tick_get();
    if (!s_dr_clear_armed || now - s_dr_clear_armed > 3000) {
        s_dr_clear_armed = now ? now : 1;
        lv_label_set_text(lv_obj_get_child(s_sq_dr_clear, 0), "Sure?");
        return;
    }
    s_dr_clear_armed = 0;
    lv_label_set_text(lv_obj_get_child(s_sq_dr_clear, 0), "Clear drum");
    int sel = steps_selected();
    pattern_t *p = steps_pattern(sel);
    uint16_t keep = (uint16_t)~(1u << s_sq_drum);
    for (int i = 0; i < STEPS_MAX; i++) { p->drums[i] &= keep; p->drum_acc[i] &= keep; }
    steps_edited(sel);
}
static void sq_drums_cb(lv_event_t *e)          /* Notes <-> Drums */
{
    (void)e;
    s_sq_drums = !s_sq_drums;
    for (int i = 0; i < 7; i++) {
        if (s_sq_drums) lv_obj_add_flag(s_sq_ed[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_sq_ed[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (s_sq_drums) lv_obj_remove_flag(s_sq_dr_row, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_sq_dr_row, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < STEPS_MAX; i++)
        lv_obj_set_style_text_color(s_cell_flag[i], lv_color_hex(s_sq_drums ? C_TEXT : C_ACCENT), 0);
    s_sq_shown = ~0u;                           /* redraw */
}

static void sq_clear_cb(lv_event_t *e)          /* twice within 3 s: every step a rest (step 34: or, showing */
                                                /*   the drums, every drum off every step) */
{
    (void)e;
    uint32_t now = lv_tick_get();
    if (!s_clear_armed || now - s_clear_armed > 3000) {
        s_clear_armed = now ? now : 1;
        lv_label_set_text(lv_obj_get_child(s_sq_clear, 0), "Sure?");
        return;
    }
    s_clear_armed = 0;
    lv_label_set_text(lv_obj_get_child(s_sq_clear, 0), "Clear");
    int sel = steps_selected();
    pattern_t *p = steps_pattern(sel);
    if (s_sq_drums) { memset(p->drums, 0, sizeof(p->drums)); memset(p->drum_acc, 0, sizeof(p->drum_acc)); }
    else for (int i = 0; i < STEPS_MAX; i++) p->s[i].flags = 0;
    steps_set_cursor(0);
    steps_edited(sel);
}
static void sq_tap_cb(lv_event_t *e)            /* tap tempo, for the pattern */
{
    (void)e;
    static uint32_t last, gaps[4];
    static int n;
    uint32_t now = lv_tick_get(), gap = now - last;
    last = now;
    if (gap > 2000 || gap < 150) { n = 0; return; }
    gaps[n % 4] = gap;
    n++;
    int k = n < 4 ? n : 4;
    uint32_t sum = 0;
    for (int i = 0; i < k; i++) sum += gaps[i];
    dial_set(DIAL_BPM, (int)(60000.0f * (float)k / (float)sum + 0.5f));
}

static void build_steps_page(lv_obj_t *pg)
{
    char b[8];
    for (int i = 0; i < STEPS_MAX; i++) {
        lv_obj_t *c = box(pg, 18 + i * 62, 0, 58, 140, C_PANEL);
        lv_obj_set_style_radius(c, 6, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(C_TEXT), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, cell_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
        snprintf(b, sizeof(b), "%d", i + 1);
        s_cell_num[i] = centred(c, 6, 58, &lv_font_montserrat_12, C_DIM, b);
        s_cell_note[i] = centred(c, 50, 58, &lv_font_montserrat_22, C_TEXT, "");
        s_cell_flag[i] = centred(c, 108, 58, &lv_font_montserrat_12, C_ACCENT, "");
        s_cell[i] = c;
    }
    int y = 152, x = 18;
    /* step 35: a little narrower each, to make room for Tick */
    s_sq_play = button(pg, x, y, 100, 64, "", sq_play_cb, NULL); x += 106;
    s_sq_rec = button(pg, x, y, 84, 64, "Rec", sq_rec_cb, NULL); x += 90;
    s_sq_trans = button(pg, x, y, 136, 64, "", sq_trans_cb, NULL); x += 148;
    for (int i = 0; i < STEPS_PATTERNS; i++) {
        snprintf(b, sizeof(b), "%d", i + 1);
        s_sq_pat[i] = button(pg, x, y, 42, 64, b, sq_pat_cb, (void *)(intptr_t)i);
        x += 46;
    }
    x += 6;
    s_sq_tick = button(pg, x, y, 62, 64, "Tick", sq_tick_cb, NULL); x += 68;          /* step 35 */
    button(pg, x, y, 66, 64, "Tap", sq_tap_cb, NULL); x += 72;
    s_sq_drums_btn = button(pg, x, y, 64, 64, "Drums", sq_drums_cb, NULL); x += 70;   /* step 34 */
    s_sq_clear = button(pg, x, y, 1006 - x, 64, "Clear", sq_clear_cb, NULL);
    y = 224; x = 18;
    static const char *const ed[7] = { "Rest", "Accent", "Slide", "-1", "+1", "Oct -", "Oct +" };
    static const int ew[7] = { 80, 92, 80, 52, 52, 68, 68 };
    for (int i = 0; i < 7; i++) { s_sq_ed[i] = button(pg, x, y, ew[i], 76, ed[i], sq_edit_cb, (void *)(intptr_t)i); x += ew[i] + 6; }
    /* step 34: in its place when the cells show the drums: < the drum > , Accent, Clear drum */
    s_sq_dr_row = layer(pg, 18, y, x - 18 - 6, 76);
    lv_obj_add_flag(s_sq_dr_row, LV_OBJ_FLAG_HIDDEN);
    {
        int dx = 0;
        button(s_sq_dr_row, dx, 0, 56, 76, LV_SYMBOL_LEFT, sq_drum_step, (void *)(intptr_t)-1); dx += 62;
        lv_obj_t *nb = box(s_sq_dr_row, dx, 0, 184, 76, C_PANEL);
        lv_obj_set_style_radius(nb, 8, 0);
        s_sq_dr_name = centred(nb, 12, 184, &lv_font_montserrat_22, C_ACCENT, "");
        s_sq_dr_hint = centred(nb, 46, 184, &lv_font_montserrat_12, C_DIM, "");
        dx += 190;
        button(s_sq_dr_row, dx, 0, 56, 76, LV_SYMBOL_RIGHT, sq_drum_step, (void *)(intptr_t)1); dx += 62;
        button(s_sq_dr_row, dx, 0, 96, 76, "Accent", sq_drum_acc, NULL); dx += 102;
        s_sq_dr_clear = button(s_sq_dr_row, dx, 0, x - 18 - 6 - dx, 76, "Clear drum", sq_drum_clear, NULL);
    }
    x += 6;
    static const char *const dn[4] = { "Tempo", "Length", "Note length", "Swing" };
    for (int d = 0; d < 4; d++) {
        int w = (1006 - x - 18) / (4 - d);
        lv_obj_t *t = box(pg, x, y, w, 76, C_PANEL);
        lv_obj_set_style_radius(t, 8, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, dial_touch, LV_EVENT_PRESSED, (void *)(intptr_t)d);
        lv_obj_add_event_cb(t, dial_touch, LV_EVENT_PRESSING, (void *)(intptr_t)d);
        centred(t, 6, w, &lv_font_montserrat_12, C_DIM, dn[d]);
        s_dial_val[d] = centred(t, 32, w, &lv_font_montserrat_22, C_TEXT, "");
        x += w + 6;
    }
}

static void refresh_steps_page(void)
{
    if (s_m.pad_hits != s_sq_pad_seen) {        /* step 34: a pad hit chooses the drum shown */
        s_sq_pad_seen = s_m.pad_hits;
        int d = s_m.pad_drum;
        if (d >= 0 && d < DRUM_COUNT && d != s_sq_drum) {
            s_sq_drum = d;
            s_dr_clear_armed = 0;
            lv_label_set_text(lv_obj_get_child(s_sq_dr_clear, 0), "Clear drum");
        }
    }
    unsigned ch = steps_changes();
    int pos = steps_pos();
    int dr_key = s_sq_drums ? s_sq_drum : -2;
    if (ch == s_sq_shown && pos == s_sq_shown_pos && dr_key == s_sq_dr_shown) return;
    s_sq_shown = ch;
    s_sq_shown_pos = pos;
    s_sq_dr_shown = dr_key;
    const pattern_t *p = steps_pattern(steps_selected());
    int cur = steps_cursor();
    char b[24], nb[8];
    button_lit(s_sq_drums_btn, s_sq_drums);
    button_lit(s_sq_tick, steps_metronome_on());     /* step 35 */
    if (s_sq_drums) {                           /* step 34: the drum shown, a coloured cell where it plays */
        uint16_t bit = (uint16_t)(1u << s_sq_drum);
        int n = 0;
        for (int i = 0; i < STEPS_MAX; i++) {
            bool used = i < p->len, hit = used && (p->drums[i] & bit), acc = hit && (p->drum_acc[i] & bit);
            int others = used ? __builtin_popcount(p->drums[i] & (uint16_t)~bit) : 0;
            n += hit;
            lv_label_set_text(s_cell_note[i], "");
            if (acc && others) snprintf(b, sizeof(b), "ACC +%d", others);
            else if (acc) snprintf(b, sizeof(b), "ACC");
            else if (others) snprintf(b, sizeof(b), "+%d", others);     /* how many other drums play here */
            else b[0] = 0;
            lv_label_set_text(s_cell_flag[i], b);
            uint32_t bg = !used ? C_BG
                        : hit ? (i == pos ? 0xFFD27A : acc ? 0xE0962A : 0x8A5E18)
                        : i == pos ? 0x3A4652 : (i / 4) % 2 ? 0x1E252C : C_PANEL;
            lv_obj_set_style_bg_color(s_cell[i], lv_color_hex(bg), 0);
            lv_obj_set_style_border_width(s_cell[i], i == cur ? 3 : 0, 0);
            lv_obj_set_style_text_color(s_cell_num[i], lv_color_hex(hit ? 0x101418 : C_DIM), 0);
            lv_obj_set_style_text_color(s_cell_flag[i], lv_color_hex(hit ? 0x101418 : C_DIM), 0);
        }
        lv_label_set_text(s_sq_dr_name, drum_name(s_sq_drum));
        snprintf(b, sizeof(b), "%d of %d  -  %d hit%s", s_sq_drum + 1, DRUM_COUNT, n, n == 1 ? "" : "s");
        lv_label_set_text(s_sq_dr_hint, b);
    }
    for (int i = 0; i < STEPS_MAX && !s_sq_drums; i++) {
        lv_obj_set_style_text_color(s_cell_num[i], lv_color_hex(C_DIM), 0);   /* (as before step 34) */
        const step_t *st = &p->s[i];
        bool used = i < p->len;
        if (!used) lv_label_set_text(s_cell_note[i], "");
        else if (!(st->flags & ST_ON)) lv_label_set_text(s_cell_note[i], "-");
        else lv_label_set_text(s_cell_note[i], note_name(st->note, nb, sizeof(nb)));
        snprintf(b, sizeof(b), "%s%s%s", (used && (st->flags & ST_ON) && (st->flags & ST_ACCENT)) ? "ACC" : "",
                 (used && (st->flags & ST_ACCENT) && (st->flags & ST_SLIDE) && (st->flags & ST_ON)) ? " " : "",
                 (used && (st->flags & ST_ON) && (st->flags & ST_SLIDE)) ? "SLD" : "");
        lv_label_set_text(s_cell_flag[i], b);
        uint32_t bg = !used ? C_BG : i == pos ? 0x5A3E10 : (i / 4) % 2 ? 0x1E252C : C_PANEL;
        lv_obj_set_style_bg_color(s_cell[i], lv_color_hex(bg), 0);
        lv_obj_set_style_border_width(s_cell[i], i == cur ? 3 : 0, 0);
    }
    int ci = steps_count_in();                       /* step 38: counting in: the beat, on the button */
    char cib[16];
    if (ci) snprintf(cib, sizeof cib, "%d ...", ci);
    lv_label_set_text(lv_obj_get_child(s_sq_play, 0), ci ? cib : steps_playing() ? LV_SYMBOL_STOP "  Stop" : LV_SYMBOL_PLAY "  Play");
    button_lit(s_sq_play, steps_playing());
    button_lit(s_sq_rec, steps_recording());
    lv_obj_set_style_text_color(lv_obj_get_child(s_sq_rec, 0), lv_color_hex(steps_recording() ? 0xFF5A4A : C_TEXT), 0);
    if (steps_transposing()) snprintf(b, sizeof(b), "Transpose %+d", steps_transpose());
    else snprintf(b, sizeof(b), "Transpose");
    lv_label_set_text(lv_obj_get_child(s_sq_trans, 0), b);
    button_lit(s_sq_trans, steps_transposing());
    for (int i = 0; i < STEPS_PATTERNS; i++) button_lit(s_sq_pat[i], i == steps_selected());
    snprintf(b, sizeof(b), "%d BPM", p->bpm); lv_label_set_text(s_dial_val[DIAL_BPM], b);
    snprintf(b, sizeof(b), "%d steps", p->len); lv_label_set_text(s_dial_val[DIAL_LEN], b);
    snprintf(b, sizeof(b), "%d %%", p->gate); lv_label_set_text(s_dial_val[DIAL_GATE], b);
    if (p->swing <= 50) snprintf(b, sizeof(b), "Off"); else snprintf(b, sizeof(b), "%d %%", p->swing);
    lv_label_set_text(s_dial_val[DIAL_SWING], b);
}

/* ------------------------------------------------------------ the name, at start-up (step 15) */
static lv_obj_t *s_splash;
static void splash_gone(lv_timer_t *t)
{
    (void)t;
    if (s_splash) { lv_obj_delete_async(s_splash); s_splash = NULL; }
}
static void splash_tap(lv_event_t *e) { (void)e; splash_gone(NULL); }
static void splash_fade(lv_timer_t *t)
{
    (void)t;
    if (s_splash) lv_obj_fade_out(s_splash, 400, 0);
    lv_timer_t *g = lv_timer_create(splash_gone, 450, NULL);
    lv_timer_set_repeat_count(g, 1);
}
static void build_splash(void)
{
    s_splash = box(lv_layer_top(), 0, 0, 1024, 600, C_BG);
    lv_obj_add_flag(s_splash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_splash, splash_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_t *name = lv_label_create(s_splash);
    lv_label_set_text(name, "AMBER 16");
    lv_obj_set_style_text_font(name, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_text_letter_space(name, 4, 0);
    lv_obj_set_style_transform_scale(name, 3 * 256, 0);         /* three times the largest font */
    lv_obj_update_layout(name);
    lv_obj_set_style_transform_pivot_x(name, lv_obj_get_width(name) / 2, 0);
    lv_obj_set_style_transform_pivot_y(name, lv_obj_get_height(name) / 2, 0);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, -60);
    lv_obj_t *l = box(s_splash, 312, 330, 400, 3, C_ACCENT);   /* an amber rule */
    (void)l;
    lv_obj_t *sub = lv_label_create(s_splash);
    lv_label_set_text(sub, "analogue-style synthesiser");
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(C_TEXT), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 70);
    char b[64];
    snprintf(b, sizeof(b), "S. Rae   |   2026   |   version %s", APP_VERSION());
    lv_obj_t *by = lv_label_create(s_splash);
    lv_label_set_text(by, b);
    lv_obj_set_style_text_font(by, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(by, lv_color_hex(C_DIM), 0);
    lv_obj_align(by, LV_ALIGN_CENTER, 0, 110);
    lv_timer_t *t = lv_timer_create(splash_fade, 2200, NULL);
    lv_timer_set_repeat_count(t, 1);
}

void ui_start(void)
{
    memset(&s_m, 0, sizeof(s_m));
    s_m.program = -1;

    ui_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* top: the name, the patch, the pages */
    /* step 29: two rows. The patch: demos, the part, the name, random, the list, save, parts; then the
     * pages, a tab each. Every button one tap, none narrower than 56 px. */
    s_demo_btn = button(scr, 8, 8, 64, 44, "", open_demos, NULL);
    s_demo_lbl = lv_obj_get_child(s_demo_btn, 0);
    lv_obj_set_style_text_font(s_demo_lbl, &lv_font_montserrat_22, 0);
    demo_button_text();
    button(scr, 78, 8, 56, 44, LV_SYMBOL_LEFT, step_patch, (void *)(intptr_t)-1);
    s_ab_btn = button(scr, 140, 8, 56, 44, "A", ab_cb, NULL);           /* step 17: the part being changed */
    s_ab_lbl = lv_obj_get_child(s_ab_btn, 0);
    lv_obj_set_style_text_font(s_ab_lbl, &lv_font_montserrat_22, 0);
    lv_obj_t *pl = box(scr, 202, 8, 400, 44, C_PANEL);
    lv_obj_set_style_radius(pl, 8, 0);
    lv_obj_add_flag(pl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(pl, open_list, LV_EVENT_CLICKED, NULL);  /* the name opens the list too */
    s_patch_lbl = text(pl, 12, 10, &lv_font_montserrat_22, C_ACCENT, "");
    lv_obj_set_size(s_patch_lbl, 376, 28);          /* one line: a long name ends in "..." (step 18b) */
    lv_label_set_long_mode(s_patch_lbl, LV_LABEL_LONG_DOT);
    button(scr, 608, 8, 56, 44, LV_SYMBOL_RIGHT, step_patch, (void *)(intptr_t)1);
    lv_obj_t *ib = button(scr, 670, 8, 64, 44, LV_SYMBOL_SHUFFLE, open_random, NULL);   /* step 26 */
    lv_obj_set_style_text_font(lv_obj_get_child(ib, 0), &lv_font_montserrat_22, 0);
    ib = button(scr, 740, 8, 64, 44, LV_SYMBOL_LIST, open_list, NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(ib, 0), &lv_font_montserrat_22, 0);
    ib = button(scr, 810, 8, 64, 44, LV_SYMBOL_SAVE, open_save, NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(ib, 0), &lv_font_montserrat_22, 0);
    s_parts_btn = button(scr, 880, 8, 136, 44, "Parts", open_parts, NULL); /* step 17 */
    lv_obj_set_style_text_font(lv_obj_get_child(s_parts_btn, 0), &lv_font_montserrat_22, 0);
    for (int k = 0; k < PAGES; k++) {               /* the pages' tabs */
        int pg = s_page_order[k];
        s_tab[pg] = button(scr, 8 + k * 112, 58, 106, 44, s_page_name[pg], tab_cb, (void *)(intptr_t)pg);
        lv_obj_set_style_text_font(lv_obj_get_child(s_tab[pg], 0), &lv_font_montserrat_22, 0);
    }

    /* the keys as they're played, and the scope beside them (step 29: both at once, smaller) */
    build_keyboard(scr, 4, 110, 690, 48);
    build_scope(scr, 700, 110, 48);
    patch_guide(&s_gd);                             /* step 39: the keyboard guide, as left */
    guide_update(true);

    /* Main: knobs 1-9 above, as on the KeyLab; below, the filter's response and the master volume
     * (step 14: the envelopes, faders 1-8, have their own page) */
    s_page[0] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    for (int i = 0; i < KNOBS; i++) build_tile(s_page[0], i, 12 + i * (TILE_W + 6), 0, true);
    build_filter_graph(s_page[0], 12, TILE_H + 8);
    build_tile(s_page[0], P_VOLUME, 12 + 8 * (TILE_W + 6), TILE_H + 8, false);
    /* Seq: the step sequencer (step 16) */
    s_page[6] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    build_steps_page(s_page[6]);
    /* Env: the two envelopes, drawn, and their faders below */
    s_page[5] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    build_env_graph(&s_eg[0], s_page[5], 12, 0, P_AMP_A, "AMP ENVELOPE     faders 1-4");
    build_env_graph(&s_eg[1], s_page[5], 12 + 4 * (TILE_W + 6) + 52, 0, P_FLT_A, "FILTER ENVELOPE     faders 5-8");
    for (int i = 0; i < 4; i++) {
        build_tile(s_page[5], P_AMP_A + i, 12 + i * (TILE_W + 6), TILE_H + 8, false);
        build_tile(s_page[5], P_FLT_A + i, 12 + 4 * (TILE_W + 6) + 52 + i * (TILE_W + 6), TILE_H + 8, false);
    }
    /* Play (step 29b, was More; step 21: in groups, each choice first and its levels after) */
    s_page[1] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    static const int16_t more1[] = { P_LFO_SHAPE, GROUP, P_BEND_RANGE, GROUP, P_OSC2_OCT, GROUP, P_VOICE_MODE, P_UNISON, P_UNI_DETUNE, ROW_END };
    static const int16_t more2[] = { P_VEL_AMP, P_VEL_FILTER, GROUP, P_VIB_DEPTH, P_WHEEL_FILTER, P_WHEEL_WAH, GROUP,
                                     P_AT_VIB, P_AT_FILTER, P_AT_WAH, ROW_END };
    tile_row(s_page[1], 0, more1);   /* (the help that was beside these: the User Manual, step 28) */
    tile_row(s_page[1], TILE_H + 8, more2);

    /* FX (step 5): chorus and delay above, reverb below, and what they do */
    s_page[3] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    static const int16_t fx1[] = { P_CHORUS, P_CHORUS_RATE, GROUP, P_DLY_TIME, P_DLY_FB, P_DLY_LEVEL, GROUP,
                                   P_REV_TIME, P_REV_TONE, P_REV_LEVEL, ROW_END };   /* step 28: one row, no help text */
    tile_row(s_page[3], 0, fx1);
    /* Arp (step 8): the arpeggiator */
    s_page[4] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    static const int16_t arp1[] = { P_ARP, P_ARP_DIV, P_ARP_OCT, P_ARP_LATCH, P_ARP_SYNC, GROUP, P_ARP_TEMPO, P_ARP_GATE, ROW_END };
    int ax0 = tile_row(s_page[4], 0, arp1) + 12;
    /* step 29c: room for two lines in each label ("Plays Part B:" and "No clock:" both take two), so
     * they no longer print over each other: arp 4-58, clock 64-102, Tap tempo 106-150 */
    s_arp_lbl = text(s_page[4], ax0, 4, &lv_font_montserrat_22, C_ACCENT, "");
    lv_obj_set_width(s_arp_lbl, 1024 - ax0 - 8);
    int ax = ax0;
    s_clk_lbl = text(s_page[4], ax, 64, &lv_font_montserrat_16, C_DIM, "");
    lv_obj_set_width(s_clk_lbl, 1024 - ax0 - 8);
    lv_obj_t *tap = button(s_page[4], ax, 106, 1024 - ax - 12, 44, "Tap tempo", NULL, NULL);
    lv_obj_add_event_cb(tap, tap_cb, LV_EVENT_PRESSED, NULL);   /* on the press: the moment the finger lands */

    /* Osc (step 6): the oscillators' waves, sub and noise, and the filter's type */
    s_page[2] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);
    static const int16_t osc1[] = { P_OSC1_WAVE, P_OSC2_WAVE, P_PW, P_PWM, P_SUB, P_NOISE, GROUP, P_FILTER_TYPE, GROUP, P_LEVEL, ROW_END };
    static const int16_t osc2[] = { P_SYNC, P_RING, GROUP, P_DRIVE_TYPE, P_DRIVE, ROW_END };
    tile_row(s_page[2], 0, osc1);
    tile_row(s_page[2], TILE_H + 8, osc2);
    s_page[7] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);             /* step 18 */
    build_mod_page(s_page[7]);
    s_page[8] = layer(scr, 0, 166, 1024, 2 * TILE_H + 8);             /* step 25 */
    build_pad_page(s_page[8]);
    show_page(0);

    /* bottom: the wheels and pedal, the keyboard, the speaker volume, and how the sound is doing */
    int yb = 484;
    text(scr, 14, yb, &lv_font_montserrat_12, C_DIM, "PITCH BEND");
    s_bend = bar(scr, 14, yb + 20, 130, 14, -8192, 8191, C_BLUE);   /* (narrower from step 20) */
    lv_bar_set_mode(s_bend, LV_BAR_MODE_SYMMETRICAL);
    s_bend_v = text(scr, 14, yb, &lv_font_montserrat_12, C_TEXT, "+0.00");
    lv_obj_set_width(s_bend_v, 130);
    lv_obj_set_style_text_align(s_bend_v, LV_TEXT_ALIGN_RIGHT, 0);
    text(scr, 158, yb, &lv_font_montserrat_12, C_DIM, "MOD WHEEL");
    s_mod = bar(scr, 158, yb + 20, 120, 14, 0, 127, C_BLUE);
    s_mod_v = text(scr, 158, yb, &lv_font_montserrat_12, C_TEXT, "0 %");
    lv_obj_set_width(s_mod_v, 120);
    lv_obj_set_style_text_align(s_mod_v, LV_TEXT_ALIGN_RIGHT, 0);
    text(scr, 292, yb, &lv_font_montserrat_12, C_DIM, "AFTERTOUCH");
    s_press = bar(scr, 292, yb + 20, 120, 14, 0, 127, C_BLUE);
    s_press_v = text(scr, 292, yb, &lv_font_montserrat_12, C_TEXT, "0 %");
    lv_obj_set_width(s_press_v, 120);
    lv_obj_set_style_text_align(s_press_v, LV_TEXT_ALIGN_RIGHT, 0);
    text(scr, 426, yb, &lv_font_montserrat_12, C_DIM, "SUSTAIN");
    s_pedal = box(scr, 426, yb + 20, 56, 14, C_LINE);
    lv_obj_set_style_radius(s_pedal, 7, 0);
    /* step 20: the keyboard's octave, and chord memory */
    text(scr, 500, yb - 6, &lv_font_montserrat_12, C_DIM, "OCTAVE");
    button(scr, 500, yb + 10, 36, 34, LV_SYMBOL_LEFT, octave_cb, (void *)(intptr_t)-1);
    s_oct_lbl = text(scr, 538, yb + 16, &lv_font_montserrat_22, C_TEXT, "0");
    lv_obj_set_width(s_oct_lbl, 36);
    lv_obj_set_style_text_align(s_oct_lbl, LV_TEXT_ALIGN_CENTER, 0);
    button(scr, 576, yb + 10, 36, 34, LV_SYMBOL_RIGHT, octave_cb, (void *)(intptr_t)1);
    text(scr, 626, yb - 6, &lv_font_montserrat_12, C_DIM, "CHORD");
    s_chord_btn = button(scr, 626, yb + 10, 128, 34, "", chord_cb, NULL);
    s_chord_lbl = lv_obj_get_child(s_chord_btn, 0);
    s_status = text(scr, 764, yb - 4, &lv_font_montserrat_22, C_ACCENT, "");
    lv_obj_set_width(s_status, 246);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
    s_status2 = text(scr, 764, yb + 22, &lv_font_montserrat_16, C_DIM, "");
    lv_obj_set_size(s_status2, 246, 22);
    lv_obj_set_style_text_align(s_status2, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_status2, LV_LABEL_LONG_DOT);

    text(scr, 14, 556, &lv_font_montserrat_16, C_DIM, "Speaker");
    lv_obj_t *vol = lv_slider_create(scr);
    lv_obj_set_pos(vol, 96, 560);
    lv_obj_set_size(vol, 156, 14);                  /* (step 31: shorter, for the play button) */
    lv_slider_set_range(vol, 0, 100);
    lv_slider_set_value(vol, 60, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(vol, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_bg_color(vol, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(vol, lv_color_hex(C_TEXT), LV_PART_KNOB);
    lv_obj_set_ext_click_area(vol, 16);
    lv_obj_add_event_cb(vol, volume_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_rec_btn = button(scr, 268, 548, 116, 36, "", rec_cb, NULL);       /* step 27: record to the card */
    s_play_btn = button(scr, 392, 548, 52, 36, LV_SYMBOL_PLAY, open_recordings, NULL);   /* step 31: and play back */
    s_rec_lbl = lv_obj_get_child(s_rec_btn, 0);
    s_rec_dot = box(s_rec_btn, 12, 11, 14, 14, 0xE5484D);
    lv_obj_set_style_radius(s_rec_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(s_rec_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_rec_dot, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_align(s_rec_lbl, LV_ALIGN_LEFT_MID, 32, 0);
    lv_label_set_text(s_rec_lbl, "Record");
    for (int i = 0; i < ST_N; i++) {                /* step 30c: each figure in its own place, a bar between */
        s_stat[i] = text(scr, s_stat_x[i], 556, &lv_font_montserrat_16, C_DIM, "");
        lv_obj_set_width(s_stat[i], s_stat_w[i]);
        lv_label_set_long_mode(s_stat[i], LV_LABEL_LONG_CLIP);
        if (i) text(scr, s_stat_x[i] - 13, 556, &lv_font_montserrat_16, 0x5A646E, "|");
    }

    lv_timer_create(refresh, 16, NULL);
#ifdef ESP_PLATFORM
    xTaskCreatePinnedToCore(ui_watch_task, "uiwatch", 4096, NULL, 2, NULL, 1);   /* the other core: it must run when the screen can't */
#endif
    lv_timer_create(refresh_slow, 200, NULL);
    refresh(NULL);
    refresh_slow(NULL);
    build_splash();                                 /* the name, for a moment (step 15) */
    ui_unlock();
}
