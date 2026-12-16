// The window, gamepads and touch on Linux, through SDL3, in the place of the Android launcher (android/app): a thread of its own makes the window and forwards SDL's events
// to the functions the launcher calls (dm/host/android/input_android.h). The Vulkan replay makes its surface from the window through nx_linux_vk_surface.
#define VK_USE_PLATFORM_XCB_KHR
#include <xcb/xcb.h>
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <android/native_window.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "android/input_android.h"

static ANativeWindow g_anw;
static SDL_Window *g_win;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static int g_ready;   // 1 window made, -1 none

#define PADS 8
static struct { SDL_JoystickID id; SDL_Gamepad *pad; int player, motion, has_acc; float acc[3]; } g_pad[PADS];
static int pad_slot(SDL_JoystickID id) { for (int i = 0; i < PADS; i++) if (g_pad[i].pad && g_pad[i].id == id) return i; return -1; }
// A pad's own motion sensors (SDL3: accelerometer m/s², gyroscope rad/s, as Android's InputDevice sensors) go to nxhost_input_motion, the path the Android
// launcher feeds from a DualSense (pad_motion.h: rest offset, DM_MOTION_AXES). Off when the host says controller motion is off (DM_MOTION=0, DM_PAD_MOTION=0)
static void pad_motion_on(int i) {
    SDL_Gamepad *p = g_pad[i].pad;
    if (!SDL_GamepadHasSensor(p, SDL_SENSOR_GYRO) || !SDL_GamepadHasSensor(p, SDL_SENSOR_ACCEL)) return;
    if (!SDL_SetGamepadSensorEnabled(p, SDL_SENSOR_GYRO, true) || !SDL_SetGamepadSensorEnabled(p, SDL_SENSOR_ACCEL, true)) return;
    g_pad[i].motion = 1; g_pad[i].has_acc = 0;
    fprintf(stderr, "[front] gamepad %d: motion sensors on (gyro %.0f Hz)\n", (int)g_pad[i].id, SDL_GetGamepadSensorDataRate(p, SDL_SENSOR_GYRO));
}
static void pad_sensor(SDL_JoystickID id, int sensor, const float d[3]) {
    int i = pad_slot(id); if (i < 0 || !g_pad[i].motion) return;
    if (sensor == SDL_SENSOR_ACCEL) { for (int k = 0; k < 3; k++) g_pad[i].acc[k] = d[k]; g_pad[i].has_acc = 1; return; }
    if (sensor != SDL_SENSOR_GYRO || !g_pad[i].has_acc) return;
    if (!nxhost_input_motion((int)id, g_pad[i].acc, d)) {   // controller motion off: stop reading the sensors
        SDL_SetGamepadSensorEnabled(g_pad[i].pad, SDL_SENSOR_GYRO, false); SDL_SetGamepadSensorEnabled(g_pad[i].pad, SDL_SENSOR_ACCEL, false); g_pad[i].motion = 0;
    }
}
static void pad_add(SDL_JoystickID id) {
    if (pad_slot(id) >= 0) return;
    for (int i = 0; i < PADS; i++) if (!g_pad[i].pad) {
        SDL_Gamepad *p = SDL_OpenGamepad(id); if (!p) return;
        const char *name = SDL_GetGamepadName(p);
        g_pad[i].id = id; g_pad[i].pad = p; g_pad[i].player = nxhost_input_device_added((int)id, name ? name : "gamepad", 0);
        if (g_pad[i].player >= 0) nxhost_rumble_route(g_pad[i].player, true);
        fprintf(stderr, "[front] gamepad %d '%s': player %d\n", (int)id, name ? name : "", g_pad[i].player + 1);
        g_pad[i].motion = 0; pad_motion_on(i);
        return;
    }
}
static void pad_remove(SDL_JoystickID id) {
    int i = pad_slot(id); if (i < 0) return;
    nxhost_input_device_removed((int)id); SDL_CloseGamepad(g_pad[i].pad); g_pad[i].pad = NULL;
    fprintf(stderr, "[front] gamepad %d removed\n", (int)id);
}
// SDL names the face buttons by position, as Android does (BUTTON_A bottom, B right, X left, Y top); the host maps positions to the Switch's labels (input_map.c)
static int pad_key(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return AK_BUTTON_A; case SDL_GAMEPAD_BUTTON_EAST: return AK_BUTTON_B; case SDL_GAMEPAD_BUTTON_WEST: return AK_BUTTON_X; case SDL_GAMEPAD_BUTTON_NORTH: return AK_BUTTON_Y;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return AK_BUTTON_L1; case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return AK_BUTTON_R1;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return AK_BUTTON_THUMBL; case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return AK_BUTTON_THUMBR;
    case SDL_GAMEPAD_BUTTON_START: return AK_BUTTON_START; case SDL_GAMEPAD_BUTTON_BACK: return AK_BUTTON_SELECT; case SDL_GAMEPAD_BUTTON_GUIDE: return AK_BUTTON_MODE;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return AK_DPAD_UP; case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return AK_DPAD_DOWN; case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return AK_DPAD_LEFT; case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return AK_DPAD_RIGHT;
    }
    return -1;
}
static void pad_axis(SDL_JoystickID id, int axis, int v) {
    float f = v < 0 ? v / 32768.0f : v / 32767.0f; int a;
    switch (axis) {
    case SDL_GAMEPAD_AXIS_LEFTX: a = AA_X; break; case SDL_GAMEPAD_AXIS_LEFTY: a = AA_Y; break;
    case SDL_GAMEPAD_AXIS_RIGHTX: a = AA_Z; break; case SDL_GAMEPAD_AXIS_RIGHTY: a = AA_RZ; break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: a = AA_LTRIGGER; break; case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: a = AA_RTRIGGER; break;
    default: return;
    }
    nxhost_input_axis((int)id, a, f);
}
// The host's rumble thread: intensity 0 stops it; sharpness picks the motor (low frequency: the large one)
static void rumble(void *ctx, int player, float intensity, float sharpness) {
    (void)ctx;
    for (int i = 0; i < PADS; i++) if (g_pad[i].pad && g_pad[i].player == player) {
        Uint16 lo = (Uint16)(65535 * intensity * (1 - 0.5f * sharpness)), hi = (Uint16)(65535 * intensity * (0.5f + 0.5f * sharpness));
        SDL_RumbleGamepad(g_pad[i].pad, lo, hi, intensity > 0 ? 1000 : 0);
    }
}
static void size_update(void) {
    int w = 0, h = 0; SDL_GetWindowSizeInPixels(g_win, &w, &h);
    if (w > 0 && h > 0) { g_anw.width = w; g_anw.height = h; nxhost_touch_layout((float)w, (float)h, 0, 0, 1, 1); }
}
static void quit(const char *why) { fprintf(stderr, "[front] %s: the host is asked to end (SIGTERM)\n", why); kill(getpid(), SIGTERM); }
// Select + Start held for 2 s on any pad quits: on a handheld's desktop there is no keyboard for Shift+Esc and a full-screen window has no close button
// (seen on the Odin 2 Pro, 2026-11-17: a game started from the desktop could only be ended by a reboot). The buttons still reach the game as well
#define QUIT_HOLD_MS 2000
static unsigned g_quit_bits;   // bit 0 Select (Back), bit 1 Start, of any pad
static Uint64 g_quit_since;
static void quit_combo(int button, bool down) {
    unsigned b = button == SDL_GAMEPAD_BUTTON_BACK ? 1u : button == SDL_GAMEPAD_BUTTON_START ? 2u : 0u;
    if (!b) return;
    g_quit_bits = down ? g_quit_bits | b : g_quit_bits & ~b;
    if (g_quit_bits == 3u) { if (!g_quit_since) g_quit_since = SDL_GetTicks(); } else g_quit_since = 0;
}

