/*
 * btswitch v7.17 - plugin ARK-4 (PSP 3000, mod Bluetooth interne)
 * - Interrupteur Wi-Fi : ON = son sur le Bluetooth seul, OFF = haut-parleurs (applique des le demarrage).
 * - Double appui sur NOTE : inverse le mode, puis remet l'egaliseur d'avant.
 * - Mode haut-parleurs : sortie casque coupee (accroche de sceCodecSetHeadphoneVolume, sceWM1801_Driver),
 *   jamais touchee pendant veille/reveil.
 * - Badge (icone + texte) en haut a gauche a chaque bascule et 3 s au rallumage ; XMB seulement sauf icone_jeux=1.
 * - Alerte si l'alim BT (inter 2 mm) est sur ON quand on passe en veille ou qu'on eteint avec POWER :
 *   badge clignotant (XMB) + LED Wi-Fi au meme rythme (XMB et jeu), 3 s ou jusqu'a la coupure de l'alim.
 *   Menu ARK, veille auto et redemarrages : jamais bloques.
 * - Arret propre au redemarrage du VSH (module_reboot_phase/before) ; thread en pause pendant veille/arret.
 * Historique : v7.6 couleurs, v7.6.1 reboot VSH, v7.8 arret, v7.9.4 POWER seulement, v7.9.5 rien en jeu,
 *   v7.10.1 coupure casque, v7.11.2 LED, v7.12 nettoyage,
 *   v7.13 badges style XMB, v7.13.1 fond a 90 % (pastille translucide, texte lisse en minuscules, comportement identique),
 *   v7.14 cle langue=fr/en (textes des badges ; ini neuf en anglais, langue=en),
 *   v7.15 personnalisation : theme=moderne/classique, couleur_bt/hp/alerte=<nom>, fond=50..100,
 *   v7.16 menu de reglages dans l'XMB (R + START), cle texte=1/0 (badge sans texte) ;
 *   v7.16b accroche des touches sur _sceCtrlReadBuf (la 1re version etait refusee) ;
 *   v7.16c masque des touches utilisateur (sceCtrlSetButtonMasks) ;
 *   v7.16f accroche de sceCtrlReadBufferPositive elle-meme (enchainee avec un eventuel autre plugin),
 *   la touche note ne coupe plus le son en ouvrant le menu ; menu ouvert par R + START ;
 *   v7.17 titre du menu : icone + BTSWITCH (BT en couleur) + REGLAGES discret ;
 *   O ou R + START = enregistrer et fermer.
 * Reglages : ms0:/SEPLUGINS/btswitch.ini   Journal : ms0:/SEPLUGINS/btswitch.log
 */
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspiofilemgr.h>
#include <pspinit.h>
#include <pspsdk.h>
#include <pspsysevent.h>
#include <string.h>
#include <stdio.h>

PSP_MODULE_INFO("btswitch", PSP_MODULE_KERNEL, 1, 9);

#define LOGFILE "ms0:/SEPLUGINS/btswitch.log"
#define INIFILE "ms0:/SEPLUGINS/btswitch.ini"
#define DOUBLE_WINDOW_US 450000
#define ICON_US          1000000

#define NID_PEEK_POS  0x3A622550
#define NID_ROUT_SET  0x36FD8AA9
#define NID_ROUT_GET  0x39240E7D
#define NID_WLAN_SW   0xD7763699
#define NID_IMP_GET   0x531C9778
#define NID_IMP_SET   0x810FB7FB
#define NID_SETFB     0x289D82FE   /* sceDisplaySetFrameBuf (bibliothèque utilisateur sceDisplay) */
#define IMP_EQ        0x4
#define IMP_MUTE      0x8          /* v7.16 : la touche note coupe aussi le son ; on le remet apres note + R */
#define NID_HP_EXIST  0x7E69EDA4   /* sceHprmIsHeadphoneExist : vaut 1 quand l'inter 2 mm est sur ON */
#define NID_REQ_SUSP  0xAC32C9CC   /* scePowerRequestSuspend */
#define NID_REQ_STBY  0x2B7C7CF4   /* scePowerRequestStandby (arret complet) */
#define NID_PWR_SW    0xEC0DE439   /* sceSysconGetPowerSwitch : 1 = bouton POWER tenu */
#define NID_CODEC_HPVOL 0x49C13ACF  /* sceCodecSetHeadphoneVolume (sceWM8750_Driver), uOFW 6.60 */
#define HPVOL_MUTE  (-200)           /* ramene le registre de volume casque a 0 = muet */
#define NID_LED_SET   0xEA24BE03   /* sceLedSetMode(led, mode, config) : led 1 = Wi-Fi, mode 0 = eteinte, 1 = allumee */
#define LED_WLAN      1
#define MODE_BTOFF    2            /* badge seulement : mode Bluetooth demande mais alim BT coupee */
#define ALERT_US      3000000    /* jauge de 3 s */
#define BLINK_US      250000     /* clignotement : 2 fois par seconde */

/* Modes constatés sur une PSP 3000 : 0 = casque/Bluetooth seul, 1 = haut-parleurs ajoutés */
#define MODE_BT 0
#define MODE_HP 1

unsigned int sctrlHENFindFunction(const char *mod, const char *lib, unsigned int nid);
void sctrlHENPatchSyscall(void *addr, void *newaddr);
void sctrlFlushCache(void);

static int (*peekPos)(SceCtrlData *, int);
static int (*routSet)(int);
static int (*routGet)(void);
static int (*wlanSw)(void);
static int (*impGet)(int);
static int (*impSet)(int, int);
static int (*setFbOrig)(void *, int, int, int);

static int cfgWlan = 1, cfgDouble = 1, cfgIcone = 1, cfgIconeJeux = 0, cfgAlerte = 1, cfgCouleur = 1, cfgLed = 1;
static int cfgEn = 0;   /* v7.14 : 0 = textes en francais, 1 = en anglais (cle langue=fr/en) */
/* v7.15 : personnalisation ; v7.16 : couleurs gardees par numero (menu) */
static int cfgClassic = 0;                 /* theme=classique : badges de la v7.12 (fond opaque, police 8x8) */
static int cfgTexte = 1;                   /* v7.16 : 0 = badge sans texte (icone seule) */
static int colBtI = 0, colHpI = 1, colWarnI = 2;
static int cfgFond = 90;                   /* opacite de la pastille, 50..100 % */

#define NCOLS 8
static const struct { const char *fr, *en, *frD, *enD; unsigned int c; } COLS[NCOLS] = {
    { "bleu", "blue", "Bleu", "Blue", 0xFFFFBE78 }, { "vert", "green", "Vert", "Green", 0xFF6EDC6E },
    { "orange", "orange", "Orange", "Orange", 0xFF00AAFF }, { "rouge", "red", "Rouge", "Red", 0xFF4646EB },
    { "violet", "purple", "Violet", "Purple", 0xFFFF82B4 }, { "cyan", "cyan", "Cyan", "Cyan", 0xFFE6DC50 },
    { "rose", "pink", "Rose", "Pink", 0xFFBE78FF }, { "blanc", "white", "Blanc", "White", 0xFFFFFFFF } };
#define colBt   (COLS[colBtI].c)
#define colHp   (COLS[colHpI].c)
#define colWarn (COLS[colWarnI].c)

/* lit un nom de couleur (fr ou en) ; garde la valeur actuelle si inconnu */
static void parseColour(const char *v, int *dst)
{
    char w[12]; int n = 0;
    while (n < 11 && v[n] && v[n] != '\r' && v[n] != ' ' && v[n] != ';') { char c = v[n]; w[n++] = (c >= 'A' && c <= 'Z') ? c + 32 : c; }
    w[n] = 0;
    for (int i = 0; i < NCOLS; i++)
        if (!strcmp(w, COLS[i].fr) || !strcmp(w, COLS[i].en)) { *dst = i; return; }
}
static int (*hpExist)(void);
static int (*reqSuspend)(void);
static int (*reqStandby)(void);
static int (*pwrSw)(void);
static int (*ledSet)(int, int, void *);
static int ledOn = 0;   /* etat impose par le plugin pendant l'alerte */
static int isVsh = 0;

