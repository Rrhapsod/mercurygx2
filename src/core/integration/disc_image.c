// SPDX-License-Identifier: GPL-2.0-only
#include "disc_image.h"
#include "cdbase.h"
#include "boot_checkpoint.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { MAX_TRACKS=99, PATH_BYTES=1024, SECTOR_BYTES=2352, MAX_FAD=449999 };
typedef struct { FILE *fp; unsigned sectors, sector_bytes; long bytes; } ImageFile;
typedef struct {
    unsigned file, control, gap;
    int index0, index1;
    unsigned begin, stored, start, end, offset;
    unsigned cooked;   /* 0.3.1: 2048-byte user data per sector (ISO, MODE1/2048, CHD MODE1): raw sector synthesized */
    unsigned audio_be; /* 0.3.1: CHD audio frames, big-endian samples */
} ImageTrack;
static ImageFile files[MAX_TRACKS];
static ImageTrack tracks[MAX_TRACKS];
static MgxDiscStats stats;
static char error[192];
#ifdef MERCURYGX2_DISC_AHEAD
static char file_paths[MAX_TRACKS][PATH_BYTES];
static void ahead_stop(void);
static void ahead_start(void);
#endif

#ifdef MERCURYGX2_DISC_CHD
/* 0.3.1: CHD images (MAME's compressed hunks of data) through libretro-common's
 * rchd reader (MIT; deflate, LZMA, FLAC and zstd decoders of its own). One
 * reader per thread that reads sectors (emulation, read-ahead): each keeps its
 * FILE, decoder state and last decoded hunk. */
