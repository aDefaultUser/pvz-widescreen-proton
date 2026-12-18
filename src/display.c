/*
 * Display stage of the PvZ GOTY 1.2.0.1096 widescreen loader.
 *
 * The game still renders into its 1066x600 back buffer; this stage only changes how that
 * buffer reaches the screen and how mouse input finds its way back:
 *
 *  - Window size: the windowed client area is one of six 16:9 presets, shrunk if needed
 *    to fit the desktop work area. The choice lives in pvz_widescreen.ini next to this DLL
 *    and is changed in the game's own Options dialog (the "Window Size" row).
 *  - Scaling: before every DDInterface::Redraw the presentation rectangle is recomputed so
 *    DirectDraw's Blt stretches the back buffer over the client area. WidgetManager maps
 *    mouse input from its source rectangle back to game coordinates, so that rectangle is
 *    set to the same value and input stays exact at every size.
 *  - Full Screen: a borderless window covering the primary monitor at its current mode,
 *    drawn through the same windowed DirectDraw path. There is no display mode change,
 *    the output is the monitor's native size (3840x2160 on a 4K screen), and the window is
 *    not topmost, so Alt+Tab works and losing focus does not minimise the game.
 *  - Menus: the 800x600 menu layout normally sits between 133 px black bars. By default
 *    the Blt source rectangle skips the bars, so the menu fills the 16:9 picture (stretched
 *    horizontally) and the mouse rectangle is widened to match. Menus=centered in the INI
 *    keeps the bars.
 *  - Other aspect ratios: menus and lawn share one 16:9 picture rectangle, centred in the
 *    window, and the bars around it are cleared to black whenever the layout changes.
 *
 * Every code site is compared with its expected bytes before anything is written, and the
 * whole stage is applied in one go or not at all.
 */
#include <windows.h>
#include <ddraw.h>
#include "display.h"

#define THISCALL __attribute__((thiscall))

/* LawnApp / SexyAppBase */
#define G_APP              0x731cdcu
#define APP_WIDGET_MANAGER 0x320
#define APP_IS_WINDOWED    0x367
#define APP_PHYS_WINDOWED  0x368
#define APP_DD_INTERFACE   0x3a0
/* DDInterface */
#define DD_CRIT_SECT       0x3c   /* CRITICAL_SECTION held by Redraw */
#define DD_PRIMARY         0x60   /* IDirectDrawSurface*: the screen; windowed Blts use screen coordinates */
#define DD_BUFFER_W        0x7c
#define DD_BUFFER_H        0x80
#define DD_DISPLAY_W       0xa0
#define DD_DISPLAY_H       0xa4
#define DD_SCALED          0x9c   /* bool: always present the whole frame through the rect */
#define DD_PRESENT_RECT    0xb0   /* x, y, w, h of the back buffer in window coordinates */
#define DD_HWND            0xce0
#define DD_WINDOWED        0xce4  /* bool: windowed DirectDraw, primary clipped to the window */
/* WidgetManager: game = (window - src.xy) * dest.wh / src.wh + dest.xy */
#define WM_MOUSE_DEST      0xe4   /* dest.x is the menu offset set by the layout patches */
#define WM_MOUSE_SRC       0xf4
/* Widget */
#define WIDGET_Y           0x44
#define WIDGET_H           0x4c
#define WIDGET_INSET_BOTTOM 0x90  /* mMouseInsets.mBottom: shrinks the hit area, not the drawing */
/* NewOptionsDialog */
#define OPTIONS_VTABLE     0x6f2388u
#define VT_DRAW            26
#define VT_RESIZE          40
#define VT_MOUSE_DOWN      56
#define DLG_3D_CHECKBOX    0x184
#define DLG_FULLSCREEN_BOX 0x180
#define DLG_ALMANAC_BUTTON 0x188
#define DLG_RESTART_BUTTON 0x190
#define DLG_MAINMENU_BUTTON 0x18c
#define FONT_OPTIONS_LABEL 0x72ed50u  /* Font* the dialog uses for its row labels */
#define FONT_VT_STRING_WIDTH 7
#define FONT_VT_DRAW_STRING  10
#define GRAPHICS_CLIP_RECT 0x20
/* Window Size row, relative to the Full Screen checkbox top; label ends at x 190, value starts at 204 */
#define ROW_OFFSET         31
#define ROW_HEIGHT         28
#define ROW_BASELINE       23
#define ROW_LABEL_RIGHT    190
#define ROW_VALUE_LEFT     204
#define ROW_LABEL          "Window Size"