static void logTrimIfBig(void)
{
    /* garde le journal petit : au demarrage de l'XMB, on le vide s'il depasse 16 Ko */
    SceUID fd = sceIoOpen(LOGFILE, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    SceOff sz = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoClose(fd);
    if (sz > 8 * 1024) { fd = sceIoOpen(LOGFILE, PSP_O_WRONLY | PSP_O_TRUNC, 0777); if (fd >= 0) sceIoClose(fd); }
}

static void logline(const char *s)
{
    SceUID fd = sceIoOpen(LOGFILE, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd >= 0) { sceIoWrite(fd, s, strlen(s)); sceIoClose(fd); }
}

/* v7.16 : ecrit l'ini complet avec les reglages actuels (commentaires dans la langue choisie) */
static void writeConfig(void)
{
    static const char *const defEn =
        "; btswitch v7.17 settings (1 = on, 0 = off) - also editable with the menu: R + START in the XMB\r\n"
        "; langue     : en = English, fr = francais\r\n"
        "langue=%s\r\n"
        "; wlan       : the Wi-Fi switch picks the output (ON = Bluetooth, OFF = speakers)\r\n"
        "wlan=%d\r\n"
        "; double     : double press on the note button toggles the output\r\n"
        "double=%d\r\n"
        "; icone      : badge in the corner on every switch (XMB)\r\n"
        "icone=%d\r\n"
        "; icone_jeux : badge in games too\r\n"
        "icone_jeux=%d\r\n"
        "; alerte     : warning for 3 s at power-off (POWER) if the Bluetooth module is still powered\r\n"
        "alerte=%d\r\n"
        "; couleur    : 1 = coloured icon, 0 = white\r\n"
        "couleur=%d\r\n"
        "; led        : 1 = the Wi-Fi LED blinks during the warning, 0 = no\r\n"
        "led=%d\r\n"
        "; theme      : moderne = rounded translucent badge, classique = v7.12 badges (opaque, pixel font)\r\n"
        "theme=%s\r\n"
        "; texte      : 1 = icon + text, 0 = icon only\r\n"
        "texte=%d\r\n"
        "; couleur_bt / couleur_hp / couleur_alerte : blue, green, orange, red, purple, cyan, pink, white\r\n"
        "couleur_bt=%s\r\n"
        "couleur_hp=%s\r\n"
        "couleur_alerte=%s\r\n"
        "; fond       : badge background opacity, 50 to 100 (moderne theme)\r\n"
        "fond=%d\r\n";
    static const char *const defFr =
        "; reglages btswitch v7.17 (1 = oui, 0 = non) - aussi modifiables avec le menu : R + START dans l'XMB\r\n"
        "; langue     : fr = francais, en = English\r\n"
        "langue=%s\r\n"
        "; wlan       : l'inter Wi-Fi choisit la sortie (ON = Bluetooth, OFF = haut-parleurs)\r\n"
        "wlan=%d\r\n"
        "; double     : double appui sur la touche note pour basculer\r\n"
        "double=%d\r\n"
        "; icone      : badge dans le coin a chaque bascule (XMB)\r\n"
        "icone=%d\r\n"
        "; icone_jeux : badge aussi en jeu\r\n"
        "icone_jeux=%d\r\n"
        "; alerte     : alerte de 3 s a l'extinction (POWER) si le module Bluetooth est encore alimente\r\n"
        "alerte=%d\r\n"
        "; couleur    : 1 = icone en couleur, 0 = blanche\r\n"
        "couleur=%d\r\n"
        "; led        : 1 = la LED Wi-Fi clignote pendant l'alerte, 0 = non\r\n"
        "led=%d\r\n"
        "; theme      : moderne = pastille translucide arrondie, classique = badges de la v7.12\r\n"
        "theme=%s\r\n"
        "; texte      : 1 = icone + texte, 0 = icone seule\r\n"
        "texte=%d\r\n"
        "; couleur_bt / couleur_hp / couleur_alerte : bleu, vert, orange, rouge, violet, cyan, rose, blanc\r\n"
        "couleur_bt=%s\r\n"
        "couleur_hp=%s\r\n"
        "couleur_alerte=%s\r\n"
        "; fond       : opacite du fond du badge, 50 a 100 (theme moderne)\r\n"
        "fond=%d\r\n";
    static char out[2200];   /* statique : pile du thread limitee a 8 Ko */
    snprintf(out, sizeof(out), cfgEn ? defEn : defFr, cfgEn ? "en" : "fr", cfgWlan, cfgDouble, cfgIcone, cfgIconeJeux,
             cfgAlerte, cfgCouleur, cfgLed, cfgClassic ? "classique" : "moderne", cfgTexte,
             cfgEn ? COLS[colBtI].en : COLS[colBtI].fr, cfgEn ? COLS[colHpI].en : COLS[colHpI].fr,
             cfgEn ? COLS[colWarnI].en : COLS[colWarnI].fr, cfgFond);
    SceUID fd = sceIoOpen(INIFILE, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0) { sceIoWrite(fd, out, strlen(out)); sceIoClose(fd); }
}

static void loadConfig(void)
{
    static char buf[2200];   /* v7.16 : 2,2 Ko (ini complet ~1,7 Ko) ; v7.11.2 : 640 octets coupait la fin (led=) */
    SceUID fd = sceIoOpen(INIFILE, PSP_O_RDONLY, 0);
    if (fd >= 0) {
        int n = sceIoRead(fd, buf, sizeof(buf) - 1);
        sceIoClose(fd);
        buf[n > 0 ? n : 0] = 0;
        int isV7 = (n > 0 && strstr(buf, "couleur") != NULL);
        if (n > 0) {
            buf[n] = 0;
            char *p = buf;
            while (*p) {
                char *line = p;
                while (*p && *p != '\n') p++;
                if (*p) *p++ = 0;
                if (line[0] == ';') continue;
                char *eq = strchr(line, '=');
                if (!eq) continue;
                int v = (eq[1] == '1');
                if (!strncmp(line, "langue", 6)) { cfgEn = (eq[1] == 'e' || eq[1] == 'E'); continue; }
                if (!strncmp(line, "theme", 5)) { cfgClassic = (eq[1] == 'c' || eq[1] == 'C'); continue; }   /* moderne (ou pastille) sinon */
                if (!strncmp(line, "texte", 5)) { cfgTexte = v; continue; }
                if (!strncmp(line, "couleur_bt", 10)) { parseColour(eq + 1, &colBtI); continue; }
                if (!strncmp(line, "couleur_hp", 10)) { parseColour(eq + 1, &colHpI); continue; }
                if (!strncmp(line, "couleur_alerte", 14)) { parseColour(eq + 1, &colWarnI); continue; }
                if (!strncmp(line, "fond", 4)) {
                    int f = 0; const char *q = eq + 1;
                    while (*q >= '0' && *q <= '9') f = f * 10 + (*q++ - '0');
                    if (q != eq + 1) cfgFond = f < 50 ? 50 : (f > 100 ? 100 : f);
                    continue;
                }
                if (!strncmp(line, "icone_jeux", 10)) cfgIconeJeux = v;
                else if (!strncmp(line, "icone", 5)) cfgIcone = v;
                else if (!strncmp(line, "wlan", 4)) cfgWlan = v;
                else if (!strncmp(line, "double", 6)) cfgDouble = v;
                else if (!strncmp(line, "alerte", 6)) cfgAlerte = v;
                else if (!strncmp(line, "couleur", 7)) cfgCouleur = v;
                else if (!strncmp(line, "led", 3)) cfgLed = v;
            }
            if (isV7) return;
        }
    }
    /* absent ou ancien format : ini complet par defaut (en gardant les choix v6) ; un ini neuf est en anglais */
    cfgEn = 1;
    writeConfig();
}

/* ---------------- icône ---------------- */
#include "badges.h"

/* v7.15 theme classique = badges de la v7.12 (icone 14x10 en pixels, police 8x8 de pspdebug, fond opaque) */
extern unsigned char msx[];
static const char *ART_HP[10] = {
    "....######....", "..##......##..", ".#..........#.", "#............#", "#............#",
    "#............#", "###........###", "###........###", "###........###", ".##........##." };
static const char *ART_HPOFF[10] = {
    "..XX######....", "..#XX.....##..", ".#..XX......#.", "#....XX......#", "#.....XX.....#",
    "#......XX....#", "###.....XX.###", "###......XX###", "###.......XX##", ".##........XX." };
static const char *ART_SPK[10] = {
    "......#.......", "....###...#...", "..#####....#..", "#######..#..#.", "#######...#.#.",
    "#######...#.#.", "#######..#..#.", "..#####....#..", "....###...#...", "......#......." };
static const char *ART_WARN[10] = {
    "......##......", ".....####.....", ".....#..#.....", "....##..##....", "....#.##.#....",
    "...##.##.##...", "...#..##..#...", "..##......##..", "..#...##...#..", "##############" };

static volatile int stopReq = 0;      /* demande d'arret propre (module_stop) */
static volatile int alertActive = 0, alertKind = 0;   /* 0 = veille, 1 = arret complet */
static volatile int pwrHeld = 0; static volatile unsigned int pwrSince = 0;   /* bouton POWER, lu par le thread */
static volatile int sysPaused = 0; static volatile unsigned int pausedAt = 0;  /* veille/arret en cours : le thread ne touche plus a rien */
static volatile int hpCached = -1;   /* lu par le thread : le gestionnaire de veille tourne interruptions coupees, il ne doit rien appeler */
static volatile unsigned int alertStart = 0, allowUntil = 0;
static volatile int iconMode = -1;
static volatile unsigned int iconUntil = 0, iconStart = 0;


/* couleurs au format PSP 32 bits (0xAABBGGRR) */
#define C_WHITE  0xFFFFFFFF
#define C_BLACK  0xFF000000
#define C_BLUE   0xFFFFAA50   /* R80  G170 B255 */
#define C_GREEN  0xFF6EDC6E   /* R110 G220 B110 */
#define C_ORANGE 0xFF00AAFF   /* R255 G170 B0   */
#define C_GREY   0xFF969696   /* R150 G150 B150 */
#define C_RED    0xFF3C3CEB   /* R235 G60  B60  */

static unsigned short to16(unsigned int c, int fmt)
{
    unsigned int r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    if (fmt == 0) return (r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11);
    if (fmt == 1) return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | 0x8000;
    return (r >> 4) | ((g >> 4) << 4) | ((b >> 4) << 8) | 0xF000;
}

/* v7.13 : badge style XMB = pastille noire translucide aux coins ronds, icone en couleur, texte lisse
   (textes et icones pre-dessines dans badges.h), melange avec l'image du dessous. */
static void rd(unsigned int base, int idx, int fmt, int *r, int *g, int *b)
{
    if (fmt == 3) { unsigned int v = ((unsigned int *)base)[idx]; *r = v & 0xFF; *g = (v >> 8) & 0xFF; *b = (v >> 16) & 0xFF; return; }
    unsigned int v = ((unsigned short *)base)[idx];
    if (fmt == 0) { *r = (v & 31) << 3; *g = ((v >> 5) & 63) << 2; *b = ((v >> 11) & 31) << 3; }
    else if (fmt == 1) { *r = (v & 31) << 3; *g = ((v >> 5) & 31) << 3; *b = ((v >> 10) & 31) << 3; }
    else { *r = (v & 15) << 4; *g = ((v >> 4) & 15) << 4; *b = ((v >> 8) & 15) << 4; }
}
static void wr(unsigned int base, int idx, int fmt, int r, int g, int b)
{
    unsigned int c = 0xFF000000 | (b << 16) | (g << 8) | r;
    if (fmt == 3) ((unsigned int *)base)[idx] = c; else ((unsigned short *)base)[idx] = to16(c, fmt);
}
/* melange la couleur c (0xAABBGGRR, alpha ignore) avec le pixel, opacite a = 0..255 */
static void mix(unsigned int base, int idx, int fmt, unsigned int c, int a)
{
    if (a <= 0) return;
    int r, g, b; rd(base, idx, fmt, &r, &g, &b);
    int cr = c & 0xFF, cg = (c >> 8) & 0xFF, cb = (c >> 16) & 0xFF;
    if (a >= 255) { wr(base, idx, fmt, cr, cg, cb); return; }
    wr(base, idx, fmt, r + (((cr - r) * a) >> 8), g + (((cg - g) * a) >> 8), b + (((cb - b) * a) >> 8));
}
#define B_BT 0
#define B_HP 1
#define B_OFF 2
#define B_WARN 3
static void drawClassic(void *top, int bw, int fmt, int which, int barPermil, unsigned int accent)
{
    static const char *const TXT[2][4] = {
        { "BLUETOOTH", "HAUT-PARLEURS", "BT ETEINT - ALLUMER LE MODULE", "BLUETOOTH ALIMENTE" },
        { "BLUETOOTH", "SPEAKERS", "BT OFF - TURN THE MODULE ON", "BLUETOOTH POWERED" } };
    const char **art = which == B_BT ? ART_HP : which == B_HP ? ART_SPK : which == B_OFF ? ART_HPOFF : ART_WARN;
    const char *txt = TXT[cfgEn ? 1 : 0][which];
    const int AW = 14, AH = 10, P = 4, GAP = 6, X0 = 8, Y0 = 8;
    int len = cfgTexte ? strlen(txt) : 0;
    int W = len ? P + AW + GAP + len * 8 + P : P + AW + P, H = P + AH + P;
    int HB = (barPermil >= 0) ? H + 3 : H;
    int barW = W * barPermil / 1000;
    unsigned int pal[4] = { C_BLACK, accent, C_WHITE, cfgCouleur ? C_RED : C_WHITE };
    unsigned short pal16[4];
    if (fmt != 3) for (int i = 0; i < 4; i++) pal16[i] = to16(pal[i], fmt);
    unsigned int base = ((unsigned int)top) | 0x40000000;
    for (int y = 0; y < HB; y++) {
        int off = (Y0 + y) * bw + X0;
        int ay = y - P, ty = y - P - 1;
        for (int x = 0; x < W; x++) {
            int k = 0;
            if (y < H) {
                int ax = x - P;
                if (ax >= 0 && ax < AW && ay >= 0 && ay < AH) { char c = art[ay][ax]; if (c == '#') k = 1; else if (c == 'X') k = 3; }
                int tx = x - (P + AW + GAP);
                if (tx >= 0 && tx < len * 8 && ty >= 0 && ty < 8 &&
                    (msx[(unsigned char)txt[tx >> 3] * 8 + ty] & (0x80 >> (tx & 7)))) k = 2;
            } else if (x < barW) k = 1;
            if (fmt == 3) ((unsigned int *)base)[off + x] = pal[k];
            else ((unsigned short *)base)[off + x] = pal16[k];
        }
    }
}

static void drawBadge(void *top, int bw, int fmt, int which, int barPermil, unsigned int accent)
{
    if (cfgClassic) { drawClassic(top, bw, fmt, which, barPermil, accent); return; }
    const int fondA = cfgFond * 255 / 100;
    const unsigned int *ico; const unsigned char *txt; int tw;
    switch (which) {
        case B_BT:  ico = ICO_BT;  txt = cfgEn ? TXT_BT_EN : TXT_BT;  tw = cfgEn ? TXTW_BT_EN : TXTW_BT;  break;
        case B_HP:  ico = ICO_HP;  txt = cfgEn ? TXT_HP_EN : TXT_HP;  tw = cfgEn ? TXTW_HP_EN : TXTW_HP;  break;
        case B_OFF: ico = ICO_OFF; txt = cfgEn ? TXT_OFF_EN : TXT_OFF; tw = cfgEn ? TXTW_OFF_EN : TXTW_OFF; break;
        default:    ico = ICO_WARN; txt = cfgEn ? TXT_WARN_EN : TXT_WARN; tw = cfgEn ? TXTW_WARN_EN : TXTW_WARN; break;
    }
    const int X0 = 10, Y0 = 8, H = BADGE_H, R = 11, IX = 9, IY = 5, TX = 26, TY = 3;
    if (!cfgTexte) tw = 0;                                  /* v7.16 : icone seule */
    int W = cfgTexte ? TX + tw + 10 : 30;
    unsigned int base = ((unsigned int)top) | 0x40000000;   /* acces non cache */
    for (int y = 0; y < H; y++) {
        int row = (Y0 + y) * bw + X0;
        for (int x = 0; x < W; x++) {
            int idx = row + x;
            /* 1. fond : pastille noire a 90 %, coins ronds lisses */
            int cov = 255;
            if (x < R) cov = BADGE_CAP[y][x];
            else if (x >= W - R) cov = BADGE_CAP[y][W - 1 - x];
            if (cov == 0) continue;
            mix(base, idx, fmt, 0xFF000000, (fondA * cov) >> 8);
            /* 2. icone (couleurs pre-calculees ; blanche si couleur=0) */
            int ix = x - IX, iy = y - IY;
            if (ix >= 0 && ix < BADGE_IS && iy >= 0 && iy < BADGE_IS) {
                unsigned int p = ico[iy * BADGE_IS + ix];
                int a = p >> 24;
                if (a) {
                    unsigned int c = p;
                    if (which != B_OFF) {   /* v7.15 : icone blanche teintee par la couleur choisie (traits sombres gardes) */
                        c = ((((p & 0xFF) * (accent & 0xFF)) / 255))
                          | ((((p >> 8) & 0xFF) * ((accent >> 8) & 0xFF) / 255) << 8)
                          | ((((p >> 16) & 0xFF) * ((accent >> 16) & 0xFF) / 255) << 16);
                    } else if (!cfgCouleur && ((p & 0xFF) + ((p >> 8) & 0xFF) + ((p >> 16) & 0xFF)) >= 200) c = C_WHITE;
                    mix(base, idx, fmt, c, a);
                }
            }
            /* 3. texte blanc lisse (masque 4 bits) */
            int tx = x - TX, ty = y - TY;
            if (tx >= 0 && tx < tw && ty >= 0 && ty < BADGE_TH) {
                int k = ty * tw + tx;
                int a4 = (txt[k >> 1] >> ((k & 1) * 4)) & 15;
                if (a4) mix(base, idx, fmt, C_WHITE, a4 * 17);
            }
            /* 4. jauge de l'alerte : trait fin de 2 lignes sous le texte */
            if (barPermil >= 0 && (y == 19 || y == 20) && x >= 10 && x < 10 + (W - 20) * barPermil / 1000)
                mix(base, idx, fmt, accent, 255);
        }
    }
}


/* ---------------- v7.16 : menu de reglages (XMB, R + START) ---------------- */
#include "menufont.h"
#define MENU_ROWS 12
static volatile int menuOpen = 0, menuSel = 0, menuBlock = 0;
static const char *const MLAB[2][MENU_ROWS] = {
    { "Langue", "Th" "\x81" "me", "Texte du badge", "Couleur Bluetooth", "Couleur haut-parleurs", "Couleur alerte", "Opacit" "\x80" " du fond", "Bascule bouton Wi-Fi", "Bascule double " "\x8C", "Badge en jeu", "Alerte extinction", "LED Wi-Fi pendant l'alerte" },
    { "Language", "Theme", "Badge text", "Bluetooth colour", "Speakers colour", "Warning colour", "Background opacity", "Wi-Fi switch toggle", "Double " "\x8C" " toggle", "Badge in games", "Power-off warning", "Wi-Fi LED on warning" } };
static const char *const MTITLE[2] = { "R" "\x8D" "GLAGES", "SETTINGS" };
static const char *const MFOOT[2] = { "\x86" "\x87" " " "\x88" "\x89" " r" "\x80" "gler      " "\x8A" " enregistrer", "\x86" "\x87" " " "\x88" "\x89" " adjust      " "\x8A" " save" };
static const char *const MYES[2][2] = { { "Non", "Oui" }, { "No", "Yes" } };
static const char *const MTHEME[2][2] = { { "Moderne", "Classique" }, { "Modern", "Classic" } };
static const char *const MLANG[2] = { "Fran" "\x82" "ais", "English" };

static int mfIdx(unsigned char c)
{
    if (c >= 32 && c < 127) return c - 32;
    if (c >= 0x80 && c < 0x80 + (MF_N - 95)) return 95 + (c - 0x80);
    return -1;
}
static int mfWidth(const char *s)
{
    int w = 0;
    for (; *s; s++) { int i = mfIdx((unsigned char)*s); if (i >= 0) w += MF_ADV[i]; }
    return w;
}
static void mfDraw(unsigned int base, int bw, int fmt, int x, int y, const char *s, unsigned int col, int alpha)
{
    for (; *s; s++) {
        int i = mfIdx((unsigned char)*s);
        if (i < 0) continue;
        const unsigned char *d = MF_DATA + MF_OFF[i];
        int w = MF_W[i];
        for (int ty = 0; ty < MF_TH; ty++)
            for (int tx = 0; tx < w; tx++) {
                int k = ty * w + tx;
                int a4 = (d[k >> 1] >> ((k & 1) * 4)) & 15;
                if (a4 && x + tx < 480) mix(base, (y + ty) * bw + x + tx, fmt, col, (a4 * 17 * alpha) >> 8);
            }
        x += MF_ADV[i];
    }
}
/* rectangle aux coins ronds, melange a l'opacite a (0..255) */
static void mfRect(unsigned int base, int bw, int fmt, int x0, int y0, int w, int h, int r, unsigned int col, int a)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int cx = x < r ? r - x : (x >= w - r ? x - (w - 1 - r) : 0);
            int cy = y < r ? r - y : (y >= h - r ? y - (h - 1 - r) : 0);
            int d2 = cx * cx + cy * cy, aa = a;
            if (cx && cy) { if (d2 > r * r) continue; if (d2 > (r - 1) * (r - 1)) aa = a / 2; }
            mix(base, (y0 + y) * bw + x0 + x, fmt, col, aa);
        }
}
static void mfDot(unsigned int base, int bw, int fmt, int cx, int cy, unsigned int col)
{
    for (int y = -5; y <= 5; y++)
        for (int x = -5; x <= 5; x++) {
            int d2 = x * x + y * y;
            if (d2 <= 16) mix(base, (cy + y) * bw + cx + x, fmt, col, 255);
            else if (d2 <= 24) mix(base, (cy + y) * bw + cx + x, fmt, col, 128);
        }
}
static void menuValue(int row, char *out, int *colI)
{
    int L = cfgEn ? 1 : 0;
    *colI = -1;
    switch (row) {
        case 0: strcpy(out, MLANG[cfgEn ? 1 : 0]); break;
        case 1: strcpy(out, MTHEME[L][cfgClassic]); break;
        case 2: strcpy(out, MYES[L][cfgTexte]); break;
        case 3: *colI = colBtI;   strcpy(out, L ? COLS[colBtI].enD : COLS[colBtI].frD); break;
        case 4: *colI = colHpI;   strcpy(out, L ? COLS[colHpI].enD : COLS[colHpI].frD); break;
        case 5: *colI = colWarnI; strcpy(out, L ? COLS[colWarnI].enD : COLS[colWarnI].frD); break;
        case 6: snprintf(out, 16, "%d %%", cfgFond); break;
        case 7: strcpy(out, MYES[L][cfgWlan]); break;
        case 8: strcpy(out, MYES[L][cfgDouble]); break;
        case 9: strcpy(out, MYES[L][cfgIconeJeux]); break;
        case 10: strcpy(out, MYES[L][cfgAlerte]); break;
        default: strcpy(out, MYES[L][cfgLed]); break;
    }
}
static void drawMenu(void *top, int bw, int fmt)
{
    const int PW = 262, RH = 17, X0 = 480 - PW - 8, Y0 = 6, PH = 34 + MENU_ROWS * RH + 20;
    int L = cfgEn ? 1 : 0;
    unsigned int base = ((unsigned int)top) | 0x40000000;
    mfRect(base, bw, fmt, X0, Y0, PW, PH, 10, C_BLACK, 215);
    /* v7.17 : titre = icone casque + "BT" en couleur + "SWITCH", "REGLAGES" discret a droite */
    unsigned int acc = cfgCouleur ? colBt : C_WHITE;
    for (int iy = 0; iy < BADGE_IS; iy++)
        for (int ix = 0; ix < BADGE_IS; ix++) {
            unsigned int p = ICO_BT[iy * BADGE_IS + ix];
            int a = p >> 24;
            if (a) mix(base, (Y0 + 9 + iy) * bw + X0 + 14 + ix, fmt, acc, a);
        }
    mfDraw(base, bw, fmt, X0 + 32, Y0 + 7, "BT", acc, 255);
    mfDraw(base, bw, fmt, X0 + 32 + mfWidth("BT"), Y0 + 7, "SWITCH", C_WHITE, 255);
    mfDraw(base, bw, fmt, X0 + PW - 14 - mfWidth(MTITLE[L]), Y0 + 7, MTITLE[L], C_WHITE, 140);
    for (int x = X0 + 12; x < X0 + PW - 12; x++) mix(base, (Y0 + 28) * bw + x, fmt, C_WHITE, 60);
    char v[24];
    for (int i = 0; i < MENU_ROWS; i++) {
        int yc = Y0 + 40 + i * RH;           /* centre de la ligne */
        int sel = (i == menuSel);
        if (sel) mfRect(base, bw, fmt, X0 + 8, yc - 8, PW - 16, 16, 5, C_WHITE, 40);
        mfDraw(base, bw, fmt, X0 + 16, yc - 8, MLAB[L][i], C_WHITE, sel ? 255 : 200);
        int colI;
        menuValue(i, v, &colI);
        int vx = X0 + PW - 16;
        int w = mfWidth(v);
        if (sel) {
            int wa = mfWidth("\x85");
            mfDraw(base, bw, fmt, vx - wa, yc - 8, "\x85", C_WHITE, 255);
            vx -= wa + 6;
        }
        mfDraw(base, bw, fmt, vx - w, yc - 8, v, C_WHITE, 255);
        vx -= w;
        if (sel) { int wa = mfWidth("\x84"); vx -= wa + 6; mfDraw(base, bw, fmt, vx, yc - 8, "\x84", C_WHITE, 255); }
        if (colI >= 0) mfDot(base, bw, fmt, vx - 9, yc, COLS[colI].c);
    }
    int fw = mfWidth(MFOOT[L]);
    mfDraw(base, bw, fmt, X0 + (PW - fw) / 2, Y0 + PH - 19, MFOOT[L], C_WHITE, 170);
}