#include "formats/rchd.h"
typedef struct {
    FILE *fp; rchd_t *chd; uint8_t *hunk, *input; size_t capacity; long pos;
    long long cached; uint32_t hunk_bytes, unit_bytes;
    uint64_t last_offset; uint32_t last_length; uint8_t last_bytes[8]; /* diagnosis of a refused image */
} ChdReader;
static ChdReader chd_main, chd_ahead;
static unsigned chd_image;
static char chd_path[PATH_BYTES];
static int chd_supply(ChdReader *r,const rchd_request_t *req,int reading) {
    (void)reading;
    if(req->source!=RCHD_SOURCE_SELF || req->offset>(uint64_t)LONG_MAX)return RCHD_ERROR_DATA;
    if(req->length>r->capacity) {
        uint8_t *p=(uint8_t *)realloc(r->input,req->length);
        if(!p)return RCHD_ERROR_MEM;
        r->input=p;r->capacity=req->length;
    }
    if(r->pos!=(long)req->offset && fseek(r->fp,(long)req->offset,SEEK_SET)) {r->pos=-1;return RCHD_ERROR_DATA;}
    if(req->length && fread(r->input,1,req->length,r->fp)!=req->length) {r->pos=-1;return RCHD_ERROR_DATA;}
    r->pos=(long)(req->offset+req->length);
    r->last_offset=req->offset;r->last_length=req->length;
    memcpy(r->last_bytes,r->input,req->length<8?req->length:8);
    return rchd_feed(r->chd,r->input,req->length);
}
static void chd_close(ChdReader *r) {
    if(r->chd)rchd_free(r->chd);
    if(r->fp)fclose(r->fp);
    free(r->hunk);free(r->input);
    memset(r,0,sizeof(*r));
}
static char chd_why[128]; /* where chd_open stopped (drive error text) */
static int chd_open(ChdReader *r,const char *path) {
    rchd_request_t req;int err=0,stage=0;const rchd_info_t *info=NULL;
    memset(r,0,sizeof(*r));r->cached=-1;r->pos=-1;
    r->fp=fopen(path,"rb");
    if(!r->fp)goto fail;
    /* Unbuffered: on the Wii U a buffered FILE read after an fseek back
       into its buffer returned wrong bytes past the first ones (the CHD
       metadata chain reads each entry's header, then the whole entry). Hunk
       reads are large, so direct reads cost nothing. */
    setvbuf(r->fp,NULL,_IONBF,0);
    stage=1;if(!(r->chd=rchd_new()))goto fail;
    stage=2;
    (void)info;
    while((err=rchd_open_step(r->chd,&req))==RCHD_PENDING)if((err=chd_supply(r,&req,0))<0) {
        snprintf(chd_why,sizeof(chd_why),"CHD READ off=%llu len=%u err=%d",(unsigned long long)req.offset,(unsigned)req.length,err);
        chd_close(r);return -1;}
    stage=3;
    if(err!=RCHD_OK || !(info=rchd_info(r->chd)) || info->has_parent || !info->hunk_bytes || info->unit_bytes<2352 ||
       info->hunk_bytes%info->unit_bytes)goto fail;
    r->hunk_bytes=info->hunk_bytes;r->unit_bytes=info->unit_bytes;
    stage=4;if(!(r->hunk=(uint8_t *)malloc(r->hunk_bytes)))goto fail;
    return 0;
fail:
    snprintf(chd_why,sizeof(chd_why),"CHD OPEN stage=%d err=%d last=%llu+%u %02x%02x%02x%02x%02x%02x%02x%02x",stage,err,
             (unsigned long long)r->last_offset,(unsigned)r->last_length,r->last_bytes[0],r->last_bytes[1],r->last_bytes[2],r->last_bytes[3],
             r->last_bytes[4],r->last_bytes[5],r->last_bytes[6],r->last_bytes[7]);
    chd_close(r);return -1;
}
/* The unit (frame) of the image, decoding its hunk when needed; NULL on error. */
static const uint8_t *chd_unit(ChdReader *r,uint32_t frame) {
    const uint32_t per=r->hunk_bytes/r->unit_bytes,hunk=frame/per;
    if(r->cached!=(long long)hunk) {
        rchd_request_t req;int err;
        r->cached=-1;
        if(rchd_read_hunk_begin(r->chd,hunk,r->hunk)!=RCHD_OK)return NULL;
        while((err=rchd_read_step(r->chd,&req))==RCHD_PENDING)if(chd_supply(r,&req,1)<0)return NULL;
        if(err!=RCHD_OK)return NULL;
        r->cached=hunk;
    }
    return r->hunk+(size_t)(frame%per)*r->unit_bytes;
}
#endif
static int fail(const char *message) {
    if(!error[0])snprintf(error,sizeof(error),"%s",message);
    return -1;
}
static void close_image(void) {
    unsigned i;
#ifdef MERCURYGX2_DISC_AHEAD
    ahead_stop();
#endif
#ifdef MERCURYGX2_DISC_CHD
    if(chd_image)files[0].fp=NULL; /* the reader's FILE */
    chd_close(&chd_main);chd_image=0;
#endif
    for(i=0;i<MAX_TRACKS;++i)if(files[i].fp)fclose(files[i].fp);
    memset(files,0,sizeof(files));memset(tracks,0,sizeof(tracks));
    stats.mounted=stats.files=stats.tracks=stats.leadout=0;
}
/* Tokenize bounded lines. Quoted UTF-8 names are kept byte-for-byte. */
static int tokens(char *line,char *out[5]) {
    int n=0;
    char *p=line;
    while(*p) {
        while(isspace((unsigned char)*p))++p;
        if(!*p)break;
        if(n==5)return -1;
        if(*p=='"') {
            out[n++]=++p;
            while(*p && *p!='"')++p;
            if(!*p)return -1;
            *p++=0;
            if(*p && !isspace((unsigned char)*p))return -1;
        } else {
            out[n++]=p;
            while(*p && !isspace((unsigned char)*p))++p;
            if(*p)*p++=0;
        }
    }
    return n;
}
static int number(const char *s,unsigned max,unsigned *out) {
    unsigned n=0;
    if(!*s)return 0;
    for(;*s;++s) {
        if(*s<'0' || *s>'9' || n>max/10)return 0;
        n=n*10+(unsigned)(*s-'0');if(n>max)return 0;
    }
    *out=n;return 1;
}
static int msf(const char *s,unsigned *out) {
    unsigned m,sec,f;
    char a[12],b[12],c[12],extra;
    if(sscanf(s,"%11[0-9]:%11[0-9]:%11[0-9]%c",a,b,c,&extra)!=3 ||
       !number(a,99,&m) || !number(b,59,&sec) || !number(c,74,&f))return 0;
    *out=m*4500+sec*75+f;return 1;
}
static int open_binary(const char *cue,const char *name) {
    char path[PATH_BYTES],relative[PATH_BYTES];
    const char *slash=strrchr(cue,'/');
    size_t base=slash?(size_t)(slash-cue+1):0,i,len=strlen(name);
    long size;
    FILE *fp;
    /* Relative to the CUE, including nested directories and Windows slashes.
       Never try cwd or a different file with a matching basename. */
    if(!len || len>=sizeof(relative) || name[0]=='/' || name[0]=='\\' || strchr(name,':'))
        return fail("CUE FILE MUST USE A RELATIVE BINARY PATH");
    for(i=0;i<=len;++i)relative[i]=name[i]=='\\'?'/':name[i];
    for(i=0;i<len;) {
        size_t start=i;
        while(i<len && relative[i]!='/')++i;
        if(i==start || (i-start==2 && !memcmp(relative+start,"..",2)))
            return fail("INVALID CUE FILE PATH");
        ++i;
    }
    if(base+len>=sizeof(path) || stats.files==MAX_TRACKS)return fail("CUE FILE LIMIT EXCEEDED");
    memcpy(path,cue,base);memcpy(path+base,relative,len+1);
    fp=fopen(path,"rb");if(!fp)return fail("CUE BINARY FILE COULD NOT BE OPENED");
    if(fseek(fp,0,SEEK_END) || (size=ftell(fp))<=0 || (size%SECTOR_BYTES && size%2048) ||
       (unsigned long)size/2048>MAX_FAD || fseek(fp,0,SEEK_SET)) {
        fclose(fp);return fail("BINARY SIZE MUST BE WHOLE 2352- OR 2048-BYTE SECTORS");
    }
#ifdef MERCURYGX2_DISC_AHEAD
    memcpy(file_paths[stats.files],path,base+len+1);
#endif
    files[stats.files].fp=fp;files[stats.files].bytes=size;files[stats.files].sector_bytes=SECTOR_BYTES;
    files[stats.files++].sectors=(unsigned long)size/SECTOR_BYTES; /* until a MODE1/2048 track says otherwise */
    return 0;
}
static int parse(FILE *cue,const char *path) {
    char line[PATH_BYTES],*t[5];
    unsigned line_bytes=0;
    int current=-1;
    while(fgets(line,sizeof(line),cue)) {
        int n;
        unsigned value,index;
        ImageTrack *track=current<0?NULL:&tracks[current];
        line_bytes+=(unsigned)strlen(line);
        if(line_bytes>131072 || (!strchr(line,'\n') && !feof(cue)))return fail("CUE TEXT LIMIT EXCEEDED");
        /* Metadata is not used for addressing. It may contain many words. */
        char *p=line;while(isspace((unsigned char)*p))++p;
        if(!strncasecmp(p,"REM",3) && (!p[3] || isspace((unsigned char)p[3])))continue;
        n=tokens(line,t);if(!n)continue;
        if(n<0)return fail("INVALID OR OVERLONG CUE LINE");
        if(!strcasecmp(t[0],"TITLE") || !strcasecmp(t[0],"PERFORMER") ||
           !strcasecmp(t[0],"SONGWRITER") || !strcasecmp(t[0],"CATALOG") || !strcasecmp(t[0],"ISRC"))continue;
        if(!strcasecmp(t[0],"FILE")) {
            if(n!=3 || strcasecmp(t[2],"BINARY") ||
               (stats.files && (current<0 || tracks[current].file!=stats.files-1)))return fail("CUE REQUIRES BINARY FILES WITH TRACKS");
            if(open_binary(path,t[1]))return -1;
            current=-1;
        } else if(!strcasecmp(t[0],"TRACK")) {
            if(n!=3 || !stats.files || !number(t[1],99,&value) || value!=stats.tracks+1 || stats.tracks==MAX_TRACKS)
                return fail("CUE TRACKS MUST BE NUMBERED 1 THROUGH 99 IN ORDER");
            current=(int)stats.tracks++;track=&tracks[current];
            track->file=stats.files-1;track->index0=track->index1=-1;
            if(!strcasecmp(t[2],"AUDIO"))track->control=0x01;
            else if(!strcasecmp(t[2],"MODE1/2352") || !strcasecmp(t[2],"MODE2/2352"))track->control=0x41;
            else if(!strcasecmp(t[2],"MODE1/2048")) { /* 0.3.1: cooked data file (ISO-style), alone in its file */
                ImageFile *f=&files[track->file];
                if(current && tracks[current-1].file==track->file)return fail("A MODE1/2048 TRACK MUST HAVE ITS OWN FILE");
                if(f->bytes%2048)return fail("MODE1/2048 FILE SIZE MUST BE WHOLE 2048-BYTE SECTORS");
                f->sector_bytes=2048;f->sectors=(unsigned)(f->bytes/2048);
                track->control=0x41;track->cooked=1;
            }
            else return fail("SUPPORTED TRACKS: AUDIO, MODE1/2352, MODE2/2352, MODE1/2048");
            if(files[track->file].sector_bytes==SECTOR_BYTES && files[track->file].bytes%SECTOR_BYTES)
                return fail("BINARY SIZE MUST BE WHOLE 2352-BYTE SECTORS");
        } else if(!strcasecmp(t[0],"INDEX")) {
            if(!track || n!=3 || !number(t[1],1,&index) || !msf(t[2],&value) ||
               track->index1>=0 || (index==0 && track->index0>=0))return fail("INVALID CUE INDEX (ONLY 00 AND 01)");
            if(index==0)track->index0=(int)value;else track->index1=(int)value;
        } else if(!strcasecmp(t[0],"PREGAP")) {
            if(!track || n!=2 || track->gap || track->index0>=0 || track->index1>=0 || !msf(t[1],&value))return fail("INVALID CUE PREGAP");
            track->gap=value;
        } else if(!strcasecmp(t[0],"FLAGS")) {
            int i;
            if(!track || n<2)return fail("INVALID CUE FLAGS");
            for(i=1;i<n;++i) {
                if(!strcasecmp(t[i],"PRE"))track->control|=0x10;
                else if(!strcasecmp(t[i],"DCP"))track->control|=0x20;
                else if(!strcasecmp(t[i],"4CH"))track->control|=0x80;
                else return fail("UNSUPPORTED CUE FLAG");
            }
        } else return fail("UNSUPPORTED CUE DIRECTIVE");
    }
    if(ferror(cue))return fail("CUE READ FAILED");
    if(!stats.tracks || current<0 || tracks[current].file!=stats.files-1)return fail("CUE HAS AN EMPTY FILE OR NO TRACKS");
    return 0;
}
static int map_tracks(void) {
    unsigned i,cursor=150;
    for(i=0;i<stats.tracks;++i) {
        ImageTrack *t=&tracks[i];
        unsigned first=t->index0<0?(unsigned)t->index1:(unsigned)t->index0;
        unsigned end=files[t->file].sectors;
        if(i+1<stats.tracks && tracks[i+1].file==t->file) {
            ImageTrack *next=&tracks[i+1];
            end=next->index0<0?(unsigned)next->index1:(unsigned)next->index0;
        }
        if(t->index1<0 || (t->index0>=0 && t->index0>t->index1) ||
           (t->gap && t->index0>=0) || first>(unsigned)t->index1 ||
           (unsigned)t->index1>=end || end>files[t->file].sectors ||
           ((!i || tracks[i-1].file!=t->file) && first!=0))return fail("CUE INDEX OUTSIDE FILE OR OVERLAPPING TRACKS");
        if(!i) {
            if(t->gap && t->gap!=150)return fail("FIRST TRACK PREGAP MUST BE 00:02:00");
            /* The mandatory lead-in is outside the program area. A stored
               first pregap precedes FAD150, not the first program sector. */
            first=(unsigned)t->index1;t->gap=0;
        } else if(t->gap && (t->control&0x40))return fail("VIRTUAL DATA PREGAPS ARE NOT SUPPORTED");
        if(cursor>MAX_FAD-t->gap || end-first>MAX_FAD-cursor-t->gap)return fail("CUE EXCEEDS CD ADDRESS RANGE");
        t->begin=cursor;t->stored=cursor+t->gap;t->offset=first;
        t->start=t->stored+(unsigned)t->index1-first;
        t->end=t->stored+end-first;cursor=t->end;
    }
    stats.leadout=cursor;return 0;
}
/* 0.3.1: ISO image = one MODE1 data track of 2048-byte sectors. */
static int open_iso(const char *path) {
    FILE *fp=fopen(path,"rb");long size;
    if(!fp)return fail("ISO FILE COULD NOT BE OPENED");
    if(fseek(fp,0,SEEK_END) || (size=ftell(fp))<=0 || size%2048 || (unsigned long)size/2048>MAX_FAD || fseek(fp,0,SEEK_SET)) {
        fclose(fp);return fail("ISO SIZE MUST BE WHOLE 2048-BYTE SECTORS");
    }
#ifdef MERCURYGX2_DISC_AHEAD
    snprintf(file_paths[0],sizeof(file_paths[0]),"%s",path);
#endif
    files[0].fp=fp;files[0].bytes=size;files[0].sector_bytes=2048;files[0].sectors=(unsigned)(size/2048);stats.files=1;
    tracks[0].file=0;tracks[0].control=0x41;tracks[0].index0=-1;tracks[0].index1=0;tracks[0].cooked=1;stats.tracks=1;
    return map_tracks();
}
#ifdef MERCURYGX2_DISC_CHD
/* 0.3.1: CHD CD image. Tracks from the image's track metadata (rchd):
 * frames include a stored pregap; a virtual pregap (PGTYPE V...) is not in
 * the file. The first track's pregap is the lead-in (outside the program
 * area, as for a CUE). Tracks are padded to 4 frames in the file. */
