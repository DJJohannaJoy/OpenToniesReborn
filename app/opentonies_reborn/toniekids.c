// Tonie Box - kinderfreundliches, grafisches Menue im HOCHFORMAT (64x128).
// Ebene 1: Serien.  Ebene 2: Geschichten.  Grosses Bild (64x96) + Name.
// OK auf einer Geschichte emuliert die SLIX-L-Figur direkt fuer die Toniebox.

#include <furi.h>
#include <stdarg.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/text_input.h>
#include <input/input.h>
#include <storage/storage.h>
#include <nfc/nfc.h>
#include <nfc/nfc_device.h>
#include <nfc/nfc_listener.h>
#include <furi_hal_light.h>
#include <furi_hal_resources.h>
#include <furi_hal_bt.h>
#include <bt/bt_service/bt.h>
#include <profiles/serial_profile.h>

#include "font_small.h"
#include "engine/otr_engine.h"

#define TONIE_DIR "/ext/nfc/Toniebox Figuren"
#define ICON_DIR  "/ext/apps_data/toniekids/icons_p" // Hochformat 64x96
#define ICON_W    64
#define ICON_H    96
#define ICON_MAX_BYTES ((ICON_W / 8) * ICON_H) // 768
// V.2: Bildbereich 64x80, darunter 3 Textzeilen fuer den ganzen Namen
#define IMG_AREA_H 80
#define TXT_SEP_Y  81
#define TXT_Y      90
#define TXT_LINE_H 9
#define TXT_Y_SMALL 88
#define TXT_LINE_H_SMALL 7
#define FAV_FILE "/ext/apps_data/toniekids/favorites.txt"
#define SETTINGS_FILE "/ext/apps_data/toniekids/settings.txt"
#define DURATIONS_FILE "/ext/apps_data/toniekids/durations.txt"
#define LOG_FILE "/ext/apps_data/toniekids/log.txt"

// --- Fernsteuerung per Bluetooth (Handy-Bibliothek) ---
// Eigener Schluesselspeicher: das Pairing der Web-App darf das System-Pairing des
// Flippers (offizielle App) nicht ueberschreiben.
#define BLE_KEYS_FILE "/ext/apps_data/toniekids/ble_keys.bin"
#define BLE_RX_LINE_MAX 192 // laengste Befehlszeile, die wir annehmen
#define BLE_TX_CHUNK 200    // < BLE_SVC_SERIAL_CHAR_VALUE_LEN_MAX (243)
#define BLE_TX_RETRY 25     // Flow-Control: so oft auf freien Puffer warten

// LED-Farbpalette (Light-Kanalmasken) + Anzeigenamen
static const uint8_t LED_COLOR_MASK[] = {
    LightGreen | LightBlue,            // Zyan
    LightBlue,                         // Blau
    LightGreen,                        // Gruen
    LightRed,                          // Rot
    LightRed | LightBlue,              // Magenta
    LightRed | LightGreen,             // Gelb
    LightRed | LightGreen | LightBlue, // Weiss
};
static const char* const LED_COLOR_NAME[] =
    {"Zyan", "Blau", "Gruen", "Rot", "Magenta", "Gelb", "Weiss"};
#define LED_COLOR_COUNT 7
static const uint8_t LED_BRIGHT_VAL[] = {30, 120, 255};
static const char* const LED_BRIGHT_NAME[] = {"niedrig", "mittel", "hoch"};
#define LED_BRIGHT_COUNT 3
// Auto-Timer: Index 0 = Aus; sonst Fallback-Minuten (echte Spieldauer hat Vorrang).
static const uint16_t TIMER_MIN[] = {0, 30, 45, 60, 90};
static const char* const TIMER_NAME[] = {"Aus", "30 min", "45 min", "60 min", "90 min"};
#define TIMER_COUNT 5
// Puffer: Spielraum, der auf jede Timer-Zeit aufgeschlagen wird. Spieldauern sind
// gerundet, und bis die Box zu spielen beginnt, vergeht auch etwas Zeit - ohne Puffer
// bricht die Emulation sonst kurz vor dem Ende der Geschichte ab.
static const uint8_t PUFFER_MIN[] = {0, 5, 10, 15, 20, 30};
static const char* const PUFFER_NAME[] = {"+0 min", "+5 min", "+10 min", "+15 min", "+20 min", "+30 min"};
#define PUFFER_COUNT 6
#define PUFFER_DEFAULT 1 // +5 min, auch fuer vorhandene settings.txt ohne den Schluessel
// Laufschrift-Tempo: Index 0 = Aus; sonst 1/8-Pixel pro Tick (Timer alle 120 ms).
// Sub-Pixel erlaubt sehr langsame Stufen (~px/s ≈ Wert): 2≈langsam-langsam, 14≈flott.
static const uint8_t SCROLL_STEP[] = {0, 2, 4, 8, 14};
static const char* const SCROLL_NAME[] =
    {"Aus", "sehr langsam", "langsam", "mittel", "schnell"};
#define SCROLL_COUNT 5
// Laufschrift der markierten Listenzeile: 1/8-Pixel pro Tick (120 ms) -> ca. 25 px/s,
// am Anfang kurz stehen bleiben, damit man den Anfang lesen kann.
#define MARQUEE_STEP     26
#define MARQUEE_PAUSE_PX 20
#define MARQUEE_GAP      "   "
#define SETTINGS_COUNT 13
static const char* const SETTING_LABEL[] = {"Schrift",    "Bilder",      "LED",
                                            "LED-Farbe",  "Helligkeit",  "Auto-Timer",
                                            "Puffer",     "Aktion",      "Ansicht",
                                            "Protokoll",  "Bluetooth",   "Signal",
                                            "Speicherort"};

// 13x13 Stern (Favoriten-Marker), XBM LSB-first
static const uint8_t star_bits[] = {
    0x40, 0x00, 0x60, 0x00, 0xe0, 0x00, 0xf0, 0x00, 0xff, 0x0f, 0xfc, 0x03, 0xf8,
    0x01, 0xf8, 0x01, 0xf8, 0x01, 0xbc, 0x03, 0x0c, 0x03, 0x04, 0x02, 0x00, 0x00};

typedef enum { ScreenSeries, ScreenEpisode, ScreenPlay, ScreenSettings, ScreenSearch, ScreenInfo } Screen;

typedef struct {
    char** items;
    size_t count;
    size_t cap;
} StrList;

typedef struct {
    uint8_t buf[ICON_MAX_BYTES];
    uint8_t w, h;
    bool valid;
} TkIcon;

typedef struct {
    FuriMutex* mutex;
    Gui* gui;
    ViewPort* view_port;
    FuriMessageQueue* queue;
    Storage* storage;

    Screen screen;
    StrList series;
    uint8_t empty_kind; // warum die Serienliste leer ist (EMPTY_*)
    size_t series_idx;
    StrList episodes;
    size_t episode_idx;
    bool from_search; // V.2: Folge kam aus der Suche -> Zurueck fuehrt zur Trefferliste
    bool preview; // V.2: Bild-Fenster der gewaehlten Folge (Listenansicht -> OK)
    char sub[128];
    StrList results;     // V.2: Suchtreffer "Serie/(Ordner/)Folge.nfc"
    size_t result_idx;
    char query[32]; // V.2: geoeffneter Unterordner der Serie ("" = Serienebene)
    StrList favorites;

    TkIcon ic;

    Nfc* nfc;
    NfcDevice* dev;
    NfcListener* listener;
    OtrEngine* engine; // eigene Emulation mit eingebauten Fixes (3.0)
    bool emulating;
    bool stopping; // Stopp laeuft (Protokoll wird gespeichert) -> Hinweis zeigen

    // Einstellungen (versteckte Setup-Seite, langes Zurueck auf der Serien-/Episoden-Ebene)
    bool opt_uppercase;     // Namen in GROSSBUCHSTABEN
    bool opt_hide_images;   // Bilder ausblenden (Lesen lernen ohne Spickzettel)
    bool opt_led_on;        // LED-Blink waehrend Emulation
    uint8_t opt_led_color;  // Index in LED_COLOR_*
    uint8_t opt_led_bright; // Index in LED_BRIGHT_*
    uint8_t opt_timer_idx;  // Index in TIMER_* (0 = Aus)
    uint8_t opt_puffer_idx; // Index in PUFFER_* (Spielraum auf die Timer-Zeit)
    bool opt_timer_action;  // false = Aus (Strom sparen), true = Replay-Bounce
    bool opt_list;          // V.2: Liste wie in der NFC-App (true) oder Bild pro Eintrag
    uint8_t opt_scroll;     // Laufschrift-Tempo: 0=Aus, 1..4 = sehr langsam..schnell
    bool opt_log;           // Diagnose-Log nach log.txt schreiben
    bool opt_exact;         // genaue Sendezeiten (eigene Signalerzeugung)
    bool opt_ble;           // Fernsteuerung per Bluetooth (Handy-Bibliothek)
    size_t settings_idx;    // markierter Eintrag in der Setup-Seite

    // --- Bluetooth-Fernsteuerung ---
    Bt* bt;
    FuriHalBleProfileBase* ble_profile;
    bool ble_on;        // Profil laeuft (nur Hauptthread schreibt)
    bool ble_connected; // aus dem Status-Callback
    FuriMutex* ble_mutex;            // schuetzt NUR ble_cmd/ble_cmd_pending
    char ble_rx[BLE_RX_LINE_MAX];    // Zeilenpuffer, nur der BLE-Thread fasst ihn an
    size_t ble_rx_len;
    bool ble_rx_over;                // true = zu lange Zeile, gesamte Zeile bis '\n' verwerfen
    char ble_cmd[BLE_RX_LINE_MAX];   // fertige Zeile fuer die Hauptschleife
    bool ble_cmd_pending;

    FuriTimer* timer;         // Auto-Aus/Replay-Timer
    bool timer_fired;         // vom Timer gesetzt, in der Hauptschleife behandelt
    bool replay_pending;      // true = 5s-Pause vor Wiederaufstellen laeuft
    FuriTimer* scroll_timer;  // periodischer Tick fuer die Laufschrift
    uint32_t scroll_off;      // aktueller Marquee-Versatz (1/8 Pixel)
    bool marquee_active;      // markierte Listenzeile ist zu lang -> Laufschrift-Tick noetig

    bool running;
} App;

// Gruende fuer eine leere Serienliste
#define EMPTY_LOADING  0 // Suche laeuft noch (Zustand direkt nach dem Start)
#define EMPTY_NO_FILES 1 // Ordner ist angelegt, aber es gibt noch keine Tonies
#define EMPTY_NO_SD    2 // Ordner laesst sich nicht anlegen (SD-Karte fehlt/gesperrt)

// ---------- StrList ----------
static void strlist_init(StrList* l) {
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}
static void strlist_append(StrList* l, const char* s) {
    if(l->count == l->cap) {
        size_t ncap = l->cap ? l->cap * 2 : 16;
        char** ni = realloc(l->items, ncap * sizeof(char*));
        if(!ni) return;
        l->items = ni;
        l->cap = ncap;
    }
    char* cp = strdup(s);
    if(!cp) return; // OOM: keinen NULL-Eintrag in die Liste haengen
    l->items[l->count++] = cp;
}
static void strlist_clear(StrList* l) {
    for(size_t i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}
static void strlist_sort(StrList* l) {
    for(size_t i = 1; i < l->count; i++) {
        char* key = l->items[i];
        size_t j = i;
        while(j > 0 && strcmp(l->items[j - 1], key) > 0) {
            l->items[j] = l->items[j - 1];
            j--;
        }
        l->items[j] = key;
    }
}
static bool ends_with_nfc(const char* name) {
    size_t n = strlen(name);
    return n > 4 && strcmp(name + n - 4, ".nfc") == 0;
}
static void strip_nfc(const char* in, char* out, size_t out_sz) {
    size_t n = strlen(in);
    if(n > 4 && strcmp(in + n - 4, ".nfc") == 0) n -= 4;
    if(n > out_sz - 1) n = out_sz - 1;
    memcpy(out, in, n);
    out[n] = 0;
}
// Serien-Praefix aus dem Episodentitel entfernen: Ebene 2 zeigt nur die Episode.
// Greift nur, wenn der Titel exakt mit dem Serien-Namen beginnt (z. B.
// "Bibi Blocksberg - Englisch lernen" -> "Englisch lernen").
static const char* strip_series_prefix(const char* title, const char* series) {
    size_t sl = strlen(series);
    if(sl > 0 && strncmp(title, series, sl) == 0) {
        const char* p = title + sl;
        while(*p == ' ' || *p == '-' || *p == '_' || *p == ':' || *p == '.') p++;
        if(*p) return p; // nur wenn danach noch Text folgt
    }
    return title;
}
// UTF-8-bewusstes Grossschreiben: ASCII a-z + Latin-1-Kleinbuchstaben
// (C3 A0..BE -> C3 80..9E, deckt aeoeue etc. ab). Byte-laengenerhaltend; ss bleibt.
static void to_upper(const char* in, char* out, size_t out_sz) {
    size_t o = 0;
    for(size_t i = 0; in[i] && o + 1 < out_sz;) {
        unsigned char c = (unsigned char)in[i];
        unsigned char d = (unsigned char)in[i + 1];
        if(c >= 'a' && c <= 'z') {
            out[o++] = (char)(c - 32);
            i++;
        } else if(c == 0xC3 && d >= 0xA0 && d <= 0xBE && d != 0xB7) {
            if(o + 2 >= out_sz) break;
            out[o++] = (char)0xC3;
            out[o++] = (char)(d - 0x20);
            i += 2;
        } else {
            out[o++] = (char)c;
            i++;
        }
    }
    out[o] = 0;
}

// ---------- Diagnose ----------
static void diag_write(App* app, const char* line, bool truncate) {
    storage_common_mkdir(app->storage, "/ext/apps_data/toniekids");
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(
           f, "/ext/apps_data/toniekids/diag.txt", FSAM_WRITE,
           truncate ? FSOM_CREATE_ALWAYS : FSOM_OPEN_APPEND)) {
        storage_file_write(f, line, strlen(line));
    }
    storage_file_close(f);
    storage_file_free(f);
}

