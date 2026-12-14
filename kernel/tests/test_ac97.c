#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/audio/ac97.h"

void rust_eh_personality(void) {}
#define PORTS 65536u
struct block { void *raw,*virt; size_t size; uint64_t phys; };
struct mock { uint32_t ports[PORTS]; struct block blocks[4]; size_t count,frees; uint64_t next_phys; bool running; bool fail_stop; uint16_t bm; };
static bool in8(void *c,uint16_t p,uint8_t *v){struct mock*m=c;*v=(uint8_t)m->ports[p];return true;}
static bool in16(void *c,uint16_t p,uint16_t *v){struct mock*m=c;if(p==m->bm+0x16){*v=m->running?0:1;return true;}*v=(uint16_t)m->ports[p];return true;}
static bool in32(void *c,uint16_t p,uint32_t *v){struct mock*m=c;if(p==m->bm+0x30){*v=1u<<8;return true;}*v=m->ports[p];return true;}
static bool out8(void *c,uint16_t p,uint8_t v){struct mock*m=c;m->ports[p]=v;if(p==m->bm+0x1b){if(v==0&&m->fail_stop)return false;if(v&2){m->running=false;m->ports[p]=0;}else m->running=(v&1)!=0;}return true;}
static bool out16(void *c,uint16_t p,uint16_t v){struct mock*m=c;m->ports[p]=v;return true;}
static bool out32(void *c,uint16_t p,uint32_t v){struct mock*m=c;m->ports[p]=v;return true;}
static bool dma_alloc(void*c,size_t size,size_t align,void**v,uint64_t*p){struct mock*m=c;if(m->count>=4)return false;void*raw=malloc(size+align);if(!raw)return false;uintptr_t a=((uintptr_t)raw+align-1)&~(uintptr_t)(align-1);uint64_t pa=(m->next_phys+align-1)&~(uint64_t)(align-1);m->next_phys=pa+size+0x100;m->blocks[m->count++]=(struct block){raw,(void*)a,size,pa};*v=(void*)a;*p=pa;return true;}
static void dma_free(void*c,void*v,uint64_t p,size_t s){struct mock*m=c;for(size_t i=0;i<m->count;i++)if(m->blocks[i].virt==v&&m->blocks[i].phys==p&&m->blocks[i].size==s){free(m->blocks[i].raw);m->blocks[i].raw=NULL;m->frees++;return;}}
int main(void){
    _Alignas(16) unsigned char state[1024];
    struct mock m={0};m.bm=0x2000;m.next_phys=0x100000;
    struct audio_ac97_platform_ops ops={in8,in16,in32,out8,out16,out32,dma_alloc,dma_free};
    if(!audio_ac97_supported(AUDIO_AC97_VENDOR_INTEL,AUDIO_AC97_DEVICE_ICH_AC97)||audio_ac97_supported(1,2))return 1;
    if(audio_ac97_state_size()>sizeof(state)||(uintptr_t)state%audio_ac97_state_alignment())return 2;
    if(!audio_ac97_init(state,sizeof(state),&ops,&m,0x8086,0x2415,0x1000,m.bm))return 3;
    if(m.count!=2||m.ports[0x1000+2]!=0x0808||m.ports[0x1000+0x18]!=0x0808)return 4;
    int16_t pcm[]={100,-100,200,-200};
    if(!audio_ac97_play_s16_stereo(state,pcm,4,true)||!m.running)return 5;
    if(m.ports[m.bm+0x10]!=(uint32_t)m.blocks[0].phys||m.ports[m.bm+0x15]!=1)return 6;
    struct audio_ac97_bdl_entry*bdl=m.blocks[0].virt;
    if(bdl[0].buffer_address!=(uint32_t)m.blocks[1].phys||bdl[0].control_length!=(AUDIO_AC97_BD_IOC|4u)||bdl[1].control_length!=(AUDIO_AC97_BD_IOC|AUDIO_AC97_BD_BUP|2u))return 7;
    if(memcmp(m.blocks[1].virt,pcm,sizeof(pcm)))return 8;
    bool done=true;if(!audio_ac97_playback_done(state,&done)||done)return 9;
    m.running=false;if(!audio_ac97_playback_done(state,&done)||!done)return 10;
    if(audio_ac97_play_s16_stereo(state,pcm,3,false))return 11;
    if(!audio_ac97_stop(state))return 12;
    m.fail_stop=true;if(audio_ac97_destroy(state)||m.frees!=0)return 13;
    m.fail_stop=false;if(!audio_ac97_destroy(state)||m.frees!=2)return 14;
    puts("AC97 playback mock tests passed");return 0;
}