/* remplace l'appel système sceDisplaySetFrameBuf : on dessine dans l'image qui va être affichée */
static int setFbHook(void *top, int bw, int fmt, int sync)
{
    if (iconMode >= 0 || alertActive || menuOpen) {
        unsigned int k1 = pspSdkSetK1(0);
        unsigned int now = sceKernelGetSystemTimeLow();
        unsigned int a = (unsigned int)top & 0x1FFFFFFF;
        int okFb = top && ((a >= 0x04000000 && a < 0x04200000) || (a >= 0x08800000 && a < 0x0A000000))
                   && bw >= 480 && bw <= 1024 && fmt >= 0 && fmt <= 3;
        if (alertActive) {
            int left = (int)(alertStart + ALERT_US - now);
            if (left < 0) left = 0;
            int visible = (((now - alertStart) / BLINK_US) % 2) == 0;
            if (okFb && visible && isVsh) drawBadge(top, bw, fmt, B_WARN, left / (ALERT_US / 1000), cfgCouleur ? colWarn : C_WHITE);
        } else if ((int)(iconUntil - now) > 0) {
            if (okFb) {
                if (iconMode == MODE_BT)
                    drawBadge(top, bw, fmt, B_BT, -1, cfgCouleur ? colBt : C_WHITE);
                else if (iconMode == MODE_BTOFF) {
                    if ((((now - iconStart) / BLINK_US) % 2) == 0)   /* clignote comme l'alerte */
                        drawBadge(top, bw, fmt, B_OFF, -1, cfgCouleur ? C_GREY : C_WHITE);
                }
                else
                    drawBadge(top, bw, fmt, B_HP, -1, cfgCouleur ? colHp : C_WHITE);
            }
        } else {
            iconMode = -1;
        }
        if (menuOpen && okFb && isVsh) {
            drawMenu(top, bw, fmt);
            /* apercu du badge pendant le reglage de l'apparence */
            if (!alertActive && (int)(iconUntil - now) <= 0 && menuSel >= 1 && menuSel <= 6) {
                int w = menuSel == 4 ? B_HP : menuSel == 5 ? B_WARN : B_BT;
                drawBadge(top, bw, fmt, w, -1, !cfgCouleur ? C_WHITE : w == B_HP ? colHp : w == B_WARN ? colWarn : colBt);
            }
        }
        pspSdkSetK1(k1);
    }
    return setFbOrig(top, bw, fmt, sync);
}