static int open_chd(const char *path) {
    unsigned i,cursor=150,n;
    if(chd_open(&chd_main,path))return fail(chd_why[0]?chd_why:"CHD FILE COULD NOT BE OPENED");
    chd_image=1;snprintf(chd_path,sizeof(chd_path),"%s",path);
    files[0].fp=chd_main.fp;stats.files=1;
    n=rchd_track_count(chd_main.chd);
    if(!n || n>MAX_TRACKS)return fail("CHD HAS NO CD TRACKS");
    for(i=0;i<n;++i) {
        const rchd_track_t *rt=rchd_track(chd_main.chd,i);
        ImageTrack *t=&tracks[i];
        unsigned stored_gap,virtual_gap;
        if(!rt || rt->synthesised || rt->frames==0)return fail("CHD TRACK METADATA MISSING");
        if(rt->type==RCHD_TRACK_AUDIO) {t->control=0x01;t->audio_be=1;if(rt->data_size!=2352)return fail("CHD AUDIO TRACK SIZE");}
        else if(rt->type==RCHD_TRACK_MODE1_RAW || rt->type==RCHD_TRACK_MODE2_RAW) {t->control=0x41;if(rt->data_size!=2352)return fail("CHD RAW TRACK SIZE");}
        else if(rt->type==RCHD_TRACK_MODE1) {t->control=0x41;t->cooked=1;if(rt->data_size!=2048)return fail("CHD MODE1 TRACK SIZE");}
        else return fail("CHD TRACK TYPE NOT SUPPORTED (MODE1, MODE1_RAW, MODE2_RAW, AUDIO)");
        stored_gap=rt->pregap_stored?rt->pregap:0;virtual_gap=rt->pregap-stored_gap;
        if(stored_gap>rt->frames)return fail("CHD PREGAP LONGER THAN TRACK");
        t->file=0;t->index0=-1;t->index1=0;t->gap=0;
        t->offset=(unsigned)(rt->logical_offset/chd_main.unit_bytes);   /* first stored frame */
        if(!i) { /* lead-in: FAD 150 is the first program sector */
            t->offset+=stored_gap;t->begin=t->stored=t->start=cursor;t->end=cursor+rt->frames-stored_gap;
        } else {
            t->begin=cursor;t->stored=cursor+virtual_gap;t->start=cursor+rt->pregap;t->end=t->stored+rt->frames;
        }
        if(t->end>MAX_FAD)return fail("CHD EXCEEDS CD ADDRESS RANGE");
        cursor=t->end;
    }
    stats.tracks=n;stats.leadout=cursor;
    return 0;
}
#endif
#ifdef MERCURYGX2_DISC_M3U
/* 102: lid open (disc change): the CD block polls the status and reports
   the tray open; inserting the next image (init_image) closes it. */
