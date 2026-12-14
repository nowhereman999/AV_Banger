/* sfbank.c - shared song banks and the run-time bank choice. See sfbank.h. */
#include "sfbank.h"
#include "plat.h"
#include "midi.h"
#include "song.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

/* ---------------------------------------------------------------- banks.txt */
typedef struct {
    char file[256], path[1024], name[SFBANK_NAME_MAX + 1];
    double gain;
    int present;
    unsigned size_mb;
} entry_t;

static void dir_of(const char *path, char *dir, size_t cap)
{
    const char *sl = strrchr(path, '/');
    if (!sl) snprintf(dir, cap, ".");
    else if (sl == path) snprintf(dir, cap, "/");
    else snprintf(dir, cap, "%.*s", (int)(sl - path), path);
}
static const char *base_of(const char *path) { const char *sl = strrchr(path, '/'); return sl ? sl + 1 : path; }

static int valid_name(const char *s, size_t n)
{
    if (n < 1 || n > SFBANK_NAME_MAX) return 0;
    for (size_t i = 0; i < n; i++) if (!isupper((unsigned char)s[i]) && !isdigit((unsigned char)s[i])) return 0;
    return 1;
}
/* NAME for a file without a banks.txt line: letters/digits of the stem, upper case, 8 at most */
static void name_from_file(const char *file, char *name)
{
    unsigned k = 0;
    for (const char *p = file; *p && *p != '.' && k < SFBANK_NAME_MAX; p++)
        if (isalnum((unsigned char)*p)) name[k++] = (char)toupper((unsigned char)*p);
    name[k] = 0;
    if (!k) strcpy(name, "BANK");
}
static void stat_entry(entry_t *e)
{
    struct stat st;
    e->present = stat(e->path, &st) == 0 && S_ISREG(st.st_mode);
    e->size_mb = e->present ? (unsigned)((st.st_size + (1 << 20) - 1) >> 20) : 0;
}
/* Read DIR/banks.txt. Lines: FILE GAIN NAME. '#' starts a comment. Bad lines are skipped (logged once
 * per read). FILE is a plain name in DIR (no '/', no leading '.'). Returns the number of entries. */