#define BUFFER_W 1066
#define BUFFER_H 600
#define MENU_W   800
#define MENU_CROP ((BUFFER_W - MENU_W) / 2)
#define WINDOW_STYLE (WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX)

static const struct { int w, h; const char *name; } presets[] = {
    {1066, 600, "1066x600"}, {1280, 720, "1280x720"}, {1600, 900, "1600x900"},
    {1920, 1080, "1920x1080"}, {2560, 1440, "2560x1440"}, {3840, 2160, "3840x2160"},
};
#define PRESET_COUNT ((int)(sizeof presets / sizeof presets[0]))

/* Read by patched game code (absolute addresses), so they must stay plain globals. */
LONG g_window_w = BUFFER_W, g_window_h = BUFFER_H;   /* client size for MakeWindow */
LONG g_client_w = BUFFER_W, g_client_h = BUFFER_H;   /* current client size */
LONG g_source_x = 0, g_source_w = BUFFER_W;          /* columns of the back buffer shown */
LONG g_screen_w = BUFFER_W, g_screen_h = BUFFER_H;   /* full screen window size */

static int size_index;            /* into presets */
static int menus_full_width = 1;
static char ini_path[MAX_PATH + 32];
static int options_row_top = -1;  /* dialog coordinates of the Window Size row */

struct rect { int x, y, w, h; };
struct color { int r, g, b, a; };
/* std::string of the game's MSVC runtime; short strings live in buf. */
struct msvc_string { void *proxy; char buf[16]; unsigned size, capacity; };

typedef char (THISCALL *redraw_fn)(void *dd, void *clip);
typedef void (THISCALL *draw_fn)(void *self, void *g);
typedef void (THISCALL *resize_fn)(void *self, int x, int y, int w, int h);
typedef void (THISCALL *mouse_down_fn)(void *self, int x, int y, int clicks);
typedef int (THISCALL *string_width_fn)(void *font, const struct msvc_string *s);
typedef void (THISCALL *draw_string_fn)(void *font, void *g, int x, int y, const struct msvc_string *s,
                                        const struct color *c, const void *clip);

static const redraw_fn original_redraw = (redraw_fn)0x565400u;
static draw_fn original_options_draw;
static resize_fn original_options_resize;
static mouse_down_fn original_options_mouse_down;

