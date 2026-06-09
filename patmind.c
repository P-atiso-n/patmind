/*
 * patmind - a star map note-taking application
 * Notes as stars, connections as constellations
 * Pure C + ncurses, Linux
 */

#define _GNU_SOURCE
/* ncursesw = wide-character ncurses; required for proper UTF-8 / Cyrillic */
#include <ncursesw/ncurses.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <unistd.h>
#include <wchar.h>

/* ── UTF-8 helper functions ──────────────────────────────────────────────── */

/* Return byte-length of the UTF-8 sequence starting at *s (1-4) */
static inline int utf8_seqlen(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1; /* continuation byte — treat as 1 */
}

/* Is this byte a UTF-8 continuation byte (10xxxxxx)? */
static inline int utf8_is_cont(unsigned char c) {
    return (c & 0xC0) == 0x80;
}

/* Count Unicode codepoints (visual characters) in a UTF-8 string.
   Used for cursor column arithmetic. */
static int utf8_strlen(const char *s) {
    int n = 0;
    while (*s) {
        if (!utf8_is_cont((unsigned char)*s)) n++;
        s++;
    }
    return n;
}

/* Number of bytes for the codepoint whose first byte is at buf[byte_pos].
   Used to advance/retreat the byte cursor by one visual character. */
static int utf8_char_bytes_at(const char *buf, int byte_pos) {
    return utf8_seqlen((unsigned char)buf[byte_pos]);
}

/* Move byte cursor left by one codepoint (skip over continuation bytes). */
static int utf8_prev_char(const char *buf, int byte_pos) {
    if (byte_pos <= 0) return 0;
    byte_pos--;
    while (byte_pos > 0 && utf8_is_cont((unsigned char)buf[byte_pos]))
        byte_pos--;
    return byte_pos;
}

#define MAX_STARS       256
#define MAX_NAME        64
#define MAX_CONTENT     8192
#define NOTES_DIR       "patmind_notes"
#define SIDEBAR_W       22
#define STATUS_H        1

/* Star color palette - muted cosmic tones like the reference */
typedef struct {
    int r, g, b;
    int pair_id;
} StarColor;

/* A note/star */
typedef struct {
    char name[MAX_NAME];
    char content[MAX_CONTENT];
    int x, y;              /* position on canvas */
    int word_count;
    int color_idx;
    int radius;            /* visual size 1-4 */
    int brightness;        /* 1-3 */
} Star;

/* An edge between two stars (constellation line) */
typedef struct {
    int a, b;
} Edge;

/* Background star (decorative, small dots) */
typedef struct {
    int x, y;
    int size; /* 0=dot, 1=small */
} BGStar;

/* ---- globals ---- */
Star   stars[MAX_STARS];
int    star_count = 0;

Edge   edges[MAX_STARS * 4];
int    edge_count = 0;

BGStar bg_stars[400];
int    bg_star_count = 0;

int selected_star = -1;  /* currently selected/editing star */
int sidebar_scroll = 0;

/* ncurses color pair IDs */
#define COLOR_BG_PAIR      1
#define COLOR_SIDEBAR_PAIR 2
#define COLOR_STATUS_PAIR  3
#define COLOR_DIM_PAIR     4
#define COLOR_TITLE_PAIR   5

/* star color pairs start at 10 */
#define STAR_COLOR_BASE    10
#define NUM_STAR_COLORS    12

/* editor state */
int editing = 0;
int editor_cursor = 0;

/* view offset for panning */
int view_x = 0, view_y = 0;

/* ---- easter egg state ---- */
int  egg_key_seq   = 0;       /* index into konami-like sequence */
int  egg_stars_burst = 0;     /* countdown for starburst animation */
int  egg_void_mode = 0;       /* "the void stares back" mode */
int  egg_total_words = 0;     /* triggers on high word count milestone */
int  egg_pan_count = 0;       /* counts total panning steps */
/* Konami-ish sequence: UP UP DOWN DOWN LEFT RIGHT LEFT RIGHT */
static const int egg_sequence[] = {
    KEY_UP, KEY_UP, KEY_DOWN, KEY_DOWN,
    KEY_LEFT, KEY_RIGHT, KEY_LEFT, KEY_RIGHT
};
#define EGG_SEQ_LEN 8

/* ---- forward declarations ---- */
void save_star(int idx);
void load_all_notes(void);
int  count_words(const char *s);
void draw_all(WINDOW *canvas, WINDOW *sidebar, WINDOW *status);
void draw_bg_stars(WINDOW *w);
void draw_stars(WINDOW *w);
void draw_edges(WINDOW *w);
void draw_sidebar(WINDOW *w);
void draw_status(WINDOW *w);
void draw_editor(WINDOW *w, int star_idx);
void open_editor(int star_idx);
void parse_links(int star_idx);
int  find_star_by_name(const char *name);
void add_edge(int a, int b);
void generate_bg_stars(int W, int H);
void init_star_colors(void);
int  star_radius(int words);
int  star_brightness(int words);
void draw_star_glyph(WINDOW *w, int y, int x, int radius, int color_pair, int bright);
void input_name_dialog(WINDOW *w, char *out, int maxlen, int y, int x);
void draw_egg_effects(WINDOW *w);

