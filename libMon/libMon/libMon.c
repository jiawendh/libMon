#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "libMon.h"

/*
 * This implementation only supports logical device numbers 0-31
 */
#define MAX_MT_DEVICES 32

typedef struct MT_MESSAGE_NODE
{
    U16BIT cmdWrd1;
    U16BIT cmdWrd2;
    BOOL hasCmdWrd2;

    MSGSTRUCT msg;

    struct MT_MESSAGE_NODE* next;
} MT_MESSAGE_NODE;

typedef struct MT_DEVICE_STATE
{
    S16BIT devNum;

    HANDLE thread;
    volatile LONG stopRequested;
    BOOL stopping;

    CRITICAL_SECTION dataLock;

    MT_MESSAGE_NODE* messages;

    unsigned int msgCount;
    unsigned int msgErrCount;

    S16BIT workerError;

} MT_DEVICE_STATE;

static MT_DEVICE_STATE* g_devices[MAX_MT_DEVICES] = { 0 };

static INIT_ONCE g_lockInit = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_deviceLock;

static BOOL CALLBACK InitializeGlobalLock(
    PINIT_ONCE initOnce,
    PVOID parameter,
    PVOID* context
)
{
    (void)initOnce;
    (void)parameter;
    (void)context;

    InitializeCriticalSection(&g_deviceLock);

    return TRUE;
}

static BOOL EnsureGlobalLock(void)
{
    return InitOnceExecuteOnce(
        &g_lockInit,
        InitializeGlobalLock,
        NULL,
        NULL
    );
}

static BOOL IsValidDeviceNumber(S16BIT devNum)
{
    return (devNum >= 0 && devNum < MAX_MT_DEVICES);
}

/*
 * Find an existing message node or create a new one.
 *
 * Must be called while dataLock is held.
 */
static MT_MESSAGE_NODE* FindOrCreateMessage(
    MT_DEVICE_STATE* state,
    const MSGSTRUCT* msg
)
{
    MT_MESSAGE_NODE* node;
    BOOL hasCmdWrd2;

    hasCmdWrd2 = (msg->wCmdWrd2Flg != 0);

    node = state->messages;

    while (node != NULL)
    {
        if (node->cmdWrd1 == msg->wCmdWrd1 &&
            node->hasCmdWrd2 == hasCmdWrd2 &&
            (!hasCmdWrd2 || node->cmdWrd2 == msg->wCmdWrd2))
        {
            return node;
        }

        node = node->next;
    }

    node = (MT_MESSAGE_NODE*)malloc(sizeof(MT_MESSAGE_NODE));

    if (node == NULL)
    {
        return NULL;
    }

    node->cmdWrd1 = msg->wCmdWrd1;
    node->cmdWrd2 = msg->wCmdWrd2;
    node->hasCmdWrd2 = hasCmdWrd2;

    node->next = state->messages;

    state->messages = node;

    return node;
}

/*
 * Free all stored message nodes.
 */
static void FreeMessages(MT_MESSAGE_NODE* node)
{
    MT_MESSAGE_NODE* next;

    while (node != NULL)
    {
        next = node->next;

        free(node);

        node = next;
    }
}

/*
 * Background monitoring thread.
 *
 * Follows DDC MTPoll decoded-message polling approach.
 */
static DWORD WINAPI MTMonitorThread(LPVOID parameter)
{
    MT_DEVICE_STATE* state;
    MSGSTRUCT msg;
    S16BIT result;
    MT_MESSAGE_NODE* node;

    state = (MT_DEVICE_STATE*)parameter;

    while (InterlockedCompareExchange(
        &state->stopRequested, 0, 0) == 0)
    {
        result = aceMTGetStkMsgDecoded(
            state->devNum,
            &msg,
            ACE_MT_MSGLOC_NEXT_PURGE,
            ACE_MT_STKLOC_ACTIVE
        );

        if (result == 1)
        {
            EnterCriticalSection(&state->dataLock);

            state->msgCount++;

            if (msg.wBlkSts & ACE_MT_BSW_ERRFLG)
            {
                state->msgErrCount++;
            }

            /*
             * Only store messages with a valid first command word.
             */
            if (msg.wCmdWrd1Flg != 0)
            {
                node = FindOrCreateMessage(state, &msg);

                if (node == NULL)
                {
                    state->workerError = ACE_ERR_INVALID_MALLOC;

                    LeaveCriticalSection(&state->dataLock);

                    break;
                }

                /*
                 * Overwrite the old message so only the latest message for this command-word key is retained.
                 */
                node->msg = msg;
            }

            LeaveCriticalSection(&state->dataLock);
        }
        else if (result < 0)
        {
            /*
             * SDK error occurred.
             * Store the error and stop polling.
             */
            EnterCriticalSection(&state->dataLock);

            state->workerError = result;

            LeaveCriticalSection(&state->dataLock);

            break;
        }
        else
        {
            /*
             * No message currently available.
             */
            Sleep(1);
        }
    }

    return 0;
}