static unsigned read_list(const char *dir, entry_t *list, int log_bad)
{
    char path[1100]; snprintf(path, sizeof path, "%s/banks.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512]; unsigned n = 0, lineno = 0;
    while (n < SFBANK_MAX && fgets(line, sizeof line, f)) {
        lineno++;
        char *h = strchr(line, '#'); if (h) *h = 0;
        char file[256], gs[64], name[64]; int k = sscanf(line, "%255s %63s %63s", file, gs, name);
        if (k <= 0) continue;
        char *end = NULL; double g = k >= 2 ? strtod(gs, &end) : 0;
        for (char *p = name; k >= 3 && *p; p++) *p = (char)toupper((unsigned char)*p);
        int ok = k == 3 && end && !*end && g >= 0.05 && g <= 4.0 && !strchr(file, '/') && file[0] != '.'
                 && valid_name(name, strlen(name));
        if (!ok) { if (log_bad) plat_log("soundfont: %s line %u ignored (want: FILE GAIN NAME)", path, lineno); continue; }
        entry_t *e = &list[n++];
        snprintf(e->file, sizeof e->file, "%s", file);
        snprintf(e->path, sizeof e->path, "%s/%s", dir, file);
        snprintf(e->name, sizeof e->name, "%s", name);
        e->gain = g;
        stat_entry(e);
    }
    fclose(f);
    return n;
}

double sfbank_gain_for(const char *path)
{
    if (!path || !path[0]) return SFBANK_GAIN_DEFAULT;
    char dir[1024]; dir_of(path, dir, sizeof dir);
    entry_t list[SFBANK_MAX]; unsigned n = read_list(dir, list, 0);
    for (unsigned i = 0; i < n; i++) if (!strcmp(list[i].file, base_of(path))) return list[i].gain;
    return SFBANK_GAIN_DEFAULT;
}

/* ---------------------------------------------------------------- start-up bank */
/* DIR/default.txt: one word, a bank NAME from banks.txt or a file name in DIR. */
static int read_default(const char *dir, char *word, size_t cap)
{
    char path[1100]; snprintf(path, sizeof path, "%s/default.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[300]; int got = 0;
    while (!got && fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#'); if (h) *h = 0;
        char w[256]; if (sscanf(line, "%255s", w) == 1) { snprintf(word, cap, "%s", w); got = 1; }
    }
    fclose(f);
    return got;
}
/* default.txt word -> banks.txt line (1-16), else 0 (and *path for a plain file in DIR) */
static unsigned default_entry(const char *dir, const char *word, entry_t *list, unsigned n, char *path, size_t cap)
{
    char up[256]; size_t k = 0;
    for (; word[k] && k < sizeof up - 1; k++) up[k] = (char)toupper((unsigned char)word[k]);
    up[k] = 0;
    for (unsigned i = 0; i < n; i++) if (!strcmp(list[i].name, up) || !strcmp(list[i].file, word)) return i + 1;
    path[0] = 0;
    if (!strchr(word, '/') && word[0] != '.') snprintf(path, cap, "%s/%s", dir, word);
    return 0;
}
const char *sfbank_startup(const char *g, char *out, unsigned cap)
{
    if (!g || !g[0]) return g;
    char dir_[1024], word[256], p[1100]; dir_of(g, dir_, sizeof dir_);
    entry_t list[SFBANK_MAX]; unsigned n = read_list(dir_, list, 0);
    struct stat st;
    if (read_default(dir_, word, sizeof word)) {
        unsigned i = default_entry(dir_, word, list, n, p, sizeof p);
        if (i && list[i - 1].present) {
            snprintf(out, cap, "%s", list[i - 1].path);
            plat_log("soundfont: start-up bank %s from %s/default.txt", list[i - 1].name, dir_);
            return out;
        }
        if (!i && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode)) {
            snprintf(out, cap, "%s", p);
            plat_log("soundfont: start-up bank %s from %s/default.txt", word, dir_);
            return out;
        }
        plat_log("soundfont: %s/default.txt names %s, which is not there; ignored", dir_, word);
    }
    if (stat(g, &st) == 0 && S_ISREG(st.st_mode)) { snprintf(out, cap, "%s", g); return out; }
    for (unsigned i = 0; i < n; i++)
        if (list[i].present) {
            snprintf(out, cap, "%s", list[i].path);
            plat_log("soundfont: %s is not there; start-up bank %s (first bank in %s/banks.txt that is)", g, list[i].name, dir_);
            return out;
        }
    plat_log("soundfont: %s is not there and no bank in %s/banks.txt is; using the -F bank", g, dir_);
    return NULL;
}
/* the banks.txt line default.txt names now (0 = none / not listed) */
static unsigned default_number(const char *dir_)
{
    char word[256], p[1100];
    if (!dir_[0] || !read_default(dir_, word, sizeof word)) return 0;
    entry_t list[SFBANK_MAX]; unsigned n = read_list(dir_, list, 0);
    return default_entry(dir_, word, list, n, p, sizeof p);
}
static int write_default(const char *dir_, unsigned n)
{
    char path[1100], tmp[1120]; snprintf(path, sizeof path, "%s/default.txt", dir_);
    if (n == 0) { if (remove(path) && errno != ENOENT) return SFB_MISSING; plat_log("soundfont: default.txt removed: the next start uses the -G bank"); return SFB_OK; }
    entry_t list[SFBANK_MAX]; unsigned cnt = read_list(dir_, list, 0);
    if (n > cnt) return SFB_NOENTRY;
    if (!list[n - 1].present) return SFB_MISSING;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) { plat_log("soundfont: cannot write %s: %s", tmp, strerror(errno)); return SFB_MISSING; }
    fprintf(f, "# start-up song / live MIDI bank (SOUNDFONT DEFAULT n writes this; delete it for the -G bank)\n%s\n", list[n - 1].name);
    int bad = fflush(f) || fsync(fileno(f)); bad |= fclose(f);
    if (bad || rename(tmp, path)) { remove(tmp); plat_log("soundfont: cannot write %s", path); return SFB_MISSING; }
    plat_log("soundfont: default.txt = %s: the next start uses bank %u", list[n - 1].name, n);
    return SFB_OK;
}

