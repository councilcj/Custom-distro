/* emufront: minimal libretro frontend (SDL2, software-rendered cores). */
#include <SDL.h>
#include <SDL_ttf.h>
#include <dirent.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "libretro.h"
#include "systems.h"

#define NSYS ((int)(sizeof systems / sizeof *systems))
static const char *coredir = "/usr/lib/libretro", *romdir = "/roms";
static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex;
static SDL_AudioDeviceID audio; static SDL_GameController *pad; static TTF_Font *font;
static enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static unsigned fw, fh; static int running;

static void logcb(enum retro_log_level l, const char *f, ...) {
    va_list a; va_start(a, f); if (l >= RETRO_LOG_WARN) vfprintf(stderr, f, a); va_end(a);
}
static bool env(unsigned cmd, void *d) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)d = true; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: fmt = *(enum retro_pixel_format *)d; return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)d = "/roms/bios"; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)d = "/roms/saves"; return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)d)->log = logcb; return true;
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: return true;
    default: return false; /* includes SET_HW_RENDER: GL cores not supported yet */
    }
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data) return;
    Uint32 sf = fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? SDL_PIXELFORMAT_ARGB8888 :
                fmt == RETRO_PIXEL_FORMAT_RGB565 ? SDL_PIXELFORMAT_RGB565 : SDL_PIXELFORMAT_ARGB1555;
    if (!tex || w != fw || h != fh) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, sf, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE); fw = w; fh = h;
    }
    SDL_UpdateTexture(tex, NULL, data, (int)pitch);
}
static size_t abatch(const int16_t *d, size_t n) { if (audio) SDL_QueueAudio(audio, d, n * 4); return n; }
static void asample(int16_t l, int16_t r) { int16_t s[2] = {l, r}; abatch(s, 1); }
static void poll_cb(void) {}
static const struct { unsigned id; SDL_Scancode key; SDL_GameControllerButton btn; } binds[] = {
#define B(n, k, b) {RETRO_DEVICE_ID_JOYPAD_##n, SDL_SCANCODE_##k, SDL_CONTROLLER_BUTTON_##b}
    B(UP, UP, DPAD_UP), B(DOWN, DOWN, DPAD_DOWN), B(LEFT, LEFT, DPAD_LEFT), B(RIGHT, RIGHT, DPAD_RIGHT),
    B(B, Z, A), B(A, X, B), B(Y, A, X), B(X, S, Y), B(L, Q, LEFTSHOULDER), B(R, W, RIGHTSHOULDER),
    B(START, RETURN, START), B(SELECT, RSHIFT, BACK),
};
static int16_t input(unsigned port, unsigned dev, unsigned idx, unsigned id) {
    (void)idx; if (port || dev != RETRO_DEVICE_JOYPAD) return 0;
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    int ctrl = SDL_GetModState() & KMOD_CTRL;
    if ((id == RETRO_DEVICE_ID_JOYPAD_UP && (k[SDL_SCANCODE_I] || (ctrl && k[SDL_SCANCODE_P]))) ||
        (id == RETRO_DEVICE_ID_JOYPAD_DOWN && (k[SDL_SCANCODE_K] || (ctrl && k[SDL_SCANCODE_N]))) ||
        (id == RETRO_DEVICE_ID_JOYPAD_LEFT && (k[SDL_SCANCODE_J] || (ctrl && k[SDL_SCANCODE_B]))) ||
        (id == RETRO_DEVICE_ID_JOYPAD_RIGHT && (k[SDL_SCANCODE_L] || (ctrl && k[SDL_SCANCODE_F])))) return 1;
    for (size_t i = 0; i < sizeof binds / sizeof *binds; i++)
        if (binds[i].id == id) return k[binds[i].key] || (pad && SDL_GameControllerGetButton(pad, binds[i].btn));
    return 0;
}
static void text(const char *s, int x, int y, SDL_Color c) {
    SDL_Surface *sf = TTF_RenderUTF8_Blended(font, s, c); if (!sf) return;
    SDL_Texture *t = SDL_CreateTextureFromSurface(ren, sf); SDL_Rect r = {x, y, sf->w, sf->h};
    SDL_RenderCopy(ren, t, NULL, &r); SDL_DestroyTexture(t); SDL_FreeSurface(sf);
}
static const SDL_Color white = {230, 230, 230, 255}, green = {60, 220, 100, 255};