/*
 * Initialize a device for MT monitoring.
 */
S16BIT InitMT(S16BIT devNum)
{
    S16BIT result;

    HWVERSIONINFO hwInfo;

    MT_DEVICE_STATE* state;

    if (!IsValidDeviceNumber(devNum))
    {
        return ACE_ERR_INVALID_DEVNUM;
    }

    if (!EnsureGlobalLock())
    {
        return ACE_ERR_OPERATION;
    }

    EnterCriticalSection(&g_deviceLock);

    if (g_devices[devNum] != NULL)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INITIALIZED;
    }

    state = (MT_DEVICE_STATE*)calloc(1, sizeof(MT_DEVICE_STATE));

    if (state == NULL)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INVALID_MALLOC;
    }

    state->devNum = devNum;

    InitializeCriticalSection(&state->dataLock);

    /*
     * Initialize the DDC device in MT mode.
     */
    result = aceInitialize(
        devNum,
        ACE_ACCESS_CARD,
        ACE_MODE_MT,
        0,
        0,
        0
    );

    if (result < 0)
    {
        DeleteCriticalSection(&state->dataLock);

        free(state);

        LeaveCriticalSection(&g_deviceLock);

        return result;
    }

    /*
     * Check hardware family.
     */
    memset(&hwInfo, 0, sizeof(hwInfo));

    result = aceGetHwVersionInfo(devNum, &hwInfo);

    if (result < 0)
    {
        aceFree(devNum);

        DeleteCriticalSection(&state->dataLock);

        free(state);

        LeaveCriticalSection(&g_deviceLock);

        return result;
    }

    /*
     * Configure the MT stacks for ACEX hardware.
     *
     * This follows the configuration approach in mtpoll.c.
     * Options = 0 means no bus is explicitly disabled.
     */
    if (hwInfo.dwFamilyNumber == ACEX)
    {
        result = aceMTConfigure(
            devNum,
            ACE_MT_DOUBLESTK,
            ACE_MT_CMDSTK_4K,
            ACE_MT_DATASTK_32K,
            0
        );

        if (result < 0)
        {
            aceFree(devNum);

            DeleteCriticalSection(&state->dataLock);

            free(state);

            LeaveCriticalSection(&g_deviceLock);

            return result;
        }
    }

    /*
     * Start MT hardware monitoring.
     */
    result = aceMTStart(devNum);

    if (result < 0)
    {
        aceFree(devNum);

        DeleteCriticalSection(&state->dataLock);

        free(state);

        LeaveCriticalSection(&g_deviceLock);

        return result;
    }

    /*
     * Start the background polling thread.
     */
    state->thread = CreateThread(
        NULL,
        0,
        MTMonitorThread,
        state,
        0,
        NULL
    );

    if (state->thread == NULL)
    {
        aceMTStop(devNum);
        aceFree(devNum);

        DeleteCriticalSection(&state->dataLock);

        free(state);

        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_OPERATION;
    }

    /*
     * Register the device state.
     */
    g_devices[devNum] = state;

    LeaveCriticalSection(&g_deviceLock);

    return ACE_ERR_SUCCESS;
}


/*
 * Retrieve the latest message matching the command-word key.
 *
 * pCmdWrd2 == NULL:
 *     Look for a message with only one valid command word.
 *
 * pCmdWrd2 != NULL:
 *     Look for a message with both command words matching.
 */
S16BIT GetMTMsg(
    S16BIT devNum,
    U16BIT* pCmdWrd1,
    U16BIT* pCmdWrd2,
    MSGSTRUCT* pMsg
)
{
    MT_DEVICE_STATE* state;
    MT_MESSAGE_NODE* node;

    if (!IsValidDeviceNumber(devNum))
    {
        return ACE_ERR_INVALID_DEVNUM;
    }

    if (pCmdWrd1 == NULL || pMsg == NULL)
    {
        return ACE_ERR_PARAMETER;
    }

    if (!EnsureGlobalLock())
    {
        return ACE_ERR_OPERATION;
    }

    EnterCriticalSection(&g_deviceLock);

    state = g_devices[devNum];

    if (state == NULL || state->stopping)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INVALID_STATE;
    }

    EnterCriticalSection(&state->dataLock);

    LeaveCriticalSection(&g_deviceLock);

    node = state->messages;

    while (node != NULL)
    {
        if (node->cmdWrd1 == *pCmdWrd1 &&
            node->hasCmdWrd2 == (pCmdWrd2 != NULL) &&
            (pCmdWrd2 == NULL || node->cmdWrd2 == *pCmdWrd2))
        {
            *pMsg = node->msg;

            LeaveCriticalSection(&state->dataLock);

            return ACE_ERR_SUCCESS;
        }

        node = node->next;
    }

    LeaveCriticalSection(&state->dataLock);

    return ACE_ERR_DATA_UNAVAILABLE;
}


