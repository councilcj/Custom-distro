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
#include <fcntl.h>
#include <sys/wait.h>
#include <time.h>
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

#define NAME "YourDistro"
enum { ACC, THEME, LAYOUT, BG, RADIUS, SIZE, COMPACT, CLOCK, HINTS, REBOOT, OFF, NOPT };
static const char *label[] = {"Accent color","Theme","Layout","Background","Corner radius","Text size","Compact rows","Clock","Key hints","Restart","Power off"};
static const char *vals[][9] = {
    {"Green","Blue","Red","Purple","Orange","Pink","Cyan","Yellow"}, {"Dark","AMOLED","Light"}, {"List","Flipped","Grid"},
    {"Solid","Stripes","Dots","Scanlines"}, {"0","8","16","24"}, {"Small","Medium","Large"}, {"Off","On"}, {"On","Off"}, {"On","Off"},
    {"Press Enter"}, {"Press Enter"}};
static const Uint32 accents[] = {0x3cdc64,0x4c9aff,0xff5d5d,0xa97bff,0xff9f43,0xff6fb5,0x2ed3e6,0xf5d547};
static int cfg[NOPT];
static int nvals(int i) { int n = 0; while (n < 9 && vals[i][n]) n++; return n; }
static void config(int save) {
    char p[512]; snprintf(p, sizeof p, "%s/../emufront.cfg", romdir);
    FILE *f = fopen(p, save ? "w" : "r"); if (!f) return;
    for (int i = 0; i < REBOOT; i++) {
        if (save) fprintf(f, "%d\n", cfg[i]);
        else if (fscanf(f, "%d", &cfg[i]) != 1 || cfg[i] < 0 || cfg[i] >= nvals(i)) cfg[i] = 0;
    }
    fclose(f); if (save) sync();
}
static SDL_Color col(Uint32 v) { SDL_Color c = {v >> 16, v >> 8, v, 255}; return c; }
static void box(int x, int y, int w, int h, int r, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    if (r > h / 2) r = h / 2;
    for (int i = 0; i < r; i++) {
        int d = r - i, in = 0; while ((r - in) * (r - in) + d * d > r * r && in < r) in++;
        SDL_RenderDrawLine(ren, x + in, y + i, x + w - in - 1, y + i);
        SDL_RenderDrawLine(ren, x + in, y + h - 1 - i, x + w - in - 1, y + h - 1 - i);
    }
    SDL_Rect m = {x, y + r, w, h - 2 * r}; SDL_RenderFillRect(ren, &m);
}
static void backdrop(Uint32 bg) {
    SDL_Color c = col(bg); SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255); SDL_RenderClear(ren);
    SDL_SetRenderDrawColor(ren, 128, 128, 128, 30);
    if (cfg[BG] == 1) for (int x = -768; x < 1024; x += 32) for (int k = 0; k < 12; k++) SDL_RenderDrawLine(ren, x + k, 768, x + k + 768, 0);
    if (cfg[BG] == 2) for (int x = 8; x < 1024; x += 24) for (int y = 8; y < 768; y += 24) box(x, y, 3, 3, 0, (SDL_Color){128,128,128,60});
    if (cfg[BG] == 3) for (int y = 0; y < 768; y += 5) box(0, y, 1024, 2, 0, (SDL_Color){128,128,128,28});
}
/* geometry of item i in the current view, for drawing and mouse hits */
static SDL_Rect slot(int tab, int i, int sel) {
    if (!tab && cfg[LAYOUT] == 2) { int top = sel / 4 > 4 ? sel / 4 - 4 : 0;
        return (SDL_Rect){32 + (i % 4) * 243, 96 + (i / 4 - top) * 116, 231, 104}; }
    int h = cfg[COMPACT] ? 40 : 52, rows = 572 / h, top = sel >= rows ? sel - rows + 1 : 0;
    int x = !tab && cfg[LAYOUT] == 1 ? 592 : 32;
    return (SDL_Rect){x, 96 + (i - top) * h, tab == 2 ? 960 : 400, h};
}
static int visible(SDL_Rect r) { return r.y >= 96 && r.y + r.h <= 690; }