#ifdef NO_MIDI
sfbank_ref_t *sfbank_acquire(const char *p, char *e, unsigned c) { (void)p; if (c) snprintf(e, c, "no MIDI"); return NULL; }

void sfbank_release(sfbank_ref_t *b) { (void)b; }
void *sfbank_sfont(sfbank_ref_t *b) { (void)b; return NULL; }
double sfbank_gain(sfbank_ref_t *b) { (void)b; return SFBANK_GAIN_DEFAULT; }
unsigned sfbank_users(const char *p) { (void)p; return 0; }
unsigned sfbank_loaded(void) { return 0; }
void sfbank_lock(sfbank_ref_t *b) {(void)b;}
void sfbank_unlock(sfbank_ref_t *b) {(void)b;}
sfbank_ref_t *sfbank_acquire_live(const char *p,char *e,unsigned c){return sfbank_acquire(p,e,c);}
void sfbank_init(const char *p) { (void)p; }
void sfbank_shutdown(void) {}
int sfbank_select(unsigned n) { (void)n; return SFB_NOENTRY; }
int sfbank_select_name(const char *s, unsigned n) { (void)s; (void)n; return SFB_NOENTRY; }
void sfbank_get_status(sfbank_status_t *st) { memset(st, 0, sizeof *st); }
int sfbank_entry(unsigned i, char *nm, int *p, unsigned *s, unsigned *g, int *c)
{ (void)i; nm[0] = 0; *p = 0; *s = 0; *g = 0; *c = 0; return SFB_NOENTRY; }
int sfbank_wait_idle(unsigned ms) { (void)ms; return 0; }
int sfbank_set_default(unsigned n) { (void)n; return SFB_NOENTRY; }
#else
#include "vlc_song_engine.h"
#include <fluidsynth.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

/* ---------------------------------------------------------------- shared copies */
struct sfbank_ref {
    char path[1024];
    fluid_settings_t *settings;
    fluid_synth_t *holder;          /* owns the sfont; never renders */
    fluid_sfont_t *sfont;
    double gain;
    unsigned users;
    int live_domain;
    pthread_mutex_t voice_mx;
    int loading;
    struct sfbank_ref *next;
};
static pthread_mutex_t reg_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t reg_cv = PTHREAD_COND_INITIALIZER;
static struct sfbank_ref *banks;
/* Live MIDI and scheduled songs use separate sample-reference domains.
 * Song rendering must never hold a mutex needed by the audio thread. */
void sfbank_lock(sfbank_ref_t *b) { if(b)pthread_mutex_lock(&b->voice_mx); }
void sfbank_unlock(sfbank_ref_t *b) { if(b)pthread_mutex_unlock(&b->voice_mx); }

static void holder_free(struct sfbank_ref *b)
{
    /* No engine holds the sfont any more, so no voice uses its samples: deleting the holder synth
     * deletes the sfont and frees the sample memory. */
    if (b->holder) delete_fluid_synth(b->holder);
    if (b->settings) delete_fluid_settings(b->settings);
    pthread_mutex_destroy(&b->voice_mx);
    free(b);
}