static int tray_open;
#endif
static int init_image(const char *path) {
    FILE *cue;
    const char *ext;
    close_image();memset(&stats,0,sizeof(stats));error[0]=0;
#ifdef MERCURYGX2_DISC_M3U
    tray_open=0;
#endif
    if(!path || !*path)return 0;
    ext=strrchr(path,'.');
    if(strlen(path)>=PATH_BYTES || !ext)return fail("SELECT A CUE, ISO OR CHD IMAGE");
    int result;
    if(!strcasecmp(ext,".iso")) result=open_iso(path);
#ifdef MERCURYGX2_DISC_CHD
    else if(!strcasecmp(ext,".chd")) result=open_chd(path);
#endif
    else if(strcasecmp(ext,".cue"))return fail("SELECT A CUE, ISO OR CHD IMAGE");
    else {
        cue=fopen(path,"rb");if(!cue)return fail("CUE FILE COULD NOT BE OPENED");
        result=parse(cue,path);fclose(cue);
        if(!result)result=map_tracks();
    }
    if(result) {close_image();return -1;}
    stats.mounted=1;
#ifdef MERCURYGX2_DISC_AHEAD
    ahead_start();
#endif
    return 0;
}
#ifdef MERCURYGX2_DISC_M3U
void mgx_disc_set_tray(int open) {tray_open=open!=0;}
static int status_image(void) { return tray_open?3:stats.mounted?0:2; }
#else
static int status_image(void) { return stats.mounted?0:2; }
#endif
static s32 toc_image(u32 *out) {
    unsigned i;
    if(!out || !stats.mounted)return 0;
    for(i=0;i<102;++i)out[i]=0xffffffff;
    for(i=0;i<stats.tracks;++i)out[i]=(tracks[i].control<<24)|tracks[i].start;
    out[99]=(tracks[0].control<<24)|0x010000;
    out[100]=(tracks[stats.tracks-1].control<<24)|(stats.tracks<<16);
    out[101]=(tracks[stats.tracks-1].control<<24)|stats.leadout;
    return 408;
}
static void set_msf(CDInterfaceToc10 *t,unsigned fad) {
    t->pmin=fad/4500;t->psec=fad/75%60;t->pframe=fad%75;
}
static s32 toc10_image(CDInterfaceToc10 *out) {
    unsigned i;
    if(!out || !stats.mounted)return 0;
    memset(out,0,102*sizeof(*out));
    for(i=0;i<stats.tracks;++i) {
        out[3+i].ctrladr=tracks[i].control;out[3+i].point=i+1;
        out[3+i].sec=2;set_msf(&out[3+i],tracks[i].start);
    }
    for(i=0;i<3;++i) {out[i].point=0xa0+i;out[i].sec=2;out[i].ctrladr=tracks[i?stats.tracks-1:0].control;}
    out[0].pmin=1;out[1].pmin=stats.tracks;set_msf(&out[2],stats.leadout);
    return (s32)stats.tracks+3;
}
static unsigned bcd(unsigned v) {return (v/10)<<4|(v%10);}
/* 0.3.1: raw MODE1 sector around 2048 bytes of user data: sync, header
 * (address, mode 1), data; EDC/ECC left zero (the CD block reads user data). */