// ---------- Log (umschaltbar im Setup) ----------
// Frisches Log mit Kopfzeile (Einstellungs-Snapshot) — bei Aktivierung/Start.
static void log_start(App* app) {
    if(!app->opt_log) return;
    storage_common_mkdir(app->storage, "/ext/apps_data/toniekids");
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, LOG_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        char l[176];
        int m = snprintf(
            l, sizeof(l), "== OpenToniesReborn Log ==\n[%lu] timer=%s aktion=%s laufschrift=%s led=%d\n",
            (unsigned long)furi_get_tick(), TIMER_NAME[app->opt_timer_idx],
            app->opt_timer_action ? "replay" : "aus", SCROLL_NAME[app->opt_scroll],
            app->opt_led_on ? 1 : 0);
        if(m > 0) storage_file_write(f, l, (size_t)m);
    }
    storage_file_close(f);
    storage_file_free(f);
}
// Ereigniszeile mit ms-Zeitstempel anhaengen (nur wenn Log an).
static void tk_log(App* app, const char* fmt, ...) {
    if(!app->opt_log) return;
    char body[112];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    char l[144];
    int m = snprintf(l, sizeof(l), "[%lu] %s\n", (unsigned long)furi_get_tick(), body);
    storage_common_mkdir(app->storage, "/ext/apps_data/toniekids");
    File* f = storage_file_alloc(app->storage);
    if(m > 0 && storage_file_open(f, LOG_FILE, FSAM_WRITE, FSOM_OPEN_APPEND)) {
        storage_file_write(f, l, (size_t)m);
    }
    storage_file_close(f);
    storage_file_free(f);
}

// ---------- Verzeichnis ----------
// Die Sammlung kennt seit Herbst 2026 eine dritte Ebene (Book Tonies/Conni/Folge.nfc).
// Folgen aus einem Unterordner stehen deshalb als "Conni/Folge.nfc" in der Liste - so
// funktionieren Pfad, Bild, Spieldauer und Bluetooth ohne weiteres Zutun.
static void read_episodes_flat(App* app, const char* path, const char* prefix, StrList* out) {
    File* dir = storage_file_alloc(app->storage);
    if(storage_dir_open(dir, path)) {
        FileInfo fi;
        char name[256];
        while(storage_dir_read(dir, &fi, name, sizeof(name))) {
            bool is_dir = (fi.flags & FSF_DIRECTORY);
            if(!is_dir && ends_with_nfc(name)) {
                if(prefix) {
                    FuriString* rel = furi_string_alloc_printf("%s/%s", prefix, name);
                    strlist_append(out, furi_string_get_cstr(rel));
                    furi_string_free(rel);
                } else {
                    strlist_append(out, name);
                }
            } else if(is_dir && !prefix) { // genau eine Ebene tiefer, nicht beliebig
                FuriString* sub = furi_string_alloc_printf("%s/%s", path, name);
                read_episodes_flat(app, furi_string_get_cstr(sub), name, out);
                furi_string_free(sub);
            }
        }
    }
    storage_dir_close(dir);
    storage_file_free(dir);
}
static void read_dir(App* app, const char* path, bool want_dirs, StrList* out) {
    strlist_clear(out);
    if(!want_dirs) {
        read_episodes_flat(app, path, NULL, out);
    } else {
        File* dir = storage_file_alloc(app->storage);
        if(storage_dir_open(dir, path)) {
            FileInfo fi;
            char name[256];
            while(storage_dir_read(dir, &fi, name, sizeof(name))) {
                if(fi.flags & FSF_DIRECTORY) strlist_append(out, name);
            }
        }
        storage_dir_close(dir);
        storage_file_free(dir);
    }
    if(out->count > 1) strlist_sort(out);
}
// V.2: Ordner wie in der NFC-App. Auf der Serienebene stehen Unterordner als eigene
// Eintraege ("Conni/"), OK oeffnet sie. Folgen darin behalten den Praefix "Conni/...",
// damit Pfad, Bild und Spieldauer unveraendert funktionieren.
static bool is_folder_item(const char* s) {
    size_t n = strlen(s);
    return n > 0 && s[n - 1] == '/';
}
static void read_level(App* app, StrList* out) {
    StrList dirs, files;
    strlist_init(&dirs);
    strlist_init(&files);
    strlist_clear(out);
    if(!app->series.count) return;
    FuriString* p = furi_string_alloc_printf("%s/%s", TONIE_DIR, app->series.items[app->series_idx]);
    if(app->sub[0]) furi_string_cat_printf(p, "/%s", app->sub);
    File* dir = storage_file_alloc(app->storage);
    if(storage_dir_open(dir, furi_string_get_cstr(p))) {
        FileInfo fi;
        char name[256];
        while(storage_dir_read(dir, &fi, name, sizeof(name))) {
            bool is_dir = (fi.flags & FSF_DIRECTORY);
            FuriString* e = NULL;
            if(is_dir && !app->sub[0]) {
                e = furi_string_alloc_printf("%s/", name);
                strlist_append(&dirs, furi_string_get_cstr(e));
            } else if(!is_dir && ends_with_nfc(name)) {
                if(app->sub[0])
                    e = furi_string_alloc_printf("%s/%s", app->sub, name);
                else
                    e = furi_string_alloc_printf("%s", name);
                strlist_append(&files, furi_string_get_cstr(e));
            }
            if(e) furi_string_free(e);
        }
    }
    storage_dir_close(dir);
    storage_file_free(dir);
    furi_string_free(p);
    if(dirs.count > 1) strlist_sort(&dirs);
    if(files.count > 1) strlist_sort(&files);
    for(size_t i = 0; i < dirs.count; i++) strlist_append(out, dirs.items[i]); // Ordner zuerst
    for(size_t i = 0; i < files.count; i++) strlist_append(out, files.items[i]);
    strlist_clear(&dirs);
    strlist_clear(&files);
}

// ---------- Icon laden ----------
static void reload_icon(App* app) {
    app->scroll_off = 0; // neuer Name -> Laufschrift von vorne
    app->ic.valid = false;
    const char* series = NULL;
    const char* item = NULL; // NULL -> _series
    if(app->screen == ScreenSeries) {
        if(!app->series.count) return;
        series = app->series.items[app->series_idx];
    } else {
        if(!app->series.count || !app->episodes.count) return;
        series = app->series.items[app->series_idx];
        item = app->episodes.items[app->episode_idx];
    }
    FuriString* p = furi_string_alloc();
    if(item == NULL) {
        furi_string_printf(p, "%s/%s/_series.fxbm", ICON_DIR, series);
    } else {
        size_t n = strlen(item);
        bool folder = is_folder_item(item);
        size_t base = folder ? n - 1 : ((n > 4) ? n - 4 : n);
        furi_string_printf(p, "%s/%s/", ICON_DIR, series);
        for(size_t i = 0; i < base; i++) furi_string_push_back(p, item[i]);
        furi_string_cat_str(p, folder ? "/_series.fxbm" : ".fxbm");
    }
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, furi_string_get_cstr(p), FSAM_READ, FSOM_OPEN_EXISTING)) {
        uint8_t hdr[2];
        if(storage_file_read(f, hdr, 2) == 2) {
            uint8_t w = hdr[0], h = hdr[1];
            size_t bytes = ((size_t)((w + 7) / 8)) * h;
            if(bytes > 0 && bytes <= ICON_MAX_BYTES) {
                if(storage_file_read(f, app->ic.buf, bytes) == bytes) {
                    app->ic.w = w;
                    app->ic.h = h;
                    app->ic.valid = true;
                }
            }
        }
    }
    storage_file_close(f);
    storage_file_free(f);
    furi_string_free(p);
}

// ---------- Favoriten ----------
static bool is_favorite(App* app, const char* name) {
    for(size_t i = 0; i < app->favorites.count; i++)
        if(strcmp(app->favorites.items[i], name) == 0) return true;
    return false;
}
static void load_favorites(App* app) {
    strlist_clear(&app->favorites);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, FAV_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        // Nicht auf einen festen Puffer stuetzen — ab 117 Eintraegen wuerde die
        // Datei sonst hinten abgeschnitten und der naechste save_favorites den
        // Rest still verlieren (FSOM_CREATE_ALWAYS ueberschreibt).
        uint64_t sz = storage_file_size(f);
        if(sz > 0 && sz < 65536) {
            char* buf = malloc((size_t)sz + 1);
            if(buf) {
                uint16_t rd = storage_file_read(f, buf, (uint16_t)sz);
                buf[rd] = 0;
                char* line = buf;
                for(uint16_t i = 0; i < rd; i++) {
                    if(buf[i] == '\n' || buf[i] == '\r') {
                        buf[i] = 0;
                        if(*line) strlist_append(&app->favorites, line);
                        line = &buf[i + 1];
                    }
                }
                if(*line) strlist_append(&app->favorites, line);
                free(buf);
            }
        }
    }
    storage_file_close(f);
    storage_file_free(f);
}
static void save_favorites(App* app) {
    storage_common_mkdir(app->storage, "/ext/apps_data/toniekids");
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, FAV_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        for(size_t i = 0; i < app->favorites.count; i++) {
            storage_file_write(f, app->favorites.items[i], strlen(app->favorites.items[i]));
            storage_file_write(f, "\n", 1);
        }
    }
    storage_file_close(f);
    storage_file_free(f);
}

