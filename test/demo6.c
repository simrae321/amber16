/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP06_voices.wav: the four new factory sounds (step 6), then one bass line through each filter type.
 *   cc -O2 -I../main demo6.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo6 && ./demo6 */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#define FS 48000
#define MAXS (FS*60)
static int16_t out[MAXS*2];
static long pos;
static float L[64],R[64];
static void on(int n,int v){ midi_msg_t m={0,0x90,n,v}; synth_midi(&m); }
static void off(int n){ midi_msg_t m={0,0x80,n,0}; synth_midi(&m); }
static void cc(int c,int v){ midi_msg_t m={0,0xB0,c,v}; synth_midi(&m); }
static void play(double s){ long end=pos+(long)(s*FS); while(pos+64<=end && pos+64<=MAXS){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ out[2*(pos+i)]=(int16_t)(L[i]*32767); out[2*(pos+i)+1]=(int16_t)(R[i]*32767);} pos+=64; } }
static void notes(const int *n,int k,int v,double hold,double gap){ for(int i=0;i<k;i++) on(n[i],v); play(hold); for(int i=0;i<k;i++) off(n[i]); play(gap); }
int main(void){
  synth_init(FS); patch_init();
  int ch1[]={48,55,60,64}, ch2[]={45,52,57,60};
  for(int p=9;p<=12;p++){
    patch_load(p); play(0.01);
    printf("%d %s at %.1f s\n",p+1,patch_name(p),(double)pos/FS);
    switch(p){
    case 9: { int b[]={33,33,45,33,36,33,43,31}; for(int i=0;i<8;i++){ on(b[i],i%2?85:120); play(0.22); off(b[i]); play(0.06);} play(0.8); break; }
    case 11: { int b[]={72,74,76,79,76,74,72}; on(b[0],90); for(int i=1;i<7;i++){ play(0.4); on(b[i],90); off(b[i-1]); } play(0.6); off(72); play(1.5); break; }
    default: notes(ch1,4,95,2.4,0.2); notes(ch2,4,85,2.4,2.0); break;
    }
    cc(120,0); play(0.3);
  }
  /* one bass line through each filter type */
  patch_load(9); play(0.01);
  int ft[4]={0,48,80,112};
  for(int k=0;k<4;k++){
    synth_set_param(P_FILTER_TYPE,ft[k]); play(0.01);
    printf("filter %d at %.1f s\n",k,(double)pos/FS);
    int b[]={33,33,45,33,36,33,43,31}; for(int i=0;i<8;i++){ on(b[i],i%2?85:120); play(0.22); off(b[i]); play(0.06);} play(0.5);
  }
  FILE *f=fopen("STEP06_voices.wav","wb"); long n=pos; uint32_t data=n*4, riff=36+data, fl=16, sr=FS, br=FS*4; uint16_t pcm=1, ch=2, ba=4, bps=16;
  fwrite("RIFF",1,4,f); fwrite(&riff,4,1,f); fwrite("WAVEfmt ",1,8,f); fwrite(&fl,4,1,f); fwrite(&pcm,2,1,f); fwrite(&ch,2,1,f); fwrite(&sr,4,1,f); fwrite(&br,4,1,f); fwrite(&ba,2,1,f); fwrite(&bps,2,1,f);
  fwrite("data",1,4,f); fwrite(&data,4,1,f); fwrite(out,4,n,f); fclose(f);
  int pk=0; for(long i=0;i<n*2;i++){ int a=abs(out[i]); if(a>pk)pk=a; } printf("%.1f s, peak %.1f dBFS\n",(double)n/FS,20*log10(pk/32767.0)); return 0; }