static void iconShow(int mode)
{
    if (!setFbOrig || !cfgIcone) return;   /* v7.16 : le crochet est aussi pose pour le menu */
    iconStart = sceKernelGetSystemTimeLow();
    iconUntil = iconStart + (mode == MODE_BTOFF ? 2 * ICON_US : ICON_US);   /* message long : 2 s */
    iconMode = mode;
}

/* ---------------- routage ---------------- */
static int desired = -1;

static void setMode(int want, const char *why, int show)
{
    char buf[64];
    int r = (routGet() == want) ? 0 : routSet(want);
    desired = want;
    snprintf(buf, sizeof(buf), "%s -> %s%s\n", why, want == MODE_BT ? "BT" : "HP", r < 0 ? " (erreur)" : "");
    logline(buf);
    if (show) iconShow(want == MODE_BT && hpCached == 0 ? MODE_BTOFF : want);
}

/* Accroche directement le debut de sceDisplaySetFrameBuf (attrape tous les appelants, XMB compris).
 * Securite : on refuse si l'une des 2 premieres instructions est un saut ou un branchement. */
static unsigned int tramp[4];
static unsigned int hookI0, hookI1, hookAddr;
static int hookState = 0; /* 0 = non pose, 1 = pose, -1 = refuse */

static int isBranch(unsigned int i)
{
    unsigned int op = i >> 26;
    if (op == 0) { unsigned int f = i & 0x3F; return f == 0x08 || f == 0x09; }  /* jr, jalr */
    return op == 0x01 || op == 0x02 || op == 0x03 || (op >= 0x04 && op <= 0x07) || (op >= 0x14 && op <= 0x17);
}

