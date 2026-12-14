/* say.c - 1.4 SAY through a separate speech program (see say.h). GPL-2.0-or-later. */
#include "say.h"
#include "mixer.h"
#include "wav.h"
#include "plat.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#define SAY_TIMEOUT_MS 10000

static const char *eng = "none";
static char eng_path[512], tdir[256], voice[64];
static uint32_t say_rate;
static struct { char t[SAY_TEXT_MAX + 1]; uint8_t vol; uint32_t gen; } q[SAY_QUEUE];
static unsigned qh, qn;
static pthread_mutex_t qmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t qcv = PTHREAD_COND_INITIALIZER;
static int started;

int say_available(void) { return strcmp(eng, "none") != 0; }
const char *say_engine(void) { return eng; }

static int find_prog(const char *name, char *out, size_t outn)
{
    const char *path = getenv("PATH");
    if (!path || !*path) path = "/usr/local/bin:/usr/bin:/bin";
    const char *p = path;
    while (*p) {
        const char *e = strchr(p, ':'); size_t L = e ? (size_t)(e - p) : strlen(p);
        if (L) {
            snprintf(out, outn, "%.*s/%s", (int)L, p, name);
            struct stat st;
            if (!stat(out, &st) && S_ISREG(st.st_mode) && !access(out, X_OK)) return 1;
        }
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

/* run the program; 0 when it made out.wav */
static int make_wav(const char *txt, const char *wav)
{
    const char *av[12]; int n = 0;
    av[n++] = eng_path;
    if (!strcmp(eng, "flite")) {
        if (voice[0]) { av[n++] = "-voice"; av[n++] = voice; }
        av[n++] = "-f"; av[n++] = txt; av[n++] = "-o"; av[n++] = wav;
    } else if (!strcmp(eng, "say")) {
        if (voice[0]) { av[n++] = "-v"; av[n++] = voice; }
        av[n++] = "-f"; av[n++] = txt; av[n++] = "-o"; av[n++] = wav; av[n++] = "--data-format=LEI16@22050";
    } else {                                                    /* espeak-ng / espeak */
        if (voice[0]) { av[n++] = "-v"; av[n++] = voice; }
        av[n++] = "-f"; av[n++] = txt; av[n++] = "-w"; av[n++] = wav;
    }
    av[n] = NULL;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid; int r = posix_spawn(&pid, eng_path, &fa, NULL, (char *const *)av, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (r) { plat_log("SAY: cannot start %s: %s", eng_path, strerror(r)); return -1; }
    uint32_t t0 = plat_ms(); int status = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w < 0 && errno != EINTR) return -1;
        if (plat_ms() - t0 > SAY_TIMEOUT_MS) {
            kill(pid, SIGKILL); waitpid(pid, &status, 0);         /* our own child, by its PID */
            plat_log("SAY: %s took longer than %u ms, stopped", eng, SAY_TIMEOUT_MS);
            return -1;
        }
        usleep(5000);
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) { plat_log("SAY: %s failed (status %d)", eng, status); return -1; }
    return 0;
}

static void *worker(void *arg)
{
    (void)arg;
    char txt[300], wav[300], dir[260];
    for (;;) {
        pthread_mutex_lock(&qmx);
        while (!qn) pthread_cond_wait(&qcv, &qmx);
        char t[SAY_TEXT_MAX + 1]; memcpy(t, q[qh].t, sizeof t);
        uint8_t vol = q[qh].vol; uint32_t gen = q[qh].gen;
        qh = (qh + 1) % SAY_QUEUE; qn--;
        pthread_mutex_unlock(&qmx);
        if (gen != mixer_stop_gen()) continue;                  /* STOP SFX since: not wanted */
        uint32_t t0 = plat_ms();
        int16_t *d = NULL; uint32_t fr = 0;                         /* a private folder per sentence */
        snprintf(dir, sizeof dir, "%s", tdir);
        if (mkdtemp(dir)) {
            snprintf(txt, sizeof txt, "%s/say.txt", dir); snprintf(wav, sizeof wav, "%s/say.wav", dir);
            FILE *f = fopen(txt, "w");
            if (f) { fprintf(f, "%s\n", t); fclose(f);
                     if (!make_wav(txt, wav)) d = wav_load_resampled(wav, say_rate, &fr); }
            unlink(txt); unlink(wav); rmdir(dir);
        } else plat_log("SAY: no temp folder (%s)", strerror(errno));
        if (!d || !fr) { free(d); plat_log("SAY: no sound made for \"%s\"", t); mixer_sfx_hold(SAY_SFX, -1, gen); continue; }
        uint32_t made = plat_ms() - t0;
        if (fr > say_rate * SAY_MAX_SEC) fr = say_rate * SAY_MAX_SEC;
        while (mixer_sfx_playing(SAY_SFX) && gen == mixer_stop_gen()) usleep(5000);   /* one sentence at a time */
        if (gen != mixer_stop_gen()) { free(d); continue; }
        mixer_set_sfx(SAY_SFX, d, fr);
        int v = mixer_play_sfx(-1, SAY_SFX, vol, 0);
        mixer_sfx_hold(SAY_SFX, -1, gen);
        plat_log("SAY: \"%s\" (%u ms of speech, made in %u ms, voice %d)", t, (unsigned)((uint64_t)fr * 1000 / say_rate), (unsigned)made, v);
    }
    return NULL;
}

int say_init(uint32_t rate)
{
    say_rate = rate ? rate : 44100;
    const char *want = getenv("AVB_TTS"), *v = getenv("AVB_TTS_VOICE");
    if (v) {   /* a voice name: letters, digits, - _ + only */
        size_t i = 0; for (; v[i] && i < sizeof voice - 1; i++) {
            char c = v[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '+')) break;
            voice[i] = c;
        }
        if (v[i]) { voice[0] = 0; plat_log("SAY: AVB_TTS_VOICE ignored (letters, digits, - _ + only)"); } else voice[i] = 0;
    }
    static const char *names[] = { "flite", "espeak-ng", "espeak",
#ifdef __APPLE__
        "say",
#endif
    };
    eng = "none";
    if (want && !strcmp(want, "off")) { plat_log("SAY: off (AVB_TTS=off)"); return 0; }
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (want && *want && strcmp(want, names[i])) continue;
        if (find_prog(names[i], eng_path, sizeof eng_path)) { eng = names[i]; break; }
    }
    if (!say_available()) {
        plat_log("SAY: no speech program found (%s); SAY is ignored. Install flite (apt install flite)", want && *want ? want : "flite, espeak-ng, espeak");
        return 0;
    }
    const char *tmp = getenv("TMPDIR"); if (!tmp || !*tmp) tmp = "/tmp";
    snprintf(tdir, sizeof tdir, "%s/avbsay.XXXXXX", tmp);         /* template; made per sentence */
    if (!started) {
        pthread_t th; if (pthread_create(&th, NULL, worker, NULL)) { eng = "none"; return 0; }
        pthread_detach(th); started = 1;
    }
    plat_log("SAY: %s (%s)%s%s", eng, eng_path, voice[0] ? ", voice " : "", voice);
    return 1;
}

void say_text(const uint8_t *t, unsigned n, uint8_t vol)
{
    char s[SAY_TEXT_MAX + 1]; unsigned o = 0; int any = 0;
    for (unsigned i = 0; i < n && o < SAY_TEXT_MAX; i++) {
        char c = (char)t[i];
        if (c < 0x20 || c > 0x7E) c = ' ';
        if (c != ' ') any = 1;
        s[o++] = c;
    }
    s[o] = 0;
    if (!any) return;
    if (!say_available()) { plat_log("SAY: \"%s\" ignored: no speech program", s); return; }
    pthread_mutex_lock(&qmx);
    if (qn >= SAY_QUEUE) { pthread_mutex_unlock(&qmx); plat_log("SAY: \"%s\" dropped: %d sentences already waiting", s, SAY_QUEUE); return; }
    unsigned k = (qh + qn) % SAY_QUEUE;
    memcpy(q[k].t, s, o + 1); q[k].vol = vol; q[k].gen = mixer_stop_gen();
    mixer_sfx_hold(SAY_SFX, 1, q[k].gen);
    qn++;
    pthread_cond_signal(&qcv);
    pthread_mutex_unlock(&qmx);
}
