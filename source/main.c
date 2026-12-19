/*
 * 高精度時計 (Multi-Color Mode) -- Nintendo 3DS port
 * 元ネタ: 時計-52.html
 *
 *   上画面 : 日付 / デジタル or アナログ時計 / タイマー表示 / ステータス
 *   下画面 : タイマー操作(テンキー付き) / カラーピッカー
 *
 * 物理ボタン
 *   A      START / STOP (Enter)        B      RESET (Esc)
 *   十字   上 +10SEC 下 -10SEC 右 +1MIN 左 -1MIN
 *   X      ANALOG / DIGITAL            Y      FONT
 *   L      COLOR                       R      TIMER パネル開閉
 *   START  終了
 *   (COLOR画面: A=APPLY B=CANCEL L/R=CLOCK/TIMER切替)
 *
 * 必要: libctru, citro2d / citro3d
 * 音: sdmc:/3ds/dspfirm.cdc があれば鳴る (無くても動作)
 */

#include <3ds.h>
#include <citro2d.h>

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define PI_F 3.14159265358979f

#define SAVE_DIR  "sdmc:/3ds/clock3ds"
#define SAVE_PATH "sdmc:/3ds/clock3ds/timer.dat"
#define UNIX_EPOCH_OFFSET_MS 2208988800000LL

/* ------------------------------------------------------------------ */
/*  色                                                                  */
/* ------------------------------------------------------------------ */
enum {
    COL_BG        = 0x0d1117,
    COL_CARD      = 0x161b22,
    COL_BORDER    = 0x30363d,
    COL_MUTED     = 0x8b949e,
    COL_DIM       = 0x6e7681,
    COL_BTN       = 0x21262d,
    COL_BTNTXT    = 0xc9d1d9,
    COL_RED       = 0xa31d1d,
    COL_ALARMBG   = 0x3e1f1f,
    COL_FOCUSBG   = 0x1f242c,
    COL_DEF_CLOCK = 0x58a6ff,
    COL_DEF_TIMER = 0xff7b72
};

static const u32 PRESETS[12] = {
    0x58a6ff, 0xff7b72, 0x56d364, 0xe3b341,
    0xbc8cff, 0x39c5bb, 0xffffff, 0xff79c6,
    0xffb86c, 0x50fa7b, 0xf1fa8c, 0x8be9fd
};
static const u32 RAINBOW_STOPS[7] = {
    0xff5858, 0xffbd4a, 0x56d364, 0x39c5bb, 0x58a6ff, 0xbc8cff, 0xff79c6
};

static u32 rgbc(u32 rgb, float a)
{
    int ai = (int)(a * 255.0f + 0.5f);
    if (ai < 0) ai = 0;
    if (ai > 255) ai = 255;
    return C2D_Color32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, ai);
}
#define C(rgb) rgbc((rgb), 1.0f)

static u32 mixRGB(u32 a, u32 b, float t)
{
    float ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    float br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    u32 r = (u32)(ar + (br - ar) * t + 0.5f);
    u32 g = (u32)(ag + (bg - ag) * t + 0.5f);
    u32 bl = (u32)(ab + (bb - ab) * t + 0.5f);
    return (r << 16) | (g << 8) | bl;
}

static bool isLightColor(u32 rgb)
{
    u32 r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    return (r * 299 + g * 587 + b * 114) / 1000 > 128;
}

static void rgb2hsv(u32 rgb, float *H, float *S, float *V)
{
    float r = ((rgb >> 16) & 255) / 255.0f;
    float g = ((rgb >> 8) & 255) / 255.0f;
    float b = (rgb & 255) / 255.0f;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b));
    float d = mx - mn, h = 0.0f;
    if (d > 0.0f) {
        if (mx == r)      h = fmodf((g - b) / d, 6.0f);
        else if (mx == g) h = (b - r) / d + 2.0f;
        else              h = (r - g) / d + 4.0f;
        h *= 60.0f;
        if (h < 0.0f) h += 360.0f;
    }
    *H = h;
    *S = mx > 0.0f ? d / mx : 0.0f;
    *V = mx;
}