static void hookDisplay(void)
{
    unsigned int a = sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", NID_SETFB);
    if (!a) { hookState = -1; return; }
    hookAddr = a;
    hookI0 = _lw(a); hookI1 = _lw(a + 4);
    if (isBranch(hookI0) || isBranch(hookI1)) { hookState = -1; return; }
    tramp[0] = hookI0;
    tramp[1] = hookI1;
    tramp[2] = 0x08000000 | (((a + 8) >> 2) & 0x03FFFFFF);   /* j a+8 */
    tramp[3] = 0;                                            /* nop */
    setFbOrig = (void *)tramp;
    sctrlFlushCache();
    _sw(0x08000000 | ((((unsigned int)setFbHook) >> 2) & 0x03FFFFFF), a);  /* j setFbHook */
    _sw(0, a + 4);                                                          /* nop */
    sctrlFlushCache();
    hookState = 1;
}

/* ---------------- v7.10 : coupure de la sortie casque en mode haut-parleurs ----------------
 * On accroche sceCodecSetHeadphoneVolume : tant que hpMute vaut 1, toute demande du systeme
 * (changement de volume, routage, reveil) est remplacee par "muet". On retient la derniere valeur
 * demandee pour la remettre quand on repasse en Bluetooth. */
static unsigned int ctramp[4];
static unsigned int cI0, cI1, cAddr;
static int codecState = 0;                 /* 0 = non pose, 1 = pose, -1 = refuse, -2 = introuvable */
static int (*codecOrig)(int);
static volatile int hpMute = 0, hpMuteApplied = 0;
static volatile int lastHpVol = 0, haveHpVol = 0;

static int codecHook(int vol)
{
    lastHpVol = vol; haveHpVol = 1;
    return codecOrig((hpMute && !sysPaused) ? HPVOL_MUTE : vol);   /* v7.10.1 : on ne touche a rien pendant veille/reveil */
}


static void hookCodec(void)
{
    unsigned int a = sctrlHENFindFunction("sceWM1801_Driver", "sceCodec_driver", NID_CODEC_HPVOL);   /* PSP 3000 */
    if (!a) a = sctrlHENFindFunction("sceWM8750_Driver", "sceCodec_driver", NID_CODEC_HPVOL);         /* PSP 1000/2000 */
    if (!a) { codecState = -2; return; }
    cAddr = a;
    cI0 = _lw(a); cI1 = _lw(a + 4);
    if (isBranch(cI0) || isBranch(cI1)) { codecState = -1; return; }
    ctramp[0] = cI0;
    ctramp[1] = cI1;
    ctramp[2] = 0x08000000 | (((a + 8) >> 2) & 0x03FFFFFF);
    ctramp[3] = 0;
    codecOrig = (void *)ctramp;
    sctrlFlushCache();
    _sw(0x08000000 | ((((unsigned int)codecHook) >> 2) & 0x03FFFFFF), a);
    _sw(0, a + 4);
    sctrlFlushCache();
    codecState = 1;
}

/* v7.16f : on accroche directement sceCtrlReadBufferPositive(pad, n) : c'est par elle que l'XMB lit
 * les touches (diag : 60 appels/s, a0 = tampon, a1 = 1). Ses premieres instructions peuvent deja etre
 * un saut pose par un autre plugin (ici "j 0x8806B854 ; nop") : le trampoline sait reprendre ce saut,
 * les deux accroches s'enchainent. Pendant le menu, les autres threads recoivent des touches vides. */
#define NID_READ_POS 0x1F803938
/* v7.16c : sceCtrlSetButtonMasks (sceCtrl_driver, 0x7CA723DC -> 0xF8346777 en 6.60, table ARK nid_660_data.c).
 * Masque 0xFFFF mode 1 = les applications en mode utilisateur (l'XMB) ne voient plus les touches,
 * lectures ET "latch" ; notre thread (mode noyau) voit toujours les vraies touches. */