/* ---- color setup ---- */
void init_star_colors(void) {
    /* Use standard bright colors with transparent (-1) background */
    int palette[NUM_STAR_COLORS] = {
        COLOR_WHITE,    /* warm white */
        COLOR_CYAN,     /* cold blue-white */
        COLOR_RED,      /* mars red */
        COLOR_BLUE,     /* neptune blue */
        COLOR_YELLOW,   /* saturn gold */
        COLOR_GREEN,    /* uranus teal */
        COLOR_MAGENTA,  /* venus/purple */
        COLOR_WHITE,    /* white */
        COLOR_CYAN,     /* sky blue */
        COLOR_RED,      /* coral */
        COLOR_GREEN,    /* mint */
        COLOR_YELLOW,   /* pale yellow */
    };
    for (int i = 0; i < NUM_STAR_COLORS; i++) {
        init_pair(STAR_COLOR_BASE + i, palette[i], -1);
    }
}

int star_radius(int words) {
    if (words < 5)   return 1;
    if (words < 20)  return 2;
    if (words < 60)  return 3;
    return 4;
}

int star_brightness(int words) {
    if (words < 10)  return 1;
    if (words < 40)  return 2;
    return 3;
}

void draw_star_glyph(WINDOW *w, int y, int x, int radius, int color_pair, int bright) {
    /* Always bold for visibility; extra attrs for bright stars */
    attr_t attrs = COLOR_PAIR(color_pair) | A_BOLD;
    (void)bright; /* brightness now always max for clarity */

    wattron(w, attrs);

    switch (radius) {
        case 1:
            mvwaddch(w, y, x, '+');
            break;
        case 2:
            mvwaddch(w, y, x, '*');
            break;
        case 3:
            mvwaddch(w, y,   x,   'O');
            mvwaddch(w, y-1, x,   '+');
            mvwaddch(w, y+1, x,   '+');
            mvwaddch(w, y,   x-1, '+');
            mvwaddch(w, y,   x+1, '+');
            break;
        case 4:
            mvwaddch(w, y,   x,   '@');
            mvwaddch(w, y-1, x,   '*');
            mvwaddch(w, y+1, x,   '*');
            mvwaddch(w, y,   x-2, '.');
            mvwaddch(w, y,   x+2, '.');
            mvwaddch(w, y-1, x-1, '.');
            mvwaddch(w, y-1, x+1, '.');
            mvwaddch(w, y+1, x-1, '.');
            mvwaddch(w, y+1, x+1, '.');
            break;
    }
    wattroff(w, attrs);
}

/* ---- file I/O ---- */
void ensure_dir(void) {
    struct stat st;
    if (stat(NOTES_DIR, &st) != 0) {
        mkdir(NOTES_DIR, 0755);
    }
}

void save_star(int idx) {
    ensure_dir();
    char path[256];
    snprintf(path, sizeof(path), "%s/%s.txt", NOTES_DIR, stars[idx].name);
    FILE *f = fopen(path, "w");
    if (!f) return;

    /* Store metadata as first line comment, content after */
    fprintf(f, "#patmind x=%d y=%d color=%d\n",
            stars[idx].x, stars[idx].y, stars[idx].color_idx);
    fprintf(f, "%s", stars[idx].content);
    fclose(f);
}

void load_all_notes(void) {
    ensure_dir();
    star_count = 0;
    edge_count = 0;

    DIR *d = opendir(NOTES_DIR);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && star_count < MAX_STARS) {
        int len = strlen(ent->d_name);
        if (len < 5) continue;
        if (strcmp(ent->d_name + len - 4, ".txt") != 0) continue;

        char path[256];
        snprintf(path, sizeof(path), "%s/%s", NOTES_DIR, ent->d_name);

        FILE *f = fopen(path, "r");
        if (!f) continue;

        Star *s = &stars[star_count];
        memset(s, 0, sizeof(Star));

        /* strip .txt from name */
        strncpy(s->name, ent->d_name, len - 4);
        s->name[len - 4] = '\0';

        /* defaults */
        s->x = 50 + rand() % 100;
        s->y = 10 + rand() % 30;
        s->color_idx = rand() % NUM_STAR_COLORS;

        char line[256];
        int first = 1;
        int content_pos = 0;

        while (fgets(line, sizeof(line), f)) {
            if (first && strncmp(line, "#patmind ", 9) == 0) {
                sscanf(line, "#patmind x=%d y=%d color=%d",
                       &s->x, &s->y, &s->color_idx);
                first = 0;
                continue;
            }
            first = 0;
            int ll = strlen(line);
            if (content_pos + ll < MAX_CONTENT - 1) {
                memcpy(s->content + content_pos, line, ll);
                content_pos += ll;
            }
        }
        s->content[content_pos] = '\0';
        fclose(f);

        s->word_count = count_words(s->content);
        s->radius     = star_radius(s->word_count);
        s->brightness = star_brightness(s->word_count);
        star_count++;
    }
    closedir(d);

    /* rebuild edges from links */
    for (int i = 0; i < star_count; i++) {
        parse_links(i);
    }
}

