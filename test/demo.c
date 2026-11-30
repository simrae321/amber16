/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP02_demo.wav:  cc -O2 -I../main demo.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c -lm -o demo && ./demo */
#include <stdlib.h>
#include "synth.h"
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#define FS 48000
#define SEC 26
static int16_t out[FS*SEC*2];
static long pos;
static float L[64],R[64];
static void cc(int c,int v){ midi_msg_t m={0,0xB0,c,v}; synth_midi(&m); }
static void on(int n,int v){ midi_msg_t m={0,0x90,n,v}; synth_midi(&m); }
static void off(int n){ midi_msg_t m={0,0x80,n,0}; synth_midi(&m); }
static void play(double s){ long end=pos+(long)(s*FS); while(pos+64<=end && pos+64<=FS*SEC){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ out[2*(pos+i)]=(int16_t)(L[i]*32767); out[2*(pos+i)+1]=(int16_t)(R[i]*32767);} pos+=64; } }
static void chord(const int *n,int k,int v,double s){ for(int i=0;i<k;i++) on(n[i],v); play(s*0.85); for(int i=0;i<k;i++) off(n[i]); play(s*0.15); }
int main(void){
  synth_init(FS);
  /* 1: the starting sound, a few chords */
  int c1[]={48,55,64,71}, c2[]={45,52,60,67}, c3[]={41,48,57,64}, c4[]={43,50,59,62};
  chord(c1,4,90,1.5); chord(c2,4,80,1.5); chord(c3,4,85,1.5); chord(c4,4,95,1.5);
  play(0.6);
  /* 2: a filter sweep with resonance (knob 1 turned slowly, knob 2 up) */
  cc(71,100); cc(76,20); cc(74,10);
  int c5[]={36,48,55,63}; for(int i=0;i<4;i++) on(c5[i],100);
  for(int k=0;k<80;k++){ cc(74,10+k*110/80); play(4.0/80); }
  for(int k=0;k<40;k++){ cc(74,120-k*80/40); play(1.5/40); }
  for(int i=0;i<4;i++) off(c5[i]); play(0.8);
  /* 3: a bass line: saw, low cutoff, snappy filter envelope, a little glide */
  cc(71,70); cc(74,30); cc(76,90); cc(81,40); cc(82,0); cc(93,0); cc(17,45); cc(75,60); cc(79,90); cc(72,30);
  int bl[]={36,36,48,39,41,43,46,48, 36,36,48,39,43,41,39,34};
  for(int r=0;r<1;r++) for(int i=0;i<16;i++){ on(bl[i],i%4==0?120:90); play(0.17); off(bl[i]); play(0.03); }
  play(0.6);
  /* 4: a pad: slow attack and release, detuned, LFO on the filter, vibrato from the mod wheel */
  cc(17,0); cc(93,60); cc(18,110); cc(71,40); cc(74,60); cc(76,40); cc(80,90); cc(81,100); cc(82,60);
  cc(73,95); cc(75,90); cc(79,110); cc(72,100); cc(19,55); cc(16,45);
  int p1[]={53,57,60,64}, p2[]={52,55,59,62};
  for(int i=0;i<4;i++) on(p1[i],80); play(2.6);
  cc(1,70); for(int i=0;i<4;i++){ off(p1[i]); on(p2[i],80);} play(2.6);
  for(int i=0;i<4;i++) off(p2[i]); cc(1,0); play(3.0);
  /* write */
  FILE *f=fopen("STEP02_demo.wav","wb"); long n=pos; uint32_t data=n*4, riff=36+data;
  fwrite("RIFF",1,4,f); fwrite(&riff,4,1,f); fwrite("WAVEfmt ",1,8,f);
  uint32_t fl=16, sr=FS, br=FS*4; uint16_t pcm=1, ch=2, ba=4, bps=16;
  fwrite(&fl,4,1,f); fwrite(&pcm,2,1,f); fwrite(&ch,2,1,f); fwrite(&sr,4,1,f); fwrite(&br,4,1,f); fwrite(&ba,2,1,f); fwrite(&bps,2,1,f);
  fwrite("data",1,4,f); fwrite(&data,4,1,f); fwrite(out,4,n,f); fclose(f);
  int16_t pk=0; for(long i=0;i<n*2;i++){ int a=abs(out[i]); if(a>pk)pk=a; }
  printf("%.1f s, peak %.1f dBFS\n",(double)n/FS,20*log10(pk/32767.0)); return 0; }