// ---------- Einstellungen ----------
// "key=" im Puffer suchen und die folgende Ganzzahl lesen (sonst Default).
static int cfg_int(const char* buf, const char* key, int def) {
    const char* p = strstr(buf, key);
    if(!p) return def;
    return atoi(p + strlen(key));
}
static void load_settings(App* app) {
    app->opt_uppercase = true;    // Default: GROSS (wie gewuenscht)
    app->opt_hide_images = false; // Default: Bilder an
    app->opt_led_on = true;       // Default: LED-Blink an
    app->opt_led_color = 0;       // Zyan
    app->opt_led_bright = 1;      // mittel
    app->opt_timer_idx = 0;       // Auto-Timer aus
    app->opt_puffer_idx = PUFFER_DEFAULT;
    app->opt_timer_action = false;// Aktion: Aus
    app->opt_scroll = 0;          // Laufschrift aus
    app->opt_list = true;         // V.2: Listenansicht
    app->opt_log = true;          // Protokolle an
    // Default AUS: die App soll sich ohne Zutun genau wie bisher verhalten. Wer die
    // Handy-Bibliothek will, schaltet Bluetooth einmal im Setup an - das haelt.
    app->opt_ble = false;
    app->opt_exact = true;
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, SETTINGS_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        char buf[256];
        size_t n = storage_file_read(f, buf, sizeof(buf) - 1);
        buf[n] = 0;
        app->opt_uppercase = cfg_int(buf, "uppercase=", 1) != 0;
        app->opt_hide_images = cfg_int(buf, "hide_images=", 0) != 0;
        app->opt_led_on = cfg_int(buf, "led_on=", 1) != 0;
        // unsigned-Cast VOR dem Modulo: sonst bleibt z.B. -1 % N == -1 -> (uint8_t)255 -> OOB-Index
        app->opt_led_color = (uint8_t)((unsigned)cfg_int(buf, "led_color=", 0) % LED_COLOR_COUNT);
        app->opt_led_bright = (uint8_t)((unsigned)cfg_int(buf, "led_bright=", 1) % LED_BRIGHT_COUNT);
        app->opt_timer_idx = (uint8_t)((unsigned)cfg_int(buf, "timer_idx=", 0) % TIMER_COUNT);
        app->opt_puffer_idx =
            (uint8_t)((unsigned)cfg_int(buf, "puffer_idx=", PUFFER_DEFAULT) % PUFFER_COUNT);
        app->opt_timer_action = cfg_int(buf, "timer_action=", 0) != 0;
        app->opt_scroll = (uint8_t)((unsigned)cfg_int(buf, "scroll=", 0) % SCROLL_COUNT);
        app->opt_log = cfg_int(buf, "proto=", 1) != 0;
        app->opt_list = cfg_int(buf, "list=", 1) != 0;
        app->opt_exact = cfg_int(buf, "exact=", 1) != 0;
        app->opt_ble = cfg_int(buf, "ble=", 0) != 0;
    }
    storage_file_close(f);
    storage_file_free(f);
}
static void save_settings(App* app) {
    storage_common_mkdir(app->storage, "/ext/apps_data/toniekids");
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, SETTINGS_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        char line[192];
        int m = snprintf(
            line, sizeof(line),
            "uppercase=%d\nhide_images=%d\nled_on=%d\nled_color=%d\nled_bright=%d\n"
            "timer_idx=%d\npuffer_idx=%d\ntimer_action=%d\nscroll=%d\nlog=%d\nble=%d\nlist=%d\nexact=%d\nproto=%d\n",
            app->opt_uppercase ? 1 : 0, app->opt_hide_images ? 1 : 0, app->opt_led_on ? 1 : 0,
            app->opt_led_color, app->opt_led_bright, app->opt_timer_idx, app->opt_puffer_idx,
            app->opt_timer_action ? 1 : 0, app->opt_scroll, 0,
            app->opt_ble ? 1 : 0, app->opt_list ? 1 : 0, app->opt_exact ? 1 : 0, app->opt_log ? 1 : 0);
        if(m > 0) storage_file_write(f, line, (size_t)m);
    }
    storage_file_close(f);
    storage_file_free(f);
}
// ---------- Automatische Einrichtung ----------
#define NFC_DIR    "/ext/nfc"
#define IMPORT_DIR TONIE_DIR "/Meine Tonies"
// Tonie-Datei? Entscheidend ist die UID im Kopf der .nfc-Datei (E0 04 03 = SLIX-L).
static bool is_tonie_file(App* app, const char* path) {
    bool ok = false;
    char* buf = malloc(513);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        size_t n = storage_file_read(f, buf, 512);
        buf[n] = 0;
        ok = strstr(buf, "\nUID: E0 04 03") != NULL;
    }
    storage_file_close(f);
    storage_file_free(f);
    free(buf);
    return ok;
}
// Alle .nfc-Dateien direkt in src (ohne Unterordner) nach "Meine Tonies" holen.
// move=true verschiebt, move=false kopiert (Original bleibt). Vorhandenes wird nie ueberschrieben.
static size_t import_files(App* app, const char* src, bool move) {
    StrList names;
    strlist_init(&names);
    File* dir = storage_file_alloc(app->storage);
    if(storage_dir_open(dir, src)) {
        FileInfo fi;
        char name[256];
        while(storage_dir_read(dir, &fi, name, sizeof(name))) {
            if(!(fi.flags & FSF_DIRECTORY) && ends_with_nfc(name)) strlist_append(&names, name);
        }
    }
    storage_dir_close(dir);
    storage_file_free(dir);

    size_t done = 0;
    FuriString* from = furi_string_alloc();
    FuriString* to = furi_string_alloc();
    for(size_t i = 0; i < names.count; i++) {
        furi_string_printf(from, "%s/%s", src, names.items[i]);
        furi_string_printf(to, "%s/%s", IMPORT_DIR, names.items[i]);
        const char* a = furi_string_get_cstr(from);
        const char* b = furi_string_get_cstr(to);
        if(!is_tonie_file(app, a) || storage_file_exists(app->storage, b)) continue;
        storage_simply_mkdir(app->storage, IMPORT_DIR);
        FS_Error err = move ? storage_common_rename(app->storage, a, b) :
                              storage_common_copy(app->storage, a, b);
        if(err == FSE_OK) done++;
    }
    furi_string_free(from);
    furi_string_free(to);
    strlist_clear(&names);
    return done;
}
static void build_series_ordered(App* app);
// Beim Start (und bei OK auf dem leeren Bildschirm): Ordner anlegen, lose Tonies einsortieren,
// Serienliste bauen. Gibt es noch gar keine, Tonies aus dem Ordner der NFC-App kopieren.
static void auto_setup(App* app) {
    storage_simply_mkdir(app->storage, NFC_DIR);
    storage_simply_mkdir(app->storage, TONIE_DIR);
    if(!storage_dir_exists(app->storage, TONIE_DIR)) {
        app->empty_kind = EMPTY_NO_SD;
        return;
    }
    import_files(app, TONIE_DIR, true);
    build_series_ordered(app);
    if(!app->series.count && import_files(app, NFC_DIR, false)) build_series_ordered(app);
    app->empty_kind = EMPTY_NO_FILES;
}
// Serienliste bauen: Favoriten zuerst (in Favoriten-Reihenfolge), dann Rest alphabetisch
static void build_series_ordered(App* app) {
    StrList all;
    strlist_init(&all);
    read_dir(app, TONIE_DIR, true, &all);
    strlist_clear(&app->series);
    for(size_t i = 0; i < app->favorites.count; i++) {
        for(size_t j = 0; j < all.count; j++) {
            if(all.items[j] && strcmp(all.items[j], app->favorites.items[i]) == 0) {
                strlist_append(&app->series, all.items[j]);
                free(all.items[j]);
                all.items[j] = NULL;
                break;
            }
        }
    }
    for(size_t j = 0; j < all.count; j++)
        if(all.items[j]) strlist_append(&app->series, all.items[j]);
    strlist_clear(&all);
    if(app->series_idx >= app->series.count) app->series_idx = 0;
}
static void toggle_favorite(App* app) {
    if(!app->series.count) return;
    const char* cur = app->series.items[app->series_idx];
    int fi = -1;
    for(size_t i = 0; i < app->favorites.count; i++)
        if(strcmp(app->favorites.items[i], cur) == 0) {
            fi = (int)i;
            break;
        }
    if(fi >= 0) {
        free(app->favorites.items[fi]);
        for(size_t i = (size_t)fi; i + 1 < app->favorites.count; i++)
            app->favorites.items[i] = app->favorites.items[i + 1];
        app->favorites.count--;
    } else {
        strlist_append(&app->favorites, cur);
    }
    save_favorites(app);
    // Bewusst KEINE Neu-Sortierung der Serienliste hier: das Markieren soll das Durchblaettern
    // NICHT unterbrechen (Cursor bleibt stehen, nur der Stern erscheint/verschwindet). Die
    // Favoriten wandern erst beim naechsten App-Start nach vorne.
    {
        char line[96];
        snprintf(
            line, sizeof(line), "fav toggle idx=%u now=%d fav_n=%u\n", (unsigned)app->series_idx,
            fi < 0 ? 1 : 0, (unsigned)app->favorites.count);
        diag_write(app, line, false);
    }
}

// ---------- LED ----------
static void led_on(App* app) {
    if(app->opt_led_on)
        furi_hal_light_blink_start(
            LED_COLOR_MASK[app->opt_led_color], LED_BRIGHT_VAL[app->opt_led_bright], 200, 900);
}
static void led_off(void) {
    furi_hal_light_blink_stop();
    furi_hal_light_set(LightRed | LightGreen | LightBlue, 0);
}

// ---------- Spieldauer ----------
// Minuten fuer den aktuellen Tonie aus durations.txt (Schluessel "<Serie>/<Datei>.nfc"),
// 0 = unbekannt.
static uint16_t lookup_duration(App* app) {
    if(!app->series.count || !app->episodes.count) return 0;
    FuriString* key = furi_string_alloc();
    furi_string_printf(
        key, "%s/%s", app->series.items[app->series_idx], app->episodes.items[app->episode_idx]);
    uint16_t mins = 0;
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, DURATIONS_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        uint64_t sz = storage_file_size(f);
        if(sz > 0 && sz < 60000) {
            char* buf = malloc((size_t)sz + 1);
            if(buf) {
                uint16_t rd = storage_file_read(f, buf, (uint16_t)sz);
                buf[rd] = 0;
                const char* kc = furi_string_get_cstr(key);
                size_t kl = strlen(kc);
                char* line = buf;
                while(line && *line) {
                    char* nl = strchr(line, '\n');
                    if(nl) *nl = 0;
                    if(strncmp(line, kc, kl) == 0 && line[kl] == '\t') {
                        mins = (uint16_t)atoi(line + kl + 1);
                        break;
                    }
                    line = nl ? nl + 1 : NULL;
                }
                free(buf);
            }
        }
    }
    storage_file_close(f);
    storage_file_free(f);
    furi_string_free(key);
    return mins;
}
// Auto-Timer scharf schalten: echte Dauer, sonst Fallback aus der Einstellung. Rueckgabe = min (0 = aus).
static uint16_t arm_timer(App* app) {
    if(TIMER_MIN[app->opt_timer_idx] == 0) {
        tk_log(app, "auto-timer AUS -> keine automatische Abschaltung");
        return 0;
    }
    uint16_t real = lookup_duration(app);
    uint16_t puffer = PUFFER_MIN[app->opt_puffer_idx];
    uint16_t mins = (real ? real : TIMER_MIN[app->opt_timer_idx]) + puffer;
    furi_timer_start(app->timer, furi_ms_to_ticks((uint32_t)mins * 60u * 1000u));
    tk_log(
        app, "timer scharf: %umin (%s, puffer +%u), aktion=%s", (unsigned)mins,
        real ? "echte dauer" : "fallback", (unsigned)puffer,
        app->opt_timer_action ? "replay" : "aus");
    return mins;
}

// ---------- Emulation ----------
static NfcCommand listener_cb(NfcGenericEvent event, void* ctx) {
    UNUSED(event);
    UNUSED(ctx);
    return NfcCommandContinue;
}
// Kurzes Protokoll der letzten Wiedergabe: was hat die Box gefragt, was wurde beantwortet?
// Keine UID, keine Namen. Datei: /ext/apps_data/toniekids/box-log.txt
static void write_box_log(App* app) {
    storage_simply_mkdir(app->storage, "/ext/apps_data/toniekids");
    FuriString* o = furi_string_alloc_printf(
        "OpenToniesReborn 3.0\nsignal=%s exact=%lu normal=%lu recovered=%lu\n",
        app->opt_exact ? "exact" : "normal", (unsigned long)otr_stats.exact,
        (unsigned long)otr_stats.normal, (unsigned long)otr_stats.recovered);
    for(int i = 0; i < 256; i++)
        if(otr_stats.rx[i])
            furi_string_cat_printf(
                o, "cmd %02X asked=%lu answered=%lu\n", i, (unsigned long)otr_stats.rx[i],
                (unsigned long)otr_stats.tx[i]);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(
           f, "/ext/apps_data/toniekids/box-log.txt", FSAM_WRITE, FSOM_CREATE_ALWAYS))
        storage_file_write(f, furi_string_get_cstr(o), furi_string_size(o));
    storage_file_close(f);
    storage_file_free(f);
    furi_string_free(o);
}
// Listener starten (Feld an, LED an) fuer bereits geladenes dev/nfc.
static void listener_arm(App* app) {
    if(!app->nfc || !app->dev) return;
    if(otr_engine_supported(app->dev)) {
        app->engine = otr_engine_start(app->nfc, app->dev, app->opt_exact);
        led_on(app);
        return;
    }
    NfcProtocol proto = nfc_device_get_protocol(app->dev);
    const NfcDeviceData* data = nfc_device_get_data(app->dev, proto);
    app->listener = nfc_listener_alloc(app->nfc, proto, data);
    nfc_listener_start(app->listener, listener_cb, app);
    led_on(app);
}
// Listener stoppen (Feld aus, LED aus) — dev/nfc bleiben fuer Replay geladen.
static void listener_disarm(App* app) {
    if(app->engine) {
        otr_engine_stop(app->engine);
        app->engine = NULL;
        if(app->opt_log) write_box_log(app);
    }
    if(app->listener) {
        nfc_listener_stop(app->listener);
        nfc_listener_free(app->listener);
        app->listener = NULL;
    }
    led_off();
}
static bool emulate_start(App* app) {
    if(!app->episodes.count) return false;
    FuriString* path = furi_string_alloc();
    furi_string_printf(
        path, "%s/%s/%s", TONIE_DIR, app->series.items[app->series_idx],
        app->episodes.items[app->episode_idx]);
    app->nfc = nfc_alloc();
    app->dev = nfc_device_alloc();
    bool ok = nfc_device_load(app->dev, furi_string_get_cstr(path));
    furi_string_free(path);
    if(!ok) {
        nfc_device_free(app->dev);
        nfc_free(app->nfc);
        app->dev = NULL;
        app->nfc = NULL;
        return false;
    }
    NfcProtocol proto = nfc_device_get_protocol(app->dev);
    listener_arm(app);
    app->emulating = true;
    app->replay_pending = false;
    tk_log(app, "emulate START: %s", app->episodes.items[app->episode_idx]);
    uint16_t tmin = arm_timer(app);
    {
        char line[128];
        snprintf(
            line, sizeof(line), "emulate ok proto=%s file=%s timer=%umin action=%s\n",
            nfc_device_get_protocol_name(proto), app->episodes.items[app->episode_idx],
            (unsigned)tmin, app->opt_timer_action ? "replay" : "off");
        diag_write(app, line, false);
    }
    return true;
}
static void emulate_stop(App* app) {
    if(app->emulating) tk_log(app, "emulate STOP");
    if(app->timer) furi_timer_stop(app->timer);
    app->replay_pending = false;
    listener_disarm(app);
    if(app->dev) {
        nfc_device_free(app->dev);
        app->dev = NULL;
    }
    if(app->nfc) {
        nfc_free(app->nfc);
        app->nfc = NULL;
    }
    app->emulating = false;
}
// Timer-Callback: nur markieren + Hauptschleife wecken (Release wird sonst ignoriert).
static void timer_cb(void* ctx) {
    App* app = ctx;
    app->timer_fired = true;
    InputEvent ev = {.type = InputTypeRelease, .key = InputKeyMAX};
    furi_message_queue_put(app->queue, &ev, 0);
}
// Marquee-Tick: lange Namen weiterschieben (nur auf Browse-Screens + Laufschrift an).
static void scroll_cb(void* ctx) {
    App* app = ctx;
    // Bewusst ohne Mutex: nur Anzeige-Zustand. scroll_off (aligned uint16) sowie screen/opt_scroll
    // sind auf Cortex-M atomar; schlimmstenfalls ein ungenauer Marquee-Frame, kein Crash/OOB.
    bool list_screen = app->screen == ScreenSearch ||
                       (app->opt_list && !app->preview &&
                        (app->screen == ScreenSeries || app->screen == ScreenEpisode));
    if(list_screen) {
        // Listen: markierte Zeile laeuft durch, aber nur wenn sie zu lang ist.
        if(app->marquee_active) {
            app->scroll_off += MARQUEE_STEP;
            view_port_update(app->view_port);
        }
    } else if(app->opt_scroll && (app->screen == ScreenSeries || app->screen == ScreenEpisode)) {
        app->scroll_off += SCROLL_STEP[app->opt_scroll];
        view_port_update(app->view_port);
    }
}

