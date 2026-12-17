#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "stdemace.h"
#include "errordef.h"
#include "libMon.h"
#include "network_protocol.h"
#include "server.h"

#pragma comment(lib, "Ws2_32.lib")

static SOCKET g_listenSocket = INVALID_SOCKET;
static SOCKET g_clientSocket = INVALID_SOCKET;

static HANDLE g_serverThread = NULL;
static volatile LONG g_serverRunning = 0;

static int SendAll(SOCKET sock, const char* buffer, int length)
{
    int total = 0;

    while (total < length)
    {
        int sent = send(sock, buffer + total, length - total, 0);

        if (sent == SOCKET_ERROR || sent == 0)
            return 0;

        total += sent;
    }

    return 1;
}

static int RecvAll(SOCKET sock, char* buffer, int length)
{
    int total = 0;

    while (total < length)
    {
        int received = recv(sock, buffer + total, length - total, 0);

        if (received == SOCKET_ERROR || received == 0)
            return 0;

        total += received;
    }

    return 1;
}

/* Process a request by calling existing Part 1 functions */
static void ProcessRequest(
    const NetworkRequest* request,
    NetworkResponse* response)
{
    U16BIT cmdWrd1;
    U16BIT cmdWrd2;
    unsigned int count;

    memset(response, 0, sizeof(NetworkResponse));

    switch (request->command)
    {
    case CMD_INIT_MT:
        response->result = InitMT(request->devNum);
        break;

    case CMD_SHUTDOWN_MT:
        response->result = ShutdownMT(request->devNum);
        break;

    case CMD_GET_MT_MSG:

        cmdWrd1 = request->cmdWrd1;
        cmdWrd2 = request->cmdWrd2;

        response->result = GetMTMsg(
            request->devNum,
            &cmdWrd1,
            request->hasCmdWrd2 ? &cmdWrd2 : NULL,
            &response->msg
        );

        break;

    case CMD_GET_MT_MSG_COUNT:

        response->result = GetMTMsgCount(
            request->devNum,
            &count
        );

        if (response->result == 0)
            response->msgCount = count;

        break;

    case CMD_GET_MT_MSG_ERR_COUNT:

        response->result = GetMTMsgErrCount(
            request->devNum,
            &count
        );

        if (response->result == 0)
            response->msgCount = count;

        break;

    default:
        response->result = ACE_ERR_PARAMETER;
        break;
    }
}

/* Handles requests from one connected client */
static void HandleClient(SOCKET clientSocket)
{
    NetworkRequest request;
    NetworkResponse response;

    while (InterlockedCompareExchange(
        &g_serverRunning, 1, 1) == 1)
    {
        if (!RecvAll(
            clientSocket,
            (char*)&request,
            sizeof(NetworkRequest)))
        {
            break;
        }

        ProcessRequest(&request, &response);

        if (!SendAll(
            clientSocket,
            (const char*)&response,
            sizeof(NetworkResponse)))
        {
            break;
        }
    }
}

/* Background listener thread */
static DWORD WINAPI ServerThread(LPVOID parameter)
{
    SOCKET clientSocket;

    (void)parameter;

    while (InterlockedCompareExchange(
        &g_serverRunning, 1, 1) == 1)
    {
        clientSocket = accept(g_listenSocket, NULL, NULL);

        if (clientSocket == INVALID_SOCKET)
        {
            if (InterlockedCompareExchange(
                &g_serverRunning, 1, 1) == 0)
                break;

            continue;
        }

        g_clientSocket = clientSocket;

        HandleClient(clientSocket);

        shutdown(clientSocket, SD_BOTH);
        closesocket(clientSocket);

        g_clientSocket = INVALID_SOCKET;
    }

    return 0;
}

/* Starts the server */
S16BIT InitServer(
    char* szListenIPAddr,
    unsigned short listenPort)
{
    WSADATA wsaData;
    struct sockaddr_in serverAddress;
    HANDLE thread;

    if (szListenIPAddr == NULL || listenPort == 0)
        return ACE_ERR_PARAMETER;

    if (g_serverThread != NULL)
        return ACE_ERR_INITIALIZED;

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
        return ACE_ERR_OPERATION;

    g_listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    if (g_listenSocket == INVALID_SOCKET)
    {
        WSACleanup();
        return ACE_ERR_OPERATION;
    }

    memset(&serverAddress, 0, sizeof(serverAddress));

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(listenPort);

    if (InetPtonA(
        AF_INET,
        szListenIPAddr,
        &serverAddress.sin_addr) != 1)
    {
        closesocket(g_listenSocket);
        g_listenSocket = INVALID_SOCKET;
        WSACleanup();
        return ACE_ERR_PARAMETER;
    }

    if (bind(
        g_listenSocket,
        (struct sockaddr*)&serverAddress,
        sizeof(serverAddress)) == SOCKET_ERROR)
    {
        closesocket(g_listenSocket);
        g_listenSocket = INVALID_SOCKET;
        WSACleanup();
        return ACE_ERR_OPERATION;
    }

    if (listen(g_listenSocket, 1) == SOCKET_ERROR)
    {
        closesocket(g_listenSocket);
        g_listenSocket = INVALID_SOCKET;
        WSACleanup();
        return ACE_ERR_OPERATION;
    }

    InterlockedExchange(&g_serverRunning, 1);

    thread = CreateThread(
        NULL,
        0,
        ServerThread,
        NULL,
        0,
        NULL
    );

    if (thread == NULL)
    {
        InterlockedExchange(&g_serverRunning, 0);

        closesocket(g_listenSocket);
        g_listenSocket = INVALID_SOCKET;

        WSACleanup();
        return ACE_ERR_OPERATION;
    }

    g_serverThread = thread;

    return ACE_ERR_SUCCESS;
}

/* Stops server and releases Winsock resources */
S16BIT ShutdownServer(void)
{
    if (g_serverThread == NULL)
        return ACE_ERR_INVALID_STATE;

    InterlockedExchange(&g_serverRunning, 0);

    if (g_clientSocket != INVALID_SOCKET)
        shutdown(g_clientSocket, SD_BOTH);

    if (g_listenSocket != INVALID_SOCKET)
        shutdown(g_listenSocket, SD_BOTH);

    if (g_listenSocket != INVALID_SOCKET)
    {
        closesocket(g_listenSocket);
        g_listenSocket = INVALID_SOCKET;
    }

    WaitForSingleObject(g_serverThread, INFINITE);

    CloseHandle(g_serverThread);
    g_serverThread = NULL;

    WSACleanup();

    return ACE_ERR_SUCCESS;
}