int count_words(const char *s) {
    int count = 0, in_word = 0;
    while (*s) {
        if (isspace((unsigned char)*s)) {
            in_word = 0;
        } else if (!in_word) {
            in_word = 1;
            count++;
        }
        s++;
    }
    return count;
}

/* Parse [[link]] syntax and create edges */
void parse_links(int idx) {
    const char *s = stars[idx].content;
    const char *p = s;
    while ((p = strstr(p, "[[")) != NULL) {
        p += 2;
        const char *end = strstr(p, "]]");
        if (!end) break;
        int len = end - p;
        if (len > 0 && len < MAX_NAME) {
            char target[MAX_NAME];
            strncpy(target, p, len);
            target[len] = '\0';
            int ti = find_star_by_name(target);
            if (ti >= 0 && ti != idx) {
                add_edge(idx, ti);
            }
        }
        p = end + 2;
    }
}

int find_star_by_name(const char *name) {
    for (int i = 0; i < star_count; i++) {
        if (strcasecmp(stars[i].name, name) == 0) return i;
    }
    return -1;
}

void add_edge(int a, int b) {
    /* avoid duplicates */
    for (int i = 0; i < edge_count; i++) {
        if ((edges[i].a == a && edges[i].b == b) ||
            (edges[i].a == b && edges[i].b == a)) return;
    }
    if (edge_count < MAX_STARS * 4) {
        edges[edge_count].a = a;
        edges[edge_count].b = b;
        edge_count++;
    }
}

/* ---- infinite procedural background stars ----
   No array needed. For every visible canvas cell we hash its world
   coordinates and decide on-the-fly whether a bg star sits there.
   Same hash -> same result every frame, so the field never flickers. */

static unsigned int cell_hash(int wx, int wy) {
    unsigned int x = (unsigned int)wx;
    unsigned int y = (unsigned int)wy;
    unsigned int h = x * 2654435761u ^ y * 2246822519u;
    h ^= h >> 16;
    h *= 0x45d9f3bu;
    h ^= h >> 16;
    return h;
}

/* kept for call-site compatibility; does nothing now */
void generate_bg_stars(int W, int H) { (void)W; (void)H; }

/* ---- constellation edge drawing ---- */
/* Pick a char that best represents the slope of this segment */
static chtype edge_char(int dx, int dy) {
    /* dx/dy are the step direction (+/-1 each) and dominant axis */
    int adx = abs(dx), ady = abs(dy);
    if (ady == 0)                    return '-';   /* horizontal */
    if (adx == 0)                    return '|';   /* vertical   */
    /* diagonal — pick slash based on direction */
    if ((dx > 0) == (dy > 0))        return '\\';  /* top-left → bottom-right */
    return '/';                                     /* top-right → bottom-left */
}

void draw_constellation_edge(WINDOW *w, int y0, int x0, int y1, int x1,
                              int color_pair_a, int color_pair_b) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);

    int ox0 = x0, oy0 = y0; /* save for midpoint */

    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    /* total steps for midpoint detection */
    int total = (dx > -dy) ? dx : -dy;
    int step  = 0;
    int mid   = total / 2;
    (void)ox0; (void)oy0;

    while (1) {
        if (x0 >= 0 && y0 >= 0 && x0 < maxx && y0 < maxy) {
            /* midpoint: draw a bright accent glyph in color of star B */
            if (step == mid) {
                wattron(w, COLOR_PAIR(color_pair_b) | A_BOLD);
                mvwaddch(w, y0, x0, '*');
                wattroff(w, COLOR_PAIR(color_pair_b) | A_BOLD);
            } else {
                /* normal segment char: directional */
                int sdx = (x1 != x0) ? (x1 > x0 ? 1 : -1) : 0;
                int sdy = (y1 != y0) ? (y1 > y0 ? 1 : -1) : 0;
                chtype ch = edge_char(sdx, sdy);
                /* first half: color A, second half: color A dimmer */
                int cp = (step < mid) ? color_pair_a : color_pair_a;
                wattron(w, COLOR_PAIR(cp));
                mvwaddch(w, y0, x0, ch);
                wattroff(w, COLOR_PAIR(cp));
            }
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        step++;
    }
}

/* ---- drawing ---- */
void draw_bg_stars(WINDOW *w) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);
    wattron(w, COLOR_PAIR(COLOR_DIM_PAIR));
    /* iterate every visible cell; use hash to decide star presence */
    for (int sy = 0; sy < maxy; sy++) {
        for (int sx = 0; sx < maxx; sx++) {
            int wx = sx + view_x;
            int wy = sy + view_y;
            unsigned int h = cell_hash(wx, wy);
            /* ~1 in 14 cells gets a dot, ~1 in 90 gets a bright dot */
            if ((h & 0x0F) == 0) {
                char ch = ((h >> 4) & 0x0F) == 0 ? '*' : '.';
                mvwaddch(w, sy, sx, ch);
            }
        }
    }
    wattroff(w, COLOR_PAIR(COLOR_DIM_PAIR));
}