/*
 * Get total number of messages received.
 */
S16BIT GetMTMsgCount(
    S16BIT devNum,
    unsigned int* pMsgCount
)
{
    MT_DEVICE_STATE* state;

    if (!IsValidDeviceNumber(devNum))
    {
        return ACE_ERR_INVALID_DEVNUM;
    }

    if (pMsgCount == NULL)
    {
        return ACE_ERR_PARAMETER;
    }

    if (!EnsureGlobalLock())
    {
        return ACE_ERR_OPERATION;
    }

    EnterCriticalSection(&g_deviceLock);

    state = g_devices[devNum];

    if (state == NULL || state->stopping)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INVALID_STATE;
    }

    EnterCriticalSection(&state->dataLock);

    LeaveCriticalSection(&g_deviceLock);

    *pMsgCount = state->msgCount;

    LeaveCriticalSection(&state->dataLock);

    return ACE_ERR_SUCCESS;
}


/*
 * Get total number of messages containing the MT BSW error flag.
 */
S16BIT GetMTMsgErrCount(
    S16BIT devNum,
    unsigned int* pMsgErrCount
)
{
    MT_DEVICE_STATE* state;

    if (!IsValidDeviceNumber(devNum))
    {
        return ACE_ERR_INVALID_DEVNUM;
    }

    if (pMsgErrCount == NULL)
    {
        return ACE_ERR_PARAMETER;
    }

    if (!EnsureGlobalLock())
    {
        return ACE_ERR_OPERATION;
    }

    EnterCriticalSection(&g_deviceLock);

    state = g_devices[devNum];

    if (state == NULL || state->stopping)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INVALID_STATE;
    }

    EnterCriticalSection(&state->dataLock);

    LeaveCriticalSection(&g_deviceLock);

    *pMsgErrCount = state->msgErrCount;

    LeaveCriticalSection(&state->dataLock);

    return ACE_ERR_SUCCESS;
}


/*
 * Stop monitoring and release a device.
 */
S16BIT ShutdownMT(S16BIT devNum)
{
    MT_DEVICE_STATE* state;

    S16BIT result;
    S16BIT stopResult;
    S16BIT freeResult;

    if (!IsValidDeviceNumber(devNum))
    {
        return ACE_ERR_INVALID_DEVNUM;
    }

    if (!EnsureGlobalLock())
    {
        return ACE_ERR_OPERATION;
    }

    EnterCriticalSection(&g_deviceLock);

    state = g_devices[devNum];

    if (state == NULL || state->stopping)
    {
        LeaveCriticalSection(&g_deviceLock);

        return ACE_ERR_INVALID_STATE;
    }

    /*
     * Prevent new API calls from using this state.
     */
    state->stopping = TRUE;

    InterlockedExchange(&state->stopRequested, 1);

    LeaveCriticalSection(&g_deviceLock);

    /*
     * Wait until the background thread exits.
     */
    WaitForSingleObject(state->thread, INFINITE);

    CloseHandle(state->thread);

    /*
     * Stop MT hardware and free the DDC device.
     */
    stopResult = aceMTStop(devNum);

    freeResult = aceFree(devNum);

    result = ACE_ERR_SUCCESS;

    if (stopResult < 0)
    {
        result = stopResult;
    }
    else if (freeResult < 0)
    {
        result = freeResult;
    }

    /*
     * Remove the state from the global device array.
     *
     * Acquiring dataLock here ensures that any API call which
     * was already reading the state has finished before freeing it.
     */
    EnterCriticalSection(&g_deviceLock);

    EnterCriticalSection(&state->dataLock);

    g_devices[devNum] = NULL;

    LeaveCriticalSection(&g_deviceLock);

    FreeMessages(state->messages);

    LeaveCriticalSection(&state->dataLock);

    DeleteCriticalSection(&state->dataLock);

    free(state);

    return result;
}
