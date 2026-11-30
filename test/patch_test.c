/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * PC test of patches, the More settings and the factory sounds:
 *   cc -O2 -I../main patch_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o patch_test && ./patch_test */
#include <stdlib.h>
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <math.h>
#include <string.h>
static int fails;
#define CHECK(c) do{ if(!(c)){printf("FAIL %d: %s\n",__LINE__,#c);fails++;} }while(0)
static float L[64],R[64],D[64];
static void msg(uint8_t st,uint8_t a,uint8_t b){ midi_msg_t m={0,st,a,b}; synth_midi(&m); }
static float run(int blocks,double *rms){ float pk=0; double s=0; long n=0; for(int b=0;b<blocks;b++){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ if(!isfinite(L[i])){fails++;printf("nan\n");return -1;} if(fabsf(L[i])>pk)pk=fabsf(L[i]); s+=L[i]*L[i]; n++; } } if(rms)*rms=sqrt(s/n); return pk; }
int main(void){
  char t[40];
  synth_init(48000); patch_init(); patch_start(); run(1,0);
  CHECK(patch_current()==0); CHECK(!strcmp(patch_name(0),"Warm Saw")); CHECK(!patch_edited());
  /* the More page's defaults read sensibly */
  for(int p=P_KEYLAB;p<P_COUNT;p++){ engine_param_text(p,t,sizeof t); printf("  %-15s %3d  %s\n",engine_param_name(p),engine_param_value(p),t);} 
  /* every factory patch: a C minor chord, level and sanity */
  for(int i=0;i<PATCH_SLOTS;i++){
    patch_load(i); run(1,0); CHECK(patch_current()==i); CHECK(!patch_edited());
    if(!patch_used(i)) continue;
    CHECK(patch_factory(i));
    msg(0x90,48,100); msg(0x90,55,100); msg(0x90,63,100); double rms; float pk=run(750,&rms);
    msg(0x80,48,0); msg(0x80,55,0); msg(0x80,63,0); run(4000,0);
    printf("  %d %-9s peak %5.1f dB  rms %5.1f dB  voices after release %d\n",i+1,patch_name(i),20*log10(pk+1e-9),20*log10(rms+1e-9),synth_active_voices());
    CHECK(pk<=1.0f && pk>0.05f);
    msg(0xB0,120,0); run(2,0);
  }
  CHECK(!patch_used(8)); CHECK(patch_name(8)[0]==0);
  /* edit, then save into slot 10 */
  patch_load(2); run(1,0); CHECK(!patch_edited());
  synth_set_param(P_CUTOFF,100); CHECK(!patch_edited());   /* not reached the engine yet */
  run(1,0); CHECK(patch_edited()); CHECK(engine_last_param()==P_CUTOFF);
  patch_save(9,"My Pad"); CHECK(!patch_edited()); CHECK(patch_current()==9); CHECK(patch_used(9)); CHECK(!strcmp(patch_name(9),"My Pad"));
  patch_load(0); run(1,0); CHECK(engine_param_value(P_CUTOFF)==66);
  patch_load(9); run(1,0); CHECK(engine_param_value(P_CUTOFF)==100); CHECK(!patch_edited());
  /* a knob from the keyboard counts as an edit too */
  msg(0xB0,71,1); run(1,0); CHECK(patch_edited());
  /* save over a factory slot, then restore it */
  patch_save(1,"Bass 2"); CHECK(!patch_factory(1)); patch_factory_restore(1); CHECK(patch_factory(1)); CHECK(!strcmp(patch_name(1),"Fat Bass"));
  /* long names are cut to 16 */
  patch_save(20,"A very long patch name indeed"); CHECK(strlen(patch_name(20))==16);
  /* osc 2 an octave up on the top note stays finite and bounded */
  patch_load(5); run(1,0); msg(0x90,127,127); float pk=run(200,0); CHECK(pk<=1.0f); msg(0xB0,120,0); run(2,0);
  /* every LFO shape */
  for(int s=0;s<128;s+=26){ synth_set_param(P_LFO_SHAPE,s); synth_set_param(P_LFO_FILTER,127); run(1,0); engine_param_text(P_LFO_SHAPE,t,sizeof t); msg(0x90,60,100); pk=run(300,0); msg(0xB0,120,0); run(2,0); printf("  LFO %-8s peak %.2f\n",t,pk); CHECK(pk<=1.0f); }
  /* bend range 12: a full bend up is an octave */
  patch_load(0); run(1,0); synth_set_param(P_BEND_RANGE,127); synth_set_param(P_CUTOFF,127); synth_set_param(P_FENV,0); synth_set_param(P_MIX,0); synth_set_param(P_KEYTRACK,0); run(1,0);
  engine_param_text(P_BEND_RANGE,t,sizeof t); CHECK(!strcmp(t,"12 semitones"));
  msg(0xE0,0x7F,0x7F); msg(0x90,57,100); run(40,0); int z=0; float prev=0; for(int b=0;b<750;b++){ synth_render(L,R,D,64); for(int i=0;i<64;i++){ if(prev<0&&D[i]>=0)z++; prev=D[i]; } }  /* before the effects */ printf("  A3 bent up 12: %d Hz\n",z); CHECK(abs(z-440)<4);
  msg(0xB0,120,0); msg(0xE0,0,0x40); run(2,0);
  printf(fails?"%d FAILED\n":"all passed\n",fails); return fails!=0; }
