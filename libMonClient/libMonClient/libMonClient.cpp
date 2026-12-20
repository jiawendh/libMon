#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <string.h>

#include "stdemace.h"
#include "errordef.h"
#include "libMonClient.h"
#include "../../libMon/libMon/network_protocol.h"

#pragma comment(lib, "Ws2_32.lib")

/* Client connection */
static SOCKET g_clientSocket = INVALID_SOCKET;
static int g_winsockInitialized = 0;
static int g_clientInitialized = 0;

/* Protects the socket from simultaneous proxy requests. */
static CRITICAL_SECTION g_clientLock;
static INIT_ONCE g_lockInitOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK InitializeLock(
    PINIT_ONCE once,
    PVOID parameter,
    PVOID* context)
{
    (void)once;
    (void)parameter;
    (void)context;

    InitializeCriticalSection(&g_clientLock);
    return TRUE;
}

/* Ensure the critical section is initialized. */
static void EnsureLockInitialized(void)
{
    InitOnceExecuteOnce(
        &g_lockInitOnce,
        InitializeLock,
        NULL,
        NULL
    );
}

/* Send the complete buffer over TCP. */
static int SendAll(
    SOCKET socketHandle,
    const char* buffer,
    int length)
{
    int total = 0;

    while (total < length)
    {
        int sent = send(
            socketHandle,
            buffer + total,
            length - total,
            0
        );

        if (sent == SOCKET_ERROR || sent == 0)
            return 0;

        total += sent;
    }

    return 1;
}

/* Receive the complete buffer over TCP. */
static int RecvAll(
    SOCKET socketHandle,
    char* buffer,
    int length)
{
    int total = 0;

    while (total < length)
    {
        int received = recv(
            socketHandle,
            buffer + total,
            length - total,
            0
        );

        if (received == SOCKET_ERROR || received == 0)
            return 0;

        total += received;
    }

    return 1;
}

/*
 * Send a request and receive its response.
 * All proxy functions use this helper.
 */
static S16BIT SendRequest(
    const NetworkRequest* request,
    NetworkResponse* response)
{
    S16BIT result = ACE_ERR_OPERATION;

    EnsureLockInitialized();

    EnterCriticalSection(&g_clientLock);

    if (!g_clientInitialized ||
        g_clientSocket == INVALID_SOCKET)
    {
        result = ACE_ERR_INVALID_STATE;
        goto cleanup;
    }

    if (!SendAll(
        g_clientSocket,
        (const char*)request,
        (int)sizeof(NetworkRequest)))
    {
        goto connection_error;
    }

    if (!RecvAll(
        g_clientSocket,
        (char*)response,
        (int)sizeof(NetworkResponse)))
    {
        goto connection_error;
    }

    result = response->result;
    goto cleanup;

connection_error:

    /* The connection can no longer be trusted. */
    shutdown(g_clientSocket, SD_BOTH);
    closesocket(g_clientSocket);

    g_clientSocket = INVALID_SOCKET;
    g_clientInitialized = 0;

cleanup:

    LeaveCriticalSection(&g_clientLock);

    return result;
}

/* Initialise and connect to the server. */
S16BIT InitClient(
    char* szConnectIPAddr,
    unsigned short connectPort)
{
    WSADATA wsaData;
    struct sockaddr_in serverAddress;
    SOCKET newSocket;

    EnsureLockInitialized();

    if (szConnectIPAddr == NULL || connectPort == 0)
        return ACE_ERR_PARAMETER;

    EnterCriticalSection(&g_clientLock);

    if (g_clientInitialized)
    {
        LeaveCriticalSection(&g_clientLock);
        return ACE_ERR_INITIALIZED;
    }

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        LeaveCriticalSection(&g_clientLock);
        return ACE_ERR_OPERATION;
    }

    g_winsockInitialized = 1;

    newSocket = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (newSocket == INVALID_SOCKET)
        goto connection_error;

    memset(&serverAddress, 0, sizeof(serverAddress));

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(connectPort);

    if (InetPtonA(
        AF_INET,
        szConnectIPAddr,
        &serverAddress.sin_addr) != 1)
    {
        closesocket(newSocket);
        newSocket = INVALID_SOCKET;
        goto parameter_error;
    }

    if (connect(
        newSocket,
        (struct sockaddr*)&serverAddress,
        sizeof(serverAddress)) == SOCKET_ERROR)
    {
        closesocket(newSocket);
        newSocket = INVALID_SOCKET;
        goto connection_error;
    }

    g_clientSocket = newSocket;
    g_clientInitialized = 1;

    LeaveCriticalSection(&g_clientLock);

    return ACE_ERR_SUCCESS;