static sfbank_ref_t *acquire_domain(const char *path, char *err, unsigned cap,int live)
{
    if (!path || !path[0]) { if (cap) snprintf(err, cap, "no song bank"); return NULL; }
    pthread_mutex_lock(&reg_mx);
    for (;;) {
        struct sfbank_ref *b = banks;
        while (b && (strcmp(b->path, path)||b->live_domain!=live)) b = b->next;
        if (!b) break;
        if (b->loading) { pthread_cond_wait(&reg_cv, &reg_mx); continue; }
        b->users++;
        pthread_mutex_unlock(&reg_mx);
        return b;
    }
    struct sfbank_ref *b = calloc(1, sizeof *b);
    if (!b) { pthread_mutex_unlock(&reg_mx); if (cap) snprintf(err, cap, "allocation failed"); return NULL; }
    b->live_domain=live;
    pthread_mutexattr_t attr;pthread_mutexattr_init(&attr);
    pthread_mutexattr_setprotocol(&attr,PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&b->voice_mx,&attr);pthread_mutexattr_destroy(&attr);
    snprintf(b->path, sizeof b->path, "%s", path);
    b->loading = 1; b->users = 1; b->next = banks; banks = b;
    pthread_mutex_unlock(&reg_mx);

    uint32_t t0 = plat_ms();
    const char *why = NULL;
    b->gain = sfbank_gain_for(path);
    b->settings = new_fluid_settings();
    if (!b->settings || vlc_profile_settings(b->settings, b->gain)) why = "allocation failed";
    /* the holder only keeps the bank: few voices, the loader settings are the engines' ones */
    if (!why) { fluid_settings_setint(b->settings, "synth.polyphony", 16); b->holder = new_fluid_synth(b->settings); }
    if (!why && !b->holder) why = "allocation failed";
    if (!why) {
        int id = fluid_synth_sfload(b->holder, path, 0);
        b->sfont = id == FLUID_FAILED ? NULL : fluid_synth_get_sfont_by_id(b->holder, id);
        if (!b->sfont) why = "cannot load song bank";
    }

    pthread_mutex_lock(&reg_mx);
    b->loading = 0;
    if (why) {
        struct sfbank_ref **pp = &banks; while (*pp != b) pp = &(*pp)->next; *pp = b->next;
    }
    pthread_cond_broadcast(&reg_cv);
    pthread_mutex_unlock(&reg_mx);
    if (why) { if (cap) snprintf(err, cap, "%s", why); holder_free(b); return NULL; }
    plat_log("soundfont: %s loaded once in %u ms (gain %.2f, shared within domain %d)", path,
             (unsigned)(plat_ms() - t0), b->gain,live);
    return b;
}

sfbank_ref_t *sfbank_acquire(const char *p,char *e,unsigned c){return acquire_domain(p,e,c,0);}
sfbank_ref_t *sfbank_acquire_live(const char *p,char *e,unsigned c){return acquire_domain(p,e,c,1);}

void sfbank_release(sfbank_ref_t *b)
{
    if (!b) return;
    pthread_mutex_lock(&reg_mx);
    int last = --b->users == 0;
    if (last) { struct sfbank_ref **pp = &banks; while (*pp != b) pp = &(*pp)->next; *pp = b->next; }
    pthread_mutex_unlock(&reg_mx);
    if (last) { plat_log("soundfont: %s freed (no engine uses it)", b->path); holder_free(b); }
}
void *sfbank_sfont(sfbank_ref_t *b) { return b ? b->sfont : NULL; }
double sfbank_gain(sfbank_ref_t *b) { return b ? b->gain : SFBANK_GAIN_DEFAULT; }
unsigned sfbank_users(const char *path)
{
    unsigned u = 0;
    pthread_mutex_lock(&reg_mx);
    for (struct sfbank_ref *b = banks; b; b = b->next) if (!strcmp(b->path, path)) u += b->users;
    pthread_mutex_unlock(&reg_mx);
    return u;
}
unsigned sfbank_loaded(void)
{
    unsigned n = 0;
    pthread_mutex_lock(&reg_mx);
    for (struct sfbank_ref *b = banks; b; b = b->next) n++;
    pthread_mutex_unlock(&reg_mx);
    return n;
}

/* ---------------------------------------------------------------- run-time choice */
static pthread_mutex_t st_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t st_cv = PTHREAD_COND_INITIALIZER;
static char default_path[1024], dir[1024];
static char cur_path[1024], cur_name[SFBANK_NAME_MAX + 1];
static unsigned cur_number, cur_size_mb, cur_gain_pct, switches;
static int state = SFB_READY, quit, started;
static char want_path[1024], want_name[SFBANK_NAME_MAX + 1];
static unsigned want_number; static int want;
static sfbank_ref_t *pin;                /* the chosen bank stays in memory between songs */
static pthread_t worker_id;

static unsigned gain_pct(double g) { return (unsigned)(g * 100 + 0.5); }