// ---------- Fernsteuerung per Bluetooth ----------
// Gegenstelle ist die Web-App (Web Bluetooth) auf dem Telefon. Uebertragen wird
// Klartext, zeilenweise mit \n — das laesst sich im Fehlerfall mit jedem
// BLE-Terminal nachstellen, was bei Binaerprotokollen nicht geht.
//
//   PING              -> PONG toniekids 2
//   LIST              -> je Folge "I <Serie>/<Datei>.nfc", am Ende "END <n>"
//   PLAY <Serie>/<Datei>.nfc -> OK PLAY <pfad>   | ERR <grund>
//   STOP              -> OK STOP
//   STATUS            -> ST play <pfad> | ST idle
//   FAVS              -> je Liebling "F <Serie>", am Ende "ENDF <n>"
//   FAV+ <Serie>      -> OK FAV+ <Serie>
//   FAV- <Serie>      -> OK FAV- <Serie>
//
// Die Lieblinge sind dieselbe Liste, die am Geraet mit langem OK gesetzt wird
// (favorites.txt). Telefon und Flipper zeigen damit denselben Stand.
//
// Der Empfang laeuft im BLE-Thread, ausgefuehrt wird ausschliesslich in der
// Hauptschleife (siehe ble_rx_cb).

// Text senden. Zerlegt in Haeppchen und respektiert die Flusskontrolle: schlaegt
// tx fehl, ist der Sendepuffer voll — dann kurz warten statt Daten zu verlieren.
// Rueckgabe false, wenn Puffer voll BLEIBT oder die Verbindung weg ist — der
// Aufrufer (ble_send_list, FAVS-Schleife) bricht dann ab statt die naechste
// Zeile in denselben verstopften Kanal zu werfen.
static bool ble_send(App* app, const char* s) {
    if(!app->ble_on || !app->ble_profile) return false;
    // Ohne Verbindung fuellt sich der Sendepuffer sowieso nie — jedes ble_send
    // wuerde bis zum Gesamtbudget warten, ohne dass eine Antwort kommt.
    if(!app->ble_connected) return false;
    size_t len = strlen(s);
    size_t off = 0;
    // Gesamtbudget je Befehl (statt je Haeppchen). BLE_TX_RETRY * 20 ms war
    // frueher das Budget PRO CHUNK — bei einer langen Nachricht summierte sich
    // das zu mehreren Sekunden, waehrend die Hauptschleife stand.
    uint32_t start = furi_get_tick();
    const uint32_t budget_ms = BLE_TX_RETRY * 20;
    while(off < len) {
        size_t chunk = len - off;
        if(chunk > BLE_TX_CHUNK) chunk = BLE_TX_CHUNK;
        while(!ble_profile_serial_tx(app->ble_profile, (uint8_t*)(s + off), (uint16_t)chunk)) {
            if(furi_get_tick() - start > furi_ms_to_ticks(budget_ms) || !app->ble_connected) {
                tk_log(app, "BLE: tx haengt, Rest verworfen (%u Byte)", (unsigned)(len - off));
                return false;
            }
            furi_delay_ms(20);
        }
        off += chunk;
    }
    return true;
}
static bool ble_sendf(App* app, const char* fmt, ...) {
    char line[BLE_RX_LINE_MAX + 32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    return ble_send(app, line);
}

// Serie + Folge anhand des relativen Pfades auswaehlen ("<Serie>/<Datei>.nfc").
// Setzt denselben Zustand, den auch die Tastenbedienung setzt — damit zeigt der
// Flipper waehrend der Wiedergabe Bild und Namen der richtigen Folge.
static bool select_by_path(App* app, const char* rel) {
    const char* slash = strchr(rel, '/');
    if(!slash || slash == rel || !*(slash + 1)) return false;
    size_t sl = (size_t)(slash - rel);
    for(size_t i = 0; i < app->series.count; i++) {
        const char* s = app->series.items[i];
        if(strlen(s) != sl || strncmp(s, rel, sl) != 0) continue;
        FuriString* p = furi_string_alloc();
        furi_string_printf(p, "%s/%s", TONIE_DIR, s);
        read_dir(app, furi_string_get_cstr(p), false, &app->episodes);
        furi_string_free(p);
        app->sub[0] = 0; // Bluetooth-Auswahl nutzt die flache Liste
        const char* ep = slash + 1;
        for(size_t j = 0; j < app->episodes.count; j++) {
            if(strcmp(app->episodes.items[j], ep) == 0) {
                app->series_idx = i;
                app->episode_idx = j;
                return true;
            }
        }
        // Serie da, Folge nicht. ⚠️ read_dir() hat app->episodes zu diesem
        // Zeitpunkt BEREITS ersetzt — die vorherige Auswahl kann hinter dem
        // Ende der neuen, kuerzeren Liste liegen. Bleibt episode_idx dann
        // stehen, liest der naechste Bildaufbau (reload_icon/draw_callback)
        // ueber den Puffer hinaus. Deshalb hier klemmen, nicht erst dort.
        if(app->episode_idx >= app->episodes.count) app->episode_idx = 0;
        return false;
    }
    return false;
}

// Komplette Sammlung senden. Bewusst aus der Hauptschleife heraus: das liest jedes
// Serienverzeichnis und dauert je nach Sammlungsgroesse einige Sekunden, in denen
// die App nicht auf Tasten reagiert.
static void ble_send_list(App* app) {
    StrList eps;
    strlist_init(&eps);
    size_t total = 0;
    bool abgebrochen = false;
    for(size_t i = 0; i < app->series.count && !abgebrochen; i++) {
        FuriString* p = furi_string_alloc();
        furi_string_printf(p, "%s/%s", TONIE_DIR, app->series.items[i]);
        read_dir(app, furi_string_get_cstr(p), false, &eps);
        furi_string_free(p);
        for(size_t j = 0; j < eps.count; j++) {
            // Beim ersten fehlgeschlagenen Senden abbrechen — sonst laeuft die
            // Schleife weitere Sekunden gegen einen verstopften oder toten
            // Kanal und die Hauptschleife (Tasteneingaben) steht so lange.
            if(!ble_sendf(app, "I %s/%s\n", app->series.items[i], eps.items[j])) {
                abgebrochen = true;
                break;
            }
            total++;
        }
    }
    strlist_clear(&eps);
    if(!abgebrochen) ble_sendf(app, "END %u\n", (unsigned)total);
    tk_log(app, "BLE: LIST %s (%u Folgen)",
           abgebrochen ? "abgebrochen" : "gesendet", (unsigned)total);
}

// Einen Lieblingseintrag entfernen. Gleiche Reihenfolge-Semantik wie
// toggle_favorite: die Serienliste wird NICHT neu sortiert, damit sich die
// Anzeige am Geraet nicht unter den Fingern verschiebt.
static bool fav_remove(App* app, const char* name) {
    for(size_t i = 0; i < app->favorites.count; i++) {
        if(strcmp(app->favorites.items[i], name) != 0) continue;
        free(app->favorites.items[i]);
        for(size_t j = i; j + 1 < app->favorites.count; j++)
            app->favorites.items[j] = app->favorites.items[j + 1];
        app->favorites.count--;
        return true;
    }
    return false;
}

// Einen empfangenen Befehl ausfuehren. Laeuft in der Hauptschleife.
static void ble_handle_cmd(App* app, const char* cmd) {
    tk_log(app, "BLE: rx '%s'", cmd);
    if(strcmp(cmd, "PING") == 0) {
        ble_send(app, "PONG toniekids 2\n");
    } else if(strcmp(cmd, "FAVS") == 0) {
        // Nur lesen, und nur aus der Hauptschleife heraus — geaendert wird die
        // Liste ausschliesslich hier und in toggle_favorite. Kein Mutex noetig,
        // und ein gehaltener Mutex waehrend des Sendens wuerde die Anzeige
        // fuer die Dauer der Uebertragung einfrieren.
        // Wie in ble_send_list: beim ersten Fehler abbrechen statt gegen
        // einen verstopften Kanal weiter zu senden.
        for(size_t i = 0; i < app->favorites.count; i++) {
            if(!ble_sendf(app, "F %s\n", app->favorites.items[i])) { break; }
        }
        ble_sendf(app, "ENDF %u\n", (unsigned)app->favorites.count);
    } else if(strncmp(cmd, "FAV+ ", 5) == 0 || strncmp(cmd, "FAV- ", 5) == 0) {
        bool add = (cmd[3] == '+');
        const char* name = cmd + 5;
        // Leere Namen und unbekannte Serien abweisen — sonst waechst die Liste
        // unbeschraenkt und save_favorites schreibt sie weiter fort.
        if(!*name) { ble_send(app, "ERR leerer Name\n"); return; }
        if(add) {
            bool bekannt = false;
            for(size_t i = 0; i < app->series.count; i++) {
                if(strcmp(app->series.items[i], name) == 0) { bekannt = true; break; }
            }
            if(!bekannt) { ble_sendf(app, "ERR unbekannte Serie: %s\n", name); return; }
        }
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        bool changed = add ? (!is_favorite(app, name) ? (strlist_append(&app->favorites, name), true)
                                                      : false)
                           : fav_remove(app, name);
        if(changed) save_favorites(app);
        furi_mutex_release(app->mutex);
        ble_sendf(app, "OK FAV%c %s\n", add ? '+' : '-', name);
        tk_log(app, "BLE: fav%c %s (%s)", add ? '+' : '-', name, changed ? "geaendert" : "unveraendert");
    } else if(strcmp(cmd, "LIST") == 0) {
        ble_send_list(app);
    } else if(strcmp(cmd, "STOP") == 0) {
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        if(app->emulating) {
            emulate_stop(app);
            app->screen = ScreenEpisode;
            reload_icon(app);
        }
        furi_mutex_release(app->mutex);
        ble_send(app, "OK STOP\n");
    } else if(strcmp(cmd, "STATUS") == 0) {
        // Erst unter dem Mutex kopieren, dann ausserhalb senden — sonst haelt
        // ein blockierendes ble_send die Anzeige (draw_callback nimmt denselben
        // Mutex) minutenlang fest.
        char pfad[256] = {0};
        bool playing = false;
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        playing = app->emulating && app->episodes.count && app->series.count;
        if(playing) {
            snprintf(pfad, sizeof(pfad), "%s/%s",
                     app->series.items[app->series_idx],
                     app->episodes.items[app->episode_idx]);
        }
        furi_mutex_release(app->mutex);
        if(playing) ble_sendf(app, "ST play %s\n", pfad);
        else        ble_send(app, "ST idle\n");
    } else if(strncmp(cmd, "PLAY ", 5) == 0) {
        const char* rel = cmd + 5;
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        if(app->emulating) emulate_stop(app); // laufende Folge zuerst beenden
        bool ok = select_by_path(app, rel);
        if(ok) {
            ok = emulate_start(app);
            if(ok) app->screen = ScreenPlay;
            reload_icon(app);
        }
        if(!ok) {
            // Fehlerzweig: emulate_stop() oben hat emulating=false gesetzt, den
            // Bildschirm aber nicht mitgezogen. Ohne diesen Zweig zeigt der
            // Flipper weiter "SPIELT!", waehrend gar nichts laeuft.
            app->screen = app->episodes.count ? ScreenEpisode : ScreenSeries;
            reload_icon(app);
        }
        furi_mutex_release(app->mutex);
        if(ok)
            ble_sendf(app, "OK PLAY %s\n", rel);
        else
            ble_sendf(app, "ERR nicht gefunden: %s\n", rel);
    } else {
        ble_sendf(app, "ERR unbekannt: %s\n", cmd);
    }
}

// Empfang (BLE-Thread!). Sammelt Bytes bis zum Zeilenende und uebergibt die fertige
// Zeile an die Hauptschleife — hier wird bewusst nichts ausgefuehrt.
static uint16_t ble_rx_cb(SerialServiceEvent event, void* ctx) {
    App* app = ctx;
    if(event.event != SerialServiceEventTypeDataReceived) return 0;
    for(uint16_t i = 0; i < event.data.size; i++) {
        char c = (char)event.data.buffer[i];
        if(c == '\n' || c == '\r') {
            // Nur dispatchen, wenn die Zeile NICHT ueberliefen ist — sonst ist
            // der Anfang verworfen und das Ende waere ein Bruchstueck, das der
            // Aufrufer als eigenen Befehl auffasst.
            if(app->ble_rx_len > 0 && !app->ble_rx_over) {
                app->ble_rx[app->ble_rx_len] = '\0';
                furi_mutex_acquire(app->ble_mutex, FuriWaitForever);
                // Noch ein unerledigter Befehl: der neue wird verworfen. Die Web-App
                // wartet je Befehl auf die Antwort, deshalb ist das kein Normalfall.
                bool took = !app->ble_cmd_pending;
                if(took) {
                    strncpy(app->ble_cmd, app->ble_rx, sizeof(app->ble_cmd) - 1);
                    app->ble_cmd[sizeof(app->ble_cmd) - 1] = '\0';
                    app->ble_cmd_pending = true;
                }
                furi_mutex_release(app->ble_mutex);
                if(took) {
                    // Hauptschleife wecken (gleiches Muster wie der Auto-Timer)
                    InputEvent ev = {.type = InputTypeRelease, .key = InputKeyMAX};
                    furi_message_queue_put(app->queue, &ev, 0);
                }
            }
            app->ble_rx_len = 0;
            app->ble_rx_over = false;
        } else if(app->ble_rx_len < sizeof(app->ble_rx) - 1) {
            if(!app->ble_rx_over) app->ble_rx[app->ble_rx_len++] = c;
        } else {
            // Zu lang: Flag setzen und bis zum naechsten '\n' alles wegwerfen.
            // Frueher wurde nur ble_rx_len auf 0 gesetzt, der Rest ab Byte 192
            // fuellte den Puffer erneut und wurde beim naechsten '\n' als eigener
            // (verstuemmelter) Befehl dispatched.
            app->ble_rx_over = true;
            app->ble_rx_len = 0;
        }
    }
    return event.data.size;
}

static void ble_status_cb(BtStatus status, void* ctx) {
    App* app = ctx;
    // Nur ein bool aus dem BT-Thread — auf Cortex-M atomar, wie beim Laufschrift-Tick.
    app->ble_connected = (status == BtStatusConnected);
    // Und den Zeilenpuffer beim Trennen leeren: sonst wird ein halb empfangener
    // Befehl beim Wiederverbinden mit dem naechsten Anfang verklebt. Waehrend
    // getrennter Verbindung liefert der Stack keine RX-Daten, der Zugriff
    // kollidiert also nicht.
    if(!app->ble_connected) { app->ble_rx_len = 0; app->ble_rx_over = false; }
}

static void ble_start(App* app) {
    if(app->ble_on) return;
    if(!app->bt) app->bt = furi_record_open(RECORD_BT);
    bt_disconnect(app->bt);
    furi_delay_ms(200); // Trennung abwarten, sonst startet das Profil auf einer offenen Verbindung
    // Eigener Schluesselspeicher: sonst ueberschreibt das Pairing mit dem Telefon
    // die gespeicherten Schluessel der offiziellen Flipper-App.
    bt_keys_storage_set_storage_path(app->bt, BLE_KEYS_FILE);
    app->ble_profile = bt_profile_start(app->bt, ble_profile_serial, NULL);
    if(!app->ble_profile) {
        tk_log(app, "BLE: Profilstart fehlgeschlagen");
        bt_keys_storage_set_default_path(app->bt);
        furi_record_close(RECORD_BT);
        app->bt = NULL;
        app->opt_ble = false; // nicht in einer Endlosschleife neu versuchen
        save_settings(app);
        return;
    }
    // Ausdruecklich kein RPC: der Serial-Kanal traegt sonst Protobuf-Rahmen der
    // offiziellen App. Wir wollen die rohen Bytes in unserem Callback.
    ble_profile_serial_set_rpc_active(app->ble_profile, false);
    ble_profile_serial_set_event_callback(app->ble_profile, BLE_RX_LINE_MAX, ble_rx_cb, app);
    bt_set_status_changed_callback(app->bt, ble_status_cb, app);
    furi_hal_bt_start_advertising();
    app->ble_on = true;
    tk_log(app, "BLE: an, wartet auf das Telefon");
}

static void ble_stop(App* app) {
    if(app->bt) {
        if(app->ble_on) {
            bt_set_status_changed_callback(app->bt, NULL, NULL);
            bt_disconnect(app->bt);
            furi_delay_ms(200);
            // Zustand des Flippers wiederherstellen: eigener Schluesselspeicher weg,
            // Standardprofil zurueck — sonst findet die offizielle App ihn nicht mehr.
            bt_keys_storage_set_default_path(app->bt);
            bt_profile_restore_default(app->bt);
            tk_log(app, "BLE: aus, Standardprofil wiederhergestellt");
        }
        furi_record_close(RECORD_BT);
        app->bt = NULL;
    }
    app->ble_profile = NULL;
    app->ble_on = false;
    app->ble_connected = false;
}

// Funkzustand an die Einstellung angleichen. Bewusst ausserhalb jedes Mutex und
// ausserhalb der Callbacks: bt_profile_start startet den zweiten Kern neu.
static void ble_sync(App* app) {
    if(app->opt_ble && !app->ble_on)
        ble_start(app);
    else if(!app->opt_ble && app->ble_on)
        ble_stop(app);
}

// ---------- Zeichnen (Hochformat 64x128) ----------
// V.2: Umbruch nach echter Pixelbreite, letzte Zeile mit ".." wenn der Name noch weitergeht.
// Schneidet nie mitten in ein UTF-8-Zeichen.
static bool wrap_px(
    Canvas* c, int x, int y, int w, const char* s, int max_lines, int line_h, bool draw) {
    const char* p = s;
    int line_no = 0;
    char line[52];
    while(*p && line_no < max_lines) {
        int n = 0, last_space = -1;
        while(p[n] && n < 46) {
            memcpy(line, p, n + 1);
            line[n + 1] = 0;
            if((int)canvas_string_width(c, line) > w) break;
            if(p[n] == ' ') last_space = n;
            n++;
        }
        bool more = p[n] != 0;
        int take = n;
        if(more && line_no == max_lines - 1) {
            while(take > 0) {
                while(take > 0 && (((unsigned char)p[take]) & 0xC0) == 0x80) take--;
                memcpy(line, p, take);
                line[take] = '.';
                line[take + 1] = '.';
                line[take + 2] = 0;
                if((int)canvas_string_width(c, line) <= w) break;
                take--;
            }
            if(draw) canvas_draw_str(c, x, y + line_no * line_h, line);
            return false;
        }
        if(more && last_space > 0) take = last_space;
        while(take > 1 && (((unsigned char)p[take]) & 0xC0) == 0x80) take--;
        if(take < 1) take = 1;
        memcpy(line, p, take);
        line[take] = 0;
        if(draw) canvas_draw_str(c, x, y + line_no * line_h, line);
        p += take;
        while(*p == ' ') p++;
        line_no++;
    }
    return *p == 0;
}
static void draw_wrapped_px(
    Canvas* c, int x, int y, int w, const char* s, int max_lines, int line_h) {
    wrap_px(c, x, y, w, s, max_lines, line_h, true);
}
// V.2: Name unter dem Bild. Passt er in 2 Zeilen normaler Schrift, bleibt sie gross;
// sonst kleine 4x6-Schrift mit bis zu 5 Zeilen, damit der ganze Name zu sehen ist.
static void draw_name_block(Canvas* c, const char* nm) {
    canvas_set_font(c, FontSecondary);
    if(wrap_px(c, 1, TXT_Y, 62, nm, 2, 10, false)) {
        wrap_px(c, 1, TXT_Y, 62, nm, 2, 10, true);
        return;
    }
    canvas_set_custom_u8g2_font(c, font_small_4x6);
    wrap_px(c, 1, TXT_Y_SMALL, 62, nm, 5, TXT_LINE_H_SMALL, true);
    canvas_set_font(c, FontSecondary);
}
static void draw_image(App* app, Canvas* canvas) {
    if(app->ic.valid) {
        int x = (ICON_W - app->ic.w) / 2;
        int h = app->ic.h > IMG_AREA_H ? IMG_AREA_H : app->ic.h; // alte 96er-Bilder oben anzeigen
        canvas_draw_xbm(canvas, x, 0, app->ic.w, h, app->ic.buf);
    } else {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str_aligned(canvas, 32, 40, AlignCenter, AlignCenter, "?");
    }
}
// Namen gemaess Einstellung aufbereiten (GROSS oder unveraendert).
static void disp_name(App* app, const char* raw, char* out, size_t out_sz) {
    if(app->opt_uppercase) {
        to_upper(raw, out, out_sz);
    } else {
        size_t n = strlen(raw);
        if(n > out_sz - 1) n = out_sz - 1;
        memcpy(out, raw, n);
        out[n] = 0;
    }
}
// Favoriten-Stern deckend zeichnen (raeumt den Hintergrund frei), damit er auch ueber
// der Laufschrift sichtbar bleibt.
static void draw_star(Canvas* c, int x, int y) {
    canvas_set_color(c, ColorWhite);
    canvas_draw_box(c, x - 1, y - 1, 15, 15);
    canvas_set_color(c, ColorBlack);
    canvas_draw_xbm(c, x, y, 13, 13, star_bits);
}
// Funkzustand oben rechts, deckend (gleiches Prinzip wie der Favoriten-Stern).
// Klein "bt" = an und wartet, invers "BT" = das Telefon ist verbunden. Der
// Unterschied muss ohne Lesen erkennbar sein, deshalb invers statt nur Text.
static void draw_ble_badge(Canvas* c, App* app) {
    if(!app->ble_on) return;
    const char* t = app->ble_connected ? "BT" : "bt";
    canvas_set_font(c, FontSecondary);
    int w = (int)canvas_string_width(c, t);
    int x = 63 - w - 2, y = 0;
    canvas_set_color(c, app->ble_connected ? ColorBlack : ColorWhite);
    canvas_draw_box(c, x - 2, y, w + 4, 11);
    canvas_set_color(c, app->ble_connected ? ColorWhite : ColorBlack);
    canvas_draw_str(c, x, y + 8, t);
    canvas_set_color(c, ColorBlack);
}

// Aktuellen Wert eines Setup-Eintrags als Text.
static void setting_value(App* app, int i, char* out, size_t n) {
    switch(i) {
    case 0: snprintf(out, n, "%s", app->opt_uppercase ? "GROSS" : "klein"); break;
    case 1: snprintf(out, n, "%s", app->opt_hide_images ? "AUS" : "AN"); break;
    case 2: snprintf(out, n, "%s", app->opt_led_on ? "AN" : "AUS"); break;
    case 3: snprintf(out, n, "%s", LED_COLOR_NAME[app->opt_led_color]); break;
    case 4: snprintf(out, n, "%s", LED_BRIGHT_NAME[app->opt_led_bright]); break;
    case 5: snprintf(out, n, "%s", TIMER_NAME[app->opt_timer_idx]); break;
    case 6: snprintf(out, n, "%s", PUFFER_NAME[app->opt_puffer_idx]); break;
    case 7: snprintf(out, n, "%s", app->opt_timer_action ? "Replay" : "Aus"); break;
    case 8: snprintf(out, n, "%s", app->opt_list ? "Liste" : "Bilder"); break;
    case 9: snprintf(out, n, "%s", app->opt_log ? "AN" : "AUS"); break;
    case 10:
        // Zeigt nicht nur die Einstellung, sondern den tatsaechlichen Funkzustand:
        // "AN" ohne Verbindung sagt sonst nicht, ob das Telefon schon dran ist.
        if(!app->opt_ble)
            snprintf(out, n, "AUS");
        else if(app->ble_connected)
            snprintf(out, n, "VERBUNDEN");
        else
            snprintf(out, n, "%s", app->ble_on ? "wartet" : "startet");
        break;
    case 11: snprintf(out, n, "%s", app->opt_exact ? "GENAU" : "NORMAL"); break;
    case 12: snprintf(out, n, "OK: zeigen"); break;
    default: out[0] = 0; break;
    }
}
// Versteckte Setup-Seite (Zugang: langes Zurueck auf der Serien-/Episoden-Ebene).
// Scrollbare Liste, 3 Eintraege sichtbar; OK aendert, Zurueck speichert.
// V.2: Zeile auf Breite kuerzen, mit ".." am Ende.
static void fit_line(Canvas* c, char* s, size_t sz, int w) {
    if((int)canvas_string_width(c, s) <= w) return;
    size_t n = strlen(s);
    char t[96];
    t[0] = 0;
    while(n > 0) {
        n--;
        while(n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80) n--;
        s[n] = 0;
        snprintf(t, sizeof(t), "%s..", s);
        if((int)canvas_string_width(c, t) <= w) break;
    }
    snprintf(s, sz, "%s", t);
}
// Naechstes UTF-8-Zeichen: Laenge in Bytes ab s[i].
static size_t utf8_len_at(const char* s, size_t i) {
    size_t n = 1;
    while(s[i + n] && (((unsigned char)s[i + n]) & 0xC0) == 0x80) n++;
    return n;
}
// Text einer Listenzeile. Ist es die markierte Zeile und zu lang, laeuft der ganze
// Name als Laufschrift durch ("Name   Name" endlos); sonst wie bisher mit "..".
// Wichtig: Zeichnen laeuft im GUI-Thread mit nur 2 KB Stack. Die Puffer sind deshalb
// statisch statt lokal (sonst Stack-Ueberlauf = Absturz). Nur der GUI-Thread zeichnet.
static char row_t[160];
static char row_loop[330];
static char row_tmp[330];
static void draw_row_text(Canvas* c, App* app, int x, int y, int w, const char* s, bool sel) {
    if(!sel || (int)canvas_string_width(c, (char*)s) <= w) {
        char* t = row_t;
        snprintf(t, sizeof(row_t), "%s", s);
        fit_line(c, t, sizeof(row_t), w);
        canvas_draw_str(c, x, y, t);
        return;
    }
    app->marquee_active = true;
    char* loop = row_loop;
    snprintf(loop, sizeof(row_loop), "%s" MARQUEE_GAP, s);
    int period = (int)canvas_string_width(c, loop); // Breite bis zum Neuanfang
    size_t half = strlen(loop);
    snprintf(loop + half, sizeof(row_loop) - half, "%s", s);
    int px = (int)(app->scroll_off / 8u);
    int cycle = period + MARQUEE_PAUSE_PX;
    int t = cycle > 0 ? px % cycle : 0;
    int shift = t < MARQUEE_PAUSE_PX ? 0 : t - MARQUEE_PAUSE_PX;
    // Startzeichen: so viele Zeichen ueberspringen, bis ihre Breite den Versatz erreicht.
    size_t start = 0;
    char* tmp = row_tmp;
    while(loop[start] && start < half) {
        size_t n = utf8_len_at(loop, start);
        memcpy(tmp, loop, start + n);
        tmp[start + n] = 0;
        if((int)canvas_string_width(c, tmp) > shift) break;
        start += n;
    }
    // Ab dort so viel zeigen, wie in die Zeile passt.
    size_t len = 0;
    const char* p = loop + start;
    while(p[len]) {
        size_t n = utf8_len_at(p, len);
        if(len + n >= sizeof(row_tmp)) break;
        memcpy(tmp, p, len + n);
        tmp[len + n] = 0;
        if((int)canvas_string_width(c, tmp) > w) break;
        len += n;
    }
    memcpy(tmp, p, len);
    tmp[len] = 0;
    canvas_draw_str(c, x, y, tmp);
}
// V.2: Listenansicht wie in der NFC-App: Kopfzeile = aktueller Ordner, darunter
// 10 Zeilen, Auswahl invertiert, Unterordner mit "/" am Ende.
static void draw_list(Canvas* c, App* app, bool eps) {
    StrList* l = eps ? &app->episodes : &app->series;
    size_t idx = eps ? app->episode_idx : app->series_idx;
    canvas_set_font(c, FontSecondary);
    char hb[200];
    if(eps && app->sub[0])
        snprintf(hb, sizeof(hb), "%s/%s", app->series.items[app->series_idx], app->sub);
    else if(eps)
        snprintf(hb, sizeof(hb), "%s", app->series.items[app->series_idx]);
    else
        snprintf(
            hb, sizeof(hb), "Tonies %u/%u", (unsigned)(app->series_idx + 1),
            (unsigned)app->series.count);
    fit_line(c, hb, sizeof(hb), 62);
    canvas_draw_str(c, 1, 8, hb);
    canvas_draw_line(c, 0, 10, 63, 10);
    const size_t rows = 10;
    const int rh = 10, y0 = 12;
    size_t top = idx >= rows / 2 ? idx - rows / 2 : 0;
    if(l->count <= rows)
        top = 0;
    else if(top > l->count - rows)
        top = l->count - rows;
    for(size_t r = 0; r < rows && top + r < l->count; r++) {
        size_t i = top + r;
        const char* raw = l->items[i];
        char nm[96];
        if(eps) {
            char base[80];
            bool f = is_folder_item(raw);
            strip_nfc(raw, base, sizeof(base));
            size_t bl = strlen(base);
            if(f && bl) base[bl - 1] = 0;
            const char* leaf = strrchr(base, '/');
            const char* ep =
                strip_series_prefix(leaf ? leaf + 1 : base, app->series.items[app->series_idx]);
            snprintf(nm, sizeof(nm), "%s%s", ep, f ? "/" : "");
        } else {
            snprintf(nm, sizeof(nm), "%s%s", is_favorite(app, raw) ? "*" : "", raw);
        }
        char up[96];
        disp_name(app, nm, up, sizeof(up));
        int y = y0 + (int)r * rh;
        if(i == idx) {
            canvas_draw_box(c, 0, y, 64, rh);
            canvas_set_color(c, ColorWhite);
        }
        draw_row_text(c, app, 2, y + 8, 60, up, i == idx);
        canvas_set_color(c, ColorBlack);
    }
    canvas_draw_line(c, 0, 114, 63, 114);
}
// Menuepunkt "Speicherort": wo liegen die Protokolle? (kleine Schrift, max. 16 Zeichen)
static void draw_info(Canvas* c, App* app) {
    canvas_set_font(c, FontSecondary);
    canvas_draw_str_aligned(
        c, 32, 9, AlignCenter, AlignBottom, app->opt_log ? "Protokoll AN" : "Protokoll AUS");
    canvas_draw_line(c, 0, 12, 63, 12);
    canvas_set_custom_u8g2_font(c, font_small_4x6);
    canvas_draw_str(c, 0, 22, "Ordner / Folder:");
    canvas_draw_str(c, 0, 31, "SD-Card/");
    canvas_draw_str(c, 0, 39, "apps_data/");
    canvas_draw_str(c, 0, 47, "toniekids/");
    canvas_draw_line(c, 0, 51, 63, 51);
    canvas_draw_str(c, 0, 61, "box-log.txt");
    canvas_draw_str(c, 0, 69, " letzte Musik");
    canvas_draw_str(c, 0, 77, " last playback");
    canvas_draw_str(c, 0, 88, "log.txt");
    canvas_draw_str(c, 0, 96, " App-Ablauf");
    canvas_draw_str(c, 0, 104, " app events");
    canvas_draw_line(c, 0, 108, 63, 108);
    canvas_draw_str(c, 0, 120, "Zurueck / Back");
    canvas_set_font(c, FontSecondary);
}
static void draw_settings(Canvas* canvas, App* app) {
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 32, 6, AlignCenter, AlignTop, "MENUE");
    canvas_draw_line(canvas, 0, 18, 63, 18);
    canvas_set_font(canvas, FontSecondary);
    const int visible = 3;
    int top = (int)app->settings_idx - 1;
    if(top < 0) top = 0;
    if(top > SETTINGS_COUNT - visible) top = SETTINGS_COUNT - visible;
    for(int r = 0; r < visible; r++) {
        int i = top + r;
        int y = 30 + r * 26;
        if(i == (int)app->settings_idx) canvas_draw_str(canvas, 0, y, ">");
        canvas_draw_str(canvas, 8, y, SETTING_LABEL[i]);
        char val[24];
        setting_value(app, i, val, sizeof(val));
        canvas_draw_str(canvas, 10, y + 12, val);
    }
    canvas_draw_line(canvas, 0, 114, 63, 114);
    canvas_draw_str(canvas, 1, 125, "OK aendert");
}
static void draw_results(Canvas* c, App* app);
// Nichts da: sagen, was los ist und wohin die Dateien gehoeren (Deutsch + Englisch).
// Kleine 4x6-Schrift: hoechstens 16 Zeichen pro Zeile.
static void draw_empty(Canvas* c, const char* de, const char* en, const char* k1, const char* k2) {
    canvas_set_font(c, FontSecondary);
    canvas_draw_str_aligned(c, 32, 9, AlignCenter, AlignBottom, "KEINE TONIES");
    canvas_draw_str_aligned(c, 32, 19, AlignCenter, AlignBottom, "NO TONIES");
    canvas_draw_line(c, 0, 22, 63, 22);
    canvas_set_custom_u8g2_font(c, font_small_4x6);
    canvas_draw_str(c, 0, 32, de);
    canvas_draw_str(c, 0, 40, en);
    canvas_draw_str(c, 0, 53, "Dateien hierhin:");
    canvas_draw_str(c, 0, 61, "Put files here:");
    canvas_draw_line(c, 0, 65, 63, 65);
    canvas_draw_str(c, 0, 74, "SD-Card/nfc/");
    canvas_draw_str(c, 0, 82, "Toniebox Figuren");
    canvas_draw_str(c, 0, 90, "/Serie (series)");
    canvas_draw_str(c, 0, 98, "/Name.nfc");
    canvas_draw_line(c, 0, 102, 63, 102);
    canvas_draw_str(c, 0, 114, k1);
    canvas_draw_str(c, 0, 122, k2);
    canvas_set_font(c, FontSecondary);
}
static void draw_notice(Canvas* c, const char* a, const char* b, const char* d, const char* e) {
    canvas_set_font(c, FontSecondary);
    canvas_draw_str_aligned(c, 32, 40, AlignCenter, AlignBottom, a);
    canvas_draw_str_aligned(c, 32, 52, AlignCenter, AlignBottom, b);
    canvas_draw_line(c, 8, 58, 55, 58);
    canvas_draw_str_aligned(c, 32, 72, AlignCenter, AlignBottom, d);
    canvas_draw_str_aligned(c, 32, 84, AlignCenter, AlignBottom, e);
}
static void draw_callback(Canvas* canvas, void* ctx) {
    App* app = ctx;
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    canvas_clear(canvas);
    app->marquee_active = false; // draw_row_text setzt es wieder, wenn noetig

    if(app->screen == ScreenSearch) {
        draw_results(canvas, app);
        furi_mutex_release(app->mutex);
        return;
    }
    if(app->screen == ScreenInfo) {
        draw_info(canvas, app);
        furi_mutex_release(app->mutex);
        return;
    }
    if(app->screen == ScreenSettings) {
        draw_settings(canvas, app);
        furi_mutex_release(app->mutex);
        return;
    }

    if(app->series.count == 0) {
        if(app->empty_kind == EMPTY_LOADING)
            draw_notice(canvas, "Suche", "Tonies...", "Searching", "Tonies...");
        else if(app->empty_kind == EMPTY_NO_SD)
            draw_notice(canvas, "SD-Karte", "pruefen!", "Check", "SD card!");
        else
            draw_empty(
                canvas, "Ordner ist da!", "Folder is ready!", "OK: neu suchen", "OK: search again");
        furi_mutex_release(app->mutex);
        return;
    }

    if(app->screen == ScreenSeries) {
        const char* sname = app->series.items[app->series_idx];
        bool fav = is_favorite(app, sname);
        char nm[80];
        disp_name(app, sname, nm, sizeof(nm));
        if(app->opt_list) {
            draw_list(canvas, app, false);
        } else if(app->opt_hide_images) {
            canvas_set_font(canvas, FontPrimary);
            draw_wrapped_px(canvas, 2, 26, 60, nm, 6, 13);
            if(fav) draw_star(canvas, 1, 1);
        } else {
            draw_image(app, canvas);
            canvas_draw_line(canvas, 0, TXT_SEP_Y, 63, TXT_SEP_Y);
            canvas_set_font(canvas, FontSecondary);
            draw_name_block(canvas, nm);
            if(fav) draw_star(canvas, 1, 1); // Badge ins Bild (oben links), nicht in den Text
        }
        canvas_set_font(canvas, FontSecondary);
        char cnt[16];
        snprintf(cnt, sizeof(cnt), "%u/%u", (unsigned)(app->series_idx + 1), (unsigned)app->series.count);
        if(app->opt_list) {
            canvas_draw_str(canvas, 1, 127, "<Suche");
            canvas_draw_str_aligned(canvas, 63, 127, AlignRight, AlignBottom, "Menue>");
        } else {
            canvas_draw_str_aligned(canvas, 63, 127, AlignRight, AlignBottom, cnt);
            canvas_draw_str(canvas, 1, 127, "<Suche");
        }
    } else if(app->screen == ScreenEpisode) {
        if(app->episodes.count) {
            char base[80];
            bool folder = is_folder_item(app->episodes.items[app->episode_idx]);
            strip_nfc(app->episodes.items[app->episode_idx], base, sizeof(base));
            if(folder) {
                size_t bl = strlen(base);
                if(bl && base[bl - 1] == '/') base[bl - 1] = 0;
            }
            // Folge aus einem Unterordner: nur ihren eigenen Namen zeigen.
            const char* leaf = strrchr(base, '/');
            const char* ep =
                strip_series_prefix(leaf ? leaf + 1 : base, app->series.items[app->series_idx]);
            char nm[80];
            disp_name(app, ep, nm, sizeof(nm));
            if(app->opt_list && !app->preview) {
                draw_list(canvas, app, true);
            } else if(app->opt_hide_images) {
                canvas_set_font(canvas, FontPrimary);
                draw_wrapped_px(canvas, 2, 26, 60, nm, 6, 13);
            } else {
                draw_image(app, canvas);
                canvas_draw_line(canvas, 0, TXT_SEP_Y, 63, TXT_SEP_Y);
                canvas_set_font(canvas, FontSecondary);
                draw_name_block(canvas, nm);
            }
            canvas_set_font(canvas, FontSecondary);
            char cnt[16];
            snprintf(
                cnt, sizeof(cnt), "%u/%u", (unsigned)(app->episode_idx + 1),
                (unsigned)app->episodes.count);
            canvas_draw_str_aligned(canvas, 63, 127, AlignRight, AlignBottom, cnt);
            canvas_draw_str(canvas, 1, 127, folder ? "OK=AUF" : "OK=PLAY");
        } else {
            draw_empty(canvas, "Serie ist leer!", "Series is empty!", "Taste: Zurueck", "Press: Back");
        }
    } else { // ScreenPlay
        if(!app->opt_hide_images) draw_image(app, canvas);
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str_aligned(canvas, 32, 112, AlignCenter, AlignBottom, app->stopping ? "MOMENT" : "SPIELT!");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(canvas, 32, 126, AlignCenter, AlignBottom,
            app->stopping ? "speichere..." : "Zurueck: Stop");
    }
    draw_ble_badge(canvas, app);
    furi_mutex_release(app->mutex);
}