void draw_edges(WINDOW *w) {
    for (int i = 0; i < edge_count; i++) {
        Star *a = &stars[edges[i].a];
        Star *b = &stars[edges[i].b];
        int ax = a->x - view_x;
        int ay = a->y - view_y;
        int bx = b->x - view_x;
        int by = b->y - view_y;
        int cpa = STAR_COLOR_BASE + a->color_idx;
        int cpb = STAR_COLOR_BASE + b->color_idx;
        draw_constellation_edge(w, ay, ax, by, bx, cpa, cpb);
    }
}

void draw_stars(WINDOW *w) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);

    for (int i = 0; i < star_count; i++) {
        int sx = stars[i].x - view_x;
        int sy = stars[i].y - view_y;
        if (sx < 0 || sy < 0 || sx >= maxx || sy >= maxy) continue;

        int cp = STAR_COLOR_BASE + stars[i].color_idx;

        /* highlight selected */
        if (i == selected_star) {
            wattron(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);
            if (sy > 0)          mvwaddch(w, sy - 1, sx,     '-');
            if (sy < maxy - 1)   mvwaddch(w, sy + 1, sx,     '-');
            if (sx > 0)          mvwaddch(w, sy,     sx - 1, '|');
            if (sx < maxx - 1)   mvwaddch(w, sy,     sx + 1, '|');
            wattroff(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);
        }

        draw_star_glyph(w, sy, sx, stars[i].radius, cp, stars[i].brightness);

        /* label */
        int lx = sx + 2;
        int ly = sy - 1;
        if (ly < 0) ly = sy + 1;
        if (lx + (int)strlen(stars[i].name) >= maxx) lx = sx - (int)strlen(stars[i].name) - 1;
        if (lx < 0) lx = 0;

        wattron(w, COLOR_PAIR(cp) | A_BOLD);
        mvwprintw(w, ly, lx, "%s", stars[i].name);
        wattroff(w, COLOR_PAIR(cp) | A_BOLD);
    }
}

void draw_sidebar(WINDOW *w) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);

    werase(w);

    /* vertical separator - plain | chars */
    wattron(w, COLOR_PAIR(COLOR_SIDEBAR_PAIR) | A_BOLD);
    for (int y = 0; y < maxy; y++)
        mvwaddch(w, y, maxx - 1, '|');
    wattroff(w, COLOR_PAIR(COLOR_SIDEBAR_PAIR) | A_BOLD);

    wattron(w, COLOR_PAIR(COLOR_TITLE_PAIR) | A_BOLD);
    mvwprintw(w, 0, 1, "* PATMIND");
    wattroff(w, COLOR_PAIR(COLOR_TITLE_PAIR) | A_BOLD);

    wattron(w, COLOR_PAIR(COLOR_SIDEBAR_PAIR));
    mvwprintw(w, 1, 1, "-------------------");
    mvwprintw(w, 2, 1, "Stars: %-4d", star_count);
    mvwprintw(w, 3, 1, "-------------------");

    int row = 4;
    for (int i = sidebar_scroll; i < star_count && row < maxy - 3; i++, row++) {
        int cp = STAR_COLOR_BASE + stars[i].color_idx;
        if (i == selected_star) {
            wattron(w, A_REVERSE | A_BOLD);
        } else {
            wattron(w, COLOR_PAIR(cp) | A_BOLD);
        }

        char sym = (stars[i].radius >= 3) ? 'O' : (stars[i].radius == 2 ? 'o' : '.');
        char line[24];
        snprintf(line, sizeof(line), " %c %-16s", sym, stars[i].name);
        mvwprintw(w, row, 0, "%-21s", line);

        if (i == selected_star)
            wattroff(w, A_REVERSE | A_BOLD);
        else
            wattroff(w, COLOR_PAIR(cp) | A_BOLD);
    }

    wattron(w, COLOR_PAIR(COLOR_SIDEBAR_PAIR));
    mvwprintw(w, maxy - 2, 1, "-------------------");
    if (star_count > 0) {
        /* easter egg: if a star named "patmind" exists, wink at the user */
        int self_ref = find_star_by_name("patmind");
        if (self_ref >= 0) {
            wattron(w, COLOR_PAIR(STAR_COLOR_BASE + stars[self_ref].color_idx) | A_BOLD);
            mvwprintw(w, maxy - 1, 1, "i know you.");
            wattroff(w, COLOR_PAIR(STAR_COLOR_BASE + stars[self_ref].color_idx) | A_BOLD);
        } else {
            mvwprintw(w, maxy - 1, 1, "%d/%d",
                      (selected_star >= 0 ? selected_star + 1 : 0), star_count);
        }
    }
    wattroff(w, COLOR_PAIR(COLOR_SIDEBAR_PAIR));
}

