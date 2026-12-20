######################################################################
# libMon – MIL-STD-1553 Monitor Library
######################################################################

## Overview

`libMon` is a C static library that monitors MIL-STD-1553 bus messages using DDC AceXtreme hardware and SDK. The library initializes the Monitor Terminal (MT), retrieves and buffers messages, tracks message statistics, and provides functions for accessing the latest received messages.

## Development Environment

| Component | Details |
|---|---|
| Programming Language | C |
| IDE | Microsoft Visual Studio Community 2022 (64-bit) Version 17.14.24 |
| Platform Toolset | Visual Studio 2022 (v143) |
| Platform | Windows |
| Solution Configuration | Debug |
| Solution Platform | x86 |
| SDK | DDC AceXtreme SDK v4.10.2 (I could not find v4.9.5 for download) |
| Library Type | Static Library (.lib) |


## Dependencies

- DDC AceXtreme SDK v4.10.2
- DDC SDK header files and libraries
- Windows API (threading and synchronization)

## Library Functions

| Function | Description |
|---|---|
| `InitMT()` | Initializes the device in Monitor Terminal mode and starts the monitoring thread. |
| `ShutdownMT()` | Stops the monitoring thread and shuts down the device. |
| `GetMTMsg()` | Retrieves the latest buffered message matching the specified Command Word pair. |
| `GetMTMsgCount()` | Returns the total number of received messages. |
| `GetMTMsgErrCount()` | Returns the total number of messages containing errors. |

## Project Structure

```text
libMon/
├── libMon.c
├── libMon.h
└── README.md
```

## Building

1. Open the project in Microsoft Visual Studio.
2. Configure the project as a Static Library (`.lib`).
3. Set the appropriate DDC SDK include directories.
4. Set the target architecture to match the DDC SDK libraries.
5. Build the project using **"Build" > "Build Solution"**.

The compiled library will be generated as:

```text
libMon.lib
```

## Usage

Include the library header in your application:

```c
#include "libMon.h"
```

Link against `libMon.lib` and the required DDC SDK libraries.

Initialize the monitor:

```c
InitMT(0);
```

Retrieve messages and statistics using the provided API functions.

When monitoring is complete, shut down the device:

```c
ShutdownMT(0);
```

## Notes

- Multiple devices can be monitored simultaneously, subject to SDK and hardware limitations.
- The library maintains the latest message for each Command Word pair.
- The monitoring thread runs in the background until `ShutdownMT()` is called.