static u32 hsv2rgb(float h, float s, float v)
{
    static const float n[3] = { 5.0f, 3.0f, 1.0f };
    float f[3];
    h = fmodf(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    for (int i = 0; i < 3; i++) {
        float k = fmodf(n[i] + h / 60.0f, 6.0f);
        float m = fminf(fminf(k, 4.0f - k), 1.0f);
        if (m < 0.0f) m = 0.0f;
        f[i] = v - v * s * m;
    }
    return ((u32)(f[0] * 255.0f + 0.5f) << 16) |
           ((u32)(f[1] * 255.0f + 0.5f) << 8) |
            (u32)(f[2] * 255.0f + 0.5f);
}

/* ------------------------------------------------------------------ */
/*  グローバル状態                                                      */
/* ------------------------------------------------------------------ */
typedef struct { float x, y, w, h; } Rect;
static inline bool inRect(Rect r, float px, float py)
{
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

static C3D_RenderTarget *gTop, *gBot;
static C2D_TextBuf gTextBuf;     /* 毎フレーム clear */
static C2D_TextBuf gGlyphBuf;    /* 数字グリフ固定キャッシュ */
static C2D_Text gGlyphT[12];     /* 0-9 : . */
static float gGlyphW[12];
static float gBaseLH = 30.0f;

static bool gTouching = false;
static int gTx = 0, gTy = 0;

/* 時刻 */
static s64 gTimeOffsetMs = 0;
static char gSyncText[16] = "SYNC: ...";

/* テーマ */
static u32 gClockRGB = COL_DEF_CLOCK;
static u32 gTimerRGB = COL_DEF_TIMER;
static bool gRainbow = false;
static char gThemeName[16] = "BLUE";

static const char *FONT_NAMES[5] = { "MONO", "ORBIT", "VT323", "MAJOR", "COURIER" };
static int gFontIdx = 0;
static bool gAnalog = false;
static bool gPanelOpen = true;

/* タイマー */
static bool gTimerRunning = false;
static bool gAlarmActive = false;
static s64 gTimerDuration = 0, gTimerRemaining = 0, gTimerTarget = 0;
static char gInput[8] = "";
static int gInputLen = 0;
static bool gTimerFocused = false;
static u64 gNextBeepMs = 0;

/* ローディング */
static bool gLoadActive = true;
static double gLoadDismissTs = 0.0;

/* カラーモーダル */
static bool gModalOpen = false;
static int gModalTarget = 0;            /* 0 clock / 1 timer */
static u32 gPending[2];
static bool gEdited[2];
static float gPickH[2], gPickS[2], gPickV[2];
static bool gDragWheel = false, gDragSlider = false;

/* レイアウト(下画面) */
static Rect rToggle[4], rTimerBox, rKey[12];
static Rect rPlus1m, rPlus10s, rMinus1m, rMinus10s, rReset, rStart;
static Rect rTabClock, rTabTimer, rSlider, rSliderHit, rSwatch, rHex;
static Rect rRainbow, rMReset, rMResetWide, rCancel, rApply;
static float gPresetX[12], gPresetY[12];
#define WHEEL_CX 78.0f
#define WHEEL_CY 92.0f
#define WHEEL_R  56.0f

static void initLayout(void)
{
    for (int i = 0; i < 4; i++) rToggle[i] = (Rect){ 8.0f + 76.0f * i, 10.0f, 76.0f, 22.0f };
    rTimerBox = (Rect){ 10.0f, 44.0f, 300.0f, 36.0f };
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            rKey[r * 3 + c] = (Rect){ 10.0f + 52.0f * c, 102.0f + 32.0f * r, 48.0f, 28.0f };
    rPlus1m   = (Rect){ 172.0f, 102.0f, 67.0f, 28.0f };
    rPlus10s  = (Rect){ 243.0f, 102.0f, 67.0f, 28.0f };
    rMinus1m  = (Rect){ 172.0f, 134.0f, 67.0f, 28.0f };
    rMinus10s = (Rect){ 243.0f, 134.0f, 67.0f, 28.0f };
    rReset    = (Rect){ 172.0f, 166.0f, 138.0f, 28.0f };
    rStart    = (Rect){ 172.0f, 198.0f, 138.0f, 28.0f };

    rTabClock = (Rect){ 6.0f, 6.0f, 152.0f, 22.0f };
    rTabTimer = (Rect){ 162.0f, 6.0f, 152.0f, 22.0f };
    rSlider   = (Rect){ 16.0f, 156.0f, 124.0f, 12.0f };
    rSliderHit= (Rect){ 8.0f, 146.0f, 140.0f, 32.0f };
    rSwatch   = (Rect){ 160.0f, 148.0f, 26.0f, 26.0f };
    rHex      = (Rect){ 192.0f, 148.0f, 122.0f, 26.0f };
    rRainbow  = (Rect){ 6.0f, 182.0f, 152.0f, 24.0f };
    rMReset   = (Rect){ 162.0f, 182.0f, 152.0f, 24.0f };
    rMResetWide = (Rect){ 6.0f, 182.0f, 308.0f, 24.0f };
    rCancel   = (Rect){ 6.0f, 210.0f, 152.0f, 24.0f };
    rApply    = (Rect){ 162.0f, 210.0f, 152.0f, 24.0f };
    for (int i = 0; i < 12; i++) {
        gPresetX[i] = 182.0f + 34.0f * (i % 4);
        gPresetY[i] = 46.0f + 30.0f * (i / 4);
    }
}

/* ------------------------------------------------------------------ */
/*  時刻                                                                */
/* ------------------------------------------------------------------ */
static s64 rawNowMs(void)   { return (s64)osGetTime() - UNIX_EPOCH_OFFSET_MS; }
static s64 clockNowMs(void) { return rawNowMs() + gTimeOffsetMs; }

static s64 daysFromCivil(int y, int m, int d)
{
    y -= (m <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int mp = (m > 2) ? (m - 3) : (m + 9);
    int doy = (153 * mp + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (s64)era * 146097 + doe - 719468;
}

/* ------------------------------------------------------------------ */
/*  サーバー時刻同期 (別スレッド / worldtimeapi.org)                    */
/* ------------------------------------------------------------------ */
static volatile int gSyncState = 0;      /* 0 実行中 1 成功 2 失敗 */
static volatile s64 gSyncOffset = 0;
static Thread gSyncThread = NULL;

static bool parseDatetime(const char *body, s64 *wallMs)
{
    const char *p = strstr(body, "\"datetime\"");
    if (!p) return false;
    p = strchr(p + 10, ':');
    if (!p) return false;
    p = strchr(p, '"');
    if (!p) return false;
    p++;
    int Y, M, D, h, m, s;
    if (sscanf(p, "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &m, &s) != 6) return false;
    int ms = 0;
    if (strlen(p) > 19 && p[19] == '.') {
        const char *q = p + 20;
        int mul = 100;
        while (*q >= '0' && *q <= '9') {
            if (mul > 0) { ms += (*q - '0') * mul; mul /= 10; }
            q++;
        }
    }
    *wallMs = (daysFromCivil(Y, M, D) * 86400LL + h * 3600 + m * 60 + s) * 1000LL + ms;
    return true;
}

static bool fetchTime(char *body, u32 cap, u64 *tSend, u64 *tRecv)
{
    char url[512];
    strncpy(url, "http://worldtimeapi.org/api/ip", sizeof(url) - 1);
    url[sizeof(url) - 1] = 0;

    for (int redirects = 0; redirects < 4; redirects++) {
        httpcContext ctx;
        Result rc = httpcOpenContext(&ctx, HTTPC_METHOD_GET, url, 1);
        if (R_FAILED(rc)) return false;
        httpcSetSSLOpt(&ctx, SSLCOPT_DisableVerify);
        httpcAddRequestHeaderField(&ctx, "User-Agent", "3ds-clock/1.0");

        *tSend = osGetTime();
        rc = httpcBeginRequest(&ctx);
        if (R_FAILED(rc)) { httpcCloseContext(&ctx); return false; }

        u32 status = 0;
        rc = httpcGetResponseStatusCode(&ctx, &status);
        if (R_FAILED(rc)) { httpcCloseContext(&ctx); return false; }

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            char loc[512];
            memset(loc, 0, sizeof(loc));
            rc = httpcGetResponseHeader(&ctx, "Location", loc, sizeof(loc));
            httpcCloseContext(&ctx);
            if (R_FAILED(rc) || !loc[0]) return false;
            strncpy(url, loc, sizeof(url) - 1);
            url[sizeof(url) - 1] = 0;
            continue;
        }
        if (status != 200) { httpcCloseContext(&ctx); return false; }

        u32 got = 0;
        rc = httpcDownloadData(&ctx, (u8 *)body, cap - 1, &got);
        *tRecv = osGetTime();
        httpcCloseContext(&ctx);
        if (R_FAILED(rc) && rc != (Result)HTTPC_RESULTCODE_DOWNLOADPENDING) return false;
        body[got] = 0;
        return true;
    }
    return false;
}

static void syncThreadFunc(void *arg)
{
    (void)arg;
    bool ok = false;
    if (R_SUCCEEDED(httpcInit(0))) {
        char body[2048];
        u64 t0 = 0, t1 = 0;
        s64 serverWall = 0;
        if (fetchTime(body, sizeof(body), &t0, &t1) && parseDatetime(body, &serverWall)) {
            /* 往復の中間点を「サーバーが時刻を返した瞬間」とみなす */
            s64 localMid = (s64)((t0 + t1) / 2) - UNIX_EPOCH_OFFSET_MS;
            gSyncOffset = serverWall - localMid;
            ok = true;
        }
        httpcExit();
    }
    __sync_synchronize();
    gSyncState = ok ? 1 : 2;
}

static void startSync(void)
{
    s32 prio = 0;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    gSyncThread = threadCreate(syncThreadFunc, NULL, 32 * 1024, prio - 1, -2, false);
    if (!gSyncThread) gSyncState = 2;
}

/* ------------------------------------------------------------------ */
/*  サウンド (1500Hz サイン, 0.3秒で減衰 / 0.5秒ごと)                   */
/* ------------------------------------------------------------------ */
#define BEEP_RATE    32000
#define BEEP_SAMPLES (BEEP_RATE * 3 / 10)
static bool gAudioOK = false;
static s16 *gBeepData = NULL;
static ndspWaveBuf gBeepWave;

static void audioInit(void)
{
    if (R_FAILED(ndspInit())) return;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, (float)BEEP_RATE);
    ndspChnSetFormat(0, NDSP_FORMAT_MONO_PCM16);
    float mix[12];
    memset(mix, 0, sizeof(mix));
    mix[0] = 1.0f;
    mix[1] = 1.0f;
    ndspChnSetMix(0, mix);

    gBeepData = (s16 *)linearAlloc(BEEP_SAMPLES * sizeof(s16));
    if (!gBeepData) { ndspExit(); return; }
    for (int i = 0; i < BEEP_SAMPLES; i++) {
        float t = (float)i / (float)BEEP_RATE;
        float gain = 0.5f * powf(0.01f, t / 0.3f);
        gBeepData[i] = (s16)(sinf(2.0f * PI_F * 1500.0f * t) * gain * 32767.0f);
    }
    DSP_FlushDataCache(gBeepData, BEEP_SAMPLES * sizeof(s16));
    memset(&gBeepWave, 0, sizeof(gBeepWave));
    gBeepWave.data_vaddr = gBeepData;
    gBeepWave.nsamples = BEEP_SAMPLES;
    gBeepWave.looping = false;
    gBeepWave.status = NDSP_WBUF_DONE;
    gAudioOK = true;
}

static void playBeep(void)
{
    if (!gAudioOK) return;
    if (gBeepWave.status == NDSP_WBUF_DONE || gBeepWave.status == NDSP_WBUF_FREE)
        ndspChnWaveBufAdd(0, &gBeepWave);
}

/* ------------------------------------------------------------------ */
/*  テキスト描画ヘルパ                                                  */
/* ------------------------------------------------------------------ */
enum { AL_L = 0, AL_C = 1, AL_R = 2 };
#define TXT_CY 0.47f

static void initText(void)
{
    gTextBuf = C2D_TextBufNew(4096);
    gGlyphBuf = C2D_TextBufNew(64);
    const char *chars = "0123456789:.";
    for (int i = 0; i < 12; i++) {
        char s[2] = { chars[i], 0 };
        C2D_TextParse(&gGlyphT[i], gGlyphBuf, s);
        C2D_TextOptimize(&gGlyphT[i]);
        float w = 0, h = 0;
        C2D_TextGetDimensions(&gGlyphT[i], 1.0f, 1.0f, &w, &h);
        gGlyphW[i] = w;
        if (i == 0 && h > 1.0f) gBaseLH = h;
    }
}

/* lineH = 行の高さ(px) */
static float measureText(const char *s, float lineH)
{
    C2D_Text t;
    C2D_TextParse(&t, gTextBuf, s);
    float sc = lineH / gBaseLH, w = 0, h = 0;
    C2D_TextGetDimensions(&t, sc, sc, &w, &h);
    return w;
}

static float drawText(const char *s, float x, float y, float lineH, u32 color, int align)
{
    C2D_Text t;
    C2D_TextParse(&t, gTextBuf, s);
    C2D_TextOptimize(&t);
    float sc = lineH / gBaseLH, w = 0, h = 0;
    C2D_TextGetDimensions(&t, sc, sc, &w, &h);
    float px = x;
    if (align == AL_C) px = x - w * 0.5f;
    else if (align == AL_R) px = x - w;
    C2D_DrawText(&t, C2D_WithColor, px, y, 0.0f, sc, sc, color);
    return w;
}

/* 中心(cx,cy)に置く */
static void drawTextCC(const char *s, float cx, float cy, float lineH, u32 color)
{
    drawText(s, cx, cy - lineH * TXT_CY, lineH, color, AL_C);
}

/* ------------------------------------------------------------------ */
/*  図形ヘルパ                                                          */
/* ------------------------------------------------------------------ */
static void fillRound(float x, float y, float w, float h, float r, u32 col)
{
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    if (r < 0.5f) { C2D_DrawRectSolid(x, y, 0, w, h, col); return; }
    C2D_DrawRectSolid(x + r, y, 0, w - 2 * r, h, col);
    C2D_DrawRectSolid(x, y + r, 0, r, h - 2 * r, col);
    C2D_DrawRectSolid(x + w - r, y + r, 0, r, h - 2 * r, col);
    C2D_DrawCircleSolid(x + r, y + r, 0, r, col);
    C2D_DrawCircleSolid(x + w - r, y + r, 0, r, col);
    C2D_DrawCircleSolid(x + r, y + h - r, 0, r, col);
    C2D_DrawCircleSolid(x + w - r, y + h - r, 0, r, col);
}

static void boxRound(Rect r, float rad, u32 fillRGB, u32 borderRGB)
{
    fillRound(r.x, r.y, r.w, r.h, rad, C(borderRGB));
    fillRound(r.x + 1, r.y + 1, r.w - 2, r.h - 2, rad - 1, C(fillRGB));
}

static void drawRainbowRect(float x, float y, float w, float h)
{
    float sw = w / 6.0f;
    for (int i = 0; i < 6; i++)
        C2D_DrawRectangle(x + sw * i, y, 0, sw + 0.5f, h,
                          C(RAINBOW_STOPS[i]), C(RAINBOW_STOPS[i + 1]),
                          C(RAINBOW_STOPS[i]), C(RAINBOW_STOPS[i + 1]));
}

static void drawButton(Rect r, const char *label, u32 bg, u32 fg, u32 border, bool pressed, float lineH)
{
    u32 b = pressed ? mixRGB(bg, 0xffffff, 0.14f) : bg;
    boxRound(r, 6.0f, b, border);
    drawTextCC(label, r.x + r.w * 0.5f, r.y + r.h * 0.5f, lineH, C(fg));
}

static bool pressedOn(Rect r) { return gTouching && inRect(r, (float)gTx, (float)gTy); }

/* ------------------------------------------------------------------ */
/*  フォント (5種): 数字セルを自前描画                                  */
/*    0 MONO    : システムフォント                                      */
/*    1 ORBIT   : 太い7セグ                                             */
/*    2 VT323   : 5x7ドットマトリクス                                    */
/*    3 MAJOR   : 細線7セグ                                             */
/*    4 COURIER : システムフォント(太字)                                */
/* ------------------------------------------------------------------ */
static const u8 SEG_MASK[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
static const u8 DOT5x7[10][7] = {
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },
    { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },
    { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E },
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }
};

static int glyphIndex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c == ':') return 10;
    return 11;
}

static void cellMetrics(int fi, float h, float *digW, float *colW, float *dotW)
{
    switch (fi) {
    case 1:  *digW = 0.74f * h; *colW = 0.34f * h; *dotW = 0.30f * h; break;
    case 3:  *digW = 0.76f * h; *colW = 0.34f * h; *dotW = 0.30f * h; break;
    case 2: {
        float p = floorf(h / 7.0f);
        if (p < 2.0f) p = 2.0f;
        *digW = 6.0f * p; *colW = 3.0f * p; *dotW = 3.0f * p;
        break;
    }
    default: {
        float sc = (h * 1.42f) / gBaseLH, mx = 0.0f;
        for (int i = 0; i < 10; i++) mx = fmaxf(mx, gGlyphW[i]);
        *digW = mx * sc * 1.04f;
        *colW = gGlyphW[10] * sc * 1.1f;
        *dotW = gGlyphW[11] * sc * 1.2f;
        break;
    }
    }
}

static float strWidth(int fi, const char *s, float h)
{
    float dW, cW, pW, w = 0;
    cellMetrics(fi, h, &dW, &cW, &pW);
    for (; *s; s++) w += (*s == ':') ? cW : (*s == '.') ? pW : dW;
    return w;
}

static void sysGlyph(char ch, float cx, float yTop, float h, u32 rgb, float alpha, float glow, bool bold)
{
    static const float off[12][3] = {
        {  3, 0, 1 }, { -3, 0, 1 }, { 0,  3, 1 }, { 0, -3, 1 },
        {  2, 2, 1 }, { -2, 2, 1 }, { 2, -2, 1 }, { -2, -2, 1 },
        {  6, 0, 0.5f }, { -6, 0, 0.5f }, { 0, 6, 0.5f }, { 0, -6, 0.5f }
    };
    int gi = glyphIndex(ch);
    float lineH = h * 1.42f;
    float sc = lineH / gBaseLH, gw = 0, gh = 0;
    C2D_TextGetDimensions(&gGlyphT[gi], sc, sc, &gw, &gh);
    float x = cx - gw * 0.5f;
    float y = yTop + h * 0.5f - lineH * 0.45f;
    if (glow > 0.0f) {
        for (int i = 0; i < 12; i++)
            C2D_DrawText(&gGlyphT[gi], C2D_WithColor, x + off[i][0], y + off[i][1], 0.0f, sc, sc,
                         rgbc(rgb, glow * 0.07f * off[i][2] * alpha));
    }
    u32 col = rgbc(rgb, alpha);
    C2D_DrawText(&gGlyphT[gi], C2D_WithColor, x, y, 0.0f, sc, sc, col);
    if (bold) C2D_DrawText(&gGlyphT[gi], C2D_WithColor, x + 1.0f, y, 0.0f, sc, sc, col);
}

static void segH(int pass, float x1, float x2, float yc, float t, float gt, u32 c)
{
    if (pass == 0) { C2D_DrawLine(x1, yc, c, x2, yc, c, gt, 0); return; }
    float hh = t * 0.5f, len = x2 - x1;
    if (len <= 0.0f) return;
    float rw = len - t;
    if (rw > 0.0f) C2D_DrawRectSolid(x1 + hh, yc - hh, 0, rw, t, c);
    C2D_DrawTriangle(x1, yc, c, x1 + hh, yc - hh, c, x1 + hh, yc + hh, c, 0);
    C2D_DrawTriangle(x2, yc, c, x2 - hh, yc - hh, c, x2 - hh, yc + hh, c, 0);
}

static void segV(int pass, float xc, float y1, float y2, float t, float gt, u32 c)
{
        if (pass == 0) { C2D_DrawLine(xc, y1, c, xc, y2, c, gt, 0); return; }
    float hh = t * 0.5f, len = y2 - y1;
    if (len <= 0.0f) return;
    float rh = len - t;
    if (rh > 0.0f) C2D_DrawRectSolid(xc - hh, y1 + hh, 0, t, rh, c);
    C2D_DrawTriangle(xc, y1, c, xc - hh, y1 + hh, c, xc + hh, y1 + hh, c, 0);
    C2D_DrawTriangle(xc, y2, c, xc - hh, y2 - hh, c, xc + hh, y2 - hh, c, 0);
}

static void segGlyph(char ch, float cellX, float cellW, float yTop, float h,
                     u32 rgb, float alpha, float glow, float boxR, float tR)
{
    float t = tR * h;
    float d = t * 0.4f + h * 0.015f;
    float gt = t + h * 0.09f;
    u32 col = rgbc(rgb, alpha), gcol = rgbc(rgb, glow * alpha * 0.22f);

    if (ch >= '0' && ch <= '9') {
        float w = boxR * h;
        float x = cellX + (cellW - w) * 0.5f, y = yTop;
        float xl = x + t * 0.5f, xr = x + w - t * 0.5f;
        float yt = y + t * 0.5f, yb = y + h - t * 0.5f, ym = (yt + yb) * 0.5f;
        u8 m = SEG_MASK[ch - '0'];
        for (int pass = 0; pass < 2; pass++) {
            if (pass == 0 && glow <= 0.0f) continue;
            u32 c = pass == 0 ? gcol : col;
            if (m & 0x01) segH(pass, xl + d, xr - d, yt, t, gt, c);
            if (m & 0x02) segV(pass, xr, yt + d, ym - d, t, gt, c);
            if (m & 0x04) segV(pass, xr, ym + d, yb - d, t, gt, c);
            if (m & 0x08) segH(pass, xl + d, xr - d, yb, t, gt, c);
            if (m & 0x10) segV(pass, xl, ym + d, yb - d, t, gt, c);
            if (m & 0x20) segV(pass, xl, yt + d, ym - d, t, gt, c);
            if (m & 0x40) segH(pass, xl + d, xr - d, ym, t, gt, c);
        }
        return;
    }
    float sq = fmaxf(t, 2.0f);
    float cx = cellX + cellW * 0.5f;
    float ys[2];
    int n = 0;
    if (ch == ':') { ys[0] = yTop + h * 0.32f; ys[1] = yTop + h * 0.68f; n = 2; }
    else           { ys[0] = yTop + h - sq * 0.5f; n = 1; }
    for (int i = 0; i < n; i++) {
        if (glow > 0.0f) C2D_DrawRectSolid(cx - sq, ys[i] - sq, 0, sq * 2, sq * 2, gcol);
        C2D_DrawRectSolid(cx - sq * 0.5f, ys[i] - sq * 0.5f, 0, sq, sq, col);
    }
}

static void dotGlyph(char ch, float cellX, float cellW, float yTop, float h,
                     u32 rgb, float alpha, float glow)
{
    float p = floorf(h / 7.0f);
    if (p < 2.0f) p = 2.0f;
    float y0 = yTop + (h - 7.0f * p) * 0.5f;
    u32 col = rgbc(rgb, alpha), gcol = rgbc(rgb, glow * alpha * 0.10f);
    float px[40], py[40];
    int n = 0;

    if (ch >= '0' && ch <= '9') {
        float x0 = cellX + (cellW - 5.0f * p) * 0.5f;
        const u8 *rows = DOT5x7[ch - '0'];
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (((rows[r] >> (4 - c)) & 1) && n < 40) {
                    px[n] = x0 + c * p; py[n] = y0 + r * p; n++;
                }
    } else {
        float cx = cellX + cellW * 0.5f - p * 0.5f;
        if (ch == ':') { px[0] = cx; py[0] = y0 + 2 * p; px[1] = cx; py[1] = y0 + 4 * p; n = 2; }
        else           { px[0] = cx; py[0] = y0 + 6 * p; n = 1; }
    }
    if (glow > 0.0f)
        for (int i = 0; i < n; i++)
            C2D_DrawRectSolid(px[i] - p * 0.5f, py[i] - p * 0.5f, 0, p * 2.0f, p * 2.0f, gcol);
    for (int i = 0; i < n; i++)
        C2D_DrawRectSolid(px[i], py[i], 0, p, p, col);
}

static void drawGlyphCell(int fi, char ch, float cellX, float cellW, float yTop, float h,
                          u32 rgb, float alpha, float glow)
{
    switch (fi) {
    case 1:  segGlyph(ch, cellX, cellW, yTop, h, rgb, alpha, glow, 0.56f, 0.17f); break;
    case 3:  segGlyph(ch, cellX, cellW, yTop, h, rgb, alpha, glow, 0.50f, 0.055f); break;
    case 2:  dotGlyph(ch, cellX, cellW, yTop, h, rgb, alpha, glow); break;
    default: sysGlyph(ch, cellX + cellW * 0.5f, yTop, h, rgb, alpha, glow, fi == 4); break;
    }
}

static float drawStr(int fi, const char *s, float x, float yTop, float h,
                     u32 rgb, float alpha, float glow)
{
    float dW, cW, pW;
    cellMetrics(fi, h, &dW, &cW, &pW);
    for (; *s; s++) {
        float w = (*s == ':') ? cW : (*s == '.') ? pW : dW;
        drawGlyphCell(fi, *s, x, w, yTop, h, rgb, alpha, glow);
        x += w;
    }
    return x;
}

typedef struct { float x0, dW, cW, base, h; } BigLayout;

/* "HH:MM:SS" + ".mmm" を cx 中心 / yBase(数字の下端) で描く */
static void drawBigTime(int fi, const char *mainS, const char *msS, float cx, float yBase,
                        float hMain, float hMs, float maxW, u32 rgb, float glow, BigLayout *out)
{
    static const float fscale[5] = { 1.0f, 0.82f, 1.0f, 1.0f, 1.0f };
    hMain *= fscale[fi];
    hMs   *= fscale[fi];
    float w1 = strWidth(fi, mainS, hMain), w2 = strWidth(fi, msS, hMs);
    float total = w1 + w2;
    if (total > maxW) {
        float k = maxW / total;
        hMain *= k; hMs *= k;
        w1 = strWidth(fi, mainS, hMain);
        w2 = strWidth(fi, msS, hMs);
        total = w1 + w2;
    }
    float x = cx - total * 0.5f;
    drawStr(fi, mainS, x, yBase - hMain, hMain, rgb, 1.0f, glow);
    drawStr(fi, msS, x + w1, yBase - hMs, hMs, rgb, 0.8f, glow);
    if (out) {
        float dW, cW, pW;
        cellMetrics(fi, hMain, &dW, &cW, &pW);
        out->x0 = x; out->dW = dW; out->cW = cW; out->base = yBase; out->h = hMain;
    }
}

/* ------------------------------------------------------------------ */
/*  アナログ時計                                                        */
/* ------------------------------------------------------------------ */
static void drawHand(float cx, float cy, float ang, float len, float width, u32 rgb)
{
    float ex = cx + cosf(ang) * len, ey = cy + sinf(ang) * len;
    C2D_DrawLine(cx, cy, rgbc(rgb, 0.18f), ex, ey, rgbc(rgb, 0.18f), width + 5.0f, 0);
    C2D_DrawLine(cx, cy, C(rgb), ex, ey, C(rgb), width, 0);
    C2D_DrawCircleSolid(ex, ey, 0, width * 0.5f, C(rgb));
}

static void drawAnalog(float cx, float cy, float r, u32 rgb, int hh, int mm, int ss, int msec)
{
    C2D_DrawCircleSolid(cx, cy, 0, r + 6.0f, rgbc(rgb, 0.06f));
    C2D_DrawCircleSolid(cx, cy, 0, r + 3.0f, rgbc(rgb, 0.10f));
    C2D_DrawCircleSolid(cx, cy, 0, r + 1.0f, C(rgb));
    C2D_DrawCircleSolid(cx, cy, 0, r - 1.0f, C(COL_CARD));

    for (int i = 0; i < 60; i++) {
        float a = (float)i / 60.0f * 2.0f * PI_F - PI_F / 2.0f;
        bool hour = (i % 5) == 0;
        float len = hour ? 9.0f : 4.5f;
        u32 col = hour ? C(rgb) : rgbc(rgb, 0.53f);
        C2D_DrawLine(cx + cosf(a) * (r - 1.0f), cy + sinf(a) * (r - 1.0f), col,
                     cx + cosf(a) * (r - len),  cy + sinf(a) * (r - len),  col,
                     hour ? 2.0f : 1.0f, 0);
    }
    float h12 = (float)(hh % 12);
    float ha = ((h12 + mm / 60.0f) / 12.0f) * 2.0f * PI_F - PI_F / 2.0f;
    float ma = ((mm + ss / 60.0f) / 60.0f) * 2.0f * PI_F - PI_F / 2.0f;
    float sa = ((ss + msec / 1000.0f) / 60.0f) * 2.0f * PI_F - PI_F / 2.0f;
    float k = r / 90.0f;
    drawHand(cx, cy, ha, r * 0.5f,  4.0f * k + 0.5f, rgb);
    drawHand(cx, cy, ma, r * 0.75f, 3.0f * k + 0.3f, rgb);
    drawHand(cx, cy, sa, r * 0.88f, 1.5f, rgb);
    C2D_DrawCircleSolid(cx, cy, 0, 4.0f, C(rgb));
}

/* ------------------------------------------------------------------ */
/*  タイマー                                                            */
/* ------------------------------------------------------------------ */
static void saveTimerState(void)
{
    FILE *f = fopen(SAVE_PATH, "w");
    if (!f) return;
    fprintf(f, "%lld\n", (long long)gTimerTarget);
    fclose(f);
}
static void clearTimerState(void) { remove(SAVE_PATH); }

static void stopAlarm(void) { gAlarmActive = false; }

static void startAlarm(void)
{
    if (gAlarmActive) return;
    gAlarmActive = true;
    gTimerRunning = false;
    gTimerTarget = 0;
    gTimerRemaining = 0;
    clearTimerState();
    gNextBeepMs = 0;
}

static void restoreTimerState(void)
{
    FILE *f = fopen(SAVE_PATH, "r");
    if (!f) return;
    long long v = 0;
    int ok = fscanf(f, "%lld", &v);
    fclose(f);
    if (ok != 1) return;
    s64 now = rawNowMs();
    if (v > now) {
        gTimerTarget = v;
        gTimerRemaining = v - now;
        gTimerDuration = gTimerRemaining;
        gTimerRunning = true;
    } else {
        clearTimerState();
        gTimerRemaining = 0;
        gTimerTarget = 0;
        startAlarm();
    }
}

static void blurTimerInput(void) { gTimerFocused = false; }

static void focusTimerInput(void)
{
    if (gTimerRunning) return;
    stopAlarm();
    gTimerFocused = true;
}

static void applyInputDigits(void)
{
    char p[5] = { '0', '0', '0', '0', 0 };
    for (int i = 0; i < gInputLen; i++) p[4 - gInputLen + i] = gInput[i];
    int mins = (p[0] - '0') * 10 + (p[1] - '0');
    int secs = (p[2] - '0') * 10 + (p[3] - '0');
    gTimerDuration = (s64)(mins * 60 + secs) * 1000;
    gTimerRemaining = gTimerDuration;
}

static void appendDigit(int d)
{
    if (gTimerRunning) return;
    if (!gTimerFocused) focusTimerInput();
    if (gInputLen >= 4) { memmove(gInput, gInput + 1, 3); gInputLen = 3; }
    gInput[gInputLen++] = (char)('0' + d);
    gInput[gInputLen] = 0;
    applyInputDigits();
    if (gInputLen == 4) blurTimerInput();
}

static void backspaceDigit(void)
{
    if (gTimerRunning) return;
    if (!gTimerFocused) focusTimerInput();
    if (gInputLen > 0) {
        gInput[--gInputLen] = 0;
        applyInputDigits();
    }
}

static void changeTimerTime(int seconds)
{
    if (gTimerRunning) return;
    stopAlarm();
    gInputLen = 0;
    gInput[0] = 0;
    gTimerDuration += (s64)seconds * 1000;
    if (gTimerDuration < 0) gTimerDuration = 0;
    gTimerRemaining = gTimerDuration;
}

static void resetTimer(void)
{
    stopAlarm();
    gTimerRunning = false;
    gTimerDuration = 0;
    gTimerRemaining = 0;
    gTimerTarget = 0;
    clearTimerState();
    gInputLen = 0;
    gInput[0] = 0;
    blurTimerInput();
}

static void toggleTimer(void)
{
    if (gAlarmActive) { resetTimer(); return; }
    if (gTimerRemaining <= 0) return;
    if (!gTimerRunning) {
        gTimerRunning = true;
        blurTimerInput();
        gTimerTarget = rawNowMs() + gTimerRemaining;
        saveTimerState();
    } else {
        gTimerRunning = false;
        gTimerDuration = gTimerRemaining;
        clearTimerState();
    }
}

static void updateTimer(void)
{
    if (gTimerRunning && gTimerTarget) {
        gTimerRemaining = gTimerTarget - rawNowMs();
        if (gTimerRemaining <= 0) {
            gTimerRemaining = 0;
            gTimerRunning = false;
            startAlarm();
        }
    }
    if (gAlarmActive) {
        u64 now = osGetTime();
        if (now >= gNextBeepMs) {
            playBeep();
            gNextBeepMs = now + 500;
        }
    }
}

/* タイマー表示文字列(入力中は左詰めパディング: Web版と同じ挙動) */
static void timerStrings(char mmss[8], char ms[8])
{
    char d[4];
    if (gTimerFocused && !gTimerRunning) {
        for (int i = 0; i < 4; i++) d[i] = (i < gInputLen) ? gInput[i] : '0';
    } else {
        s64 total = gTimerRemaining > 0 ? gTimerRemaining / 1000 : 0;
        char tmp[16];
        snprintf(tmp, sizeof(tmp), "%02d", (int)(total / 60));
        d[0] = tmp[0]; d[1] = tmp[1];
        snprintf(tmp, sizeof(tmp), "%02d", (int)(total % 60));
        d[2] = tmp[0]; d[3] = tmp[1];
    }
    snprintf(mmss, 8, "%c%c:%c%c", d[0], d[1], d[2], d[3]);
    s64 rem = gTimerRemaining > 0 ? gTimerRemaining : 0;
    snprintf(ms, 8, ".%03d", (int)(rem % 1000));
}

/* ------------------------------------------------------------------ */
/*  UI操作                                                              */
/* ------------------------------------------------------------------ */
static void toggleTimerPanel(void)
{
    gPanelOpen = !gPanelOpen;
    if (!gPanelOpen) blurTimerInput();
}
static void toggleClockMode(void) { gAnalog = !gAnalog; }
static void nextFont(void) { gFontIdx = (gFontIdx + 1) % 5; }

static void loadPicker(int t, u32 rgb)
{
    rgb2hsv(rgb, &gPickH[t], &gPickS[t], &gPickV[t]);
    gPending[t] = rgb;
}

static void openColorModal(void)
{
    gModalOpen = true;
    gModalTarget = 0;
    gEdited[0] = gEdited[1] = false;
    loadPicker(0, gClockRGB);
    loadPicker(1, gTimerRGB);
    gDragWheel = gDragSlider = false;
    blurTimerInput();
}

static void closeColorModal(void)
{
    gModalOpen = false;
    gDragWheel = gDragSlider = false;
}

static void applyModal(void)
{
    if (gEdited[0]) {
        gClockRGB = gPending[0];
        gRainbow = false;
        snprintf(gThemeName, sizeof(gThemeName), "CUSTOM");
    }
    if (gEdited[1]) gTimerRGB = gPending[1];
    closeColorModal();
}

static void applyRainbow(void)
{
    gClockRGB = 0xff5858;
    gRainbow = true;
    snprintf(gThemeName, sizeof(gThemeName), "RAINBOW");
    closeColorModal();
}

static void applyReset(void)
{
    int t = gModalTarget;
    if (t == 0) {
        gClockRGB = COL_DEF_CLOCK;
        gRainbow = false;
        snprintf(gThemeName, sizeof(gThemeName), "BLUE");
    } else {
        gTimerRGB = COL_DEF_TIMER;
    }
    loadPicker(t, t == 0 ? COL_DEF_CLOCK : COL_DEF_TIMER);
    gEdited[t] = false;
}

static void pendingFromHSV(void)
{
    int t = gModalTarget;
    gPending[t] = hsv2rgb(gPickH[t], gPickS[t], gPickV[t]);
    gEdited[t] = true;
}

static void wheelUpdate(float x, float y)
{
    float dx = x - WHEEL_CX, dy = y - WHEEL_CY;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > WHEEL_R) dist = WHEEL_R;
    float ang = atan2f(dy, dx) * 180.0f / PI_F;
    int t = gModalTarget;
    gPickH[t] = fmodf(ang + 360.0f, 360.0f);
    gPickS[t] = dist / WHEEL_R;
    pendingFromHSV();
}

