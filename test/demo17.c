/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Writes STEP17_split.wav (step 17): Split at C4, Part B on 14 Arp Pluck arpeggiating the chords, Part A on
 * 16 Moog Lead playing an original tune over them.
 *   cc -O2 -I../main demo17.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo17 && ./demo17 */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdint.h>
#include <math.h>
static FILE *f; static long frames;
static void msg(int s,int a,int b){ midi_msg_t m={0,(uint8_t)s,(uint8_t)a,(uint8_t)b}; synth_midi(&m); }
static void run_ms(int ms){ float L[64],R[64]; int blocks = ms*48/64; for(int b=0;b<blocks;b++){ synth_render(L,R,NULL,64); for(int i=0;i<64;i++){ int16_t s[2]={ (int16_t)lrintf(L[i]*30000), (int16_t)lrintf(R[i]*30000)}; fwrite(s,2,2,f);} frames+=64; } }
static void hdr(void){ uint32_t d=frames*4, r=48000, br=r*4; uint16_t ch=2,bits=16,al=4,fmt=1; fseek(f,0,SEEK_SET);
 fwrite("RIFF",1,4,f); uint32_t x=36+d; fwrite(&x,4,1,f); fwrite("WAVEfmt ",1,8,f); x=16; fwrite(&x,4,1,f); fwrite(&fmt,2,1,f); fwrite(&ch,2,1,f); fwrite(&r,4,1,f); fwrite(&br,4,1,f); fwrite(&al,2,1,f); fwrite(&bits,2,1,f); fwrite("data",1,4,f); fwrite(&d,4,1,f); }
int main(void){
 f=fopen("STEP17_split.wav","wb"); fseek(f,44,SEEK_SET);
 synth_init(48000); patch_init(); synth_set_master(110);
 synth_parts_t p={PARTS_SPLIT,60,{0,0},2}; synth_set_parts(&p);
 patch_load_part(1,13);     /* B: Arp Pluck (arp up) */
 patch_load_part(0,15);     /* A: Moog Lead */
 synth_set_edit_part(1); synth_set_param(P_ARP_TEMPO, 45); synth_set_param(P_ARP_OCT, 32); synth_set_edit_part(0);
 run_ms(50);
 /* left hand: chords, held; right hand: an original tune over them. 112 BPM-ish, beat = 535 ms */
 const int chords[4][3]={{45,48,52},{41,45,48},{43,47,50},{40,43,47}};   /* Am F G Em */
 const int mel[4][8]={{76,-1,74,72,74,-1,69,-1},{72,-1,69,67,69,-1,65,-1},{67,69,71,74,72,-1,71,-1},{71,-1,67,-1,64,-1,-1,-1}};
 const int beat=536;
 for(int rep=0;rep<2;rep++) for(int c=0;c<4;c++){
   for(int k=0;k<3;k++) msg(0x90,chords[c][k],90);
   for(int e=0;e<8;e++){
     int n= rep? mel[c][e] : -1;
     if(n>=0) msg(0x90,n,100);
     run_ms(beat/2);
     if(n>=0){ int nx = e<7? mel[c][e+1] : -2; if(nx!=-1) msg(0x80,n,0); else { run_ms(0); } }
     if(n>=0 && e<7 && mel[c][e+1]==-1){ /* held through the rest */ run_ms(beat/2); msg(0x80,n,0); e++; }
   }
   for(int k=0;k<3;k++) msg(0x80,chords[c][k],0);
 }
 msg(0x90,45,90); msg(0x90,52,90); msg(0x90,81,100); run_ms(beat*4); msg(0x80,45,0); msg(0x80,52,0); msg(0x80,81,0);
 run_ms(3000);
 hdr(); fclose(f); printf("%.1f s\n", frames/48000.0); return 0; }