void draw_status(WINDOW *w) {
    werase(w);
    wattron(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);
    /* easter egg: void mode replaces status bar */
    if (egg_void_mode) {
        mvwprintw(w, 0, 0,
            "  the void stares back. keep writing.                                               ");
    } else if (egg_stars_burst > 0) {
        mvwprintw(w, 0, 0,
            "  * * * a new constellation is born * * *                                          ");
    } else {
        mvwprintw(w, 0, 0,
            " patmind  [SPACE] new star  [ENTER] edit  [TAB] next  [<>^v] pan  [D] delete  [Q] quit");
    }
    wattroff(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);
}

/* draw easter egg overlay effects on canvas */
void draw_egg_effects(WINDOW *w) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);

    /* starburst: random bright sparks across canvas */
    if (egg_stars_burst > 0) {
        int sparks = egg_stars_burst * 3;
        if (sparks > 40) sparks = 40;
        for (int i = 0; i < sparks; i++) {
            int sy = rand() % maxy;
            int sx = rand() % maxx;
            int cp = STAR_COLOR_BASE + (rand() % NUM_STAR_COLORS);
            wattron(w, COLOR_PAIR(cp) | A_BOLD);
            static const char *glyphs[] = {"*", "+", "x", "o", "."};
            mvwprintw(w, sy, sx, "%s", glyphs[rand() % 5]);
            wattroff(w, COLOR_PAIR(cp) | A_BOLD);
        }
        egg_stars_burst--;
    }

    /* void mode: dim the whole canvas slightly with sparse symbols */
    if (egg_void_mode) {
        wattron(w, COLOR_PAIR(COLOR_DIM_PAIR));
        /* draw faint eyes at corners */
        mvwprintw(w, 1,        1,        "* .");
        mvwprintw(w, 1,        maxx - 4, ". *");
        mvwprintw(w, maxy - 2, 1,        ". *");
        mvwprintw(w, maxy - 2, maxx - 4, "* .");
        wattroff(w, COLOR_PAIR(COLOR_DIM_PAIR));
    }
}

/* ---- name input mini-dialog ---- */
void input_name_dialog(WINDOW *w, char *out, int maxlen, int y, int x) {
    int maxy, maxx;
    getmaxyx(w, maxy, maxx);
    (void)maxy;

    int dw = 30;
    if (x + dw > maxx) x = maxx - dw - 1;
    if (x < 0) x = 0;

    wattron(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);
    mvwprintw(w, y, x, "[ Name: ");
    wattroff(w, COLOR_PAIR(COLOR_STATUS_PAIR) | A_BOLD);

    echo();
    curs_set(1);
    wmove(w, y, x + 8);
    wgetnstr(w, out, maxlen - 1);
    noecho();
    curs_set(0);

    /* strip trailing spaces/newlines */
    int l = strlen(out);
    while (l > 0 && (out[l-1] == '\n' || out[l-1] == ' ')) out[--l] = '\0';
}