/* The DLL is built without a C runtime; the compiler may still emit these. */
void *memset(void *dst, int c, size_t n)
{
    unsigned char *p = dst;
    while (n--) *p++ = (unsigned char)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

static int field(const unsigned char *base, unsigned offset) { return *(const int *)(base + offset); }

static void set_rect(unsigned char *base, unsigned offset, const struct rect *r)
{
    int *p = (int *)(base + offset);
    p[0] = r->x; p[1] = r->y; p[2] = r->w; p[3] = r->h;
}

static unsigned char *game_app(void) { return *(unsigned char **)G_APP; }

/* ------------------------------------------------------------------ settings */

/* 1 to 5 decimal digits; longer numbers are rejected instead of overflowing. */
static int parse_number(const char **s, int *out)
{
    int v = 0, digits = 0;
    for (; **s >= '0' && **s <= '9'; (*s)++) {
        if (++digits > 5) return 0;
        v = v * 10 + (**s - '0');
    }
    *out = v;
    return digits > 0;
}

static int parse_size(const char *s, int *w, int *h)
{
    while (*s == ' ') s++;
    if (!parse_number(&s, w)) return 0;
    if (*s != 'x' && *s != 'X') return 0;
    s++;
    return parse_number(&s, h);
}

static void save_settings(void)
{
    WritePrivateProfileStringA("Display", "WindowSize", presets[size_index].name, ini_path);
    WritePrivateProfileStringA("Display", "Menus", menus_full_width ? "full" : "centered", ini_path);
}

static void load_settings(HMODULE self)
{
    DWORD n = GetModuleFileNameA(self, ini_path, MAX_PATH);
    while (n && ini_path[n - 1] != '\\') n--;
    lstrcpyA(ini_path + n, "pvz_widescreen.ini");

    char value[32];
    int w, h, missing = 0;
    if (GetPrivateProfileStringA("Display", "WindowSize", "", value, sizeof value, ini_path) &&
        parse_size(value, &w, &h)) {
        for (int i = 0; i < PRESET_COUNT; i++)
            if (presets[i].w == w && presets[i].h == h) size_index = i;
    } else {
        missing = 1;
    }
    if (GetPrivateProfileStringA("Display", "Menus", "", value, sizeof value, ini_path))
        menus_full_width = lstrcmpiA(value, "centered") != 0 && lstrcmpiA(value, "center") != 0;
    else
        missing = 1;
    if (missing) save_settings();   /* write the defaults so the file is there to edit */
}

/* Largest client size of the preset's aspect that fits the work area with its frame. */
static void fit_client(int index, LONG *out_w, LONG *out_h)
{
    int w = presets[index].w, h = presets[index].h;
    RECT work, frame = {0, 0, 0, 0};
    if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0) && AdjustWindowRectEx(&frame, WINDOW_STYLE, FALSE, 0)) {
        /* MakeWindow keeps 4 px from each work-area edge. */
        int max_w = (work.right - work.left) - (frame.right - frame.left) - 8;
        int max_h = (work.bottom - work.top) - (frame.bottom - frame.top) - 8;
        if (max_w >= 320 && max_h >= 180 && (w > max_w || h > max_h)) {
            if ((long long)max_w * h < (long long)max_h * w) {
                h = MulDiv(max_w, h, w);
                w = max_w;
            } else {
                w = MulDiv(max_h, w, h);
                h = max_h;
            }
        }
    }
    *out_w = w;
    *out_h = h;
}

/* Called from the patched MakeWindow (through ws_window_size_thunk) right before it
 * sizes the window, so a size picked in Options applies to every later window. */
__attribute__((used)) void ws_compute_window_size(void)
{
    fit_client(size_index, &g_window_w, &g_window_h);
}

/* Returns ecx = client width; MakeWindow then loads the height from g_window_h. */
void ws_window_size_thunk(void);
__asm__(".text\n"
        ".globl _ws_window_size_thunk\n"
        "_ws_window_size_thunk:\n"
        "    pushal\n"
        "    pushfl\n"
        "    call _ws_compute_window_size\n"
        "    popfl\n"
        "    popal\n"
        "    movl _g_window_w, %ecx\n"
        "    ret\n");

__attribute__((used)) void ws_compute_screen_size(void)
{
    g_screen_w = GetSystemMetrics(SM_CXSCREEN);
    g_screen_h = GetSystemMetrics(SM_CYSCREEN);
}

/* Full screen branch of MakeWindow: returns ecx = screen height (read first), the width
 * is then loaded from g_screen_w. */
void ws_screen_size_thunk(void);
__asm__(".text\n"
        ".globl _ws_screen_size_thunk\n"
        "_ws_screen_size_thunk:\n"
        "    pushal\n"
        "    pushfl\n"
        "    call _ws_compute_screen_size\n"
        "    popfl\n"
        "    popal\n"
        "    movl _g_screen_h, %ecx\n"
        "    ret\n");

