// SPDX-License-Identifier: Apache-2.0
#pragma once

// Fire OS2.0.209.0.VMXMIXM libpowerhal.so, the backend only.
// The vendor's combined service would register a second IPower/default.
extern "C" {
int libpowerhal_Init(int startWorker);
int libpowerhal_LockAcq(int* resources, int handle, int count, int pid, int reserved, int duration);
int libpowerhal_LockRel(int handle);
int libpowerhal_CusLockHint(int hint, int duration, int pid);
int libpowerhal_UserGetCapability(int cmd, int param);
int libpowerhal_SetSysInfo(int type, const char* data);
void libpowerhal_NotifyAppState(const char* package, const char* activity, int pid, int state, int uid);
}