/* ---- full-screen editor ---- */
void open_editor(int star_idx) {
    if (star_idx < 0 || star_idx >= star_count) return;

    Star *s = &stars[star_idx];

    /* create a full-window editor overlay */
    int rows, cols;
    getmaxyx(stdscr, rows, cols);

    WINDOW *ew = newwin(rows, cols, 0, 0);
    keypad(ew, TRUE);

    /* work on a copy */
    char buf[MAX_CONTENT];
    strncpy(buf, s->content, MAX_CONTENT - 1);
    buf[MAX_CONTENT - 1] = '\0';
    int cur = strlen(buf);

    /* raw() lets us catch Ctrl+S before the terminal does (no XOFF) */
    raw();
    noecho();
    curs_set(1);

    /* Content area: centered column with padding */
    /* CONTENT_W: readable line width; MARGIN: left offset to center it */
    #define EDITOR_CONTENT_W 72

    while (1) {
        werase(ew);

        int margin = (cols - EDITOR_CONTENT_W) / 2;
        if (margin < 2) margin = 2;

        int cp_star = STAR_COLOR_BASE + s->color_idx;

        /* ── decorative top border ── */
        wattron(ew, COLOR_PAIR(cp_star));
        for (int x = margin; x < margin + EDITOR_CONTENT_W; x++)
            mvwaddch(ew, 0, x, '-');
        wattroff(ew, COLOR_PAIR(cp_star));

        /* ── BIG spaced-out title (simulate large font via letter spacing) ── */
        /* Build spaced name: insert space between every char */
        char spaced[MAX_NAME * 2 + 1];
        int si = 0;
        /* Iterate codepoints for spacing; toupper skipped (Cyrillic-safe) */
        int k = 0;
        while (s->name[k] && si < (int)sizeof(spaced) - 5) {
            int seqlen = utf8_seqlen((unsigned char)s->name[k]);
            for (int kk = 0; kk < seqlen && s->name[k+kk]; kk++)
                spaced[si++] = s->name[k + kk];
            spaced[si++] = ' ';
            k += seqlen;
        }
        if (si > 0) si--; /* remove trailing space */
        spaced[si] = '\0';

        /* center the spaced title */
        /* si is byte count; for centering we need visual width (codepoints) */
        int title_vis = utf8_strlen(spaced);
        int title_x = margin + (EDITOR_CONTENT_W - title_vis) / 2;
        if (title_x < margin) title_x = margin;

        wattron(ew, COLOR_PAIR(cp_star) | A_BOLD);
        mvwprintw(ew, 2, title_x, "%s", spaced);
        wattroff(ew, COLOR_PAIR(cp_star) | A_BOLD);

        /* star glyph flanking the title */
        wattron(ew, COLOR_PAIR(cp_star) | A_BOLD);
        if (title_x > margin + 2)
            mvwprintw(ew, 2, title_x - 2, "*");
        mvwprintw(ew, 2, title_x + title_vis + 1, "*");
        wattroff(ew, COLOR_PAIR(cp_star) | A_BOLD);

        /* ── subtitle line: word count + hint ── */
        wattron(ew, COLOR_PAIR(COLOR_SIDEBAR_PAIR));
        int wc = count_words(buf);
        char sub[128];
        snprintf(sub, sizeof(sub), "~ %d word%s ~  [[name]] to link",
                 wc, wc == 1 ? "" : "s");
        int sub_x = margin + (EDITOR_CONTENT_W - (int)strlen(sub)) / 2;
        if (sub_x < margin) sub_x = margin;
        mvwprintw(ew, 3, sub_x, "%s", sub);
        wattroff(ew, COLOR_PAIR(COLOR_SIDEBAR_PAIR));

        /* ── separator ── */
        wattron(ew, COLOR_PAIR(cp_star));
        for (int x = margin; x < margin + EDITOR_CONTENT_W; x++)
            mvwaddch(ew, 4, x, '-');
        wattroff(ew, COLOR_PAIR(cp_star));

        /* ── draw content, wrapped at EDITOR_CONTENT_W, starting at margin ── */
        int content_start_y = 6;
        int tw = EDITOR_CONTENT_W;
        int ty = content_start_y;
        int tx = 0; /* visual column offset within content width */
        int cur_screen_y = content_start_y, cur_screen_x = margin;

        int buflen = (int)strlen(buf);
        int i = 0;
        while (i <= buflen) {
            /* record cursor position before this character */
            if (i == cur) {
                cur_screen_y = ty;
                cur_screen_x = margin + tx;
            }
            if (i == buflen) break;

            unsigned char c = (unsigned char)buf[i];

            if (c == '\n') {
                ty++;
                tx = 0;
                i++;
                continue;
            }

            /* word-wrap */
            if (tx >= tw) {
                ty++;
                tx = 0;
            }

            /* determine byte length of this UTF-8 codepoint */
            int seqlen = utf8_seqlen(c);

            if (ty < rows - 2) {
                /* copy the codepoint bytes into a tiny null-terminated string
                   and let mvwprintw / the terminal handle the rendering */
                char glyphbuf[8] = {0};
                for (int k = 0; k < seqlen && (i+k) < buflen; k++)
                    glyphbuf[k] = buf[i + k];
                wattron(ew, COLOR_PAIR(COLOR_BG_PAIR) | A_BOLD);
                mvwprintw(ew, ty, margin + tx, "%s", glyphbuf);
                wattroff(ew, COLOR_PAIR(COLOR_BG_PAIR) | A_BOLD);
            }

            i += seqlen;
            tx++; /* one visual column per codepoint (CJK would need 2, but
                     Cyrillic is always 1 — acceptable simplification) */
        }

        /* ── bottom hint ── */
        wattron(ew, COLOR_PAIR(COLOR_SIDEBAR_PAIR));
        mvwprintw(ew, rows - 1, margin, "ESC / Ctrl+S  save & close");
        wattroff(ew, COLOR_PAIR(COLOR_SIDEBAR_PAIR));

        wmove(ew, cur_screen_y, cur_screen_x);
        wrefresh(ew);

        int ch = wgetch(ew);

        if (ch == 27 || ch == ('s' & 0x1f)) { /* ESC or Ctrl+S */
            break;

        } else if (ch == KEY_BACKSPACE || ch == 127) {
            /* delete one full UTF-8 codepoint to the left */
            if (cur > 0) {
                int prev = utf8_prev_char(buf, cur);
                int l    = strlen(buf);
                memmove(buf + prev, buf + cur, l - cur + 1);
                cur = prev;
            }

        } else if (ch == KEY_DC) {
            /* delete codepoint under cursor */
            int l = strlen(buf);
            if (cur < l) {
                int seq = utf8_char_bytes_at(buf, cur);
                memmove(buf + cur, buf + cur + seq, l - cur - seq + 1);
            }

        } else if (ch == KEY_LEFT) {
            if (cur > 0) cur = utf8_prev_char(buf, cur);

        } else if (ch == KEY_RIGHT) {
            if (cur < (int)strlen(buf))
                cur += utf8_char_bytes_at(buf, cur);

        } else if (ch == KEY_HOME) {
            cur = 0;

        } else if (ch == KEY_END) {
            cur = strlen(buf);

        } else if (ch == '\n' || ch == '\r') {
            int l = strlen(buf);
            if (l < MAX_CONTENT - 2) {
                memmove(buf + cur + 1, buf + cur, l - cur + 1);
                buf[cur] = '\n';
                cur++;
            }

        } else if (ch >= 32 && ch < 127) {
            /* plain ASCII character */
            int l = strlen(buf);
            if (l < MAX_CONTENT - 2) {
                memmove(buf + cur + 1, buf + cur, l - cur + 1);
                buf[cur] = (char)ch;
                cur++;
            }

        } else if (ch >= 0x80) {
            /* First byte of a UTF-8 multibyte sequence (e.g. Cyrillic).
               wgetch in raw() mode returns one byte at a time.
               We assemble the full sequence by reading remaining bytes. */
            unsigned char seq[4] = {0};
            seq[0] = (unsigned char)ch;
            int seqlen = utf8_seqlen(seq[0]);
            for (int si = 1; si < seqlen; si++) {
                int nb = wgetch(ew);
                if (nb == ERR) break;
                seq[si] = (unsigned char)nb;
            }
            int l = strlen(buf);
            if (l + seqlen < MAX_CONTENT - 1) {
                memmove(buf + cur + seqlen, buf + cur, l - cur + 1);
                for (int si = 0; si < seqlen; si++)
                    buf[cur + si] = (char)seq[si];
                cur += seqlen;
            }
        }
    }

    cbreak();   /* back to normal cooked mode, disables raw() */
    noecho();
    curs_set(0);

    /* commit */
    strncpy(s->content, buf, MAX_CONTENT - 1);
    s->word_count = count_words(s->content);
    s->radius     = star_radius(s->word_count);
    s->brightness = star_brightness(s->word_count);

    save_star(star_idx);

    /* easter egg: naming a star exactly "void" toggles void mode */
    if (strcasecmp(s->name, "void") == 0) {
        egg_void_mode = !egg_void_mode;
    }

    /* easter egg: 100+ words in one note → starburst */
    if (s->word_count >= 100 && egg_total_words < 100) {
        egg_stars_burst = 20;
    }
    egg_total_words = 0;
    for (int i = 0; i < star_count; i++) egg_total_words += stars[i].word_count;

    /* easter egg: naming a star "patmind" shows a special message in sidebar */
    /* (handled in draw_sidebar via name check) */

    /* rebuild edges */
    edge_count = 0;
    for (int i = 0; i < star_count; i++) parse_links(i);

    delwin(ew);
}