static void cooked_to_raw(unsigned char *b,u32 fad) {
    memmove(b+16,b,2048);memset(b+16+2048,0,SECTOR_BYTES-16-2048);
    b[0]=0;memset(b+1,0xFF,10);b[11]=0;
    b[12]=(unsigned char)bcd(fad/4500);b[13]=(unsigned char)bcd(fad/75%60);b[14]=(unsigned char)bcd(fad%75);b[15]=1;
}
/* 1 = sector, 0 = outside the disc, -1 = read error (buffer zeroed). */
static int sector_fetch(u32 fad,void *buffer,FILE *const *fps,long *pos,void *chd_reader) {
    unsigned i;
    (void)chd_reader;
    memset(buffer,0,SECTOR_BYTES);
    if(fad<150 || fad>=stats.leadout)return 0;
    for(i=0;i<stats.tracks;++i) {
        ImageTrack *t=&tracks[i];
        if(fad<t->begin || fad>=t->end)continue;
        if(fad<t->stored)return 1; /* Explicit AUDIO pregap: digital silence. */
#ifdef MERCURYGX2_DISC_CHD
        if(chd_image) {
            const uint8_t *u=chd_unit((ChdReader *)chd_reader,t->offset+fad-t->stored);
            if(!u)return -1;
            if(t->cooked) {memcpy(buffer,u,2048);cooked_to_raw((unsigned char *)buffer,fad);}
            else if(t->audio_be) {unsigned k;unsigned char *b=(unsigned char *)buffer;for(k=0;k<SECTOR_BYTES;k+=2) {b[k]=u[k+1];b[k+1]=u[k];}}
            else memcpy(buffer,u,SECTOR_BYTES);
            return 1;
        }
#endif
        const unsigned bytes=files[t->file].sector_bytes;
        const unsigned long offset=(unsigned long)(t->offset+fad-t->stored)*bytes;
        FILE *fp=fps[t->file];
        if(offset>LONG_MAX)return -1;
        if((!pos || pos[t->file]!=(long)offset) && fseek(fp,(long)offset,SEEK_SET)) {if(pos)pos[t->file]=-1;return -1;}
        if(fread(buffer,1,bytes,fp)!=bytes) {memset(buffer,0,SECTOR_BYTES);if(pos)pos[t->file]=-1;return -1;}
        if(pos)pos[t->file]=(long)offset+(long)bytes;
        if(t->cooked)cooked_to_raw((unsigned char *)buffer,fad);
        return 1;
    }
    return 0;
}
static int sector_image_result(int r) {
    if(r>0)return 1;
    if(r<0) {++stats.failures;fail("DISC SECTOR READ FAILED");}
    return 0;
}
static int sector_image_read(u32 fad,void *buffer) {
    FILE *fps[MAX_TRACKS];unsigned i;
    if(!buffer)return 0;
    memset(buffer,0,SECTOR_BYTES);
    if(!stats.mounted || fad<150 || fad>=stats.leadout)return 0;
    ++stats.reads;
    for(i=0;i<stats.files;++i)fps[i]=files[i].fp;
#ifdef MERCURYGX2_DISC_CHD
    return sector_image_result(sector_fetch(fad,buffer,fps,NULL,&chd_main));
#else
    return sector_image_result(sector_fetch(fad,buffer,fps,NULL,NULL));
#endif
}
#ifdef MERCURYGX2_DISC_AHEAD
/* MercuryGX2: read-ahead of the image on a free core. A worker with its own
 * FILE handles keeps the sectors that follow the last one read in a ring;
 * the emulation thread copies a sector from the ring when it is there and
 * otherwise reads it itself as before (and moves the window). The bytes and
 * results are those of sector_image_read, so emulated timing is unchanged;
 * only the SD access leaves the emulation core. Window reset by every miss
 * and by the drive's read-ahead hint (play/seek start position). */
enum { AHEAD_SLOTS=96, AHEAD_CHUNK=8 };
static unsigned char ahead_data[AHEAD_SLOTS][SECTOR_BYTES];
static signed char ahead_res[AHEAD_SLOTS];
static u32 ahead_base;          /* FAD of slot ahead_head */
static unsigned ahead_head,ahead_count,ahead_gen;
static int ahead_live,ahead_quit,ahead_want;
static FILE *ahead_fps[MAX_TRACKS];
static long ahead_pos[MAX_TRACKS];
static uint64_t ahead_hits,ahead_misses;
/* 94: where the reader is (1 waiting, 2 reading the SD, 3 storing) and the
 * FAD it reads, for the stop log; a reader that did not end in time is left
 * running with its files open (ahead_orphan) until it is seen terminated. */