static void input_callback(InputEvent* event, void* ctx) {
    App* app = ctx;
    furi_message_queue_put(app->queue, event, FuriWaitForever);
}

// ---------- Eingabe ----------
static void move_idx(size_t* idx, size_t count, int delta) {
    if(!count) return;
    long v = (long)*idx + delta;
    while(v < 0) v += count;
    v %= (long)count;
    *idx = (size_t)v;
}
// ---------- V.2: Suche ----------
// Kleinschreibung, Umlaute als ae/oe/ue/ss (wie in den Dateinamen der Sammlung).
static void norm_lower(const char* in, char* out, size_t sz) {
    size_t o = 0;
    for(size_t i = 0; in[i] && o + 3 < sz; i++) {
        unsigned char ch = (unsigned char)in[i];
        if(ch == 0xC3 && in[i + 1]) {
            unsigned char n = (unsigned char)in[++i];
            const char* rep = NULL;
            if(n == 0xA4 || n == 0x84) rep = "ae";
            else if(n == 0xB6 || n == 0x96) rep = "oe";
            else if(n == 0xBC || n == 0x9C) rep = "ue";
            else if(n == 0x9F) rep = "ss";
            if(rep) {
                out[o++] = rep[0];
                out[o++] = rep[1];
            }
            continue;
        }
        out[o++] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : (char)ch;
    }
    out[o] = 0;
}
typedef struct {
    ViewDispatcher* vd;
    bool ok;
} SearchAsk;
static void search_done_cb(void* ctx) {
    SearchAsk* a = ctx;
    a->ok = true;
    view_dispatcher_stop(a->vd);
}
static bool search_back_cb(void* ctx) {
    SearchAsk* a = ctx;
    a->ok = false;
    view_dispatcher_stop(a->vd);
    return true;
}
// Tastatur des Flippers zeigen. Liefert false bei Zurueck.
static bool ask_query(App* app) {
    gui_remove_view_port(app->gui, app->view_port);
    SearchAsk a = {.vd = view_dispatcher_alloc(), .ok = false};
    TextInput* ti = text_input_alloc();
    text_input_set_header_text(ti, "Tonie suchen");
    text_input_set_minimum_length(ti, 1);
    text_input_set_result_callback(ti, search_done_cb, &a, app->query, sizeof(app->query), true);
    view_dispatcher_set_event_callback_context(a.vd, &a);
    view_dispatcher_set_navigation_event_callback(a.vd, search_back_cb);
    view_dispatcher_add_view(a.vd, 0, text_input_get_view(ti));
    view_dispatcher_attach_to_gui(a.vd, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_switch_to_view(a.vd, 0);
    view_dispatcher_run(a.vd);
    view_dispatcher_remove_view(a.vd, 0);
    view_dispatcher_free(a.vd);
    text_input_free(ti);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);
    return a.ok && app->query[0];
}
static void search_try(App* app, const char* nq, const char* rel) {
    char nm[256];
    norm_lower(rel, nm, sizeof(nm));
    if(strstr(nm, nq)) strlist_append(&app->results, rel);
}
// Alle Folgen (Serie/Folge und Serie/Ordner/Folge) nach dem Suchtext durchgehen.
static void search_collect(App* app) {
    strlist_clear(&app->results);
    app->result_idx = 0;
    char nq[64];
    norm_lower(app->query, nq, sizeof(nq));
    size_t ql = strlen(nq);
    while(ql && nq[ql - 1] == ' ') nq[--ql] = 0;
    if(!ql) return;
    File* d1 = storage_file_alloc(app->storage);
    File* d2 = storage_file_alloc(app->storage);
    FileInfo fi;
    char name[256], name2[256];
    for(size_t i = 0; i < app->series.count && app->results.count < 300; i++) {
        const char* se = app->series.items[i];
        FuriString* p = furi_string_alloc_printf("%s/%s", TONIE_DIR, se);
        if(storage_dir_open(d1, furi_string_get_cstr(p))) {
            while(storage_dir_read(d1, &fi, name, sizeof(name)) && app->results.count < 300) {
                if(fi.flags & FSF_DIRECTORY) {
                    FuriString* p2 = furi_string_alloc_printf("%s/%s", furi_string_get_cstr(p), name);
                    if(storage_dir_open(d2, furi_string_get_cstr(p2))) {
                        FileInfo fi2;
                        while(storage_dir_read(d2, &fi2, name2, sizeof(name2))) {
                            if(!(fi2.flags & FSF_DIRECTORY) && ends_with_nfc(name2)) {
                                FuriString* rel = furi_string_alloc_printf("%s/%s/%s", se, name, name2);
                                search_try(app, nq, furi_string_get_cstr(rel));
                                furi_string_free(rel);
                            }
                        }
                    }
                    storage_dir_close(d2);
                    furi_string_free(p2);
                } else if(ends_with_nfc(name)) {
                    FuriString* rel = furi_string_alloc_printf("%s/%s", se, name);
                    search_try(app, nq, furi_string_get_cstr(rel));
                    furi_string_free(rel);
                }
            }
        }
        storage_dir_close(d1);
        furi_string_free(p);
    }
    storage_file_free(d1);
    storage_file_free(d2);
    if(app->results.count > 1) strlist_sort(&app->results);
}
// Treffer oeffnen: passende Serie/Ordner laden und direkt das Bild-Fenster zeigen.
static void open_result(App* app, const char* rel) {
    const char* s1 = strchr(rel, '/');
    if(!s1) return;
    size_t sl = (size_t)(s1 - rel);
    for(size_t i = 0; i < app->series.count; i++) {
        const char* se = app->series.items[i];
        if(strlen(se) != sl || strncmp(se, rel, sl) != 0) continue;
        app->series_idx = i;
        const char* rest = s1 + 1;
        const char* s2 = strchr(rest, '/');
        app->sub[0] = 0;
        if(s2) {
            size_t l = (size_t)(s2 - rest);
            if(l >= sizeof(app->sub)) l = sizeof(app->sub) - 1;
            memcpy(app->sub, rest, l);
            app->sub[l] = 0;
        }
        read_level(app, &app->episodes);
        app->episode_idx = 0;
        for(size_t j = 0; j < app->episodes.count; j++) {
            if(strcmp(app->episodes.items[j], rest) == 0) {
                app->episode_idx = j;
                break;
            }
        }
        app->screen = ScreenEpisode;
        app->preview = true;
        app->from_search = true;
        reload_icon(app);
        return;
    }
}
static void draw_results(Canvas* c, App* app) {
    canvas_set_font(c, FontSecondary);
    char hb[64];
    snprintf(hb, sizeof(hb), "%s (%u)", app->query, (unsigned)app->results.count);
    fit_line(c, hb, sizeof(hb), 62);
    canvas_draw_str(c, 1, 8, hb);
    canvas_draw_line(c, 0, 10, 63, 10);
    if(!app->results.count) {
        canvas_draw_str(c, 2, 30, "Nichts");
        canvas_draw_str(c, 2, 42, "gefunden");
    }
    const size_t rows = 10;
    const int rh = 10, y0 = 12;
    size_t idx = app->result_idx, n = app->results.count;
    size_t top = idx >= rows / 2 ? idx - rows / 2 : 0;
    if(n <= rows)
        top = 0;
    else if(top > n - rows)
        top = n - rows;
    for(size_t r = 0; r < rows && top + r < n; r++) {
        size_t i = top + r;
        char base[160];
        strip_nfc(app->results.items[i], base, sizeof(base));
        const char* leaf = strrchr(base, '/');
        char nm[160], up[160];
        snprintf(nm, sizeof(nm), "%s", leaf ? leaf + 1 : base);
        disp_name(app, nm, up, sizeof(up));
        int y = y0 + (int)r * rh;
        if(i == idx) {
            canvas_draw_box(c, 0, y, 64, rh);
            canvas_set_color(c, ColorWhite);
        }
        draw_row_text(c, app, 2, y + 8, 60, up, i == idx);
        canvas_set_color(c, ColorBlack);
    }
    canvas_draw_line(c, 0, 114, 63, 114);
    canvas_draw_str(c, 1, 125, "OK=WAEHLEN");
}
static void handle_key(App* app, InputKey key) {
    // Alle Pfeilrichtungen navigieren (orientierungs-robust); Halten = schnell.
    if(app->screen == ScreenSearch) {
        size_t n = app->results.count;
        app->scroll_off = 0; // neue Auswahl -> Laufschrift von vorne
        if(key == InputKeyUp || key == InputKeyLeft) {
            move_idx(&app->result_idx, n, -1);
        } else if(key == InputKeyDown || key == InputKeyRight) {
            move_idx(&app->result_idx, n, +1);
        } else if(key == InputKeyOk && n) {
            open_result(app, app->results.items[app->result_idx]);
        } else if(key == InputKeyBack) {
            app->screen = ScreenSeries;
            reload_icon(app);
        }
        return;
    }
    if(app->screen == ScreenSeries) {
        size_t n = app->series.count;
        if(key == InputKeyRight && (app->opt_list || !n)) { // rechts = Menue
            app->settings_idx = 0;
            app->screen = ScreenSettings;
            return;
        }
        switch(key) {
        case InputKeyUp:
        case InputKeyLeft:
            move_idx(&app->series_idx, n, -1);
            reload_icon(app);
            break;
        case InputKeyDown:
        case InputKeyRight:
            move_idx(&app->series_idx, n, +1);
            reload_icon(app);
            break;
        case InputKeyOk: {
            if(!app->series.count) { // leere Sammlung: neu einrichten und suchen
                auto_setup(app);
                app->series_idx = 0;
                reload_icon(app);
                break;
            }
            app->sub[0] = 0;
            app->preview = false;
            app->from_search = false;
            read_level(app, &app->episodes);
            app->episode_idx = 0;
            app->screen = ScreenEpisode;
            reload_icon(app);
            break;
        }
        case InputKeyBack:
            app->running = false;
            break;
        default:
            break;
        }
    } else if(app->screen == ScreenEpisode) {
        size_t n = app->episodes.count;
        switch(key) {
        case InputKeyUp:
        case InputKeyLeft:
            move_idx(&app->episode_idx, n, -1);
            reload_icon(app);
            break;
        case InputKeyDown:
        case InputKeyRight:
            move_idx(&app->episode_idx, n, +1);
            reload_icon(app);
            break;
        case InputKeyOk:
            if(n && is_folder_item(app->episodes.items[app->episode_idx])) {
                const char* it = app->episodes.items[app->episode_idx];
                size_t l = strlen(it) - 1;
                if(l >= sizeof(app->sub)) l = sizeof(app->sub) - 1;
                memcpy(app->sub, it, l);
                app->sub[l] = 0;
                app->preview = false;
                app->from_search = false;
                read_level(app, &app->episodes);
                app->episode_idx = 0;
                reload_icon(app);
            } else if(n && app->opt_list && !app->preview) {
                app->preview = true; // erst Bild zeigen, zweites OK spielt ab
                reload_icon(app);
            } else if(emulate_start(app)) {
                app->screen = ScreenPlay;
            }
            break;
        case InputKeyBack:
            if(app->from_search) {
                // zurueck zur Trefferliste, Auswahl bleibt stehen
                app->preview = false;
                app->from_search = false;
                app->screen = ScreenSearch;
            } else if(app->preview) {
                app->preview = false;
            } else if(app->sub[0]) {
                char was[sizeof(app->sub) + 1];
                snprintf(was, sizeof(was), "%s/", app->sub);
                app->sub[0] = 0;
                read_level(app, &app->episodes);
                app->episode_idx = 0;
                for(size_t i = 0; i < app->episodes.count; i++) {
                    if(strcmp(app->episodes.items[i], was) == 0) {
                        app->episode_idx = i;
                        break;
                    }
                }
                reload_icon(app);
            } else {
                app->screen = ScreenSeries;
                reload_icon(app);
            }
            break;
        default:
            break;
        }
    } else if(app->screen == ScreenPlay) {
        if(key == InputKeyBack || key == InputKeyOk) {
            emulate_stop(app);
            app->screen = ScreenEpisode;
            reload_icon(app);
        }
    } else if(app->screen == ScreenInfo) {
        if(key == InputKeyBack || key == InputKeyOk) app->screen = ScreenSettings;
    } else if(app->screen == ScreenSettings) {
        switch(key) {
        case InputKeyUp:
        case InputKeyLeft:
            move_idx(&app->settings_idx, SETTINGS_COUNT, -1);
            break;
        case InputKeyDown:
        case InputKeyRight:
            move_idx(&app->settings_idx, SETTINGS_COUNT, +1);
            break;
        case InputKeyOk:
            switch(app->settings_idx) {
            case 0: app->opt_uppercase = !app->opt_uppercase; break;
            case 1: app->opt_hide_images = !app->opt_hide_images; break;
            case 2: app->opt_led_on = !app->opt_led_on; break;
            case 3: app->opt_led_color = (app->opt_led_color + 1) % LED_COLOR_COUNT; break;
            case 4: app->opt_led_bright = (app->opt_led_bright + 1) % LED_BRIGHT_COUNT; break;
            case 5: app->opt_timer_idx = (app->opt_timer_idx + 1) % TIMER_COUNT; break;
            case 6: app->opt_puffer_idx = (app->opt_puffer_idx + 1) % PUFFER_COUNT; break;
            case 7: app->opt_timer_action = !app->opt_timer_action; break;
            case 8: app->opt_list = !app->opt_list; break;
            case 9:
                app->opt_log = !app->opt_log;
                if(app->opt_log) log_start(app); // frisches Log beim Einschalten
                break;
            // Nur die Einstellung kippen. Das eigentliche Starten/Stoppen macht die
            // Hauptschleife (Soll-Ist-Abgleich) - es startet den zweiten Kern neu und
            // darf deshalb nicht unter dem Zeichen-Mutex laufen.
            case 10: app->opt_ble = !app->opt_ble; break;
            case 11: app->opt_exact = !app->opt_exact; break;
            case 12: app->screen = ScreenInfo; break;
            default: break;
            }
            save_settings(app);
            break;
        case InputKeyBack:
            save_settings(app);
            app->screen = ScreenSeries;
            reload_icon(app);
            break;
        default:
            break;
        }
    }
}

