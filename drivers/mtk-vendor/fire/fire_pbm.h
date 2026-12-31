/* SPDX-License-Identifier: GPL-2.0 */
#ifndef FIRE_PBM_H
#define FIRE_PBM_H

unsigned int fire_cpu_mw(unsigned int cpu, unsigned int khz, u32 coeff);
void fire_pbm_sample(int soc, int mv, int ma);

#endif