static volatile int ahead_phase;
static volatile u32 ahead_at;
#ifdef __WIIU__
static int ahead_orphan;
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <whb/log.h>
#include <coreinit/mutex.h>
#include <coreinit/condition.h>
#include <coreinit/core.h>
static OSThread ahead_thread __attribute__((aligned(8)));
#ifdef MERCURYGX2_DISC_CHD
static unsigned char ahead_stack[256*1024] __attribute__((aligned(16))); /* 0.3.1: CHD decoders run on this thread */
#else
static unsigned char ahead_stack[32*1024] __attribute__((aligned(16)));
#endif
static OSMutex ahead_mutex;static OSCondition ahead_cond;
#define AHEAD_LOCK() OSLockMutex(&ahead_mutex)
#define AHEAD_UNLOCK() OSUnlockMutex(&ahead_mutex)
#define AHEAD_WAIT() OSWaitCond(&ahead_cond,&ahead_mutex)
#define AHEAD_SIGNAL() OSSignalCond(&ahead_cond)
#else
#include <pthread.h>
static pthread_t ahead_thread;
static pthread_mutex_t ahead_mutex=PTHREAD_MUTEX_INITIALIZER;static pthread_cond_t ahead_cond=PTHREAD_COND_INITIALIZER;
#define AHEAD_LOCK() pthread_mutex_lock(&ahead_mutex)
#define AHEAD_UNLOCK() pthread_mutex_unlock(&ahead_mutex)
#define AHEAD_WAIT() pthread_cond_wait(&ahead_cond,&ahead_mutex)
#define AHEAD_SIGNAL() pthread_cond_signal(&ahead_cond)
#endif
static unsigned char ahead_tmp[AHEAD_CHUNK][SECTOR_BYTES];
static void ahead_loop(void) {
    AHEAD_LOCK();
    for(;;) {
        ahead_phase=1;
        while(!ahead_quit && (!ahead_want || ahead_count==AHEAD_SLOTS || ahead_base+ahead_count>=stats.leadout))AHEAD_WAIT();
        if(ahead_quit)break;
        const unsigned gen=ahead_gen,have=ahead_count;
        const u32 next=ahead_base+have;
        unsigned n=AHEAD_SLOTS-have;if(n>AHEAD_CHUNK)n=AHEAD_CHUNK;
        ahead_at=next;ahead_phase=2;
        AHEAD_UNLOCK();
        signed char res[AHEAD_CHUNK];
        #ifdef MERCURYGX2_DISC_CHD
        for(unsigned k=0;k<n;++k)res[k]=(signed char)sector_fetch(next+k,ahead_tmp[k],ahead_fps,ahead_pos,&chd_ahead);
#else
        for(unsigned k=0;k<n;++k)res[k]=(signed char)sector_fetch(next+k,ahead_tmp[k],ahead_fps,ahead_pos,NULL);
#endif
        AHEAD_LOCK();
        ahead_phase=3;
        if(gen==ahead_gen && ahead_base+ahead_count==next) {
            for(unsigned k=0;k<n && ahead_count<AHEAD_SLOTS;++k) {
                const unsigned slot=(ahead_head+ahead_count)%AHEAD_SLOTS;
                memcpy(ahead_data[slot],ahead_tmp[k],SECTOR_BYTES);ahead_res[slot]=res[k];++ahead_count;
            }
        }
    }
    AHEAD_UNLOCK();
}
#ifdef __WIIU__
static int ahead_entry(int argc,const char **argv) {(void)argc;(void)argv;ahead_loop();return 0;}
#else
static void *ahead_entry(void *unused) {(void)unused;ahead_loop();return NULL;}
#endif
#ifdef __WIIU__
void mgx_core_load_register(void *thread,unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
void mgx_guard_thread(void *thread) __attribute__((weak)); /* storage.cpp (LOG_WORKER builds) */
#endif
static void ahead_start(void) {
    unsigned i;
    if(ahead_live)return;
#ifdef __WIIU__
    if(ahead_orphan) { /* the reader left by a stop that timed out */
        if(!OSIsThreadTerminated(&ahead_thread)) {WHBLogPrintf("DISC AHEAD off: the previous reader is still running");return;}
        {int r=0;OSJoinThread(&ahead_thread,&r);}
        for(i=0;i<MAX_TRACKS;++i)if(ahead_fps[i]) {fclose(ahead_fps[i]);ahead_fps[i]=NULL;}
#ifdef MERCURYGX2_DISC_CHD
        chd_close(&chd_ahead);
#endif
        ahead_orphan=0;WHBLogPrintf("DISC AHEAD previous reader ended");
    }
#endif
#ifdef MERCURYGX2_DISC_CHD
    if(chd_image) {if(chd_open(&chd_ahead,chd_path))return;} /* its own reader; no FILE per track */
    else
#endif
    for(i=0;i<stats.files;++i) {
        ahead_fps[i]=fopen(file_paths[i],"rb");ahead_pos[i]=-1;
        if(!ahead_fps[i]) {
#ifdef __WIIU__
            /* 94: Fighters Megamix (42 files) never had read-ahead in 93 */
            WHBLogPrintf("DISC AHEAD off: second open failed at file %u of %u",i+1,(unsigned)stats.files);
#endif
            while(i--) {fclose(ahead_fps[i]);ahead_fps[i]=NULL;}
            return;
        }
        setvbuf(ahead_fps[i],NULL,_IOFBF,64*1024);
    }
    ahead_base=150;ahead_head=ahead_count=0;ahead_gen=0;ahead_quit=0;ahead_want=0;ahead_hits=ahead_misses=0;
#ifdef __WIIU__
    OSInitMutex(&ahead_mutex);OSInitCond(&ahead_cond);
    {   OSThread *owner=OSGetCurrentThread();
        const unsigned target=(OSGetCoreId()+1)%3; /* core 2 beside the codegen core 1: VDP1 async, semaphores */
        if(!OSCreateThread(&ahead_thread,ahead_entry,0,NULL,ahead_stack+sizeof(ahead_stack),sizeof(ahead_stack),
                           OSGetThreadPriority(owner),(OSThreadAttributes)(1u<<target))) goto fail;
        OSSetThreadName(&ahead_thread,"MercuryGX2 disc");
        OSResumeThread(&ahead_thread);
        if(mgx_core_load_register)mgx_core_load_register(&ahead_thread,target);
        if(mgx_guard_thread)mgx_guard_thread(&ahead_thread);
    }
#else
    {const char *off=getenv("MGX_DISC_AHEAD");if(off && !atoi(off))goto fail;}
    if(pthread_create(&ahead_thread,NULL,ahead_entry,NULL))goto fail;
#endif
    ahead_live=1;return;
fail:
    for(i=0;i<stats.files;++i)if(ahead_fps[i]) {fclose(ahead_fps[i]);ahead_fps[i]=NULL;}
#ifdef MERCURYGX2_DISC_CHD
    chd_close(&chd_ahead);
#endif
}
static void ahead_stop(void) {
    unsigned i;
    if(!ahead_live)return;
    AHEAD_LOCK();ahead_quit=1;AHEAD_SIGNAL();AHEAD_UNLOCK();
#ifdef __WIIU__
    /* 94: physical 93 froze once here (Guardian Heroes, back to the list
       after a long game; last line core.stop.sh2). Wait with a limit; log
       the reader and every thread, and if it never ends leave it running
       (files, stack and ring stay untouched) instead of freezing the console. */
    {   const OSTime t0=OSGetSystemTime();unsigned dumps=0;
        for(;;) {
            if(OSIsThreadTerminated(&ahead_thread))break;
            const unsigned ms=(unsigned)OSTicksToMilliseconds(OSGetSystemTime()-t0);
            if((ms>=500 && dumps==0) || (ms>=2500 && dumps==1)) {
                WHBLogPrintf("DISC AHEAD STOP waiting ms=%u phase=%d fad=%u state=%u prio=%d core_ms=%llu",ms,ahead_phase,
                    (unsigned)ahead_at,(unsigned)ahead_thread.state,(int)ahead_thread.priority,
                    (unsigned long long)(ahead_thread.coreTimeConsumedNs/1000000u));
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
                mgx_thread_dump(dumps?"disc stop 2.5 s":"disc stop 0.5 s");
#endif
                ++dumps;
            }
            if(ms>=3000) {
                WHBLogPrintf("DISC AHEAD STOP timeout: reader left running, read-ahead off until it ends");
                ahead_orphan=1;ahead_live=0;return;
            }
            OSSleepTicks(OSMillisecondsToTicks(2));
        }
        {int r=0;OSJoinThread(&ahead_thread,&r);}
        if(dumps)WHBLogPrintf("DISC AHEAD STOP ended late ms=%u",(unsigned)OSTicksToMilliseconds(OSGetSystemTime()-t0));
    }
#else
    pthread_join(ahead_thread,NULL);
#endif
    ahead_live=0;
    for(i=0;i<MAX_TRACKS;++i)if(ahead_fps[i]) {fclose(ahead_fps[i]);ahead_fps[i]=NULL;}
#ifdef MERCURYGX2_DISC_CHD
    chd_close(&chd_ahead);
#endif
    MGX_BOOT_CHECKPOINT("core.stop.disc.reader",0);
}
/* Window starts at fad (caller holds the lock). */
static void ahead_reset(u32 fad) {ahead_base=fad;ahead_head=0;ahead_count=0;++ahead_gen;ahead_want=1;AHEAD_SIGNAL();}
static int sector_image_ahead(u32 fad,void *buffer) {
    if(!buffer)return 0;
    if(!ahead_live)return sector_image_read(fad,buffer);
    if(!stats.mounted || fad<150 || fad>=stats.leadout) {memset(buffer,0,SECTOR_BYTES);return 0;}
    AHEAD_LOCK();
    if(ahead_count && fad>=ahead_base && fad<ahead_base+ahead_count) {
        const unsigned skip=fad-ahead_base,slot=(ahead_head+skip)%AHEAD_SLOTS;
        memcpy(buffer,ahead_data[slot],SECTOR_BYTES);const int r=ahead_res[slot];
        ahead_head=(slot+1)%AHEAD_SLOTS;ahead_count-=skip+1;ahead_base=fad+1;++ahead_hits;
        AHEAD_SIGNAL();AHEAD_UNLOCK();
        ++stats.reads;return sector_image_result(r);
    }
    ahead_reset(fad+1);++ahead_misses;
    AHEAD_UNLOCK();
    return sector_image_read(fad,buffer);
}
void mgx_disc_ahead_stats(uint64_t out[2]) {out[0]=ahead_hits;out[1]=ahead_misses;}
/* 0.5.1 (round 103): the reader thread ends (or is left, after its time
   limit) before the core frees anything; reads go to the drive directly. */
void mgx_disc_quiesce(void) {ahead_stop();}
#endif
#ifdef MERCURYGX2_MATCH_TRACE
#include "match_trace.h"
#endif
static int sector_image(u32 fad,void *buffer) {
#ifdef MERCURYGX2_MATCH_TRACE
    uint64_t start=mgx_match_clock();
#endif
#ifdef MERCURYGX2_DISC_AHEAD
    int result=sector_image_ahead(fad,buffer);
#else
    int result=sector_image_read(fad,buffer);
#endif
#ifdef MERCURYGX2_MATCH_TRACE
    mgx_match_cost(MGX_MATCH_DISC,start);
#endif
    return result;
}
#ifdef MERCURYGX2_DISC_AHEAD
static void ahead_image(u32 fad) {
    if(!ahead_live || fad<150 || fad>=stats.leadout)return;
    AHEAD_LOCK();
    if(!(ahead_count && fad>=ahead_base && fad<ahead_base+ahead_count))ahead_reset(fad);
    AHEAD_UNLOCK();
}
#else
static void ahead_image(u32 fad) { (void)fad; }
#endif
#ifdef MERCURYGX2_CART_AUTO
static int ip_text(char *out,const unsigned char *field,int n) {
    memcpy(out,field,(size_t)n);out[n]=0;
    while(n>0 && (out[n-1]==' ' || !out[n-1]))out[--n]=0;
    return n;
}
int mgx_disc_ip_fields(const char *path,char product[11],char peripherals[17]) {
    static unsigned char sector[SECTOR_BYTES];
    static const unsigned offsets[2]={16,24}; /* MODE1, MODE2 form 1 user data */
    char ignored[17];
    int ok=0;
    unsigned i;
    if(!peripherals)peripherals=ignored;
    memset(product,0,11);memset(peripherals,0,17);
    if(!init_image(path) && stats.mounted && (tracks[0].control&0x40) && sector_image_read(tracks[0].start,sector)) {
        for(i=0;i<2 && !ok;++i) {
            const unsigned char *ip=sector+offsets[i];
            if(memcmp(ip,"SEGA SEGASATURN ",16))continue;
            ok=ip_text(product,ip+0x20,10)>0;
            ip_text(peripherals,ip+0x50,16);
        }
    }
    close_image();memset(&stats,0,sizeof(stats));error[0]=0;
    return ok;
}
int mgx_disc_product_id(const char *path,char out[11]) { return mgx_disc_ip_fields(path,out,NULL); }
/* 0.4.1: IP.BIN "compatible peripherals" (offset 0x50). Sega's disc format
 * specification lists the codes: J standard pad, E multi controller (the
 * 3D Control Pad, sold in Japan as the Sega Multi Controller), A analog
 * (Mission Stick), S steering, G gun, T multitap, K keyboard, M mouse. A game
 * that lists E reads the 3D Control Pad in analog mode (NiGHTS, Sonic Jam,
 * Daytona USA CCE, The House of the Dead). */
int mgx_pad_analog_auto(const char *peripherals) {
    return peripherals && strchr(peripherals,'E')!=NULL;
}
/* Sources: satakore.com/cartridge.php (complete listing, 57 entries),
 * Mednafen Saturn documentation "Internal Databases: Cart" (1.32.1) and the
 * IDs listed by Seta GX. 4 = needs the 4 MiB cart. 1 = 1 MiB, also for the
 * games that accept either size and for those that corrupt graphics with
 * 4 MiB (KOF '96, Real Bout, Samurai Spirits Amakusa). 0 = ROM cart games
 * (KOF '95, Ultraman: not emulated here) and games documented to crash with
 * a RAM cart (Die Hard Trilogy). */
static const struct {const char *id;unsigned char mib;} carts[]={
    /* 4 MiB */
    {"T-1224G",4},{"T-1245G",4},{"T-1249G",4},{"T-1248G",4},{"T-1239G",4},{"T-1238G",4},
    {"T-1230G",4},{"T-1247G",4},{"T-1246G",4},{"T-1228G",4},{"T-1229G",4},{"T-1227G",4},
    {"T-1226G",4},{"610-6881",4},
    /* 1 MiB (accepts 1 or 4) */
    {"T-1521G",1},{"T-9904G",1},{"T-1217G",1},{"T-1216G",1},{"GS-9107",1},{"GS-9153",1},
    {"T-20109G",1},{"T-14411G",1},{"T-14413G",1},{"T-7032H-05",1},{"T-7032H-50",1},
    {"T-7032H-51",1},{"T-1215G",1},{"T-1214H",1},{"T-3111G",1},{"T-3114G",1},{"T-22206G",1},
    {"T-22205G",1},{"T-20114G",1},{"T-3124G",1},{"T-3117G",1},{"T-3119G",1},{"T-3123G",1},
    {"T-3106G",1},{"T-3104G",1},{"T-16509G",1},{"T-16510G",1},{"T-3120G",1},{"T-3121G",1},
    {"T-3125G",1},{"T-1516G",1},{"T-1515G",1},{"610-6869",1},{"610636008",1},
    /* 1 MiB only (4 MiB corrupts graphics) */
    {"T-3105G",1},{"T-3116G",1},{"T-3118G",1},{"T-3108G",1},{"T-3109G",1},{"T-3110G",1},
    {"610-6730",1},
    /* no RAM cart */
    {"T-3101G",0},{"MK-81088",0},{"T-13308G",0},{"T-16103H",0},{"GS-9123",0},
};
unsigned mgx_cart_auto_mib(const char *product,int *known) {
    unsigned i;
    if(known)*known=0;
    if(!product)return 0;
    for(i=0;i<sizeof(carts)/sizeof(carts[0]);++i)
        if(!strcmp(product,carts[i].id)) {if(known)*known=1;return carts[i].mib;}
    return 0;
}
/* 0.4.1: games that need the SH-2 cache model with the Seta core (Seta runs
 * uncached for speed; the model routes every access through the cache
 * emulation, so it is enabled only where a game needs it). Sources: Mednafen
 * emulates the data cache for every game by default and notes Astal as
 * needing it (db.c, commented "CPUCACHE_EMUMODE_DATA"); MercuryGX2 round 96:
 * Astal (USA) hangs after the SEGA logo without it (the master waits for a
 * flag its interrupt handler clears; uncached it never clears), with it the
 * game starts, as on the interpreter with its cache. */
static const char *const cache_games[]={
    "MK-81019", /* Astal (USA) */
    "GS-9019",  /* Astal (Japan) */
};
int mgx_cache_auto(const char *product) {
    unsigned i;
    if(!product)return 0;
    for(i=0;i<sizeof(cache_games)/sizeof(cache_games[0]);++i)if(!strcmp(product,cache_games[i]))return 1;
    return 0;
}
#endif
/* 0.5.1 (round 103): the close of the core stop (and of a disc change), with its own step */
static void deinit_image(void) {close_image();MGX_BOOT_CHECKPOINT("disc.closed",0);}
CDInterface MercuryImageCD={CDCORE_ISO,"MercuryGX2 BINARY CUE",init_image,deinit_image,status_image,toc_image,toc10_image,sector_image,ahead_image};
#ifdef MERCURYGX2_DISC_CHD
/* 0.3.1: the first 256 bytes of user data of a CHD's first data track (the
 * game list's IP.BIN fields), with a reader of its own: the drive (a game
 * may be paused in it) is not touched. 1 on success. */
int mgx_chd_ip(const char *path,unsigned char out[256]) {
    ChdReader r;unsigned i,n;int ok=0;
    if(chd_open(&r,path))return 0;
    n=rchd_track_count(r.chd);
    for(i=0;i<n && !ok;++i) {
        const rchd_track_t *t=rchd_track(r.chd,i);
        const uint8_t *u;
        if(!t || t->type==RCHD_TRACK_AUDIO)continue;
        u=chd_unit(&r,(uint32_t)(t->logical_offset/r.unit_bytes)+(t->pregap_stored?t->pregap:0));
        if(u) {memcpy(out,u+(t->data_size==2048?0:16),256);ok=1;}
        break;
    }
    chd_close(&r);
    return ok;
}
#endif
void mgx_disc_stats(MgxDiscStats *out) {if(out)*out=stats;}
const char *mgx_disc_error(void) {return error;}