/* Apply a new preset to the running window (windowed mode only). */
static void resize_window_now(void)
{
    unsigned char *app = game_app();
    if (!app || !app[APP_IS_WINDOWED] || !app[APP_PHYS_WINDOWED]) return;
    unsigned char *dd = *(unsigned char **)(app + APP_DD_INTERFACE);
    if (!dd || !dd[DD_WINDOWED]) return;
    HWND hwnd = *(HWND *)(dd + DD_HWND);
    if (!hwnd) return;

    fit_client(size_index, &g_window_w, &g_window_h);
    RECT r = {0, 0, g_window_w, g_window_h}, work;
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongA(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(hwnd, GWL_EXSTYLE));
    int ww = r.right - r.left, wh = r.bottom - r.top, x = 0, y = 0;
    if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0)) {
        x = work.left + (work.right - work.left - ww) / 2;
        y = work.top + (work.bottom - work.top - wh) / 2;
    }
    SetWindowPos(hwnd, NULL, x, y, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(hwnd, NULL, FALSE);
}

/* -------------------------------------------------------- scaled presentation */

/*
 * Where the picture lands in a win_w x win_h window: the largest rectangle of the back
 * buffer's aspect, centred. Menus and lawn share it, so switching screens never changes
 * the bars. A window within 1% of that aspect is filled exactly instead of leaving a
 * one-pixel bar (1066x600 is not quite 16:9, the presets are).
 */
static struct rect presentation_rect(int win_w, int win_h)
{
    struct rect r = {0, 0, win_w, win_h};
    long long a = (long long)BUFFER_W * win_h, b = (long long)BUFFER_H * win_w;
    long long diff = a > b ? a - b : b - a;
    if (diff * 100 > b) {
        if (a > b) r.h = MulDiv(win_w, BUFFER_H, BUFFER_W); else r.w = MulDiv(win_h, BUFFER_W, BUFFER_H);
        r.x = (win_w - r.w) / 2;
        r.y = (win_h - r.h) / 2;
    }
    return r;
}

/* What the bars around the picture were last cleared for. */
static struct { HWND hwnd; POINT origin; int win_w, win_h, foreground; struct rect r; } shown;
static int clear_frames;   /* frames left in which the bars are cleared again */

/*
 * Returns 1 when the bars around the picture need clearing this frame. Redraw only ever
 * writes the picture rectangle, so after the layout, window or focus changes the bars would
 * keep stale pixels. They are cleared for a few frames after each change, which also covers
 * a window that is shown or uncovered a little after the change.
 */
static int bars_need_clearing(HWND hwnd, int win_w, int win_h, const struct rect *r)
{
    POINT origin = {0, 0};
    ClientToScreen(hwnd, &origin);
    int foreground = GetForegroundWindow() == hwnd;
    if (hwnd != shown.hwnd || origin.x != shown.origin.x || origin.y != shown.origin.y ||
        win_w != shown.win_w || win_h != shown.win_h || foreground != shown.foreground ||
        r->x != shown.r.x || r->y != shown.r.y || r->w != shown.r.w || r->h != shown.r.h) {
        shown.hwnd = hwnd; shown.origin = origin; shown.win_w = win_w; shown.win_h = win_h;
        shown.foreground = foreground; shown.r = *r;
        clear_frames = 30;
    }
    if (r->x == 0 && r->y == 0 && r->w == win_w && r->h == win_h) clear_frames = 0;
    return clear_frames > 0;
}

/* Fill the bars around the picture black on the primary surface (screen coordinates; the
 * window's clipper keeps the fill inside the window). */
static int clear_bars(unsigned char *dd)
{
    IDirectDrawSurface *primary = *(IDirectDrawSurface **)(dd + DD_PRIMARY);
    if (!primary) return 0;
    const struct rect *r = &shown.r;
    RECT bars[4] = {
        {0, 0, shown.win_w, r->y},                                /* top */
        {0, r->y + r->h, shown.win_w, shown.win_h},               /* bottom */
        {0, r->y, r->x, r->y + r->h},                             /* left */
        {r->x + r->w, r->y, shown.win_w, r->y + r->h},            /* right */
    };
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;   /* fill colour 0: black */
    int ok = 1;
    for (int i = 0; i < 4; i++) {
        if (bars[i].right <= bars[i].left || bars[i].bottom <= bars[i].top) continue;
        OffsetRect(&bars[i], shown.origin.x, shown.origin.y);
        if (FAILED(primary->lpVtbl->Blt(primary, &bars[i], NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx)))
            ok = 0;
    }
    return ok;
}

