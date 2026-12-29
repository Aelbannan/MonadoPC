#pragma once

#include "monolib/vm/yvm2.h"

void ocUnitRegist();

bool isValid();
int walkR(VMThread* pThread, uintptr_t handle);
int onEvent(VMThread* pThread, uintptr_t handle);