static void run_game(const char *core, const char *rom) {
    char path[1024]; snprintf(path, sizeof path, "%s/%s_libretro.so", coredir, core);
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "%s\n", dlerror()); return; }
#define SYM(n) __typeof__(n) *p_##n = (__typeof__(n) *)dlsym(h, #n)
    SYM(retro_set_environment); SYM(retro_set_video_refresh); SYM(retro_set_audio_sample);
    SYM(retro_set_audio_sample_batch); SYM(retro_set_input_poll); SYM(retro_set_input_state);
    SYM(retro_init); SYM(retro_deinit); SYM(retro_load_game); SYM(retro_unload_game);
    SYM(retro_run); SYM(retro_get_system_info); SYM(retro_get_system_av_info);
    fmt = RETRO_PIXEL_FORMAT_0RGB1555;
    p_retro_set_environment(env); p_retro_init();
    p_retro_set_video_refresh(video); p_retro_set_audio_sample(asample);
    p_retro_set_audio_sample_batch(abatch); p_retro_set_input_poll(poll_cb);
    p_retro_set_input_state(input);
    struct retro_system_info si = {0}; p_retro_get_system_info(&si);
    struct retro_game_info gi = {0}; void *buf = NULL;
    if (rom) {
        gi.path = rom;
        if (!si.need_fullpath) {
            FILE *f = fopen(rom, "rb"); if (!f) goto done;
            fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
            if (n <= 0 || !(buf = malloc(n)) || fread(buf, 1, n, f) != (size_t)n) { fclose(f); goto done; }
            fclose(f); gi.data = buf; gi.size = n;
        }
    }
    if (!p_retro_load_game(rom ? &gi : NULL)) { fprintf(stderr, "load failed: %s\n", core); goto done; }
    struct retro_system_av_info av = {0}; p_retro_get_system_av_info(&av);
    SDL_AudioSpec want = {0}; want.freq = (int)av.timing.sample_rate; want.format = AUDIO_S16SYS;
    want.channels = 2; want.samples = 1024;
    audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0); if (audio) SDL_PauseAudioDevice(audio, 0);
    double frame = 1000.0 / (av.timing.fps > 1 ? av.timing.fps : 60), next = SDL_GetTicks();
    for (int play = 1; play && running;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = 0;
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) play = 0;
            if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) play = 0;
        }
        p_retro_run();
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255); SDL_RenderClear(ren);
        if (tex) SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        next += frame; double wait = next - SDL_GetTicks();
        if (wait > 0) SDL_Delay((Uint32)wait); else if (wait < -200) next = SDL_GetTicks();
    }
    if (audio) SDL_CloseAudioDevice(audio);
    audio = 0; p_retro_unload_game();
done:
    free(buf); p_retro_deinit(); dlclose(h);
    if (tex) SDL_DestroyTexture(tex);
    tex = NULL;
}

static int menu_key(SDL_Keysym s) {
    int c = s.sym;
    if (s.mod & KMOD_CTRL)
        return c == SDLK_p ? SDLK_UP : c == SDLK_n ? SDLK_DOWN : c == SDLK_b ? SDLK_LEFT : c == SDLK_f ? SDLK_RIGHT : 0;
    switch (c) {
    case SDLK_k: case SDLK_w: return SDLK_UP;
    case SDLK_j: case SDLK_s: return SDLK_DOWN;
    case SDLK_h: case SDLK_a: return SDLK_LEFT;
    case SDLK_l: case SDLK_d: return SDLK_RIGHT;
    case SDLK_SPACE: case SDLK_KP_ENTER: return SDLK_RETURN;
    case SDLK_BACKSPACE: case SDLK_q: return SDLK_ESCAPE;
    }
    return c;
}
static char files[512][256];
static int cmp(const void *a, const void *b) { return strcasecmp(a, b); }
static int scan(const struct sys *s) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", romdir, s->dir);
    DIR *d = opendir(p); struct dirent *e; int n = 0; if (!d) return 0;
    while ((e = readdir(d)) && n < 512) {
        const char *x = strrchr(e->d_name, '.'); if (e->d_name[0] == '.' || !x) continue;
        char ext[16]; snprintf(ext, sizeof ext, "|%s|", x + 1);
        for (char *c = ext; *c; c++) *c = SDL_tolower(*c);
        char all[160]; snprintf(all, sizeof all, "|%s|", s->ext);
        if (strstr(all, ext)) snprintf(files[n++], 256, "%s", e->d_name);
    }
    closedir(d); qsort(files, n, 256, cmp); return n;
}