/* number/name of a path: its banks.txt line, else 0 and the file stem */
static void describe(const char *path, unsigned *number, char *name, unsigned *size_mb, unsigned *gp)
{
    entry_t list[SFBANK_MAX]; unsigned n = read_list(dir, list, 0);
    for (unsigned i = 0; i < n; i++)
        if (!strcmp(list[i].path, path)) {
            *number = i + 1; strcpy(name, list[i].name); *size_mb = list[i].size_mb; *gp = gain_pct(list[i].gain); return;
        }
    entry_t e; memset(&e, 0, sizeof e); snprintf(e.path, sizeof e.path, "%s", path); stat_entry(&e);
    *number = 0; name_from_file(base_of(path), name); *size_mb = e.size_mb; *gp = gain_pct(sfbank_gain_for(path));
}

static void nap(unsigned ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, NULL); }

/* One switch. Order keeps one big bank in memory at a time: songs drop the old bank and take the new
 * path (a SONG sent meanwhile waits for the load), live MIDI is parked (engines deleted), the old bank
 * is freed, the new one loaded once, then live MIDI gets a fresh engine on it. */
static int do_switch(const char *from, const char *to, char *why, unsigned cap)
{
    song_set_bank(to);
    if (midi_bank_park(2000)) { snprintf(why, cap, "live MIDI did not stop"); song_set_bank(from); return -1; }
    /* the song worker deletes its engines on its own thread; wait (briefly) so the memory is free */
    for (unsigned t = 0; t < 3000 && pin && sfbank_users(from) > 1; t += 10) nap(10);
    sfbank_release(pin); pin = NULL;
    pin = sfbank_acquire(to, why, cap);
    if (!pin) { song_set_bank(from); pin = sfbank_acquire(from, why + strlen(why), 0); midi_bank_resume(from); return -1; }
    midi_bank_resume(to);
    return 0;
}

static void *worker(void *a)
{
    (void)a;
    char err[256];
    pin = sfbank_acquire(default_path, err, sizeof err);          /* same copy the engines take */
    if (!pin) plat_log("soundfont: start-up bank %s: %s", default_path, err);
    pthread_mutex_lock(&st_mx);
    while (!quit) {
        if (!want) { pthread_cond_wait(&st_cv, &st_mx); continue; }
        char to[1024], from[1024]; unsigned num = want_number;
        snprintf(to, sizeof to, "%s", want_path); snprintf(from, sizeof from, "%s", cur_path);
        want = 0;
        pthread_mutex_unlock(&st_mx);
        uint32_t t0 = plat_ms();
        plat_log("soundfont: switching to bank %u %s (songs stop; live MIDI is silent while it loads)", num, to);
        char why[256] = "";
        int r = do_switch(from, to, why, sizeof why);
        pthread_mutex_lock(&st_mx);
        if (!r) {
            snprintf(cur_path, sizeof cur_path, "%s", to);
            describe(cur_path, &cur_number, cur_name, &cur_size_mb, &cur_gain_pct);
            switches++; state = SFB_READY;
            plat_log("soundfont: bank %u %s ready in %u ms", cur_number, cur_name, (unsigned)(plat_ms() - t0));
        } else {
            state = SFB_FAILED;
            plat_log("soundfont: bank %s not loaded (%s); kept %s", to, why, cur_path);
        }
        pthread_cond_broadcast(&st_cv);
    }
    pthread_mutex_unlock(&st_mx);
    return NULL;
}

void sfbank_init(const char *path)
{
    if (started || !path || !path[0]) return;
    snprintf(default_path, sizeof default_path, "%s", path);
    dir_of(path, dir, sizeof dir);
    snprintf(cur_path, sizeof cur_path, "%s", path);
    describe(cur_path, &cur_number, cur_name, &cur_size_mb, &cur_gain_pct);
    entry_t list[SFBANK_MAX]; unsigned n = read_list(dir, list, 1);
    quit = 0; state = SFB_READY; want = 0;
    if (pthread_create(&worker_id, NULL, worker, NULL)) { plat_log("soundfont: worker creation failed"); return; }
    started = 1;
    plat_log("soundfont: start-up bank %u %s (%s), %u in %s/banks.txt", cur_number, cur_name, path, n, dir);
}
void sfbank_shutdown(void)
{
    if (!started) return;
    pthread_mutex_lock(&st_mx); quit = 1; pthread_cond_broadcast(&st_cv); pthread_mutex_unlock(&st_mx);
    pthread_join(worker_id, NULL); started = 0;
    sfbank_release(pin); pin = NULL;
}

