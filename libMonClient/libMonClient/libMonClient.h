#pragma once

#define WIN32_LEAN_AND_MEAN

#ifndef LIBMONCLIENT_H
#define LIBMONCLIENT_H

#include "stdemace.h"

S16BIT InitClient(char* szConnectIPAddr, unsigned short connectPort);

S16BIT InitMT(S16BIT devNum);

S16BIT ShutdownMT(S16BIT devNum);

S16BIT GetMTMsg(
    S16BIT devNum,
    U16BIT* pCmdWrd1,
    U16BIT* pCmdWrd2,
    MSGSTRUCT* pMsg
);

S16BIT GetMTMsgCount(
    S16BIT devNum,
    unsigned int* pMsgCount
);

S16BIT GetMTMsgErrCount(
    S16BIT devNum,
    unsigned int* pMsgErrCount
);

S16BIT ShutdownClient(void);

#endif