// ---- The software keyboard (nn::swkbd::ShowKeyboard → front_text_input → nxhost_text_input_callback): Android shows the launcher's input box; here an on-screen
// keyboard driven by the pad is drawn over the game, in the present's overlay (nxhost_overlay_set, vka_present.c), as one full-display block. The guest thread that
// asked waits (the game's other threads and its presents go on, hle_swkbd.c); this thread draws it (SDL's software renderer, SDL's built-in 8x8 font: ASCII only)
// and takes the pad while it is up. Elden Ring's character name was the first that needed it (2026-12-16: without a callback every request was a cancel, nothing shown).
// A pad: d-pad / left stick move, A types the key, B deletes (B on an empty text cancels), Y space, X shift, + OK. A physical keyboard (or Steam's) types too.
// Without the overlay (DM_VK_OVERLAY=0): zenity's entry box when there is one, else cancel
int nxhost_overlay_set(int slot, const void *px, int w, int h, int stride);
int nxhost_overlay_state(void);
enum { OSK_COLS = 11, OSK_ROWS = 5, OSK_SHIFT = -1, OSK_SPACE = -2, OSK_DEL = -3, OSK_CANCEL = -4, OSK_OK = -5 };
typedef struct { int row, col, span, ch; const char *label; } osk_key;
static const char *const osk_rows[2][4] = {{"1234567890-", "qwertyuiop_", "asdfghjkl'@", "zxcvbnm,.!?"}, {"1234567890-", "QWERTYUIOP_", "ASDFGHJKL'@", "ZXCVBNM,.!?"}};
static const osk_key osk_bottom[] = {{4, 0, 2, OSK_SHIFT, "Shift"}, {4, 2, 3, OSK_SPACE, "Space"}, {4, 5, 2, OSK_DEL, "Delete"}, {4, 7, 2, OSK_CANCEL, "Cancel"}, {4, 9, 2, OSK_OK, "OK"}};
static struct {
    pthread_mutex_t mu; pthread_cond_t cv;
    int want, up, done, result;                    // want: a request waits for this thread; up: shown; done: answered (result 1 OK, 0 cancel)
    char title[200], sub[400], text[1024]; int max, min;
    int row, col, shift, dir, dir_x, dir_y; Uint64 next_repeat;   // the cursor, shift, the held direction (pad) and its repeat time
    SDL_Surface *surf; SDL_Renderer *rnd;
} g_osk = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER};
static Uint32 g_osk_event;