/* ---- main ---- */
int main(void) {
    /* Must be called before initscr() so ncurses uses the system locale
       (typically UTF-8) for wide-character rendering */
    setlocale(LC_ALL, "");

    srand(time(NULL));

    /* init ncurses */
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    nodelay(stdscr, FALSE);

    if (!has_colors()) {
        endwin();
        fprintf(stderr, "patmind requires a color terminal.\n");
        return 1;
    }

    start_color();
    use_default_colors(); /* -1 = transparent, use terminal's own background */

    /* All pairs with -1 bg so terminal background shows through */
    init_pair(COLOR_BG_PAIR,      COLOR_WHITE,   -1);
    init_pair(COLOR_SIDEBAR_PAIR, COLOR_CYAN,    -1);
    init_pair(COLOR_STATUS_PAIR,  COLOR_CYAN,    -1);
    init_pair(COLOR_DIM_PAIR,     COLOR_WHITE,   -1);
    init_pair(COLOR_TITLE_PAIR,   COLOR_CYAN,    -1);

    init_star_colors();

    int rows, cols;
    getmaxyx(stdscr, rows, cols);

    /* windows */
    WINDOW *sidebar = newwin(rows - STATUS_H, SIDEBAR_W, 0, 0);
    WINDOW *canvas  = newwin(rows - STATUS_H, cols - SIDEBAR_W, 0, SIDEBAR_W);
    WINDOW *status  = newwin(STATUS_H, cols, rows - STATUS_H, 0);

    keypad(canvas,  TRUE);
    keypad(sidebar, TRUE);

    /* No wbkgd - use terminal's own background color */

    int crows, ccols;
    getmaxyx(canvas, crows, ccols);

    generate_bg_stars(ccols, crows);
    load_all_notes();

    /* main loop */
    int running = 1;
    while (running) {
        /* redraw */
        werase(canvas);
        draw_bg_stars(canvas);
        draw_edges(canvas);
        draw_stars(canvas);
        draw_egg_effects(canvas);
        draw_sidebar(sidebar);
        draw_status(status);

        wrefresh(sidebar);
        wrefresh(canvas);
        wrefresh(status);

        int ch = wgetch(canvas);

        getmaxyx(canvas, crows, ccols);

        switch (ch) {
            case 'q':
            case 'Q':
                running = 0;
                break;

            /* panning + konami egg sequence check */
            case KEY_LEFT:
                view_x -= 4;
                egg_pan_count++;
                /* egg: pan 200 times → void mode toggle */
                if (egg_pan_count == 200) egg_void_mode = !egg_void_mode;
                if (ch == egg_sequence[egg_key_seq]) egg_key_seq++;
                else egg_key_seq = (ch == egg_sequence[0]) ? 1 : 0;
                if (egg_key_seq >= EGG_SEQ_LEN) {
                    egg_stars_burst = 15; /* konami: starburst! */
                    egg_key_seq = 0;
                }
                break;
            case KEY_RIGHT:
                view_x += 4;
                egg_pan_count++;
                if (egg_pan_count == 200) egg_void_mode = !egg_void_mode;
                if (ch == egg_sequence[egg_key_seq]) egg_key_seq++;
                else egg_key_seq = (ch == egg_sequence[0]) ? 1 : 0;
                if (egg_key_seq >= EGG_SEQ_LEN) { egg_stars_burst = 15; egg_key_seq = 0; }
                break;
            case KEY_UP:
                view_y -= 2;
                if (ch == egg_sequence[egg_key_seq]) egg_key_seq++;
                else egg_key_seq = (ch == egg_sequence[0]) ? 1 : 0;
                if (egg_key_seq >= EGG_SEQ_LEN) { egg_stars_burst = 15; egg_key_seq = 0; }
                break;
            case KEY_DOWN:
                view_y += 2;
                if (ch == egg_sequence[egg_key_seq]) egg_key_seq++;
                else egg_key_seq = (ch == egg_sequence[0]) ? 1 : 0;
                if (egg_key_seq >= EGG_SEQ_LEN) { egg_stars_burst = 15; egg_key_seq = 0; }
                break;

            /* new star on SPACE */
            case ' ': {
                if (star_count >= MAX_STARS) break;

                /* ask for name */
                char newname[MAX_NAME] = {0};
                input_name_dialog(canvas, newname, MAX_NAME, crows / 2, ccols / 2 - 15);
                if (strlen(newname) == 0) break;

                /* check duplicate */
                if (find_star_by_name(newname) >= 0) break;

                Star *ns = &stars[star_count];
                memset(ns, 0, sizeof(Star));
                strncpy(ns->name, newname, MAX_NAME - 1);
                /* place roughly in center of view */
                ns->x = view_x + ccols / 2 + (rand() % 20 - 10);
                ns->y = view_y + crows / 2 + (rand() % 10 - 5);
                ns->color_idx = rand() % NUM_STAR_COLORS;
                ns->word_count = 0;
                ns->radius = 1;
                ns->brightness = 1;
                selected_star = star_count;
                star_count++;
                save_star(selected_star);
                /* open editor immediately */
                open_editor(selected_star);
                break;
            }

            /* edit selected star */
            case '\n':
            case KEY_ENTER:
                if (selected_star >= 0) {
                    open_editor(selected_star);
                }
                break;

            /* tab: cycle through stars */
            case '\t': {
                if (star_count == 0) break;
                selected_star = (selected_star + 1) % star_count;
                /* re-read canvas size in case terminal was resized */
                int tw, th;
                getmaxyx(canvas, th, tw);
                /* center view on the star (allow negative offsets) */
                view_x = stars[selected_star].x - tw / 2;
                view_y = stars[selected_star].y - th / 2;
                /* sync sidebar scroll */
                sidebar_scroll = selected_star > 4 ? selected_star - 4 : 0;
                break;
            }

            /* delete selected star */
            case KEY_DC:
            case 'd': {
                if (selected_star < 0) break;
                char path[256];
                snprintf(path, sizeof(path), "%s/%s.txt",
                         NOTES_DIR, stars[selected_star].name);
                remove(path);

                /* shift array */
                int del = selected_star;
                for (int i = del; i < star_count - 1; i++)
                    stars[i] = stars[i + 1];
                star_count--;

                /* fix edges */
                int ne = 0;
                for (int i = 0; i < edge_count; i++) {
                    int a = edges[i].a, b = edges[i].b;
                    if (a == del || b == del) continue;
                    if (a > del) a--;
                    if (b > del) b--;
                    edges[ne].a = a;
                    edges[ne].b = b;
                    ne++;
                }
                edge_count = ne;

                if (selected_star >= star_count) selected_star = star_count - 1;
                break;
            }

            /* reload */
            case 'r':
            case 'R':
                load_all_notes();
                generate_bg_stars(ccols, crows);
                break;

            default:
                break;
        }
    }

    delwin(canvas);
    delwin(sidebar);
    delwin(status);
    endwin();

    printf("\npatmind closed. Notes saved in ./%s/\n", NOTES_DIR);
    return 0;
}
