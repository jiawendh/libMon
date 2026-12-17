#ifndef NETWORK_PROTOCOL_H
#define NETWORK_PROTOCOL_H

#include "stdemace.h"

#define LIBMON_MAX_DATA_SIZE 256

typedef enum
{
    CMD_INIT_MT = 1,
    CMD_SHUTDOWN_MT,
    CMD_GET_MT_MSG,
    CMD_GET_MT_MSG_COUNT,
    CMD_GET_MT_MSG_ERR_COUNT
} NetworkCommand;

typedef struct
{
    unsigned int command;
    S16BIT devNum;

    U16BIT cmdWrd1;
    U16BIT cmdWrd2;

    unsigned int hasCmdWrd2;

} NetworkRequest;

typedef struct
{
    S16BIT result;

    unsigned int msgCount;
    MSGSTRUCT msg;

} NetworkResponse;

#endif