static void sliderUpdate(float x)
{
    float v = (x - rSlider.x) / rSlider.w;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    gPickV[gModalTarget] = v;
    pendingFromHSV();
}

static bool parseHex(const char *s, u32 *out)
{
    if (*s == '#') s++;
    if (strlen(s) != 6) return false;
    for (int i = 0; i < 6; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    *out = (u32)strtoul(s, NULL, 16);
    return true;
}

static void editHexWithKeyboard(void)
{
    int t = gModalTarget;
    char cur[16], buf[32];
    snprintf(cur, sizeof(cur), "#%06lX", (unsigned long)gPending[t]);
    memset(buf, 0, sizeof(buf));
    SwkbdState swkbd;
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 7);
    swkbdSetValidation(&swkbd, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    swkbdSetHintText(&swkbd, "#RRGGBB");
    swkbdSetInitialText(&swkbd, cur);
    SwkbdButton b = swkbdInputText(&swkbd, buf, sizeof(buf));
        if (b == SWKBD_BUTTON_CONFIRM) {
        u32 rgb;
        if (parseHex(buf, &rgb)) {
            loadPicker(t, rgb);
            gEdited[t] = true;
        }
    }
    gDragWheel = gDragSlider = false;
}

static void onTouchDownNormal(int x, int y)
{
    float fx = (float)x, fy = (float)y;
    for (int i = 0; i < 4; i++) {
        if (inRect(rToggle[i], fx, fy)) {
            if (i == 0) toggleTimerPanel();
            else if (i == 1) openColorModal();
            else if (i == 2) nextFont();
            else toggleClockMode();
            return;
        }
    }
    if (gPanelOpen) {
        if (inRect(rTimerBox, fx, fy)) { focusTimerInput(); return; }
        for (int i = 0; i < 12; i++) {
            if (inRect(rKey[i], fx, fy)) {
                if (i == 9) backspaceDigit();
                else if (i == 10) appendDigit(0);
                else if (i == 11) blurTimerInput();
                else appendDigit(i + 1);
                return;
            }
        }
        if (inRect(rPlus1m, fx, fy))   { changeTimerTime(60);  return; }
        if (inRect(rPlus10s, fx, fy))  { changeTimerTime(10);  return; }
        if (inRect(rMinus1m, fx, fy))  { changeTimerTime(-60); return; }
        if (inRect(rMinus10s, fx, fy)) { changeTimerTime(-10); return; }
        if (inRect(rReset, fx, fy))    { resetTimer(); return; }
        if (inRect(rStart, fx, fy))    { toggleTimer(); return; }
    }
    blurTimerInput();   /* パネル外タップで入力解除 */
}

static void onTouchDownModal(int x, int y)
{
    float fx = (float)x, fy = (float)y;
    int t = gModalTarget;
    if (inRect(rTabClock, fx, fy)) { gModalTarget = 0; return; }
    if (inRect(rTabTimer, fx, fy)) { gModalTarget = 1; return; }
    {
        float dx = fx - WHEEL_CX, dy = fy - WHEEL_CY;
        if (dx * dx + dy * dy <= (WHEEL_R + 3) * (WHEEL_R + 3)) {
            gDragWheel = true;
            wheelUpdate(fx, fy);
            return;
        }
    }
    if (inRect(rSliderHit, fx, fy)) { gDragSlider = true; sliderUpdate(fx); return; }
    for (int i = 0; i < 12; i++) {
        float dx = fx - gPresetX[i], dy = fy - gPresetY[i];
        if (dx * dx + dy * dy <= 13.0f * 13.0f) {
            loadPicker(t, PRESETS[i]);
            gEdited[t] = true;
            return;
        }
    }
    if (inRect(rHex, fx, fy) || inRect(rSwatch, fx, fy)) { editHexWithKeyboard(); return; }
    if (t == 0 && inRect(rRainbow, fx, fy)) { applyRainbow(); return; }
    if (inRect(t == 0 ? rMReset : rMResetWide, fx, fy)) { applyReset(); return; }
    if (inRect(rCancel, fx, fy)) { closeColorModal(); return; }
    if (inRect(rApply, fx, fy))  { applyModal(); return; }
}

/* ------------------------------------------------------------------ */
/*  描画: 共通                                                          */
/* ------------------------------------------------------------------ */
static u32 effClockRGB(double ts)
{
    bool rb = gRainbow;
    u32 base = gClockRGB;
    if (gModalOpen && gEdited[0]) { rb = false; base = gPending[0]; }
    if (rb) {
        float h, s, v;
        rgb2hsv(0xff5858, &h, &s, &v);
        h = fmodf(h + (float)fmod(ts, 6.0) * 60.0f, 360.0f);
        return hsv2rgb(h, s, v);
    }
    return base;
}

static u32 effTimerRGB(void)
{
    return (gModalOpen && gEdited[1]) ? gPending[1] : gTimerRGB;
}

static u32 bodyBg(double ts)
{
    if (!gAlarmActive) return C(COL_BG);
    float ph = (float)fmod(ts, 1.0);
    float tri = ph < 0.5f ? ph * 2.0f : (1.0f - ph) * 2.0f;
    float e = tri * tri * (3.0f - 2.0f * tri);
    return C(mixRGB(COL_BG, COL_ALARMBG, e));
}

static float loadingAlpha(double ts)
{
    if (gLoadActive) return 1.0f;
    float a = 1.0f - (float)((ts - gLoadDismissTs) / 0.4);
    return a < 0.0f ? 0.0f : a;
}

static void drawLoadingOverlay(bool isTop, double ts)
{
    float a = loadingAlpha(ts);
    if (a <= 0.001f) return;
    C2D_DrawRectSolid(0, 0, 0, isTop ? 400.0f : 320.0f, 240.0f, rgbc(COL_BG, a));
    if (!isTop) return;
    static const char *dots[4] = { "Loading", "Loading.", "Loading..", "Loading..." };
    int di = ((int)(ts / 0.4)) & 3;
    drawTextCC(dots[di], 200.0f, 112.0f, 18.0f, rgbc(COL_MUTED, a));
    if (gLoadActive) {
        int cd = 10 - (int)ts;
        if (cd < 0) cd = 0;
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", cd);
        drawTextCC(buf, 200.0f, 136.0f, 14.0f, rgbc(COL_MUTED, a * 0.6f));
    }
}

/* ------------------------------------------------------------------ */
/*  描画: 上画面                                                        */
/* ------------------------------------------------------------------ */
static void renderTop(double ts)
{
    static const char *DOW[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };

    s64 nms = clockNowMs();
    time_t sec = (time_t)(nms / 1000);
    int msec = (int)(nms % 1000);
    if (msec < 0) msec += 1000;
    struct tm tmv;
    gmtime_r(&sec, &tmv);

    char hms[16], msS[8], dateS[48];
    snprintf(hms, sizeof(hms), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    snprintf(msS, sizeof(msS), ".%03d", msec);
    snprintf(dateS, sizeof(dateS), "%04d-%02d-%02d [%s]",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, DOW[tmv.tm_wday % 7]);

    u32 ccol = effClockRGB(ts);
    u32 tcol = effTimerRGB();
    char tmm[8], tms[8];
    timerStrings(tmm, tms);

    boxRound((Rect){ 6, 6, 388, 228 }, 14.0f, COL_CARD, COL_BORDER);

    if (gModalOpen) drawText("[ COLOR PICKER ]", 16.0f, 12.0f, 11.0f, C(COL_MUTED), AL_L);
    drawText(dateS, 200.0f, 13.0f, 18.0f, C(COL_MUTED), AL_C);

    if (!gAnalog) {
        float yb = gPanelOpen ? 108.0f : 140.0f;
        drawBigTime(gFontIdx, hms, msS, 200.0f, yb, 54.0f, 30.0f, 366.0f, ccol, 0.8f, NULL);
        if (gPanelOpen)
            drawBigTime(gFontIdx, tmm, tms, 200.0f, 176.0f, 34.0f, 20.0f, 340.0f, tcol, 0.7f, NULL);
    } else {
        float acx = gPanelOpen ? 122.0f : 200.0f;
        drawAnalog(acx, 122.0f, 80.0f, ccol, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, msec);
        if (gPanelOpen)
            drawBigTime(gFontIdx, tmm, tms, 302.0f, 134.0f, 32.0f, 18.0f, 160.0f, tcol, 0.7f, NULL);
    }

    /* ステータス */
    C2D_DrawRectSolid(14.0f, 207.0f, 0, 372.0f, 1.0f, C(COL_BTN));
    drawText(gSyncText, 16.0f, 213.0f, 12.0f, C(COL_DIM), AL_L);
    char themeS[32], fontS[32];
    snprintf(themeS, sizeof(themeS), "THEME: %s", gThemeName);
    snprintf(fontS, sizeof(fontS), "FONT: %s", FONT_NAMES[gFontIdx]);
    float w = drawText(themeS, 384.0f, 213.0f, 12.0f, C(COL_DIM), AL_R);
    drawText(fontS, 384.0f - w - 10.0f, 213.0f, 12.0f, C(COL_DIM), AL_R);

    drawLoadingOverlay(true, ts);
}

/* ------------------------------------------------------------------ */
/*  描画: 下画面                                                        */
/* ------------------------------------------------------------------ */
static void drawToggleTimer(Rect r, u32 col)
{
    float lh = 12.0f;
    float wb = measureText("[", lh), wt = measureText("TIMER", lh);
    float tri = 7.0f, gap = 4.0f;
    float total = wb + gap + tri + gap + wt + gap + wb;
    float x = r.x + (r.w - total) * 0.5f, cy = r.y + r.h * 0.5f;
    drawText("[", x, cy - lh * TXT_CY, lh, C(col), AL_L);
    x += wb + gap;
    if (gPanelOpen)
        C2D_DrawTriangle(x, cy + 3.0f, C(col), x + tri, cy + 3.0f, C(col), x + tri * 0.5f, cy - 3.5f, C(col), 0);
    else
        C2D_DrawTriangle(x, cy - 3.0f, C(col), x + tri, cy - 3.0f, C(col), x + tri * 0.5f, cy + 3.5f, C(col), 0);
    x += tri + gap;
    drawText("TIMER", x, cy - lh * TXT_CY, lh, C(col), AL_L);
    x += wt + gap;
    drawText("]", x, cy - lh * TXT_CY, lh, C(col), AL_L);
}

static void renderNormalBottom(double ts)
{
    u32 theme = effClockRGB(ts);
    boxRound((Rect){ 4, 4, 312, 232 }, 12.0f, COL_CARD, COL_BORDER);

    /* トグル行 */
    for (int i = 0; i < 4; i++) {
        Rect r = rToggle[i];
        u32 col = pressedOn(r) ? theme : COL_MUTED;
        if (i == 0) drawToggleTimer(r, col);
        else {
            const char *lab = i == 1 ? "[ COLOR ]" : i == 2 ? "[ FONT ]" : (gAnalog ? "[ DIGITAL ]" : "[ ANALOG ]");
            drawTextCC(lab, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 12.0f, C(col));
        }
    }
    for (float x = 12.0f; x < 308.0f; x += 7.0f)
        C2D_DrawRectSolid(x, 37.0f, 0, 4.0f, 1.0f, C(COL_BORDER));

    if (!gPanelOpen) return;

    /* タイマー表示 */
    bool foc = gTimerFocused && !gTimerRunning;
    if (foc) boxRound(rTimerBox, 8.0f, COL_FOCUSBG, theme);
    else if (pressedOn(rTimerBox)) boxRound(rTimerBox, 8.0f, COL_BTN, effTimerRGB());
    u32 tcol = foc ? theme : effTimerRGB();
    char tmm[8], tms[8];
    timerStrings(tmm, tms);
    BigLayout bl;
    float cyBox = rTimerBox.y + rTimerBox.h * 0.5f;
    drawBigTime(gFontIdx, tmm, tms, rTimerBox.x + rTimerBox.w * 0.5f, cyBox + 12.0f, 24.0f, 14.0f, 280.0f, tcol, 0.6f, &bl);
    if (foc && gInputLen < 4 && ((int)(ts / 0.4) & 1) == 0) {
        static const int pos[4] = { 0, 1, 3, 4 };    /* "MM:SS" 内の桁位置 */
        int idx = pos[gInputLen];
        float x = bl.x0 + bl.dW * (idx > 2 ? 2 : idx) + (idx > 2 ? bl.cW + bl.dW * (idx - 3) : 0.0f);
        C2D_DrawRectSolid(x, bl.base + 3.0f, 0, bl.dW, 3.0f, C(tcol));
    }

    /* ガイド */
    drawText(foc ? "数字を入力中... [OK]で確定 / Aでスタート" : "タイマーをタップして数字入力",
             160.0f, 84.0f, 12.0f, rgbc(COL_MUTED, 0.75f), AL_C);

    /* テンキー */
    static const char *KL[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "0", "OK" };
    for (int i = 0; i < 12; i++)
        drawButton(rKey[i], KL[i], COL_BTN, (i == 9 || i == 11) ? COL_MUTED : COL_BTNTXT, COL_BORDER,
                   pressedOn(rKey[i]), 14.0f);

    /* コントロール */
    drawButton(rPlus1m,   "+1 MIN",  COL_BTN, COL_BTNTXT, COL_BORDER, pressedOn(rPlus1m), 12.5f);
    drawButton(rPlus10s,  "+10 SEC", COL_BTN, COL_BTNTXT, COL_BORDER, pressedOn(rPlus10s), 12.5f);
    drawButton(rMinus1m,  "-1 MIN",  COL_BTN, COL_MUTED, COL_BTN, pressedOn(rMinus1m), 12.5f);
    drawButton(rMinus10s, "-10 SEC", COL_BTN, COL_MUTED, COL_BTN, pressedOn(rMinus10s), 12.5f);
    drawButton(rReset, "RESET", COL_BTN, COL_BTNTXT, COL_BORDER, pressedOn(rReset), 13.0f);
    if (gAlarmActive)        drawButton(rStart, "STOP ALARM", COL_RED, 0xffffff, COL_BORDER, pressedOn(rStart), 13.0f);
    else if (gTimerRunning)  drawButton(rStart, "STOP", COL_RED, 0xffffff, COL_BORDER, pressedOn(rStart), 13.0f);
    else                     drawButton(rStart, "START", COL_BTN, COL_BTNTXT, COL_BORDER, pressedOn(rStart), 13.0f);
}

static void drawWheel(void)
{
    int t = gModalTarget;
    float v = gPickV[t];
    u32 center = hsv2rgb(0.0f, 0.0f, v);
    const int N = 120;
    for (int i = 0; i < N; i++) {
        float a0 = (float)i * 360.0f / N, a1 = (float)(i + 1) * 360.0f / N;
        float r0 = a0 * PI_F / 180.0f, r1 = a1 * PI_F / 180.0f;
        C2D_DrawTriangle(WHEEL_CX, WHEEL_CY, C(center),
                         WHEEL_CX + cosf(r0) * WHEEL_R, WHEEL_CY + sinf(r0) * WHEEL_R, C(hsv2rgb(a0, 1.0f, v)),
                         WHEEL_CX + cosf(r1) * WHEEL_R, WHEEL_CY + sinf(r1) * WHEEL_R, C(hsv2rgb(a1, 1.0f, v)), 0);
    }
    float ang = gPickH[t] * PI_F / 180.0f, dist = gPickS[t] * WHEEL_R;
    float sx = WHEEL_CX + cosf(ang) * dist, sy = WHEEL_CY + sinf(ang) * dist;
    C2D_DrawCircleSolid(sx, sy, 0, 8.0f, rgbc(0x000000, 0.45f));
    C2D_DrawCircleSolid(sx, sy, 0, 7.0f, C(0xffffff));
    C2D_DrawCircleSolid(sx, sy, 0, 4.5f, C(gPending[t]));
}

static void renderModalBottom(double ts)
{
    (void)ts;
    int t = gModalTarget;
    bool rbPreview = (t == 0 && gRainbow && !gEdited[0]);

    boxRound((Rect){ 4, 4, 312, 232 }, 12.0f, COL_CARD, COL_BORDER);

    /* ターゲットタブ */
    for (int i = 0; i < 2; i++) {
        Rect r = i == 0 ? rTabClock : rTabTimer;
        bool act = (t == i);
        boxRound(r, 6.0f, act ? COL_BORDER : COL_BTN, act ? COL_MUTED : COL_BORDER);
        drawTextCC(i == 0 ? "CLOCK" : "TIMER", r.x + r.w * 0.5f, r.y + r.h * 0.5f, 12.0f,
                   C(act ? COL_BTNTXT : COL_DIM));
    }

    drawWheel();

    /* プリセット */
    for (int i = 0; i < 12; i++) {
        C2D_DrawCircleSolid(gPresetX[i], gPresetY[i], 0, 11.0f, C(COL_BORDER));
        C2D_DrawCircleSolid(gPresetX[i], gPresetY[i], 0, 9.5f, C(PRESETS[i]));
    }

    /* 明るさスライダー */
    C2D_DrawRectangle(rSlider.x, rSlider.y, 0, rSlider.w, rSlider.h,
                      C(0x000000), C(0xffffff), C(0x000000), C(0xffffff));
    float kx = rSlider.x + gPickV[t] * rSlider.w, ky = rSlider.y + rSlider.h * 0.5f;
    C2D_DrawCircleSolid(kx, ky, 0, 9.0f, C(COL_BORDER));
    C2D_DrawCircleSolid(kx, ky, 0, 7.5f, C(0xffffff));

    /* プレビュー + HEX */
    char hex[16];
    if (rbPreview) {
        fillRound(rSwatch.x, rSwatch.y, rSwatch.w, rSwatch.h, 7.0f, C(COL_BORDER));
        drawRainbowRect(rSwatch.x + 2, rSwatch.y + 2, rSwatch.w - 4, rSwatch.h - 4);
        snprintf(hex, sizeof(hex), "RAINBOW");
    } else {
        boxRound(rSwatch, 7.0f, gPending[t], COL_BORDER);
        snprintf(hex, sizeof(hex), "#%06lX", (unsigned long)gPending[t]);
    }
    boxRound(rHex, 6.0f, COL_BG, pressedOn(rHex) ? COL_MUTED : COL_BORDER);
    drawTextCC(hex, rHex.x + rHex.w * 0.5f, rHex.y + rHex.h * 0.5f, 15.0f,
               C(rbPreview ? 0xffffff : gPending[t]));

    /* RAINBOW / RESET */
    if (t == 0) {
        fillRound(rRainbow.x, rRainbow.y, rRainbow.w, rRainbow.h, 6.0f, C(COL_BORDER));
        drawRainbowRect(rRainbow.x + 2, rRainbow.y + 2, rRainbow.w - 4, rRainbow.h - 4);
        drawTextCC("RAINBOW", rRainbow.x + rRainbow.w * 0.5f + 1, rRainbow.y + rRainbow.h * 0.5f + 1, 13.0f, rgbc(0x000000, 0.6f));
        drawTextCC("RAINBOW", rRainbow.x + rRainbow.w * 0.5f, rRainbow.y + rRainbow.h * 0.5f, 13.0f, C(0xffffff));
    }
    Rect rr = t == 0 ? rMReset : rMResetWide;
    drawButton(rr, "RESET", COL_BTN, COL_MUTED, COL_BORDER, pressedOn(rr), 13.0f);

    /* CANCEL / APPLY */
    drawButton(rCancel, "CANCEL", COL_BTN, COL_MUTED, COL_BORDER, pressedOn(rCancel), 13.0f);
    if (rbPreview) {
        fillRound(rApply.x, rApply.y, rApply.w, rApply.h, 6.0f, C(COL_BORDER));
        drawRainbowRect(rApply.x + 2, rApply.y + 2, rApply.w - 4, rApply.h - 4);
        drawTextCC("APPLY", rApply.x + rApply.w * 0.5f + 1, rApply.y + rApply.h * 0.5f + 1, 13.0f, rgbc(0x000000, 0.6f));
        drawTextCC("APPLY", rApply.x + rApply.w * 0.5f, rApply.y + rApply.h * 0.5f, 13.0f, C(0xffffff));
    } else {
        u32 pc = gPending[t];
        drawButton(rApply, "APPLY", pc, isLightColor(pc) ? COL_BG : 0xffffff, pc, pressedOn(rApply), 13.0f);
    }
}

static void renderBottom(double ts)
{
    if (gModalOpen) renderModalBottom(ts);
    else            renderNormalBottom(ts);
    drawLoadingOverlay(false, ts);
}

/* ------------------------------------------------------------------ */
/*  ローディング管理                                                    */
/* ------------------------------------------------------------------ */
static void updateLoading(double ts)
{
    if (!gLoadActive) return;
    if (gSyncState != 0) {
        __sync_synchronize();
        if (gSyncState == 1) {
            gTimeOffsetMs = gSyncOffset;
            snprintf(gSyncText, sizeof(gSyncText), "SYNC: SERVER");
        } else {
            gTimeOffsetMs = 0;
            snprintf(gSyncText, sizeof(gSyncText), "SYNC: LOCAL");
        }
        gLoadActive = false;
        gLoadDismissTs = ts;
    } else if (ts >= 10.0) {
        gTimeOffsetMs = 0;
        snprintf(gSyncText, sizeof(gSyncText), "SYNC: LOCAL");
        gLoadActive = false;
        gLoadDismissTs = ts;
    }
}

/* ------------------------------------------------------------------ */
/*  main                                                                */
/* ------------------------------------------------------------------ */
int main(int argc, char **argv)
{
    (void)argc; (void)argv;

    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(8192);
    C2D_Prepare();
    osSetSpeedupEnable(true);

    gTop = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    gBot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    initText();
    initLayout();
    audioInit();
    mkdir("sdmc:/3ds", 0777);
    mkdir(SAVE_DIR, 0777);

    const u64 startMs = osGetTime();
    startSync();
    restoreTimerState();

    while (aptMainLoop()) {
        double ts = (double)(osGetTime() - startMs) / 1000.0;

        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();
        u32 kUp   = hidKeysUp();

        if (kDown & KEY_START) break;

        touchPosition tp;
        memset(&tp, 0, sizeof(tp));
        gTouching = (kHeld & KEY_TOUCH) != 0;
        if (gTouching) hidTouchRead(&tp);
        gTx = tp.px;
        gTy = tp.py;

        updateLoading(ts);

        if (!gLoadActive) {
            if (gModalOpen) {
                if (kDown & KEY_TOUCH) onTouchDownModal(gTx, gTy);
                else if (gTouching) {
                    if (gDragWheel) wheelUpdate((float)gTx, (float)gTy);
                    if (gDragSlider) sliderUpdate((float)gTx);
                }
                if (kUp & KEY_TOUCH) { gDragWheel = false; gDragSlider = false; }
                if (kDown & KEY_A) applyModal();
                else if (kDown & KEY_B) closeColorModal();
                else if (kDown & KEY_L) gModalTarget = 0;
                else if (kDown & KEY_R) gModalTarget = 1;
            } else {
                if (kDown & KEY_TOUCH) onTouchDownNormal(gTx, gTy);
                if (kDown & KEY_A) { if (gTimerFocused) blurTimerInput(); toggleTimer(); }
                if (kDown & KEY_B) resetTimer();
                if (kDown & KEY_DUP)    changeTimerTime(10);
                if (kDown & KEY_DDOWN)  changeTimerTime(-10);
                if (kDown & KEY_DRIGHT) changeTimerTime(60);
                if (kDown & KEY_DLEFT)  changeTimerTime(-60);
                if (kDown & KEY_X) toggleClockMode();
                if (kDown & KEY_Y) nextFont();
                if (kDown & KEY_L) openColorModal();
                if (kDown & KEY_R) toggleTimerPanel();
            }
        }

        updateTimer();

        C2D_TextBufClear(gTextBuf);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        u32 bg = bodyBg(ts);
        C2D_TargetClear(gTop, bg);
        C2D_SceneBegin(gTop);
        renderTop(ts);
        C2D_TargetClear(gBot, bg);
        C2D_SceneBegin(gBot);
        renderBottom(ts);
        C3D_FrameEnd(0);
    }

    /* 終了処理 */
    if (gSyncThread) {
        if (gSyncState != 0) {          /* 完了済みの時だけ回収 (通信中なら放置してプロセス終了に任せる) */
            threadJoin(gSyncThread, U64_MAX);
            threadFree(gSyncThread);
        }
    }
    if (gAudioOK) {
        ndspChnWaveBufClear(0);
        ndspExit();
        linearFree(gBeepData);
    }
    C2D_TextBufDelete(gGlyphBuf);
    C2D_TextBufDelete(gTextBuf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