/* Returns 1 when the bars around the picture should be cleared after this Redraw. */
static int update_presentation(unsigned char *dd)
{
    unsigned char *app = game_app();
    if (!app || field(dd, DD_BUFFER_W) != BUFFER_W || field(dd, DD_BUFFER_H) != BUFFER_H) return 0;
    unsigned char *wm = *(unsigned char **)(app + APP_WIDGET_MANAGER);

    int win_w, win_h;
    HWND hwnd = NULL;
    if (dd[DD_WINDOWED]) {
        RECT rc;
        hwnd = *(HWND *)(dd + DD_HWND);
        if (!hwnd || !GetClientRect(hwnd, &rc)) return 0;
        win_w = rc.right;
        win_h = rc.bottom;
    } else {
        win_w = field(dd, DD_DISPLAY_W);
        win_h = field(dd, DD_DISPLAY_H);
    }
    if (win_w <= 0 || win_h <= 0) return 0;   /* minimised */

    int in_menu = wm && field(wm, WM_MOUSE_DEST) != 0;
    int crop = in_menu && menus_full_width ? MENU_CROP : 0;
    int src_w = BUFFER_W - 2 * crop;
    struct rect r = presentation_rect(win_w, win_h);

    /* DirectDraw gets the visible part only (a destination outside the surface fails);
     * the patched Redraw reads the matching source columns from g_source_x/w. */
    g_source_x = crop;
    g_source_w = src_w;
    set_rect(dd, DD_PRESENT_RECT, &r);
    dd[DD_SCALED] = crop || r.x || r.y || r.w != BUFFER_W || r.h != BUFFER_H;
    if (wm) {
        /* The mouse maps the whole buffer, including the cropped bars, onto the window. */
        struct rect m = {r.x - MulDiv(crop, r.w, src_w), r.y, MulDiv(BUFFER_W, r.w, src_w), r.h};
        set_rect(wm, WM_MOUSE_SRC, &m);
        int *dest = (int *)(wm + WM_MOUSE_DEST);
        dest[2] = BUFFER_W;
        dest[3] = BUFFER_H;
    }
    g_client_w = win_w;
    g_client_h = win_h;
    return hwnd && bars_need_clearing(hwnd, win_w, win_h, &r);
}

static char THISCALL redraw_hook(void *dd, void *clip)
{
    int clear = update_presentation(dd);
    char drawn = original_redraw(dd, clip);
    if (clear && drawn) {
        CRITICAL_SECTION *lock = (CRITICAL_SECTION *)((unsigned char *)dd + DD_CRIT_SECT);
        EnterCriticalSection(lock);
        if (clear_bars(dd)) clear_frames--;
        LeaveCriticalSection(lock);
    }
    return drawn;
}

/* ------------------------------------------------------------- Options row */

static void make_string(struct msvc_string *s, const char *text)
{
    unsigned n = 0;
    s->proxy = NULL;
    while (text[n] && n < sizeof s->buf - 1) { s->buf[n] = text[n]; n++; }
    s->buf[n] = 0;
    s->size = n;
    s->capacity = sizeof s->buf - 1;
}

static int text_width(void *font, const char *text)
{
    struct msvc_string s;
    make_string(&s, text);
    return ((string_width_fn)(*(void ***)font)[FONT_VT_STRING_WIDTH])(font, &s);
}

/* align: 1 = text ends at x, 0 = text starts at x */
static void draw_text(void *g, const char *text, int x, int y, int align, const struct color *c)
{
    void *font = *(void **)FONT_OPTIONS_LABEL;
    if (!font) return;
    struct msvc_string s;
    make_string(&s, text);
    if (align) x -= text_width(font, text);
    ((draw_string_fn)(*(void ***)font)[FONT_VT_DRAW_STRING])(font, g, x, y, &s, c,
                                                            (unsigned char *)g + GRAPHICS_CLIP_RECT);
}