static int (*setBtnMask)(unsigned int, unsigned int);
static int maskOn = 0;
static int maskRet = 0x7777;
static void menuMask(int on)
{
    if (!setBtnMask || on == maskOn) return;
    int r = setBtnMask(0xFFFF, on ? 1 : 0);
    if (on) maskRet = r;
    maskOn = on;
}
static unsigned int rtramp[8];
static unsigned int rI0, rI1, rAddr;
static int ctrlState = 0;                  /* 0 = non pose, 1 = pose, -1..-4 = refuse (raison) */
static int (*readOrig)(SceCtrlData *, int);
static SceUID mainThid = -1;
static int readHook(SceCtrlData *pad, int n)
{
    int r = readOrig(pad, n);
    if ((menuOpen || menuBlock) && r > 0 && pad && sceKernelGetThreadId() != mainThid) {
        for (int i = 0; i < r && i < 64; i++) { pad[i].Buttons = 0; pad[i].Lx = 128; pad[i].Ly = 128; }
    }
    return r;
}
/* branchement conditionnel simple (beq, bne, blez, bgtz, versions "likely", bltz/bgez[l]) ? */
static int isCondBranch(unsigned int i)
{
    unsigned int op = i >> 26;
    if ((op >= 0x04 && op <= 0x07) || (op >= 0x14 && op <= 0x17)) return 1;
    if (op == 0x01) { unsigned int rt = (i >> 16) & 0x1F; return rt <= 3; }
    return 0;
}
/* Trampoline qui execute les 2 premieres instructions deplacees puis revient dans la fonction.
 * Gere un branchement conditionnel en 1re ou 2e position (cible recalculee via un saut long).
 * Renvoie -1 si la forme n'est pas geree (jr, j, jal, branchement avec lien, 2 branchements). */
static int makeTramp(unsigned int a, unsigned int *t)
{
    unsigned int i0 = _lw(a), i1 = _lw(a + 4), i2 = _lw(a + 8);
    /* saut simple "j X" (adresse absolue) : on le recopie tel quel avec son delai, pas de retour */
    if ((i0 >> 26) == 0x02 && !isBranch(i1)) { t[0] = i0; t[1] = i1; return 0; }
    if ((i1 >> 26) == 0x02 && !isBranch(i0) && !isBranch(i2)) { t[0] = i0; t[1] = i1; t[2] = i2; return 0; }
    int b0 = isCondBranch(i0), b1 = isCondBranch(i1);
    if ((isBranch(i0) && !b0) || (isBranch(i1) && !b1) || (b0 && b1)) return -1;
    if (!b0 && !b1) {
        t[0] = i0; t[1] = i1;
        t[2] = 0x08000000 | (((a + 8) >> 2) & 0x03FFFFFF); t[3] = 0;
        return 0;
    }
    if (b1 && isBranch(i2)) return -1;
    int bi = b0 ? 0 : 1;
    unsigned int bins = b0 ? i0 : i1;
    unsigned int target = a + bi * 4 + 4 + (((int)(short)(bins & 0xFFFF)) << 2);
    if (b0) {   /* [b->stub, delai, j a+8, nop, stub: j cible, nop] */
        t[0] = (bins & 0xFFFF0000) | ((4 - 1) & 0xFFFF); t[1] = i1;
        t[2] = 0x08000000 | (((a + 8) >> 2) & 0x03FFFFFF); t[3] = 0;
        t[4] = 0x08000000 | ((target >> 2) & 0x03FFFFFF); t[5] = 0;
    } else {    /* [i0, b->stub, delai(i2), j a+12, nop, stub: j cible, nop] */
        t[0] = i0; t[1] = (bins & 0xFFFF0000) | ((5 - 2) & 0xFFFF); t[2] = i2;
        t[3] = 0x08000000 | (((a + 12) >> 2) & 0x03FFFFFF); t[4] = 0;
        t[5] = 0x08000000 | ((target >> 2) & 0x03FFFFFF); t[6] = 0;
    }
    return 0;
}

static void hookCtrl(void)
{
    unsigned int a = sctrlHENFindFunction("sceController_Service", "sceCtrl", NID_READ_POS);
    if (!a) { ctrlState = -1; return; }
    if ((a & 0x1FFFFFFF) < 0x08000000 || (a & 0x1FFFFFFF) >= 0x0A000000) { ctrlState = -3; return; }
    rAddr = a;
    rI0 = _lw(a); rI1 = _lw(a + 4);
    if (makeTramp(a, rtramp) < 0) { ctrlState = -4; return; }
    readOrig = (void *)rtramp;
    sctrlFlushCache();
    _sw(0x08000000 | ((((unsigned int)readHook) >> 2) & 0x03FFFFFF), a);
    _sw(0, a + 4);
    sctrlFlushCache();
    ctrlState = 1;
}

/* appele par le thread (jamais pendant veille/arret) */
static void codecApply(void)
{
    if (codecState != 1 || hpMute == hpMuteApplied) return;
    if (hpMute) codecOrig(HPVOL_MUTE);
    else if (haveHpVol) codecOrig(lastHpVol);
    hpMuteApplied = hpMute;
}

/* ---------------- alerte a la mise en veille ---------------- */
/* Appele par le systeme quand on glisse POWER. 0x100 = demande de mise en veille : en renvoyant
 * une valeur negative, on la refuse ; notre thread la redemande apres l'alerte. */
static int sysEvent(int ev_id, char *ev_name, void *param, int *result)
{
    if (ev_id == 0x102) { pausedAt = sceKernelGetSystemTimeLow(); sysPaused = 1; hpMuteApplied = 0; return 0; }   /* v7.10.1 : coupure reappliquee apres le reveil */   /* demande acceptee */
    if (ev_id == 0x101 || ev_id == 0x400000) { sysPaused = 0; return 0; }                       /* annulee / reveil */
    if (ev_id != 0x100) return 0;
    /* param[1] : 0 = mise en veille, 1 = arret complet OU redemarrage (ARK). On les distingue par le
     * bouton POWER : un arret complet demande de le tenir 2 s, un redemarrage ARK ne le touche pas. */
    if (!param) return 0;
    int kind = ((volatile unsigned int *)param)[1] != 0;
    unsigned int now = sceKernelGetSystemTimeLow();
    if ((int)(allowUntil - now) > 0) return 0;                       /* demande refaite par nous */
    if (alertActive) {
        if (kind != alertKind) return 0;                             /* autre demande : on ne s'en mele pas */
        if ((now - alertStart) < ALERT_US + 3000000) return -1;     /* alerte en cours */
        alertActive = 0;                                             /* securite : thread bloque ? on laisse passer */
        return 0;
    }
    int useLed = cfgLed && ledSet;
    if (!cfgAlerte || !((setFbOrig && cfgIcone) || useLed)) return 0;
    if (hpCached != 1) return 0;                                     /* alim BT deja coupee */
    /* Alerte seulement si la demande vient du bouton POWER (tenu, ou relache il y a moins d'1 s).
     * Menu ARK, veille automatique, redemarrages : on laisse passer tout de suite. */
    if (!(pwrHeld || (now - pwrSince) < 1000000)) return 0;
    if (!(isVsh && setFbOrig && cfgIcone) && !useLed) return 0;                  /* rien pour se signaler (jeu sans LED) */
    if (kind == 0) {
        if (!reqSuspend) return 0;
    } else {
        /* arret complet seulement si POWER tenu >= 1 s (un redemarrage ARK ne touche pas POWER) */
        if (!reqStandby || !pwrHeld || (now - pwrSince) < 1000000) return 0;
    }
    alertKind = kind;
    alertStart = now;
    alertActive = 1;
    return -1;
}

static PspSysEventHandler sysEventHandler = {
    sizeof(PspSysEventHandler), "btswitch", 0x00FFFF00, sysEvent };
static int sysEventOk = -999;

