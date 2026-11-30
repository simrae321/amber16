/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * PC test of the engine and the synth queue:  cc -O2 -I../main engine_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c -lm -o engine_test && ./engine_test */
#include "synth.h"
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <time.h>
static int fails;
#define CHECK(c) do{ if(!(c)){printf("FAIL %d: %s\n",__LINE__,#c);fails++;} }while(0)
static void msg(uint8_t st,uint8_t a,uint8_t b){ midi_msg_t m={0,st,a,b}; synth_midi(&m); }
static float L[64],R[64];
static float run(int blocks){ float pk=0; for(int b=0;b<blocks;b++){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ if(!isfinite(L[i])||L[i]!=R[i]){fails++;printf("bad\n");return -1;} if(fabsf(L[i])>pk)pk=fabsf(L[i]); } } return pk; }
static double freq(int blocks){ int z=0; float prev=0; for(int b=0;b<blocks;b++){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ if(prev<0&&L[i]>=0) z++; prev=L[i]; } } return z*750.0/blocks; }
int main(void){
  char t[32];
  synth_init(48000);
  printf("defaults:\n"); for(int p=0;p<P_COUNT;p++){ engine_param_text(p,t,sizeof t); printf("  CC%-3d %-15s %3d  %s\n",engine_param_cc(p),engine_param_name(p),engine_param_value(p),t);} 
  CHECK(engine_last_param()==-1);
  CHECK(run(10)==0);
  /* the map: every knob and fader */
  int ccs[18]={74,71,76,77,93,18,19,16,17,73,75,79,72,80,81,82,83,85};
  for(int p=0;p<18;p++){ CHECK(engine_param_cc(p)==ccs[p]); }
  msg(0xB0,74,127); run(1); CHECK(engine_param_value(P_CUTOFF)==127 && engine_last_param()==P_CUTOFF);
  engine_param_text(P_CUTOFF,t,sizeof t); CHECK(!strcmp(t,"16.0 kHz"));
  msg(0xB0,74,0); run(1); engine_param_text(P_CUTOFF,t,sizeof t); CHECK(!strcmp(t,"40 Hz"));
  msg(0xB0,85,0); run(1); engine_param_text(P_VOLUME,t,sizeof t); CHECK(!strcmp(t,"Off"));
  msg(0xB0,7,127); run(1); engine_param_text(P_VOLUME,t,sizeof t); CHECK(!strcmp(t,"0 dB")); CHECK(engine_last_param()==P_VOLUME);
  msg(0xB0,17,0); run(1); engine_param_text(P_GLIDE,t,sizeof t); CHECK(!strcmp(t,"Off"));
  msg(0xB0,93,0); run(1); engine_param_text(P_MIX,t,sizeof t); CHECK(!strcmp(t,"Osc 1"));
  msg(0xB0,73,127); run(1); engine_param_text(P_AMP_A,t,sizeof t); CHECK(!strcmp(t,"5.00 s"));
  msg(0xB0,72,127); run(1); engine_param_text(P_AMP_R,t,sizeof t); CHECK(!strcmp(t,"8.00 s"));
  /* back to a plain bright patch for pitch tests: filter open, saw only, quick envelopes, full sustain */
  msg(0xB0,74,127); msg(0xB0,76,0); msg(0xB0,77,0); msg(0xB0,71,0); msg(0xB0,73,0); msg(0xB0,79,127); msg(0xB0,72,20); msg(0xB0,85,110);
  msg(0x90,69,100); run(20); double f=freq(750); printf("A4: %.1f Hz\n",f); CHECK(fabs(f-440)<3);
  msg(0xE0,0x7F,0x7F); run(2); f=freq(750); CHECK(fabs(f-440*pow(2,2.0*8191/8192/12))<4); msg(0xE0,0,0x40); run(2);
  msg(0x80,69,0); run(800); CHECK(synth_active_voices()==0);
  /* glide: from A4 up to A5 takes time */
  msg(0xB0,17,90); run(1); engine_param_text(P_GLIDE,t,sizeof t); printf("glide %s\n",t);
  msg(0x90,69,100); run(50); msg(0x80,69,0); msg(0x90,81,100);
  f=freq(8); printf("just after: %.0f Hz\n",f); CHECK(f<800);
  run(1500); f=freq(750); printf("later: %.0f Hz\n",f); CHECK(fabs(f-880)<6);
  msg(0x80,81,0); msg(0xB0,17,0); run(900); CHECK(synth_active_voices()==0);
  /* sustain pedal */
  msg(0xB0,64,127); msg(0x90,60,90); run(5); msg(0x80,60,0); run(400); CHECK(synth_active_voices()==1);
  msg(0xB0,64,0); run(900); CHECK(synth_active_voices()==0);
  /* 20 notes: 16 voices, bounded */
  msg(0xB0,71,127); msg(0xB0,16,127); msg(0xB0,19,127);    /* full resonance, LFO on the filter, fast */
  for(int n=0;n<20;n++) msg(0x90,30+n*4,127);
  float pk=run(300); printf("20 notes, full resonance: peak %.3f, voices %d\n",pk,synth_active_voices()); CHECK(pk<=1.0f); CHECK(synth_active_voices()==16);
  msg(0xB0,120,0); run(2); CHECK(synth_active_voices()==0); CHECK(run(5)==0);
  /* render time for 16 voices on this PC */
  for(int n=0;n<16;n++) msg(0x90,40+n*3,100);
  clock_t c0=clock(); run(7500); double s=(double)(clock()-c0)/CLOCKS_PER_SEC; printf("16 voices: %.1f%% of real time on this PC\n",100*s/10.0);
  msg(0xB0,123,0); run(1000);
  printf(fails?"%d FAILED\n":"all passed\n",fails); return fails!=0;
}