/* ---- setup, file browser, media ---- */
static struct sys shown[NSYS]; static int nshown;
static const char *hosts[] = {"retrobox", "arcade", "living-room"};
static const char *feats[] = {"Files", "Videos", "Music", "Photos"};
static const char *exts[] = {"", "|mp4|mkv|avi|webm|mov|mpg|m4v|", "|mp3|flac|ogg|opus|wav|m4a|aac|", "|jpg|jpeg|png|bmp|gif|webp|"};
static char host[32] = "retrobox"; static unsigned long long coremask = ~0ULL; static int featmask = 15;
static void apply_setup(void) {
    nshown = 0;
    for (int i = 0; i < NSYS; i++) if (coremask >> i & 1) shown[nshown++] = systems[i];
    if (!nshown) shown[nshown++] = systems[0];
    if (sethostname(host, strlen(host))) {}
}
static int setup_io(int save) {
    char p[512]; snprintf(p, sizeof p, "%s/../emusetup.cfg", romdir);
    FILE *f = fopen(p, save ? "w" : "r"); if (!f) return 0;
    if (save) fprintf(f, "%s\n%llu\n%d\n", host, coremask, featmask);
    else if (fscanf(f, "%31s %llu %d", host, &coremask, &featmask) != 3) { fclose(f); return 0; }
    fclose(f); if (save) sync(); return 1;
}
static void frame_list(const char *title, const char *hint, int n, int cur, const char *(*item)(int)) {
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255); SDL_RenderClear(ren);
    SDL_Color g = col(accents[cfg[ACC]]), w = col(0xe8ecf1);
    SDL_Rect b = {162, 60, 700, 650}; SDL_SetRenderDrawColor(ren, g.r, g.g, g.b, 255); SDL_RenderDrawRect(ren, &b);
    text(title, 190, 80, g);
    int top = cur > 16 ? cur - 16 : 0;
    for (int i = top; i < n && i < top + 17; i++) {
        int y = 130 + (i - top) * 31;
        if (i == cur) box(180, y, 664, 30, 0, g);
        text(item(i), 190, y + 2, i == cur ? col(0) : w);
    }
    text(hint, 190, 672, col(0x808896)); SDL_RenderPresent(ren);
}
static int wait_key(void) {
    SDL_Event e;
    while (SDL_WaitEvent(&e)) {
        if (e.type == SDL_QUIT) { running = 0; return SDLK_ESCAPE; }
        if (e.type == SDL_KEYDOWN) return e.key.keysym.sym;
        if (e.type == SDL_WINDOWEVENT) return 0;
    }
    return SDLK_ESCAPE;
}
static int step_no;
static char line[320];
static const char *setup_item(int i) {
    static const char *th[] = {"Dark", "AMOLED", "Light"}, *ly[] = {"List with panel", "Flipped", "Grid"};
    static const char *ac[] = {"Green","Blue","Red","Purple","Orange","Pink","Cyan","Yellow"};
    static const char *inst[] = {"Stay on this drive"};
    switch (step_no) {
    case 0: return hosts[i];
    case 1: snprintf(line, sizeof line, "[%c] %s  (%s)", coremask >> i & 1 ? 'x' : ' ', systems[i].name, systems[i].core); return line;
    case 2: snprintf(line, sizeof line, "[%c] %s", featmask >> i & 1 ? 'x' : ' ', feats[i]); return line;
    case 3: return ac[i];
    case 4: return th[i];
    case 5: return ly[i];
    }
    return inst[i];
}
static void wizard(void) {
    static const char *title[] = {"1/7 Hostname", "2/7 Systems to show", "3/7 Features", "4/7 UI accent color", "5/7 Theme", "6/7 Layout", "7/7 Install location"};
    const int count[] = {3, NSYS, 4, 8, 3, 3, 1};
    for (step_no = 0; step_no < 7 && running;) {
        int multi = step_no == 1 || step_no == 2;
        int *val = step_no == 3 ? &cfg[ACC] : step_no == 4 ? &cfg[THEME] : step_no == 5 ? &cfg[LAYOUT] : NULL;
        int cur = val ? *val : 0, k = 0;
        while (running) {
            char t[96]; snprintf(t, sizeof t, "%s%s%s", title[step_no], step_no ? "" : ": ", step_no ? "" : host);
            frame_list(t, step_no == 0 ? "Type a name, or pick with arrows. Enter next, Esc back" : multi ? "Space toggle, Enter next, Esc back" : "Arrows pick, Enter next, Esc back", count[step_no], cur, setup_item);
            k = wait_key();
            if (k == SDLK_RETURN || k == SDLK_ESCAPE) break;
            if ((k == SDLK_UP && cur > 0) || (k == SDLK_DOWN && cur < count[step_no] - 1)) {
                cur += k == SDLK_UP ? -1 : 1;
                if (step_no == 0) strcpy(host, hosts[cur]);
                if (val) *val = cur;
            }
            if (k == SDLK_SPACE && step_no == 1) coremask ^= 1ULL << cur;
            if (k == SDLK_SPACE && step_no == 2) featmask ^= 1 << cur;
            if (step_no == 0) {
                size_t n = strlen(host);
                if (k == SDLK_BACKSPACE && n) host[n - 1] = 0;
                if (((k >= 'a' && k <= 'z') || (k >= '0' && k <= '9') || k == '-') && n < 30) { host[n] = k; host[n + 1] = 0; }
            }
        }
        if (k == SDLK_ESCAPE) { if (step_no) step_no--; } else step_no++;
    }
    if (!host[0]) strcpy(host, "retrobox");
    setup_io(1); config(1); apply_setup();
}
static int open_window(void) {
    win = SDL_CreateWindow("frontend", 0, 0, 1024, 768, SDL_WINDOW_FULLSCREEN_DESKTOP);
    ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL; if (!ren) return 0;
    SDL_RenderSetLogicalSize(ren, 1024, 768); SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND); return 1;
}
/* mpv needs the display, so give it up while it runs */
static void play(const char *path) {
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_QuitSubSystem(SDL_INIT_VIDEO);
    pid_t pid = fork();
    if (!pid) {
        int t = open("/dev/tty1", O_RDWR); if (t >= 0) { dup2(t, 0); dup2(t, 1); }
        execlp("mpv", "mpv", "--vo=drm", "--hwdec=no", "--profile=sw-fast", "--image-display-duration=inf", "--force-window=yes", "--osd-level=1", "--input-terminal=yes", "--", path, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) waitpid(pid, NULL, 0);
    SDL_InitSubSystem(SDL_INIT_VIDEO); if (!open_window()) running = 0;
}
static char ents[512][256]; static int nents;
static const char *ent_item(int i) { return ents[i]; }
static void browse(int kind) {
    char dir[1024]; const char *start = getenv("EMU_FILES"); struct stat st;
    snprintf(dir, sizeof dir, "%s", start ? start : stat("/data", &st) ? "/" : "/data");
    int cur = 0, reload = 1;
    while (running) {
        if (reload) {
            DIR *d = opendir(dir); struct dirent *e; nents = 0; strcpy(ents[nents++], "../");
            while (d && (e = readdir(d)) && nents < 512) {
                if (e->d_name[0] == '.') continue;
                char p[1300]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
                if (stat(p, &st)) continue;
                if (S_ISDIR(st.st_mode)) { snprintf(ents[nents++], 256, "%.254s/", e->d_name); continue; }
                if (kind) { const char *x = strrchr(e->d_name, '.'); char m[16] = "";
                    if (x) snprintf(m, sizeof m, "|%s|", x + 1);
                    for (char *c = m; *c; c++) *c = SDL_tolower(*c);
                    if (!x || !strstr(exts[kind], m)) continue; }
                snprintf(ents[nents++], 256, "%s", e->d_name);
            }
            if (d) closedir(d);
            qsort(ents + 1, nents - 1, 256, cmp); reload = 0; cur = 0;
        }
        frame_list(dir, "Enter open, Backspace up, Esc close", nents, cur, ent_item);
        int k = wait_key();
        if (k == SDLK_ESCAPE) return;
        if (k == SDLK_UP && cur > 0) cur--;
        if (k == SDLK_DOWN && cur < nents - 1) cur++;
        if (k == SDLK_BACKSPACE || (k == SDLK_RETURN && cur == 0)) {
            char *x = strrchr(dir, '/'); if (x) *(x == dir ? x + 1 : x) = 0; reload = 1;
        } else if (k == SDLK_RETURN) {
            char p[1300]; snprintf(p, sizeof p, "%s/%s", strcmp(dir, "/") ? dir : "", ents[cur]);
            size_t n = strlen(p);
            if (p[n - 1] == '/') { p[n - 1] = 0; snprintf(dir, sizeof dir, "%.1023s", p); reload = 1; }
            else play(p);
        }
    }
}
int main(void) {
    if (getenv("EMU_CORES")) coredir = getenv("EMU_CORES");
    if (getenv("EMU_ROMS")) romdir = getenv("EMU_ROMS");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) || TTF_Init()) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    win = SDL_CreateWindow(NAME, 0, 0, 1024, 768, SDL_WINDOW_FULLSCREEN_DESKTOP);
    ren = SDL_CreateRenderer(win, -1, 0); if (!ren) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(ren, 1024, 768); SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    config(0);
    int first = !setup_io(0); apply_setup();
    TTF_Font *fonts[3]; static const int sizes[] = {17, 20, 24};
    for (int i = 0; i < 3; i++) {
        fonts[i] = TTF_OpenFont("/usr/share/fonts/dejavu/DejaVuSans.ttf", sizes[i]);
        if (!fonts[i]) fonts[i] = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", sizes[i]);
        if (!fonts[i]) return 1;
    }
    static const char *tabs[] = {"EMUS", "APPS", "Settings"};
    int app = 0, tab = 0, sel = 0, opt = 0, open = -1, nfiles = 0, fsel = 0; running = 1;
    if (first && !getenv("EMU_SHOT")) wizard();
    while (running) {
        SDL_Event e; font = fonts[cfg[SIZE]];
        while (SDL_PollEvent(&e)) {
            int k = 0;
            if (e.type == SDL_QUIT) running = 0;
            if (e.type == SDL_CONTROLLERDEVICEADDED && !pad) pad = SDL_GameControllerOpen(e.cdevice.which);
            if (e.type == SDL_KEYDOWN) k = menu_key(e.key.keysym);
            if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                static const int map[][2] = {{SDL_CONTROLLER_BUTTON_DPAD_UP,SDLK_UP},{SDL_CONTROLLER_BUTTON_DPAD_DOWN,SDLK_DOWN},{SDL_CONTROLLER_BUTTON_DPAD_LEFT,SDLK_LEFT},{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,SDLK_RIGHT},{SDL_CONTROLLER_BUTTON_A,SDLK_RETURN},{SDL_CONTROLLER_BUTTON_B,SDLK_ESCAPE},{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,SDLK_TAB}};
                for (int i = 0; i < 7; i++) if (map[i][0] == e.cbutton.button) k = map[i][1];
            }
            if (e.type == SDL_MOUSEWHEEL && e.wheel.y) k = e.wheel.y > 0 ? SDLK_UP : SDLK_DOWN;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) k = SDLK_ESCAPE;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                SDL_Point m = {e.button.x, e.button.y};
                if (m.y < 70) { for (int i = 0; i < 3; i++) if (m.x >= 590 + i * 130 && m.x < 720 + i * 130) { tab = i; open = -1; } }
                else if (open >= 0) { int i = (fsel > 20 ? fsel - 20 : 0) + (m.y - 130) / 27; if (m.y >= 130 && i < nfiles) { fsel = i; k = SDLK_RETURN; } }
                else if (tab == 1) { int i = (m.y - 96) / 52; if (m.x < 432 && m.y >= 96 && i < 5) { app = i; k = SDLK_RETURN; } }
                else { int n = tab == 0 ? nshown : tab == 2 ? NOPT : 0, cur = tab ? opt : sel;
                    for (int i = 0; i < n; i++) { SDL_Rect r = slot(tab, i, cur);
                        if (visible(r) && SDL_PointInRect(&m, &r)) { if (tab) opt = i; else sel = i; k = SDLK_RETURN; break; } } }
            }
            if (k >= SDLK_1 && k <= SDLK_3) { tab = k - SDLK_1; open = -1; continue; }
            if (k == SDLK_TAB) { tab = (tab + 1) % 3; open = -1; }
            else if (tab == 2) {
                if (k == SDLK_UP) opt = (opt + NOPT - 1) % NOPT;
                if (k == SDLK_DOWN) opt = (opt + 1) % NOPT;
                if (opt < REBOOT && (k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_RETURN)) {
                    cfg[opt] = (cfg[opt] + (k == SDLK_LEFT ? nvals(opt) - 1 : 1)) % nvals(opt); config(1);
                } else if (k == SDLK_RETURN) { sync(); if (system(opt == REBOOT ? "reboot" : "poweroff")) fputs("power failed\n", stderr); }
            } else if (tab == 1) {
                if (k == SDLK_UP && app > 0) app--;
                if (k == SDLK_DOWN && app < 4) app++;
                if (k == SDLK_RETURN) {
                    if (app == 4) { wizard(); sel = 0; open = -1; }
                    else if (featmask >> app & 1) browse(app);
                }
            }
            else if (open < 0) {
                int step = cfg[LAYOUT] == 2 ? 4 : 1;
                if (k == SDLK_UP && sel >= step) sel -= step;
                if (k == SDLK_DOWN && sel + step < nshown) sel += step;
                if (k == SDLK_LEFT && step == 4 && sel > 0) sel--;
                if (k == SDLK_RIGHT && step == 4 && sel < nshown - 1) sel++;
                if (k == SDLK_RETURN) {
                    if (!shown[sel].ext[0]) run_game(shown[sel].core, NULL);
                    else { open = sel; fsel = 0; nfiles = scan(&shown[open]); }
                }
            } else {
                if (k == SDLK_ESCAPE) open = -1;
                if (k == SDLK_UP && fsel > 0) fsel--;
                if (k == SDLK_DOWN && fsel < nfiles - 1) fsel++;
                if (k == SDLK_RETURN && nfiles && open >= 0) {
                    char p[1024]; snprintf(p, sizeof p, "%s/%s/%s", romdir, shown[open].dir, files[fsel]);
                    run_game(shown[open].core, p);
                }
            }
        }
        int light = cfg[THEME] == 2; Uint32 bg = light ? 0xeef1f4 : cfg[THEME] == 1 ? 0 : 0x0b0d10;
        SDL_Color fg = col(light ? 0x111111 : 0xe8ecf1), dim = col(0x808896), ac = col(accents[cfg[ACC]]), ink = col(0x06100a);
        int r = cfg[RADIUS] * 8;
        font = fonts[cfg[SIZE]]; backdrop(bg);
        text(NAME, 32, 28, fg);
        for (int i = 0; i < 3; i++) { text(tabs[i], 600 + i * 130, 28, i == tab ? ac : dim); if (i == tab) box(600 + i * 130, 62, 90, 4, 0, ac); }
        if (cfg[CLOCK] == 0) { char t[8]; time_t now = time(NULL); strftime(t, sizeof t, "%H:%M", localtime(&now)); text(t, 480, 28, dim); }
        if (tab == 1) for (int i = 0; i < 5; i++) {
            if (i == app) box(32, 96 + i * 52, 400, 48, r, ac);
            text(i == 4 ? "Run setup again" : feats[i], 46, 104 + i * 52, i == app ? ink : i < 4 && !(featmask >> i & 1) ? dim : fg);
        }
        else if (open >= 0 && !tab) {
            text(shown[open].name, 32, 86, ac);
            if (!nfiles) text("No games found. Add them on your EMUDATA drive.", 32, 130, fg);
            int top = fsel > 20 ? fsel - 20 : 0;
            for (int i = top; i < nfiles && i < top + 21; i++) text(files[i], 32, 130 + (i - top) * 27, i == fsel ? ac : fg);
        } else {
            int n = tab ? NOPT : nshown, cur = tab ? opt : sel;
            for (int i = 0; i < n; i++) {
                SDL_Rect q = slot(tab, i, cur); if (!visible(q)) continue;
                if (i == cur) box(q.x, q.y, q.w, q.h - 4, r, ac);
                else if (!tab && cfg[LAYOUT] == 2) box(q.x, q.y, q.w, q.h - 4, r, col(light ? 0xd5dbe2 : 0x1d222a));
                SDL_Color c = i == cur ? ink : fg; int ty = q.y + q.h / 2 - 16;
                text(tab ? label[i] : shown[i].name, q.x + 14, ty, c);
                if (tab) text(vals[i][cfg[i]], q.x + 640, ty, c);
            }
            if (!tab && cfg[LAYOUT] != 2) {
                static const Uint32 hue[] = {0x8a6d1d,0x8f2430,0x4b3f8f,0x1f4f8a,0x1f6b45,0x7a2a6b,0x2b5d73,0x8a4b1d};
                int x = cfg[LAYOUT] == 1 ? 32 : 456; SDL_Color w = col(0xffffff);
                box(x, 96, 536, 572, r * 2, col(hue[sel % 8]));
                text(shown[sel].name, x + 32, 590, w); text(shown[sel].core, x + 32, 624, w);
            }
        }
        if (cfg[HINTS] == 0) text("Arrows/JK move   Enter select   Esc back   Tab switch", 32, 724, dim);
        SDL_RenderPresent(ren);
        if (getenv("EMU_SHOT")) {
            SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, 1024, 768, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch); SDL_SaveBMP(s, getenv("EMU_SHOT")); break;
        }
        SDL_Delay(16);
    }
    SDL_Quit(); return 0;
}