static void resolve(void)
{
    char buf[200];
    peekPos = (void *)sctrlHENFindFunction("sceController_Service", "sceCtrl", NID_PEEK_POS);
    routSet = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceAudioRouting", NID_ROUT_SET);
    routGet = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceAudioRouting", NID_ROUT_GET);
    wlanSw  = (void *)sctrlHENFindFunction("sceWlan_Driver", "sceWlanDrv", NID_WLAN_SW);
    impGet  = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", NID_IMP_GET);
    impSet  = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", NID_IMP_SET);

    int wantIcon = cfgIcone && (isVsh || cfgIconeJeux);
    if (wantIcon || isVsh) hookDisplay();   /* v7.16 : toujours dans l'XMB (menu) */
    if (isVsh) {
        hookCtrl();
        setBtnMask = (void *)sctrlHENFindFunction("sceController_Service", "sceCtrl_driver", 0xF8346777);
        if (!setBtnMask) setBtnMask = (void *)sctrlHENFindFunction("sceController_Service", "sceCtrl_driver", 0x7CA723DC);
    }
    hpExist    = (void *)sctrlHENFindFunction("sceHP_Remote_Driver", "sceHprm", NID_HP_EXIST);
    reqSuspend = (void *)sctrlHENFindFunction("scePower_Service", "scePower", NID_REQ_SUSP);
    reqStandby = (void *)sctrlHENFindFunction("scePower_Service", "scePower", NID_REQ_STBY);
    if (codecState != 1) hookCodec();
    pwrSw      = (void *)sctrlHENFindFunction("sceSYSCON_Driver", "sceSyscon_driver", NID_PWR_SW);
    if (cfgLed) ledSet = (void *)sctrlHENFindFunction("sceLED_Service", "sceLed_driver", NID_LED_SET);
    sysEventOk = sceKernelRegisterSysEventHandler(&sysEventHandler);
    snprintf(buf, sizeof(buf), "start v7.17 (%s, %s): %s, mode %s, icone %s, alerte %s%s, couleur %d, coupure casque %s, led %s, menu %s%s\n",
             cfgEn ? "en" : "fr", cfgClassic ? "classique" : "moderne", isVsh ? "XMB" : "jeu", routGet && routGet() == MODE_BT ? "BT" : "HP",
             hookState == 1 ? "ok" : hookState == 0 ? "off" : "REFUSEE",
             !cfgAlerte ? "off" : (sysEventOk >= 0 && (hookState == 1 || ledSet) && hpExist && reqSuspend) ? "ok" : "indispo", (cfgAlerte && reqStandby && pwrSw) ? " +arret" : "", cfgCouleur,
             codecState == 1 ? "ok" : codecState == -2 ? "INTROUVABLE" : "REFUSEE",
             !cfgLed ? "off" : ledSet ? "ok" : "INTROUVABLE", ctrlState == 1 ? "ok" : !isVsh ? "off" : ctrlState == -1 ? "REFUSE 1" : ctrlState == -2 ? "REFUSE 2" : ctrlState == -3 ? "REFUSE 3" : "REFUSE 4", !isVsh ? "" : setBtnMask ? " +masque" : " (masque INTROUVABLE)");
    logline(buf);
}

static int menuDirty = 0, wlanBefore = 1;
/* v7.17 : copie des reglages a l'ouverture du menu, pour annuler avec O */
static int snap[14];
static void snapSave(void)
{
    int v[14] = { cfgEn, cfgClassic, cfgTexte, colBtI, colHpI, colWarnI, cfgFond, cfgWlan, cfgDouble,
                  cfgIconeJeux, cfgAlerte, cfgLed, cfgCouleur, 0 };
    for (int i = 0; i < 14; i++) snap[i] = v[i];
}
static void snapRestore(void)
{
    cfgEn = snap[0]; cfgClassic = snap[1]; cfgTexte = snap[2]; colBtI = snap[3]; colHpI = snap[4]; colWarnI = snap[5];
    cfgFond = snap[6]; cfgWlan = snap[7]; cfgDouble = snap[8]; cfgIconeJeux = snap[9]; cfgAlerte = snap[10];
    cfgLed = snap[11]; cfgCouleur = snap[12];
}
static unsigned int repeatAt = 0;

/* v7.16 : change la valeur de la ligne du menu (applique tout de suite, enregistre a la fermeture) */
static void menuChange(int row, int dir)
{
    switch (row) {
        case 0: cfgEn = !cfgEn; break;
        case 1: cfgClassic = !cfgClassic; break;
        case 2: cfgTexte = !cfgTexte; break;
        case 3: colBtI = (colBtI + dir + NCOLS) % NCOLS; cfgCouleur = 1; break;
        case 4: colHpI = (colHpI + dir + NCOLS) % NCOLS; cfgCouleur = 1; break;
        case 5: colWarnI = (colWarnI + dir + NCOLS) % NCOLS; cfgCouleur = 1; break;
        case 6: { int f = (cfgFond + 5) / 10 * 10 + dir * 10; cfgFond = f < 50 ? 50 : (f > 100 ? 100 : f); break; }
        case 7: cfgWlan = !cfgWlan; break;
        case 8: cfgDouble = !cfgDouble; break;
        case 9: cfgIconeJeux = !cfgIconeJeux; break;
        case 10: cfgAlerte = !cfgAlerte; break;
        default:
            cfgLed = !cfgLed;
            if (cfgLed && !ledSet) ledSet = (void *)sctrlHENFindFunction("sceLED_Service", "sceLed_driver", NID_LED_SET);
            break;
    }
}

