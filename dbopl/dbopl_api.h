/*
 * DOSBox's OPL2/OPL3 emulator (DBOPL), as used by DOSBox 0.74 and DOSBox
 * Staging up to 0.75: a C interface for sound.cpp (msdos-player).
 */
#ifndef DBOPL_API_H
#define DBOPL_API_H

#ifdef __cplusplus
extern "C" {
#endif

void dbopl_init(unsigned rate);
void dbopl_write(unsigned reg, unsigned char val);	// reg: 000h-1FFh
void dbopl_generate(int *stereo, unsigned frames);	// interleaved L R

#ifdef __cplusplus
}
#endif

#endif