static int start_switch(const char *path, unsigned number, const char *name)
{
    pthread_mutex_lock(&st_mx);
    int r = SFB_OK;
    if (!started) r = SFB_NOENTRY;
    else if (state == SFB_LOADING) r = SFB_BUSY;
    else if (!strcmp(path, cur_path)) state = SFB_READY;          /* already in use */
    else {
        snprintf(want_path, sizeof want_path, "%s", path); want_number = number;
        snprintf(want_name, sizeof want_name, "%s", name);
        want = 1; state = SFB_LOADING; pthread_cond_broadcast(&st_cv);
    }
    pthread_mutex_unlock(&st_mx);
    return r;
}
int sfbank_select(unsigned n)
{
    if (n == 0) { char nm[SFBANK_NAME_MAX + 1]; unsigned a, b, c; describe(default_path, &a, nm, &b, &c); return start_switch(default_path, a, nm); }
    entry_t list[SFBANK_MAX]; unsigned cnt = read_list(dir, list, 0);
    if (n > cnt) return SFB_NOENTRY;
    if (!list[n - 1].present) { plat_log("soundfont: bank %u: %s is missing", n, list[n - 1].path); return SFB_MISSING; }
    return start_switch(list[n - 1].path, n, list[n - 1].name);
}
int sfbank_select_name(const char *s, unsigned len)
{
    char name[SFBANK_NAME_MAX + 1];
    if (!valid_name(s, len)) return SFB_NONAME;
    memcpy(name, s, len); name[len] = 0;
    entry_t list[SFBANK_MAX]; unsigned cnt = read_list(dir, list, 0);
    for (unsigned i = 0; i < cnt; i++) if (!strcmp(list[i].name, name)) return sfbank_select(i + 1);
    char dn[SFBANK_NAME_MAX + 1]; name_from_file(base_of(default_path), dn);
    if (!strcmp(dn, name)) return sfbank_select(0);
    return SFB_NOENTRY;
}
void sfbank_get_status(sfbank_status_t *st)
{
    entry_t list[SFBANK_MAX];
    memset(st, 0, sizeof *st);
    unsigned cnt = started ? read_list(dir, list, 0) : 0;
    pthread_mutex_lock(&st_mx);
    st->number = cur_number; st->state = state; st->count = cnt;
    snprintf(st->name, sizeof st->name, "%s", cur_name);
    st->size_mb = cur_size_mb; st->gain_pct = cur_gain_pct; st->switches = switches;
    pthread_mutex_unlock(&st_mx);
    st->default_number = started ? default_number(dir) : 0;
}
int sfbank_entry(unsigned i, char name[SFBANK_NAME_MAX + 1], int *present, unsigned *size_mb, unsigned *gp, int *current)
{
    entry_t list[SFBANK_MAX]; unsigned cnt = started ? read_list(dir, list, 0) : 0;
    name[0] = 0; *present = 0; *size_mb = 0; *gp = 0; *current = 0;
    if (i < 1 || i > cnt) return SFB_NOENTRY;
    entry_t *e = &list[i - 1];
    snprintf(name, SFBANK_NAME_MAX + 1, "%s", e->name);
    *present = e->present; *size_mb = e->size_mb; *gp = gain_pct(e->gain);
    pthread_mutex_lock(&st_mx); *current = !strcmp(e->path, cur_path); pthread_mutex_unlock(&st_mx);
    return SFB_OK;
}
int sfbank_set_default(unsigned n)
{
    if (!started) return SFB_NOENTRY;
    return write_default(dir, n);
}
int sfbank_wait_idle(unsigned ms)
{
    uint32_t end = plat_ms() + ms;
    for (;;) {
        pthread_mutex_lock(&st_mx); int busy = state == SFB_LOADING; pthread_mutex_unlock(&st_mx);
        if (!busy) return 0;
        if ((int32_t)(plat_ms() - end) >= 0) return -1;
        nap(10);
    }
}
#endif
