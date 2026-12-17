/* GPL-2.0-or-later. PLAY on the live MIDI bus. Only the audio thread
 * advances the clock. No allocation, blocking lock or synth calls under
 * the score lock on the render path. */
#include "play.h"
#include "play_score.h"
#include <pthread.h>
#include <stdatomic.h>

typedef struct {
    play_settings settings;
    play_note notes[PLAY_LIMIT];
    unsigned head, count, repeat, pan, volume, dirty, kill;
} voice;
static voice voices[PLAY_VOICES];
static play_vars vars;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int held;
static atomic_int pending;

/* Render-owned state, separate from the producer's queues. */
typedef struct { uint64_t left; unsigned key, fraction; } clock_state;
static clock_state clocks[PLAY_VOICES];

static void clear_voice(voice *v)
{
    *v=(voice){.settings=PLAY_DEFAULTS,.pan=128,.volume=255,.kill=1};
}

void play_reset(void)
{
    pthread_mutex_lock(&lock);
    for (unsigned i=0; i<PLAY_VOICES; i++) clear_voice(&voices[i]);
    memset(&vars,0,sizeof vars);
    held=0;
    atomic_store(&pending,1);
    pthread_mutex_unlock(&lock);
}

static int enqueue(const play_command *cmd)
{
    if (cmd->action==PLAY_STOP) {
        for (unsigned i=0; i<PLAY_VOICES; i++)
            if (!cmd->voice || cmd->voice==i+1) clear_voice(&voices[i]);
        if (!cmd->voice) held=0;
        return 0;
    }
    if (cmd->action==PLAY_HOLD || cmd->action==PLAY_GO) {
        held=cmd->action==PLAY_HOLD;
        return 0;
    }
    play_score score={.settings=PLAY_DEFAULTS};
    if (cmd->action==PLAY_LET) {
        for (unsigned i=0;i<PLAY_PHRASES;i++) {
            if (!vars.numbers[i].name[0] || !strcmp(vars.numbers[i].name,cmd->name)) {
                strcpy(vars.numbers[i].name,cmd->name);
                vars.numbers[i].value=cmd->value;
                return 0;
            }
        }
        return 4;
    }
    if (cmd->action==PLAY_DEF) {
        if (!play_parse(&score,cmd->music,NULL,0)) return 2;
        for (unsigned i=0; i<PLAY_PHRASES; i++) {
            if (!vars.strings[i].name[0] || !strcmp(vars.strings[i].name,cmd->name)) {
                strcpy(vars.strings[i].name,cmd->name);
                strcpy(vars.strings[i].text,cmd->music);
                return 0;
            }
        }
        return 4;
    }
    voice *v=&voices[cmd->voice-1];
    if (!v->settings.tempo) clear_voice(v);
    if (cmd->action==PLAY_PAN || cmd->action==PLAY_VOL) {
        if (cmd->action==PLAY_PAN) v->pan=cmd->value;
        else v->volume=cmd->value;
        v->dirty=1;
        return 0;
    }
    score.settings=v->settings;
    if (cmd->explicit_program) score.settings.program=cmd->value;
    if (!play_parse(&score,cmd->music,&vars,0)) return 2;
    if (cmd->action==PLAY_LOOP) {
        if (!score.count) return 2;
        v->kill=1; v->head=v->count=0; v->repeat=score.count;
    } else if (score.count && v->repeat) {
        v->kill=1; v->head=v->count=v->repeat=0;
    }
    if (score.count>PLAY_LIMIT-v->count) return 4;
    v->settings=score.settings;
    for (unsigned i=0; i<score.count; i++)
        v->notes[(v->head+v->count++)%PLAY_LIMIT]=score.notes[i];
    return 0;
}

int play_submit(const uint8_t *data,unsigned n)
{
    if (!n || n>PLAY_TEXT) return 2;
    char s[PLAY_TEXT+1];
    for (unsigned i=0; i<n; i++) {
        if (data[i]<33 || data[i]>126) return 2;
        s[i]=(char)data[i];
    }
    s[n]=0;
    play_command cmd;
    if (!play_decode(s,&cmd)) return 2;
    pthread_mutex_lock(&lock);
    int result=enqueue(&cmd);
    if (!result) atomic_store(&pending,1);
    pthread_mutex_unlock(&lock);
    return result;
}

/* Get boundary events for all voices. Shared queue stays locked only
 * for the copy. If busy, let current notes progress and retry shortly. */
typedef struct { play_note note; unsigned start, kill, dirty, pan, volume; } boundary;
static void fetch(boundary *b)
{
    if (!atomic_load(&pending) || pthread_mutex_trylock(&lock)) return;
    int more=0;
    for (unsigned i=0;i<PLAY_VOICES;i++) {
        voice *v=&voices[i];
        b[i].kill=v->kill; b[i].dirty=v->dirty;
        v->kill=v->dirty=0;
        b[i].pan=v->pan; b[i].volume=v->volume;
        if (!held && (!clocks[i].left || b[i].kill) && v->count) {
            b[i].note=v->notes[v->head];
            b[i].start=1;
            v->head=(v->head+1)%PLAY_LIMIT;
            if (!--v->count && v->repeat) {
                v->head=0;
                v->count=v->repeat;
            }
        }
        more |= v->count!=0;
    }
    atomic_store(&pending,more);
    pthread_mutex_unlock(&lock);
}

unsigned play_step(unsigned frames,unsigned rate,play_emit emit)
{
    boundary b[PLAY_VOICES]={0};
    fetch(b);
    for (unsigned i=0;i<PLAY_VOICES;i++) {
        /* Upper eight melodic channels, skipping General MIDI drums. */
        unsigned ch=i<2?7+i:8+i;
        clock_state *c=&clocks[i];
        if (b[i].kill || !c->left) {
            if (c->key) emit(0x80|ch,c->key,0);
            c->key=0;
            if (b[i].kill) c->fraction=c->left=0;
        }
        if (b[i].start || (c->key && b[i].dirty)) {
            emit(0xb0|ch,10,b[i].pan>>1);
            emit(0xb0|ch,7,b[i].volume>>1);
        }
        if (b[i].start) {
            play_note e=b[i].note;
            uint64_t total=(uint64_t)e.ticks*rate+c->fraction;
            c->left=total/60;
            c->fraction=total%60;
            if (e.velocity) {
                emit(0xc0|ch,e.program,0);
                emit(0x90|ch,e.key,e.velocity);
                c->key=e.key;
            }
        }
        if (c->left && c->left<frames) frames=(unsigned)c->left;
    }
    for (unsigned i=0;i<PLAY_VOICES;i++)
        if (clocks[i].left) clocks[i].left-=frames;
    return frames;
}