static int main_thread(SceSize args, void *argp)
{
    unsigned int prev = 0, lastPress = 0, lastCheck = 0, restoreAt = 0;
    int waitingSecond = 0, restorePending = 0, prevWlan = -1, eqSaved = -1, muteSaved = -1, prevHp = -1, alertLogged = 0;

    /* 1) tout de suite, sans aucun acces a la carte memoire : appliquer la position de l'interrupteur
     *    Wi-Fi avant le son de demarrage (sinon il part vers le module Bluetooth) */
    int early = -1;
    unsigned int tRout = 0;
    for (int i = 0; i < 500 && early < 0 && !stopReq; i++) {   /* jusqu'a 5 s, toutes les 10 ms */
        if (!routSet) routSet = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceAudioRouting", NID_ROUT_SET);
        if (!routGet) routGet = (void *)sctrlHENFindFunction("sceImpose_Driver", "sceAudioRouting", NID_ROUT_GET);
        if (!wlanSw)  wlanSw  = (void *)sctrlHENFindFunction("sceWlan_Driver", "sceWlanDrv", NID_WLAN_SW);
        if (routSet && routGet && !tRout) {
            /* des que possible : haut-parleurs par defaut, pour que le son de demarrage ne parte
             * jamais vers le module (les ecouteurs ne sont pas encore connectes a ce moment-la) */
            desired = MODE_HP;
            if (routGet() != MODE_HP) routSet(MODE_HP);
            tRout = sceKernelGetSystemTimeLow();
        }
        if (routSet && routGet && wlanSw) {
            int w = wlanSw();
            if (w >= 0) {
                early = w;
                desired = w ? MODE_BT : MODE_HP;
                if (routGet() != desired) routSet(desired);
                if (codecState == 0) hookCodec();          /* v7.10 : coupure casque des le demarrage (sans I/O) */
                hpMute = (desired == MODE_HP);
                codecApply();
                break;
            }
        }
        sceKernelDelayThread(10000);
    }

    /* 2) plus tard, une fois l'XMB charge : reglages, journal, icone */
    for (int i = 0; i < 100 && !stopReq; i++) {      /* 5 s, en maintenant le mode si le systeme le remet par defaut */
        if (desired >= 0 && routGet && routGet() != desired) routSet(desired);
        if (codecState == 0) hookCodec();
        if (codecState == -2 && i < 99) codecState = 0;     /* pilote pas encore charge : on reessaie */
        hpMute = (desired == MODE_HP);
        codecApply();
        sceKernelDelayThread(50000);
    }
    if (stopReq) return 0;
    isVsh = (sceKernelInitKeyConfig() == PSP_INIT_KEYCONFIG_VSH);
    if (isVsh) logTrimIfBig();
    loadConfig();
    resolve();
    if (!peekPos || !routSet || !routGet) { logline("erreur: fonction introuvable, arret\n"); return 0; }
    if (!cfgWlan) desired = -1;          /* l'interrupteur Wi-Fi est desactive dans les reglages */
    if (wlanSw && cfgWlan) prevWlan = wlanSw();
    /* badge d'etat une fois au rallumage : l'XMB est deja affiche a ce moment (pas de dessin pendant le logo) */
    if (hpExist) hpCached = hpExist();
    unsigned int startBadgeAt = sceKernelGetSystemTimeLow() + 3000000;   /* badge de rallumage : 3 s plus tard */
    int startBadge = (desired >= 0);

    while (!stopReq) {
        if (sysPaused) {                                   /* aucun appel systeme pendant l'arret */
            if ((sceKernelGetSystemTimeLow() - pausedAt) > 20000000) sysPaused = 0;   /* securite : reveil manque */
            sceKernelDelayThread(20000);
            continue;
        }
        if (ledOn && !alertActive && ledSet) { ledSet(LED_WLAN, 0, 0); ledOn = 0; }   /* securite : alerte terminee ailleurs */
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        peekPos(&pad, 1);
        unsigned int now = sceKernelGetSystemTimeLow();
        int pressed = (pad.Buttons & PSP_CTRL_NOTE) && !(prev & PSP_CTRL_NOTE);
        /* v7.16 : R + START ouvre/ferme le menu (XMB seulement ; sans la touche note, qui affiche l'egaliseur) */
        const unsigned int NR = PSP_CTRL_START | PSP_CTRL_RTRIGGER;
        int combo = isVsh && ctrlState == 1 && hookState == 1 && (pad.Buttons & NR) == NR && (prev & NR) != NR;
        unsigned int edge = pad.Buttons & ~prev;
        prev = pad.Buttons;
        if (menuBlock && !menuOpen && !(pad.Buttons & 0xFFFF)) menuBlock = 0;   /* touches relachees apres fermeture */
        menuMask(menuOpen || menuBlock);

        if (impGet && !waitingSecond && !restorePending && (now - lastPress) > 1000000) {
            int eq = impGet(IMP_EQ);
            if (eq >= 0) eqSaved = eq;
            int mu = impGet(IMP_MUTE);
            if (mu >= 0) muteSaved = mu;
        }

        int cancel = 0;   /* option "annuler" retiree (non voulue) */
        if (combo || (menuOpen && (edge & PSP_CTRL_CIRCLE))) {
            if (!menuOpen) {
                menuSel = 0; menuDirty = 0; wlanBefore = cfgWlan;
                snapSave();
                menuOpen = 1;
            } else if (cancel) {             /* v7.17 : O = quitter sans enregistrer, reglages d'avant remis */
                snapRestore();
                menuOpen = 0; menuBlock = 1;
            } else {                         /* X ou R + START = enregistrer et fermer */
                menuOpen = 0; menuBlock = 1;
                if (menuDirty) {
                    writeConfig();
                    logline("menu: reglages enregistres\n");
                    if (cfgWlan != wlanBefore) {
                        if (cfgWlan && wlanSw) {
                            prevWlan = wlanSw();
                            if (prevWlan >= 0) setMode(prevWlan ? MODE_BT : MODE_HP, "menu: WLAN", 0);
                        } else desired = -1;   /* inter Wi-Fi ignore : on garde la sortie actuelle */
                    }
                }
            }
            waitingSecond = 0;
        } else if (menuOpen) {
            /* navigation : haut/bas choisit, gauche/droite change ; repetition si la touche reste appuyee */
            unsigned int dirs = pad.Buttons & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
            int fire = 0;
            if (edge & dirs) { fire = 1; repeatAt = now + 400000; }
            else if (dirs && (int)(now - repeatAt) >= 0) { fire = 1; repeatAt = now + 120000; }
            if (fire) {
                if (dirs & PSP_CTRL_UP) menuSel = (menuSel + MENU_ROWS - 1) % MENU_ROWS;
                else if (dirs & PSP_CTRL_DOWN) menuSel = (menuSel + 1) % MENU_ROWS;
                else if (dirs & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) { menuChange(menuSel, (dirs & PSP_CTRL_RIGHT) ? 1 : -1); menuDirty = 1; }
            }
            waitingSecond = 0;
        } else if (pressed && cfgDouble) {
            if (waitingSecond && (now - lastPress) < DOUBLE_WINDOW_US) {
                setMode(routGet() == MODE_BT ? MODE_HP : MODE_BT, "double appui", 1);
                waitingSecond = 0;
                restorePending = 1;
                restoreAt = now + 400000;
            } else {
                waitingSecond = 1;
            }
            lastPress = now;
        } else if (waitingSecond && (now - lastPress) >= DOUBLE_WINDOW_US) {
            waitingSecond = 0;
        }

        if (restorePending && (int)(now - restoreAt) >= 0) {
            restorePending = 0;
            if (impSet && eqSaved >= 0 && impGet(IMP_EQ) != eqSaved) impSet(IMP_EQ, eqSaved);
            if (impSet && muteSaved >= 0 && impGet(IMP_MUTE) != muteSaved) impSet(IMP_MUTE, muteSaved);
        }

        if (hpExist) hpCached = hpExist();
        if (startBadge && (int)(now - startBadgeAt) >= 0) {
            startBadge = 0;
            if (desired >= 0 && iconMode < 0 && !alertActive) {
                iconShow(desired == MODE_BT && hpCached == 0 ? MODE_BTOFF : desired);
                iconUntil = iconStart + 3 * ICON_US;   /* 3 s au rallumage */
            }
        }
        if (pwrSw) {                                   /* bouton POWER : sert a reconnaitre un arret complet */
            int p = pwrSw() ? 1 : 0;
            if (p != pwrHeld) { pwrSince = now; pwrHeld = p; }
        }
        if (alertActive && !alertLogged) {
            alertLogged = 1;
            logline("alerte debut\n");
        }
        if (!alertActive) alertLogged = 0;
        if (alertActive) {
            int off = (hpCached != 1);                 /* alim BT coupee */
            int timeout = (now - alertStart) >= ALERT_US;
            if (cfgLed && ledSet && !off && !timeout) {
                /* meme rythme que le message a l'ecran : 0,25 s allumee, 0,25 s eteinte */
                int want = (((now - alertStart) / BLINK_US) % 2) == 0;
                if (want != ledOn) { ledSet(LED_WLAN, want, 0); ledOn = want; }
            }
            if (off || timeout) {
                char b[80];
                if (ledSet && ledOn) { ledSet(LED_WLAN, 0, 0); ledOn = 0; }   /* eteinte AVANT la demande */
                int kind = alertKind;
                /* journal AVANT la demande : plus aucune ecriture une fois la veille/l'arret lance */
                snprintf(b, sizeof(b), "alerte: %s -> %s\n", off ? "alim coupee" : "3 s", kind ? "arret" : "veille");
                logline(b);
                allowUntil = sceKernelGetSystemTimeLow() + 3000000;
                alertActive = 0;
                if (kind) reqStandby(); else reqSuspend();
            }
        }

        if ((now - lastCheck) >= 100000) {   /* 0,1 s : reprise de veille, lancement de jeu */
            lastCheck = now;
            if (wlanSw && cfgWlan) {
                int w = wlanSw();
                if (w >= 0 && prevWlan >= 0 && w != prevWlan) setMode(w ? MODE_BT : MODE_HP, w ? "WLAN ON" : "WLAN OFF", 1);
                if (w >= 0) prevWlan = w;
            }
            /* alim BT basculee (inter 2 mm) pendant le mode Bluetooth : badge automatique */
            if (hpCached >= 0) {
                if (prevHp >= 0 && hpCached != prevHp && desired == MODE_BT && !alertActive) {
                    logline(hpCached == 1 ? "alim BT ON\n" : "alim BT OFF\n");
                    iconShow(hpCached == 1 ? MODE_BT : MODE_BTOFF);
                }
                prevHp = hpCached;
            }
            if (desired >= 0) {
                int cur = routGet();
                if (cur >= 0 && cur != desired) routSet(desired);
            }
            hpMute = (desired == MODE_HP);
            codecApply();
        }
        sceKernelDelayThread(20000);
    }
    return 0;
}

int module_start(SceSize args, void *argp)
{
    mainThid = sceKernelCreateThread("btswitch", main_thread, 0x20, 0x2000, 0, NULL);
    if (mainThid >= 0) sceKernelStartThread(mainThid, 0, NULL);
    return 0;
}

/* Nettoyage complet : appele a l'arret du module ET au redemarrage du VSH (dans ce cas le systeme
 * n'appelle PAS module_stop mais module_reboot_phase / module_reboot_before : sans ca, notre thread
 * continuait d'interroger des pilotes en cours d'arret -> long freeze puis extinction). */
static volatile int cleaned = 0;
static void cleanup(void)
{
    if (cleaned) return;
    cleaned = 1;
    stopReq = 1;
    alertActive = 0;
    iconMode = -1;
    if (sysEventOk >= 0) { sceKernelUnregisterSysEventHandler(&sysEventHandler); sysEventOk = -1; }
    if (codecState == 1 && cAddr) {
        hpMute = 0;
        hpMuteApplied = 0;
        _sw(cI0, cAddr);
        _sw(cI1, cAddr + 4);
        sctrlFlushCache();
        codecState = 0;
    }
    menuOpen = 0; menuBlock = 0;
    menuMask(0);
    if (ctrlState == 1 && rAddr) {
        _sw(rI0, rAddr);
        _sw(rI1, rAddr + 4);
        sctrlFlushCache();
        ctrlState = 0;
    }
    if (hookState == 1 && hookAddr) {
        _sw(hookI0, hookAddr);
        _sw(hookI1, hookAddr + 4);
        sctrlFlushCache();
        hookState = 0;
    }
    if (mainThid >= 0) {
        SceUInt timeout = 300000;
        if (sceKernelWaitThreadEnd(mainThid, &timeout) < 0) sceKernelTerminateThread(mainThid);
        sceKernelDeleteThread(mainThid);
        mainThid = -1;
    }
}

int module_stop(SceSize args, void *argp) { cleanup(); return 0; }
int module_reboot_phase(int phase, void *a, int b, int c) { cleanup(); return 0; }
int module_reboot_before(void *a, int b, int c, int d) { cleanup(); return 0; }