static void THISCALL options_draw(void *self, void *g)
{
    original_options_draw(self, g);
    if (options_row_top < 0) return;
    /* Label in the dialog's label colour, value in the green of its buttons (it is one:
     * left click = next size, right click = previous). The value is about 146 px wide,
     * so it starts a little left of the slider column to stay inside the panel. */
    static const struct color label = {107, 109, 145, 255}, value = {32, 214, 32, 255};
    draw_text(g, ROW_LABEL, ROW_LABEL_RIGHT, options_row_top + ROW_BASELINE, 1, &label);
    draw_text(g, presets[size_index].name, ROW_VALUE_LEFT, options_row_top + ROW_BASELINE, 0, &value);
}

/* The row's hit area: from the start of the label to the end of the value, plus a margin. */
static int in_options_row(int x, int y)
{
    void *font = *(void **)FONT_OPTIONS_LABEL;
    if (options_row_top < 0 || !font || y < options_row_top || y >= options_row_top + ROW_HEIGHT)
        return 0;
    return x >= ROW_LABEL_RIGHT - text_width(font, ROW_LABEL) - 6 &&
           x < ROW_VALUE_LEFT + text_width(font, presets[size_index].name) + 6;
}

static void shift_widget(unsigned char *dialog, unsigned slot, int dy)
{
    unsigned char *widget = *(unsigned char **)(dialog + slot);
    if (widget) *(int *)(widget + WIDGET_Y) += dy;
}

/*
 * Make room for the Window Size row under Full Screen: the two checkboxes (and their
 * labels, see the Draw patches) move up a few pixels and the button stack moves down
 * with a slightly tighter pitch, so everything still clears the Back To Game button.
 */
static void THISCALL options_resize(void *self, int x, int y, int w, int h)
{
    unsigned char *dialog = self;
    original_options_resize(self, x, y, w, h);
    shift_widget(dialog, DLG_3D_CHECKBOX, -4);
    shift_widget(dialog, DLG_FULLSCREEN_BOX, -7);
    shift_widget(dialog, DLG_ALMANAC_BUTTON, 21);
    shift_widget(dialog, DLG_RESTART_BUTTON, 19);
    shift_widget(dialog, DLG_MAINMENU_BUTTON, 17);
    unsigned char *box = *(unsigned char **)(dialog + DLG_FULLSCREEN_BOX);
    options_row_top = -1;
    if (!box) return;
    options_row_top = *(int *)(box + WIDGET_Y) + ROW_OFFSET;
    /* The checkbox image (45 px) reaches into the row, and child widgets get the mouse
     * before the dialog. Trim the overlap from the checkbox's hit area only; it draws as before. */
    int overlap = *(int *)(box + WIDGET_H) - ROW_OFFSET;
    if (overlap > 0) *(int *)(box + WIDGET_INSET_BOTTOM) = overlap;
}

static void THISCALL options_mouse_down(void *self, int x, int y, int clicks)
{
    /* clicks: 1/2 left button (single/double), negative right button, 3 middle */
    if (clicks != 3 && in_options_row(x, y)) {
        size_index = (size_index + (clicks < 0 ? PRESET_COUNT - 1 : 1)) % PRESET_COUNT;
        save_settings();
        resize_window_now();
        return;
    }
    original_options_mouse_down(self, x, y, clicks);
}

/* ------------------------------------------------------------------ patching */

struct site { unsigned va, len; unsigned char old[16], new_[16]; };

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* opcode (+ modrm) followed by a 32-bit operand, padded with nops to the site length */
static void encode(struct site *s, unsigned char op, int modrm, unsigned operand)
{
    unsigned n = 0;
    s->new_[n++] = op;
    if (modrm >= 0) s->new_[n++] = (unsigned char)modrm;
    put32(s->new_ + n, operand);
    for (n += 4; n < s->len; n++) s->new_[n] = 0x90;
}

static unsigned rel32(unsigned site, unsigned len_to_next, const void *target)
{
    return (unsigned)(ULONG_PTR)target - (site + len_to_next);
}