static osk_key osk_at(int row, int col) {
    if (row == 4) { for (size_t i = 0; i < sizeof osk_bottom / sizeof *osk_bottom; i++) if (col >= osk_bottom[i].col && col < osk_bottom[i].col + osk_bottom[i].span) return osk_bottom[i]; }
    osk_key k = {row, col, 1, (unsigned char)osk_rows[g_osk.shift][row][col], NULL}; return k;
}
static int u8_count(const char *s) { int n = 0; for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80; return n; }
static void u8_pop(char *s) { size_t n = strlen(s); while (n && ((unsigned char)s[n - 1] & 0xC0) == 0x80) n--; if (n) n--; s[n] = 0; }
static void osk_add(const char *t) {   // typed text, kept to the maximum (characters; the host cuts to UTF-16 units again)
    for (const char *p = t; *p;) {
        int k = (unsigned char)*p < 0x80 ? 1 : (unsigned char)*p < 0xE0 ? 2 : (unsigned char)*p < 0xF0 ? 3 : 4;
        if ((g_osk.max > 0 && u8_count(g_osk.text) >= g_osk.max) || strlen(g_osk.text) + k >= sizeof g_osk.text) return;
        strncat(g_osk.text, p, (size_t)k); p += k;
    }
}
// Text for the 8x8 font: ASCII stays, accented Latin letters lose the accent, the rest is '?'
static void ascii_of(const char *s, char *o, size_t cap) {
    static const char *const from[] = {"á", "à", "â", "ä", "é", "è", "ê", "ë", "í", "ì", "î", "ï", "ó", "ò", "ô", "ö", "ú", "ù", "û", "ü", "ñ", "ç", "Á", "É", "Í", "Ó", "Ú", "Ñ", "¿", "¡", "’", "“", "”"};
    static const char to[] = "aaaaeeeeiiiioooouuuuncAEIOUN?!'\"\"";
    size_t n = 0;
    while (*s && n + 1 < cap) {
        if ((unsigned char)*s < 0x80) { o[n++] = *s >= 32 ? *s : ' '; s++; continue; }
        size_t i, m = sizeof from / sizeof *from;
        for (i = 0; i < m; i++) if (!strncmp(s, from[i], strlen(from[i]))) break;
        if (i < m) { o[n++] = to[i]; s += strlen(from[i]); continue; }
        o[n++] = '?'; s++; while (((unsigned char)*s & 0xC0) == 0x80) s++;
    }
    o[n] = 0;
}
static void osk_textline(float x, float y, float wmax, const char *s, int tail) {   // one line cut to wmax (logical units); tail: keep its end
    char a[512]; ascii_of(s, a, sizeof a);
    size_t fit = (size_t)(wmax / SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE), n = strlen(a);
    SDL_RenderDebugText(g_osk.rnd, x, y, n <= fit ? a : tail ? a + (n - fit) : (a[fit] = 0, a));
}
static void osk_fill(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    SDL_FRect f = {x, y, w, h}; SDL_SetRenderDrawColor(g_osk.rnd, r, g, b, a); SDL_RenderFillRect(g_osk.rnd, &f);
}
static void osk_draw(void) {
    if (!g_osk.rnd) return;
    SDL_Renderer *R = g_osk.rnd; int W = g_osk.surf->w, H = g_osk.surf->h;
    float s = H / 360.0f; if (s < 1) s = 1;
    float LW = W / s;   // logical width (360 logical rows)
    SDL_SetRenderScale(R, 1, 1); SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    osk_fill(0, 0, (float)W, (float)H, 0, 0, 0, 150);   // the game, dimmed
    SDL_SetRenderScale(R, s, s);
    float px = (LW - 560) / 2, py = 36;
    osk_fill(px, py, 560, 300, 28, 30, 38, 245);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(R, 240, 240, 240, 255); osk_textline(px + 10, py + 10, 540, g_osk.title[0] ? g_osk.title : "Enter text", 0);
    SDL_SetRenderDrawColor(R, 160, 165, 180, 255); osk_textline(px + 10, py + 24, 540, g_osk.sub, 0);
    osk_fill(px + 10, py + 40, 540, 22, 235, 235, 240, 255);
    { char t[1100]; snprintf(t, sizeof t, "%s_", g_osk.text); SDL_SetRenderDrawColor(R, 10, 10, 15, 255); osk_textline(px + 16, py + 47, 470, t, 1); }
    { char c[32]; int n = u8_count(g_osk.text); if (g_osk.max > 0) snprintf(c, sizeof c, "%d/%d", n, g_osk.max); else snprintf(c, sizeof c, "%d", n);
      SDL_SetRenderDrawColor(R, n < g_osk.min ? 200 : 90, 90, 100, 255); SDL_RenderDebugText(R, px + 550 - 8.0f * strlen(c) - 6, py + 47, c); }
    float kx = px + 5, ky = py + 74, cw = 50, rh = 40;
    for (int r = 0; r < OSK_ROWS; r++)
        for (int c = 0; c < OSK_COLS;) {
            osk_key k = osk_at(r, c);
            int sel = g_osk.row == r && g_osk.col >= k.col && g_osk.col < k.col + k.span;
            int off = k.ch == OSK_OK && u8_count(g_osk.text) < g_osk.min;
            SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
            if (sel) osk_fill(kx + k.col * cw, ky + r * rh, k.span * cw - 4, rh - 4, 255, 190, 40, 255);
            else if (k.ch == OSK_OK) osk_fill(kx + k.col * cw, ky + r * rh, k.span * cw - 4, rh - 4, off ? 60 : 40, off ? 62 : 120, off ? 70 : 220, 255);
            else if (k.ch == OSK_SHIFT && g_osk.shift) osk_fill(kx + k.col * cw, ky + r * rh, k.span * cw - 4, rh - 4, 90, 110, 160, 255);
            else osk_fill(kx + k.col * cw, ky + r * rh, k.span * cw - 4, rh - 4, 58, 62, 76, 255);
            SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
            char l[8]; const char *lab = k.label ? k.label : (l[0] = (char)k.ch, l[1] = 0, l);
            if (sel) SDL_SetRenderDrawColor(R, 0, 0, 0, 255); else if (off) SDL_SetRenderDrawColor(R, 120, 120, 130, 255); else SDL_SetRenderDrawColor(R, 245, 245, 250, 255);
            SDL_RenderDebugText(R, kx + k.col * cw + (k.span * cw - 4 - 8.0f * strlen(lab)) / 2, ky + r * rh + (rh - 4 - 8) / 2, lab);
            c = k.col + k.span;
        }
    SDL_SetRenderDrawColor(R, 160, 165, 180, 255);
    SDL_RenderDebugText(R, px + 10, py + 282, "A type  B delete  Y space  X shift  + OK");
    SDL_RenderPresent(R);
    // premultiplied, as the overlay blends it (ONE, ONE_MINUS_SRC_ALPHA)
    Uint8 *p = g_osk.surf->pixels;
    for (int y = 0; y < H; y++) for (Uint8 *q = p + (size_t)y * g_osk.surf->pitch, *e = q + (size_t)W * 4; q < e; q += 4)
        if (q[3] != 255) { q[0] = (Uint8)(q[0] * q[3] / 255); q[1] = (Uint8)(q[1] * q[3] / 255); q[2] = (Uint8)(q[2] * q[3] / 255); }
    nxhost_overlay_set(0, p, W, H, g_osk.surf->pitch);
}
static void osk_close(int result) {
    nxhost_overlay_set(0, NULL, 0, 0, 0);
    if (g_osk.rnd) SDL_DestroyRenderer(g_osk.rnd);
    if (g_osk.surf) SDL_DestroySurface(g_osk.surf);
    g_osk.rnd = NULL; g_osk.surf = NULL;
    if (g_win) SDL_StopTextInput(g_win);
    fprintf(stderr, "[front] keyboard: %s\n", result ? "OK" : "cancel");
    pthread_mutex_lock(&g_osk.mu); g_osk.up = 0; g_osk.result = result; g_osk.done = 1; pthread_cond_broadcast(&g_osk.cv); pthread_mutex_unlock(&g_osk.mu);
}
static void osk_open(void) {
    pthread_mutex_lock(&g_osk.mu); g_osk.want = 0; g_osk.up = 1; pthread_mutex_unlock(&g_osk.mu);
    int W = g_anw.width > 0 ? g_anw.width : 1280, H = g_anw.height > 0 ? g_anw.height : 720;
    g_osk.surf = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGBA32);
    g_osk.rnd = g_osk.surf ? SDL_CreateSoftwareRenderer(g_osk.surf) : NULL;
    if (!g_osk.rnd) { fprintf(stderr, "[RED] [front] keyboard: no software renderer (%s): cancel\n", SDL_GetError()); osk_close(0); return; }
    g_osk.row = 1; g_osk.col = 0; g_osk.shift = g_osk.text[0] == 0; g_osk.dir = 0;   // a name starts with a capital
    SDL_StartTextInput(g_win);
    fprintf(stderr, "[front] keyboard up: '%s' (max %d, min %d)\n", g_osk.title, g_osk.max, g_osk.min);
    osk_draw();
}
static void osk_move(int dx, int dy) {
    if (dy) { g_osk.row = (g_osk.row + dy + OSK_ROWS) % OSK_ROWS; }
    if (dx) { osk_key k = osk_at(g_osk.row, g_osk.col); g_osk.col = dx > 0 ? (k.col + k.span) % OSK_COLS : (k.col + OSK_COLS - 1) % OSK_COLS; g_osk.col = osk_at(g_osk.row, g_osk.col).col; }
}
static void osk_press(int ch) {
    switch (ch) {
    case OSK_SHIFT: g_osk.shift ^= 1; break;
    case OSK_SPACE: osk_add(" "); break;
    case OSK_DEL: u8_pop(g_osk.text); break;
    case OSK_CANCEL: osk_close(0); return;
    case OSK_OK: if (u8_count(g_osk.text) >= g_osk.min) { osk_close(1); return; } break;
    default: { char t[2] = {(char)ch, 0}; osk_add(t); if (g_osk.shift && u8_count(g_osk.text) == 1) g_osk.shift = 0; }   // the capital of a name: one letter
    }
    osk_draw();
}
static void osk_button(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: g_osk.dir = 1; g_osk.dir_x = 0; g_osk.dir_y = -1; break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: g_osk.dir = 1; g_osk.dir_x = 0; g_osk.dir_y = 1; break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: g_osk.dir = 1; g_osk.dir_x = -1; g_osk.dir_y = 0; break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: g_osk.dir = 1; g_osk.dir_x = 1; g_osk.dir_y = 0; break;
    case SDL_GAMEPAD_BUTTON_SOUTH: osk_press(osk_at(g_osk.row, g_osk.col).ch); return;
    case SDL_GAMEPAD_BUTTON_EAST: if (g_osk.text[0]) osk_press(OSK_DEL); else osk_close(0); return;
    case SDL_GAMEPAD_BUTTON_NORTH: osk_press(OSK_SPACE); return;
    case SDL_GAMEPAD_BUTTON_WEST: osk_press(OSK_SHIFT); return;
    case SDL_GAMEPAD_BUTTON_START: osk_press(OSK_OK); return;
    default: return;
    }
    osk_move(g_osk.dir_x, g_osk.dir_y); g_osk.next_repeat = SDL_GetTicks() + 380; osk_draw();
}
static void osk_stick(int axis, int v) {   // the left stick as a d-pad (the same repeat)
    static int sx, sy;
    if (axis == SDL_GAMEPAD_AXIS_LEFTX) sx = v > 20000 ? 1 : v < -20000 ? -1 : (v > 12000 || v < -12000) ? sx : 0;
    else if (axis == SDL_GAMEPAD_AXIS_LEFTY) sy = v > 20000 ? 1 : v < -20000 ? -1 : (v > 12000 || v < -12000) ? sy : 0;
    else return;
    int dx = sy ? 0 : sx, dy = sy;
    if (!dx && !dy) { if (g_osk.dir == 2) g_osk.dir = 0; return; }
    if (g_osk.dir == 2 && dx == g_osk.dir_x && dy == g_osk.dir_y) return;
    g_osk.dir = 2; g_osk.dir_x = dx; g_osk.dir_y = dy; osk_move(dx, dy); g_osk.next_repeat = SDL_GetTicks() + 380; osk_draw();
}
static void osk_repeat(void) {
    if (!g_osk.dir || SDL_GetTicks() < g_osk.next_repeat) return;
    osk_move(g_osk.dir_x, g_osk.dir_y); g_osk.next_repeat = SDL_GetTicks() + 110; osk_draw();
}
// The guest thread's request (front_text_input → android_text_input, which holds the game's input around it): 1 OK (out filled), 0 cancel
static int zenity_entry(const char *title, const char *initial, char *out, int out_cap) {
    if (system("command -v zenity >/dev/null 2>&1")) return 0;
    char cmd[1600], t[400], i[1100]; size_t n = 0;
    for (const char *s = title && *title ? title : "Enter text"; *s && n + 5 < sizeof t; s++) { if (*s == '\'') { memcpy(t + n, "'\\''", 4); n += 4; } else t[n++] = *s; } t[n] = 0; n = 0;
    for (const char *s = initial ? initial : ""; *s && n + 5 < sizeof i; s++) { if (*s == '\'') { memcpy(i + n, "'\\''", 4); n += 4; } else i[n++] = *s; } i[n] = 0;
    snprintf(cmd, sizeof cmd, "zenity --entry --title=Asterwake --text='%s' --entry-text='%s' 2>/dev/null", t, i);
    FILE *f = popen(cmd, "r"); if (!f) return 0;
    if (!fgets(out, out_cap, f)) out[0] = 0;
    int r = pclose(f); out[strcspn(out, "\n")] = 0;
    return r == 0;
}
static int text_input(void *ctx, const char *title, const char *sub, const char *guide, const char *initial, int max_chars, int min_chars, char *out, int out_cap) {
    (void)ctx;
    if (nxhost_overlay_state() < 0) { fprintf(stderr, "[RED] [front] keyboard: no overlay to draw it in (DM_VK_OVERLAY=0?): zenity's box\n"); return zenity_entry(title, initial, out, out_cap); }
    pthread_mutex_lock(&g_osk.mu);
    while (g_osk.want || g_osk.up) pthread_cond_wait(&g_osk.cv, &g_osk.mu);   // one at a time
    snprintf(g_osk.title, sizeof g_osk.title, "%s", title);
    snprintf(g_osk.sub, sizeof g_osk.sub, "%s", sub && *sub ? sub : guide ? guide : "");
    snprintf(g_osk.text, sizeof g_osk.text, "%s", initial ? initial : "");
    g_osk.max = max_chars; g_osk.min = min_chars; g_osk.want = 1; g_osk.done = 0;
    pthread_mutex_unlock(&g_osk.mu);
    SDL_Event e = {0}; e.type = g_osk_event; SDL_PushEvent(&e);
    pthread_mutex_lock(&g_osk.mu);
    while (!g_osk.done) pthread_cond_wait(&g_osk.cv, &g_osk.mu);
    int r = g_osk.result;
    if (r) snprintf(out, (size_t)out_cap, "%s", g_osk.text);
    g_osk.done = 0; pthread_cond_broadcast(&g_osk.cv);
    pthread_mutex_unlock(&g_osk.mu);
    return r;
}