// ---------- App ----------
static App* app_alloc(void) {
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    // Eigener, kleiner Mutex nur fuer die Befehlsuebergabe. Nie zusammen mit
    // app->mutex halten — verschachtelte Sperren haengen lautlos fuer immer.
    app->ble_mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app->storage = furi_record_open(RECORD_STORAGE);
    app->gui = furi_record_open(RECORD_GUI);
    app->timer = furi_timer_alloc(timer_cb, FuriTimerTypeOnce, app);
    app->view_port = view_port_alloc();
    view_port_set_orientation(app->view_port, ViewPortOrientationVertical);
    strlist_init(&app->series);
    strlist_init(&app->episodes);
    strlist_init(&app->results);
    strlist_init(&app->favorites);
    app->screen = ScreenSeries;
    app->running = true;
    view_port_draw_callback_set(app->view_port, draw_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);
    app->scroll_timer = furi_timer_alloc(scroll_cb, FuriTimerTypePeriodic, app);
    furi_timer_start(app->scroll_timer, furi_ms_to_ticks(120));
    return app;
}
static void app_free(App* app) {
    emulate_stop(app);
    ble_stop(app); // Funk zurueck auf das Standardprofil, bevor die App verschwindet
    if(app->scroll_timer) {
        furi_timer_stop(app->scroll_timer);
        furi_timer_free(app->scroll_timer);
    }
    if(app->timer) furi_timer_free(app->timer);
    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    strlist_clear(&app->series);
    strlist_clear(&app->episodes);
    strlist_clear(&app->results);
    strlist_clear(&app->favorites);
    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_STORAGE);
    furi_message_queue_free(app->queue);
    furi_mutex_free(app->ble_mutex);
    furi_mutex_free(app->mutex);
    free(app);
}