static int same(const unsigned char *a, const unsigned char *b, unsigned n)
{
    while (n--) if (*a++ != *b++) return 0;
    return 1;
}

const char *display_init(HMODULE self)
{
    load_settings(self);

    /* Sites as they look after the widescreen layout patches. */
    struct site code[] = {
        /* MakeWindow, windowed: client width (layout patch: mov ecx,1066) and height */
        {0x5db3b5u, 6, {0xb9, 0x2a, 0x04, 0x00, 0x00, 0x90}, {0}},
        {0x5db3c4u, 6, {0x8b, 0x82, 0xc4, 0x00, 0x00, 0x00}, {0}},
        /* MakeWindow, full screen (two CreateWindowEx variants): popup height and width
         * become the monitor size, and DirectDraw stays windowed (mIsPhysWindowed = 1). */
        {0x5db5dbu, 6, {0x8b, 0x88, 0xc4, 0x00, 0x00, 0x00}, {0}},
        {0x5db5e8u, 6, {0xb8, 0x2a, 0x04, 0x00, 0x00, 0x90}, {0}},
        {0x5db635u, 6, {0x8b, 0x88, 0xc4, 0x00, 0x00, 0x00}, {0}},
        {0x5db642u, 6, {0xb8, 0x2a, 0x04, 0x00, 0x00, 0x90}, {0}},
        {0x5db680u, 7, {0xc6, 0x82, 0x68, 0x03, 0x00, 0x00, 0x00}, {0xc6, 0x82, 0x68, 0x03, 0x00, 0x00, 0x01}},
        /* cursor-inside-window test: client width and height */
        {0x5dc741u, 6, {0xb9, 0x2a, 0x04, 0x00, 0x00, 0x90}, {0}},
        {0x5dc74du, 6, {0x8b, 0x82, 0xc4, 0x00, 0x00, 0x00}, {0}},
        /* SexyAppBase::Redraw -> call DDInterface::Redraw */
        {0x5d4997u, 5, {0xe8, 0x64, 0x0a, 0xf9, 0xff}, {0}},
        /* DDInterface::Redraw, whole-frame path: source Rect(0, 0, mWidth, mHeight) becomes
         * Rect(g_source_x, 0, g_source_w, mHeight): push [w]; mov ecx,[x]; xor edx,edx */
        {0x5655fcu, 14, {0x8b, 0x8d, 0x40, 0xfd, 0xff, 0xff, 0x8b, 0x51, 0x7c, 0x52, 0x33, 0xd2, 0x33, 0xc9},
         {0xff, 0x35, 0, 0, 0, 0, 0x8b, 0x0d, 0, 0, 0, 0, 0x33, 0xd2}},
        /* NewOptionsDialog::Draw: 3D Acceleration and Full Screen label baselines */
        {0x4630c4u, 5, {0x05, 0xc5, 0x00, 0x00, 0x00}, {0x05, 0xc1, 0x00, 0x00, 0x00}},
        {0x4631b5u, 6, {0x81, 0xc6, 0xe5, 0x00, 0x00, 0x00}, {0x81, 0xc6, 0xde, 0x00, 0x00, 0x00}},
        /* MakeWindow, full screen: both popups drop WS_EX_TOPMOST (push 8 -> push 0), so
         * Alt+Tab can bring other windows in front */
        {0x5db60cu, 2, {0x6a, 0x08}, {0x6a, 0x00}},
        {0x5db666u, 2, {0x6a, 0x08}, {0x6a, 0x00}},
    };
    encode(&code[0], 0xe8, -1, rel32(code[0].va, 5, ws_window_size_thunk));   /* call thunk */
    encode(&code[1], 0xa1, -1, (unsigned)(ULONG_PTR)&g_window_h);             /* mov eax,[h] */
    for (int i = 2; i <= 4; i += 2) {
        encode(&code[i], 0xe8, -1, rel32(code[i].va, 5, ws_screen_size_thunk));  /* call thunk */
        encode(&code[i + 1], 0xa1, -1, (unsigned)(ULONG_PTR)&g_screen_w);         /* mov eax,[w] */
    }
    encode(&code[7], 0x8b, 0x0d, (unsigned)(ULONG_PTR)&g_client_w);           /* mov ecx,[w] */
    encode(&code[8], 0xa1, -1, (unsigned)(ULONG_PTR)&g_client_h);             /* mov eax,[h] */
    encode(&code[9], 0xe8, -1, rel32(code[9].va, 5, (const void *)redraw_hook));
    put32(code[10].new_ + 2, (unsigned)(ULONG_PTR)&g_source_w);
    put32(code[10].new_ + 8, (unsigned)(ULONG_PTR)&g_source_x);

    static const struct { unsigned slot, old; } vt_old[] = {
        {VT_DRAW, 0x462e30u}, {VT_RESIZE, 0x462cb0u}, {VT_MOUSE_DOWN, 0x44bf30u},
    };
    unsigned *vtable = (unsigned *)(ULONG_PTR)OPTIONS_VTABLE;

    const int code_count = sizeof code / sizeof code[0];
    for (int i = 0; i < code_count; i++)
        if (!same((const unsigned char *)(ULONG_PTR)code[i].va, code[i].old, code[i].len))
            return "display site mismatch";
    for (int i = 0; i < 3; i++)
        if (vtable[vt_old[i].slot] != vt_old[i].old) return "Options dialog vtable mismatch";

    /* Make the code span and the vtable entries writable before writing anything, so a
     * failed protection change leaves the game untouched rather than half patched. */
    unsigned lo = code[0].va, hi = lo;
    for (int i = 0; i < code_count; i++) {
        if (code[i].va < lo) lo = code[i].va;
        if (code[i].va + code[i].len > hi) hi = code[i].va + code[i].len;
    }
    void *code_span = (void *)(ULONG_PTR)lo, *vt_span = &vtable[VT_DRAW];
    SIZE_T code_len = hi - lo, vt_len = (VT_MOUSE_DOWN + 1 - VT_DRAW) * sizeof *vtable;
    DWORD code_protect, vt_protect, unused;
    if (!VirtualProtect(code_span, code_len, PAGE_EXECUTE_READWRITE, &code_protect))
        return "VirtualProtect failed on code";
    if (!VirtualProtect(vt_span, vt_len, PAGE_READWRITE, &vt_protect)) {
        VirtualProtect(code_span, code_len, code_protect, &unused);
        return "VirtualProtect failed on the Options dialog vtable";
    }

    original_options_draw = (draw_fn)(ULONG_PTR)vtable[VT_DRAW];
    original_options_resize = (resize_fn)(ULONG_PTR)vtable[VT_RESIZE];
    original_options_mouse_down = (mouse_down_fn)(ULONG_PTR)vtable[VT_MOUSE_DOWN];
    vtable[VT_DRAW] = (unsigned)(ULONG_PTR)options_draw;
    vtable[VT_RESIZE] = (unsigned)(ULONG_PTR)options_resize;
    vtable[VT_MOUSE_DOWN] = (unsigned)(ULONG_PTR)options_mouse_down;
    for (int i = 0; i < code_count; i++) memcpy((void *)(ULONG_PTR)code[i].va, code[i].new_, code[i].len);

    VirtualProtect(vt_span, vt_len, vt_protect, &unused);
    VirtualProtect(code_span, code_len, code_protect, &unused);
    FlushInstructionCache(GetCurrentProcess(), code_span, code_len);

    ws_compute_window_size();
    return NULL;
}

void display_log_settings(void)
{
    log_add("window ");
    log_add(presets[size_index].name);
    if (g_window_w != presets[size_index].w || g_window_h != presets[size_index].h) {
        log_add(" (fitted to work area: ");
        log_uint((unsigned)g_window_w);
        log_add("x");
        log_uint((unsigned)g_window_h);
        log_add(")");
    }
    log_add(menus_full_width ? ", menus full width" : ", menus centered");
}