// Test switch NX_TEST_OSK=<seconds>: that long after the window, the keyboard is asked for as the game would ("Name", max 16, min 1), and the answer is logged
static void *osk_test(void *arg) {
    (void)arg; sleep((unsigned)atoi(getenv("NX_TEST_OSK")));
    char out[256] = ""; int r = text_input(NULL, "Enter your character's name", "", "", "", 16, 1, out, sizeof out);
    fprintf(stderr, "[front] NX_TEST_OSK: %s '%s'\n", r ? "OK" : "cancel", out);
    return NULL;
}

static void *front_thread(void *arg) {
    (void)arg;
    SDL_SetAppMetadata("Asterwake", NULL, "dev.asterwake.linux");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    int ok = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
    if (ok) {
        const char *ws = getenv("NX_WINDOW");   // NX_WINDOW=1280x720: a window of that size instead of the whole screen
        int w = 1280, h = 720; SDL_WindowFlags fl = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (ws && sscanf(ws, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) fl |= SDL_WINDOW_RESIZABLE; else { w = 1280; h = 720; fl |= SDL_WINDOW_FULLSCREEN; }
        g_win = SDL_CreateWindow("Asterwake", w, h, fl);
    }
    pthread_mutex_lock(&g_mu);
    if (g_win) { size_update(); g_anw.surface = g_win; g_anw.kind = 1; g_ready = 1; fprintf(stderr, "[front] SDL %s window %dx%d\n", SDL_GetCurrentVideoDriver(), g_anw.width, g_anw.height); }
    else {   // a game nobody sees and nobody can close is worse than none: the reason is logged with the display environment and the host ends (NX_NO_WINDOW_OK=1 runs on)
        const char *e[] = {"DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "SDL_VIDEODRIVER", "XDG_RUNTIME_DIR", "XDG_SESSION_TYPE"};
        fprintf(stderr, "[RED] [front] no window (%s)\n", SDL_GetError());
        for (size_t i = 0; i < sizeof e / sizeof *e; i++) { const char *v = getenv(e[i]); fprintf(stderr, "[front]   %s=%s\n", e[i], v ? v : "(unset)"); }
        fprintf(stderr, "[front]   SDL video drivers built in:"); for (int i = 0; i < SDL_GetNumVideoDrivers(); i++) fprintf(stderr, " %s", SDL_GetVideoDriver(i)); fprintf(stderr, "\n");
        const char *k = getenv("NX_NO_WINDOW_OK");
        if (!(k && *k == '1')) { fprintf(stderr, "[RED] [front] the host ends: there is nothing to show the game in\n"); fflush(stderr); _exit(3); }
        g_ready = -1;
    }
    pthread_cond_broadcast(&g_cv); pthread_mutex_unlock(&g_mu);
    if (!ok) return NULL;
    SDL_HideCursor();
    { int n = 0; SDL_JoystickID *j = SDL_GetJoysticks(&n); fprintf(stderr, "[front] %d joysticks\n", n);
      for (int i = 0; j && i < n; i++) fprintf(stderr, "[front] joystick %d '%s' %04x:%04x: %s\n", (int)j[i], SDL_GetJoystickNameForID(j[i]), SDL_GetJoystickVendorForID(j[i]), SDL_GetJoystickProductForID(j[i]), SDL_IsGamepad(j[i]) ? "a gamepad" : "no gamepad mapping");
      SDL_free(j); }
    nxhost_touch_controls_enable(false);   // no on-screen controls are drawn here: every touch goes to the game
    nxhost_rumble_callback(rumble, NULL);
    g_osk_event = SDL_RegisterEvents(1);
    if (g_osk_event) nxhost_text_input_callback(text_input, NULL);
    if (g_osk_event && getenv("NX_TEST_OSK")) { pthread_t t; if (!pthread_create(&t, NULL, osk_test, NULL)) pthread_detach(t); }
    for (SDL_Event e;;) {
        int got = SDL_WaitEventTimeout(&e, g_osk.up ? 30 : 250);   // (a timeout so a held quit combo and the keyboard's held direction are seen without a new event)
        if (g_quit_since && SDL_GetTicks() - g_quit_since >= QUIT_HOLD_MS) { g_quit_since = 0; quit("Select+Start held 2 s"); }
        if (g_osk.up) osk_repeat();
        if (!got) continue;
        if (g_osk_event && e.type == g_osk_event) { if (g_osk.want) osk_open(); continue; }
        if (g_osk.up) switch (e.type) {   // the keyboard takes the pad and the keys while it is up (the game gets none of them: the host holds its input too)
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: osk_button(e.gbutton.button); quit_combo(e.gbutton.button, true); continue;
        case SDL_EVENT_GAMEPAD_BUTTON_UP: { int b = e.gbutton.button; if (b >= SDL_GAMEPAD_BUTTON_DPAD_UP && b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT && g_osk.dir == 1) g_osk.dir = 0;
                                            quit_combo(b, false); continue; }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: osk_stick(e.gaxis.axis, e.gaxis.value); continue;
        case SDL_EVENT_TEXT_INPUT: osk_add(e.text.text); osk_draw(); continue;
        case SDL_EVENT_KEY_DOWN:
            if (e.key.key == SDLK_BACKSPACE) osk_press(OSK_DEL);
            else if (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) osk_press(OSK_OK);
            else if (e.key.key == SDLK_ESCAPE && !(e.key.mod & SDL_KMOD_SHIFT)) osk_close(0);
            else if (e.key.key == SDLK_ESCAPE) quit("Shift+Esc");
            continue;
        case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED: continue;
        default: break;
        }
        switch (e.type) {
        case SDL_EVENT_QUIT: quit("window closed"); break;
        case SDL_EVENT_KEY_DOWN: if (e.key.key == SDLK_ESCAPE && (e.key.mod & SDL_KMOD_SHIFT)) quit("Shift+Esc"); break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: size_update(); break;
        case SDL_EVENT_GAMEPAD_ADDED: pad_add(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED: pad_remove(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: { int k = pad_key(e.gbutton.button); if (k >= 0) nxhost_input_key((int)e.gbutton.which, k, e.gbutton.down);
                                                                         quit_combo(e.gbutton.button, e.gbutton.down); break; }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: pad_axis(e.gaxis.which, e.gaxis.axis, e.gaxis.value); break;
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: pad_sensor(e.gsensor.which, e.gsensor.sensor, e.gsensor.data); break;
        case SDL_EVENT_FINGER_DOWN: nxhost_input_touch(AM_POINTER_DOWN, (int)(e.tfinger.fingerID & 0x7fff), e.tfinger.x, e.tfinger.y); break;
        case SDL_EVENT_FINGER_MOTION: nxhost_input_touch(AM_MOVE, (int)(e.tfinger.fingerID & 0x7fff), e.tfinger.x, e.tfinger.y); break;
        case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED: nxhost_input_touch(AM_POINTER_UP, (int)(e.tfinger.fingerID & 0x7fff), e.tfinger.x, e.tfinger.y); break;
        }
    }
    return NULL;
}

// The window for nxhost_set_window, or NULL when there is no display (NX_HEADLESS=1 asks for none)
ANativeWindow *nx_linux_window(void) {
    static int started;
    if (getenv("NX_HEADLESS")) return NULL;
    pthread_mutex_lock(&g_mu);
    if (!started) { started = 1; pthread_t t; if (pthread_create(&t, NULL, front_thread, NULL)) g_ready = -1; else pthread_detach(t); }
    while (!g_ready) pthread_cond_wait(&g_cv, &g_mu);
    pthread_mutex_unlock(&g_mu);
    return g_ready > 0 ? &g_anw : NULL;
}
// On X11 (gamescope's Xwayland in Game Mode) the surface is an xcb one on a connection of its own. SDL's window lives on SDL's Xlib connection, which its event thread
// uses; a surface on that same connection has the Vulkan driver's present thread talk on it too, and Xlib then aborts (_XEventsQueued, seen 2026-11-14) or presents time out.
static int on_x11(void) { const char *d = SDL_GetCurrentVideoDriver(); return d && !strcmp(d, "x11"); }
// The instance extensions the window's surface needs (dm/gfx/vk_android/vka_dev.c); 0 without a window
int nx_linux_vk_instance_exts(const char **out, int max) {
    if (g_ready <= 0) return 0;
    if (on_x11() && max >= 2) { out[0] = VK_KHR_SURFACE_EXTENSION_NAME; out[1] = VK_KHR_XCB_SURFACE_EXTENSION_NAME; return 2; }
    Uint32 n = 0; const char *const *e = SDL_Vulkan_GetInstanceExtensions(&n); if (!e || (int)n > max) return 0;
    for (Uint32 i = 0; i < n; i++) out[i] = e[i];
    return (int)n;
}
// The window's VkSurfaceKHR (vka_present.c window_take); 0 = made
int nx_linux_vk_surface(ANativeWindow *w, void *instance, void *surface_out) {
    if (!w || !w->surface) return -1;
    SDL_Window *win = w->surface;
    if (on_x11()) {
        static xcb_connection_t *c;
        if (!c) { c = xcb_connect(NULL, NULL); if (xcb_connection_has_error(c)) { fprintf(stderr, "[RED] [front] no X connection for the surface\n"); c = NULL; return -1; } }
        xcb_window_t xw = (xcb_window_t)SDL_GetNumberProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
        PFN_vkCreateXcbSurfaceKHR mk = gipa ? (PFN_vkCreateXcbSurfaceKHR)gipa((VkInstance)instance, "vkCreateXcbSurfaceKHR") : NULL;
        VkXcbSurfaceCreateInfoKHR si = {VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR, .connection = c, .window = xw};
        VkResult r = mk && xw ? mk((VkInstance)instance, &si, NULL, (VkSurfaceKHR *)surface_out) : VK_ERROR_INITIALIZATION_FAILED;
        if (r) { fprintf(stderr, "[RED] [front] vkCreateXcbSurfaceKHR on window %#x: %d\n", xw, r); return -1; }
        fprintf(stderr, "[front] xcb surface on window %#x, on a connection of its own\n", xw);
        return 0;
    }
    if (!SDL_Vulkan_CreateSurface(win, (VkInstance)instance, NULL, (VkSurfaceKHR *)surface_out)) { fprintf(stderr, "[RED] [front] SDL_Vulkan_CreateSurface: %s\n", SDL_GetError()); return -1; }
    return 0;
}