parameter_error:

    if (g_winsockInitialized)
    {
        WSACleanup();
        g_winsockInitialized = 0;
    }

    LeaveCriticalSection(&g_clientLock);
    return ACE_ERR_PARAMETER;

connection_error:

    if (g_winsockInitialized)
    {
        WSACleanup();
        g_winsockInitialized = 0;
    }

    LeaveCriticalSection(&g_clientLock);
    return ACE_ERR_OPERATION;
}

/* Proxy: InitMT */
S16BIT InitMT(S16BIT devNum)
{
    NetworkRequest request;
    NetworkResponse response;

    memset(&request, 0, sizeof(request));

    request.command = CMD_INIT_MT;
    request.devNum = devNum;

    return SendRequest(&request, &response);
}

/* Proxy: ShutdownMT */
S16BIT ShutdownMT(S16BIT devNum)
{
    NetworkRequest request;
    NetworkResponse response;

    memset(&request, 0, sizeof(request));

    request.command = CMD_SHUTDOWN_MT;
    request.devNum = devNum;

    return SendRequest(&request, &response);
}

/* Proxy: GetMTMsg */
S16BIT GetMTMsg(
    S16BIT devNum,
    U16BIT* pCmdWrd1,
    U16BIT* pCmdWrd2,
    MSGSTRUCT* pMsg)
{
    NetworkRequest request;
    NetworkResponse response;
    S16BIT result;

    if (pCmdWrd1 == NULL || pMsg == NULL)
        return ACE_ERR_PARAMETER;

    memset(&request, 0, sizeof(request));
    memset(&response, 0, sizeof(response));

    request.command = CMD_GET_MT_MSG;
    request.devNum = devNum;
    request.cmdWrd1 = *pCmdWrd1;

    if (pCmdWrd2 != NULL)
    {
        request.hasCmdWrd2 = 1;
        request.cmdWrd2 = *pCmdWrd2;
    }

    result = SendRequest(&request, &response);

    if (result == ACE_ERR_SUCCESS)
        *pMsg = response.msg;

    return result;
}

/* Proxy: GetMTMsgCount */
S16BIT GetMTMsgCount(
    S16BIT devNum,
    unsigned int* pMsgCount)
{
    NetworkRequest request;
    NetworkResponse response;
    S16BIT result;

    if (pMsgCount == NULL)
        return ACE_ERR_PARAMETER;

    memset(&request, 0, sizeof(request));
    memset(&response, 0, sizeof(response));

    request.command = CMD_GET_MT_MSG_COUNT;
    request.devNum = devNum;

    result = SendRequest(&request, &response);

    if (result == ACE_ERR_SUCCESS)
        *pMsgCount = response.msgCount;

    return result;
}

/* Proxy: GetMTMsgErrCount */
S16BIT GetMTMsgErrCount(
    S16BIT devNum,
    unsigned int* pMsgErrCount)
{
    NetworkRequest request;
    NetworkResponse response;
    S16BIT result;

    if (pMsgErrCount == NULL)
        return ACE_ERR_PARAMETER;

    memset(&request, 0, sizeof(request));
    memset(&response, 0, sizeof(response));

    request.command = CMD_GET_MT_MSG_ERR_COUNT;
    request.devNum = devNum;

    result = SendRequest(&request, &response);

    if (result == ACE_ERR_SUCCESS)
        *pMsgErrCount = response.msgCount;

    return result;
}

/* Disconnect from the server and clean up Winsock. */
S16BIT ShutdownClient(void)
{
    EnsureLockInitialized();

    EnterCriticalSection(&g_clientLock);

    if (!g_clientInitialized)
    {
        LeaveCriticalSection(&g_clientLock);
        return ACE_ERR_INVALID_STATE;
    }

    shutdown(g_clientSocket, SD_BOTH);
    closesocket(g_clientSocket);

    g_clientSocket = INVALID_SOCKET;
    g_clientInitialized = 0;

    if (g_winsockInitialized)
    {
        WSACleanup();
        g_winsockInitialized = 0;
    }

    LeaveCriticalSection(&g_clientLock);

    return ACE_ERR_SUCCESS;
}