int main(void) {
    if (getenv("EMU_CORES")) coredir = getenv("EMU_CORES");
    if (getenv("EMU_ROMS")) romdir = getenv("EMU_ROMS");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) || TTF_Init()) {
        fprintf(stderr, "%s\n", SDL_GetError()); return 1;
    }
    win = SDL_CreateWindow("emufront", 0, 0, 1024, 768, SDL_WINDOW_FULLSCREEN_DESKTOP);
    ren = SDL_CreateRenderer(win, -1, 0); if (!ren) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(ren, 1024, 768); SDL_ShowCursor(1);
    font = TTF_OpenFont("/usr/share/fonts/dejavu/DejaVuSans.ttf", 20);
    if (!font) font = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 20);
    if (!font) return 1;
    int tab = 0, sel = 0, open = -1, nfiles = 0, fsel = 0; running = 1;
    static const char *tabs[] = {"EMUS", "APPS", "Settings"};
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            int k = 0;
            if (e.type == SDL_QUIT) running = 0;
            if (e.type == SDL_CONTROLLERDEVICEADDED && !pad) pad = SDL_GameControllerOpen(e.cdevice.which);
            if (e.type == SDL_KEYDOWN) k = menu_key(e.key.keysym);
            if (k >= SDLK_1 && k <= SDLK_3) { tab = k - SDLK_1; open = -1; continue; }
            if (e.type == SDL_MOUSEWHEEL && e.wheel.y) k = e.wheel.y > 0 ? SDLK_UP : SDLK_DOWN;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) k = SDLK_ESCAPE;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                int x = e.button.x, y = e.button.y; /* already in logical coordinates */
                if (y >= 710) { for (int i = 0; i < 3; i++) if (x >= 240 + i * 220 && x < 460 + i * 220) { tab = i; open = -1; } }
                else if (!tab && open < 0) {
                    int top = sel / 4 > 4 ? sel / 4 - 4 : 0, col = (x - 20) / 250, row = (y - 20) / 136, i = (top + row) * 4 + col;
                    if (x >= 20 && y >= 20 && col < 4 && row < 5 && i < NSYS) { sel = i; k = SDLK_RETURN; }
                } else if (!tab && y >= 70) {
                    int top = fsel > 20 ? fsel - 20 : 0, i = top + (y - 70) / 28;
                    if (i < nfiles) { fsel = i; k = SDLK_RETURN; }
                }
            }
            if (e.type == SDL_CONTROLLERBUTTONDOWN) switch (e.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_DPAD_UP: k = SDLK_UP; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: k = SDLK_DOWN; break;
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT: k = SDLK_LEFT; break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: k = SDLK_RIGHT; break;
                case SDL_CONTROLLER_BUTTON_A: k = SDLK_RETURN; break;
                case SDL_CONTROLLER_BUTTON_B: k = SDLK_ESCAPE; break;
                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: k = SDLK_TAB; break;
            }
            if (k == SDLK_TAB) { tab = (tab + 1) % 3; open = -1; }
            if (tab) continue;
            if (open < 0) {
                if (k == SDLK_LEFT && sel > 0) sel--;
                if (k == SDLK_RIGHT && sel < NSYS - 1) sel++;
                if (k == SDLK_UP && sel >= 4) sel -= 4;
                if (k == SDLK_DOWN && sel + 4 < NSYS) sel += 4;
                if (k == SDLK_RETURN) {
                    if (!systems[sel].ext[0]) run_game(systems[sel].core, NULL);
                    else { open = sel; fsel = 0; nfiles = scan(&systems[open]); }
                }
            } else {
                if (k == SDLK_ESCAPE) open = -1;
                if (k == SDLK_UP && fsel > 0) fsel--;
                if (k == SDLK_DOWN && fsel < nfiles - 1) fsel++;
                if (k == SDLK_RETURN && nfiles && open >= 0) {
                    char p[1024]; snprintf(p, sizeof p, "%s/%s/%s", romdir, systems[open].dir, files[fsel]);
                    run_game(systems[open].core, p);
                }
            }
        }
        SDL_SetRenderDrawColor(ren, 16, 18, 22, 255); SDL_RenderClear(ren);
        if (tab) text("Coming soon", 40, 40, white);
        else if (open < 0) {
            int top = sel / 4 > 4 ? sel / 4 - 4 : 0;
            for (int i = top * 4; i < NSYS && i < (top + 5) * 4; i++) {
                SDL_Rect r = {20 + (i % 4) * 250, 20 + (i / 4 - top) * 136, 235, 120};
                SDL_SetRenderDrawColor(ren, i == sel ? 30 : 34, i == sel ? 110 : 38, i == sel ? 60 : 46, 255);
                SDL_RenderFillRect(ren, &r); text(systems[i].name, r.x + 10, r.y + 48, white);
            }
        } else {
            text(systems[open].name, 40, 20, green);
            if (!nfiles) text("No games found. Add them to the roms folder.", 40, 70, white);
            int top = fsel > 20 ? fsel - 20 : 0;
            for (int i = top; i < nfiles && i < top + 21; i++) text(files[i], 40, 70 + (i - top) * 28, i == fsel ? green : white);
        }
        for (int i = 0; i < 3; i++) text(tabs[i], 260 + i * 220, 724, i == tab ? green : white);
        SDL_RenderPresent(ren); SDL_Delay(16);
    }
    SDL_Quit(); return 0;
}
