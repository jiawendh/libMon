#ifndef LIBMON_SERVER_H
#define LIBMON_SERVER_H

#include "stdemace.h"

S16BIT InitServer(char* szListenIPAddr, unsigned short listenPort);

S16BIT ShutdownServer(void);

#endif
