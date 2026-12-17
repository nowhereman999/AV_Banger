/* Extended Color BASIC score grammar. GPL-2.0-or-later.
 * Pure parser: the serial detector can try speculative readings without
 * advancing a channel, defining a phrase or triggering any sound. */
#ifndef AVB_PLAY_SCORE_H
#define AVB_PLAY_SCORE_H
#include <stdint.h>
#include <string.h>

enum { PLAY_VOICES=8, PLAY_LIMIT=256, PLAY_TEXT=96, PLAY_FRAME=0x36 };
typedef struct { unsigned octave, length, dots, tempo, volume, program; } play_settings;
#define PLAY_DEFAULTS ((play_settings){2,4,0,2,15,0})
typedef struct { uint16_t ticks; uint8_t key, velocity, program; } play_note;
typedef struct {
    play_settings settings;
    play_note notes[PLAY_LIMIT];
    unsigned count, scanned;
} play_score;
typedef struct { char name[3], text[PLAY_TEXT+1]; } play_phrase;
enum { PLAY_PHRASES=26 };

static inline int play_number(const char **s, unsigned lo, unsigned hi, unsigned *out)
{
    const char *p=*s;
    unsigned v=0;
    if (*p<'0' || *p>'9') return 0;
    do {
        v=10*v+(unsigned)(*p++-'0');
        if (v>hi) return 0;
    } while (*p>='0' && *p<='9');
    if (v<lo) return 0;
    *s=p; *out=v;
    return 1;
}

static inline int play_name(const char **s, char name[3], char end)
{
    const char *p=*s;
    if (*p<'A' || *p>'Z') return 0;
    name[0]=*p++;
    name[1]=((*p>='A' && *p<='Z') || (*p>='0' && *p<='9')) ? *p++ : 0;
    name[2]=0;
    if (*p!=end) return 0;
    *s=p+1;
    return 1;
}

typedef struct {
    play_phrase strings[PLAY_PHRASES];
    struct { char name[3]; unsigned value; } numbers[PLAY_PHRASES];
} play_vars;

static inline int play_value(const char **s,unsigned lo,unsigned hi,unsigned *out,const play_vars *vars)
{
    if (**s!='=') return play_number(s,lo,hi,out);
    char name[3];
    (*s)++;
    if (!play_name(s,name,';')) return 0;
    if (!vars) { *out=lo; return 1; }
    for (unsigned i=0;i<PLAY_PHRASES;i++) {
        if (!strcmp(vars->numbers[i].name,name)) {
            *out=vars->numbers[i].value;
            return *out>=lo && *out<=hi;
        }
    }
    return 0;
}

/* When vars is NULL, only validate the grammar. Relative limits and
 * substring resolution depend on the state at execution, not detection. */
static int play_parse(play_score *score,const char *s,const play_vars *vars,unsigned depth)
{
    play_settings *m=&score->settings;
    if (depth>8) return 0;
    while (*s) {
        if (++score->scanned>1024) return 0;
        char c=*s++;
        if (c==';') continue;
        if (c=='X') {
            char name[3];
            if (!play_name(&s,name,'$') || *s++!=';') return 0;
            if (!vars) continue;
            unsigned i=0;
            while (i<PLAY_PHRASES && strcmp(vars->strings[i].name,name)) i++;
            if (i==PLAY_PHRASES || !play_parse(score,vars->strings[i].text,vars,depth+1)) return 0;
            continue;
        }
        if (c=='O'||c=='T'||c=='V'||c=='L') {
            unsigned *v=c=='O'?&m->octave:c=='T'?&m->tempo:c=='V'?&m->volume:&m->length;
            unsigned lo=c=='V'?0:1, hi=c=='O'?5:c=='V'?31:255;
            if (*s && strchr("+-<>",*s)) {
                char op=*s++;
                if (vars) {
                    unsigned x=op=='+'?*v+1:op=='-'?*v-1:op=='>'?*v*2:*v/2;
                    if (x<lo || x>hi) return 0;
                    *v=x;
                }
            } else if (!play_value(&s,lo,hi,v,vars)) return 0;
            if (c=='L') {
                m->dots=0;
                while (*s=='.') { m->dots++; s++; }
            }
            continue;
        }
        unsigned length=m->length, dots=m->dots, note=0;
        if (c=='P') {
            if (!play_value(&s,1,255,&length,vars)) return 0;
            dots=0;
        } else if (c>='A' && c<='G') {
            static const unsigned scale[]={10,12,1,3,5,6,8};
            note=scale[c-'A'];
            if (*s=='+' || *s=='#') { note++; s++; }
            else if (*s=='-') { note--; s++; }
            if (note<1 || note>12) return 0;
        } else {
            if (c!='N') s--;
            if (!play_value(&s,1,12,&note,vars)) return 0;
        }
        if (score->count==PLAY_LIMIT) return 0;
        /* ROM timer starts at 255, each dot adds half the base.
         * Each 60 Hz IRQ subtracts tempo times the length denominator. */
        unsigned timer=255*(2+dots)/2, step=m->tempo*length;
        unsigned key=note ? 36+12*m->octave+note-1 : 0;
        score->notes[score->count++]=(play_note){
            (uint16_t)((timer+step-1)/step), (uint8_t)key,
            (uint8_t)(note ? (m->volume*127+15)/31 : 0), (uint8_t)m->program};
    }
    return 1;
}

enum play_action { PLAY_ADD, PLAY_LOOP, PLAY_STOP, PLAY_HOLD, PLAY_GO, PLAY_PAN, PLAY_VOL, PLAY_LET, PLAY_DEF };
typedef struct {
    enum play_action action;
    unsigned voice, value;
    char name[3];
    const char *music;
    int explicit_program;
} play_command;

/* Body is uppercase, compact ASCII after PLAY. Voice zero means stop all. */
static inline int play_decode(const char *s,play_command *cmd)
{
    *cmd=(play_command){.voice=1};
    if (!strcmp(s,"HOLD")) { cmd->action=PLAY_HOLD; return 1; }
    if (!strcmp(s,"GO")) { cmd->action=PLAY_GO; return 1; }
    if (!strncmp(s,"STOP",4)) {
        cmd->action=PLAY_STOP; cmd->voice=0; s+=4;
        return !*s || (play_number(&s,1,PLAY_VOICES,&cmd->voice) && !*s);
    }
    if (!strncmp(s,"PAN",3) || !strncmp(s,"VOL",3)) {
        cmd->action=*s=='P'?PLAY_PAN:PLAY_VOL; s+=3;
        return play_number(&s,1,PLAY_VOICES,&cmd->voice) && *s++==',' &&
               play_number(&s,0,255,&cmd->value) && !*s;
    }
    if (!strncmp(s,"LET",3)) {
        cmd->action=PLAY_LET; s+=3;
        return play_name(&s,cmd->name,',') && play_number(&s,0,255,&cmd->value) && !*s;
    }
    if (!strncmp(s,"DEF",3) && strchr(s,'$') && strchr(s,',')) {
        cmd->action=PLAY_DEF; s+=3;
        if (!play_name(&s,cmd->name,'$') || *s++!=',') return 0;
    } else {
        if (!strncmp(s,"LOOP",4)) { cmd->action=PLAY_LOOP; s+=4; }
        if (strchr(s,',')) {
            if (!play_number(&s,1,PLAY_VOICES,&cmd->voice) || *s++!=',' ||
                !play_number(&s,0,127,&cmd->value) || *s++!=',') return 0;
            cmd->explicit_program=1;
        }
    }
    cmd->music=s;
    return *s && s[strspn(s,";")];
}
#endif