int32_t toniekids_app(void* p) {
    UNUSED(p);
    App* app = app_alloc();
    load_favorites(app);
    load_settings(app);
    auto_setup(app);
    reload_icon(app);
    {
        char line[128];
        snprintf(
            line, sizeof(line),
            "start series=%u fav=%u icon_c=%d up=%d img=%d led=%d timer=%s orient=vertical first=%s\n",
            (unsigned)app->series.count, (unsigned)app->favorites.count, app->ic.valid ? 1 : 0,
            app->opt_uppercase ? 1 : 0, app->opt_hide_images ? 1 : 0, app->opt_led_on ? 1 : 0,
            TIMER_NAME[app->opt_timer_idx], app->series.count ? app->series.items[0] : "-");
        diag_write(app, line, true);
    }
    log_start(app);
    view_port_update(app->view_port);
    ble_sync(app); // war Bluetooth zuletzt an, gleich beim Start wieder anbieten

    InputEvent event;
    while(app->running) {
        if(furi_message_queue_get(app->queue, &event, FuriWaitForever) == FuriStatusOk) {
            if(app->timer_fired) {
                // Auto-Timer abgelaufen: je nach Aktion beenden oder Replay-Bounce.
                furi_mutex_acquire(app->mutex, FuriWaitForever);
                app->timer_fired = false;
                if(app->screen == ScreenPlay) {
                    if(app->replay_pending) {
                        app->replay_pending = false; // 5s vorbei -> wieder aufstellen
                        listener_arm(app);
                        arm_timer(app);
                        tk_log(app, "replay: 5s um -> wieder aufgestellt");
                    } else if(app->opt_timer_action) {
                        tk_log(app, "replay: Timer abgelaufen -> 5s aus");
                        listener_disarm(app); // Replay: kurz weg (Feld aus), 5s Pause
                        app->replay_pending = true;
                        furi_timer_start(app->timer, furi_ms_to_ticks(5000));
                    } else {
                        tk_log(app, "auto-aus: Timer abgelaufen -> Emulation beenden");
                        emulate_stop(app); // Aus: Emulation beenden (Strom sparen)
                        app->screen = ScreenEpisode;
                        reload_icon(app);
                    }
                } else {
                    tk_log(app, "Timer feuerte ausserhalb der Wiedergabe (ignoriert)");
                }
                furi_mutex_release(app->mutex);
                view_port_update(app->view_port);
            }
            // Befehl vom Telefon: der BLE-Thread hat die Zeile nur abgelegt und geweckt,
            // ausgefuehrt wird sie hier. Kopie ziehen und den kleinen Mutex sofort wieder
            // freigeben — ble_handle_cmd nimmt selbst app->mutex.
            bool have_cmd = false;
            char cmd[BLE_RX_LINE_MAX];
            furi_mutex_acquire(app->ble_mutex, FuriWaitForever);
            if(app->ble_cmd_pending) {
                strncpy(cmd, app->ble_cmd, sizeof(cmd) - 1);
                cmd[sizeof(cmd) - 1] = '\0';
                app->ble_cmd_pending = false;
                have_cmd = true;
            }
            furi_mutex_release(app->ble_mutex);
            if(have_cmd) {
                ble_handle_cmd(app, cmd);
                view_port_update(app->view_port);
            }

            bool nav = (event.key == InputKeyUp || event.key == InputKeyDown ||
                        event.key == InputKeyLeft || event.key == InputKeyRight);
            if(event.type == InputTypeShort && event.key == InputKeyLeft &&
               app->screen == ScreenSeries) {
                // V.2: Links auf der Serienliste = Suche mit Tastatur
                if(ask_query(app)) {
                    furi_mutex_acquire(app->mutex, FuriWaitForever);
                    search_collect(app);
                    app->screen = ScreenSearch;
                    furi_mutex_release(app->mutex);
                }
                view_port_update(app->view_port);
            } else if(event.type == InputTypeShort || (event.type == InputTypeRepeat && nav)) {
                if(app->screen == ScreenPlay &&
                   (event.key == InputKeyBack || event.key == InputKeyOk)) {
                    // Das Stoppen kann dauern: erst den Hinweis zeichnen lassen.
                    app->stopping = true;
                    view_port_update(app->view_port);
                    furi_delay_ms(80);
                }
                furi_mutex_acquire(app->mutex, FuriWaitForever);
                handle_key(app, event.key);
                app->stopping = false;
                furi_mutex_release(app->mutex);
                view_port_update(app->view_port);
            } else if(event.type == InputTypeLong && event.key == InputKeyOk) {
                // Langes OK: Serie als Favorit markieren/entfernen
                furi_mutex_acquire(app->mutex, FuriWaitForever);
                if(app->screen == ScreenSeries) toggle_favorite(app);
                furi_mutex_release(app->mutex);
                view_port_update(app->view_port);
            } else if(event.type == InputTypeLong && event.key == InputKeyBack) {
                // Verstecktes Setup: langes Zurueck (nicht offensichtlich fuer Kinder)
                furi_mutex_acquire(app->mutex, FuriWaitForever);
                if(app->screen == ScreenSeries || app->screen == ScreenEpisode) {
                    app->settings_idx = 0;
                    app->screen = ScreenSettings;
                }
                furi_mutex_release(app->mutex);
                view_port_update(app->view_port);
            }
            // Funk an die Einstellung angleichen (im Setup umgeschaltet). Muss hier
            // stehen: startet den zweiten Kern neu und darf keinen Mutex halten.
            ble_sync(app);
        }
    }
    app_free(app);
    return 0;
}
