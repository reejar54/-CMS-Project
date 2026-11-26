/* RS232Comm.cpp - Implementation for the RS232 communications module
 * By: Michael A. Galle
 *
 */
#include <Windows.h>    // Includes the functions for serial communication via RS232
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "RS232Comm.h"

#define EX_FATAL 1

// Initializes the port and sets the communication parameters
void initPort(HANDLE* hCom, wchar_t* COMPORT, int nComRate, int nComBits, COMMTIMEOUTS timeout) {
	createPortFile(hCom, COMPORT);						// Initializes hCom to point to PORT#
	if (*hCom == INVALID_HANDLE_VALUE) return;
    purgePort(hCom);
    if (!SetComParms(hCom, nComRate, nComBits, timeout)) {
        printf("\nUnable to configure COM port. Error: 0x%lx\n", GetLastError());
        CloseHandle(*hCom);
        *hCom = INVALID_HANDLE_VALUE;
        return;
    }
    purgePort(hCom);
}

// Purge any outstanding requests on the serial port (initialize)
void purgePort(HANDLE* hCom) {
	PurgeComm(*hCom, PURGE_RXABORT | PURGE_RXCLEAR | PURGE_TXABORT | PURGE_TXCLEAR);
}

// Output/Input messages to/from ports 
void outputToPort(HANDLE* hCom, LPCVOID buf, DWORD szBuf) {
    const BYTE* bytes = static_cast<const BYTE*>(buf);
    DWORD total = 0;
    while (total < szBuf) {
        DWORD written = 0;
        if (!WriteFile(*hCom, bytes + total, szBuf - total, &written, NULL)) {
            printf("\nWrite Error: 0x%lx\n", GetLastError());
            DWORD errors = 0;
            COMSTAT stat = {};
            ClearCommError(*hCom, &errors, &stat);
            return;
        }
        if (written == 0) {
            printf("\nWrite timed out after %lu bytes.\n", total);
            return;
        }
        total += written;
    }
    printf("\nSuccessful transmission, there were %lu bytes transmitted\n", total);
}

DWORD inputFromPort(HANDLE* hCom, LPVOID buf, DWORD szBuf) {
    DWORD bytesRead = 0;
    if (!ReadFile(*hCom, buf, szBuf, &bytesRead, NULL)) {
        printf("\nRead Error: 0x%lx\n", GetLastError());
        DWORD errors = 0;
        COMSTAT stat = {};
        ClearCommError(*hCom, &errors, &stat);
        return 0;
    }
    if (bytesRead != 0)
        printf("\nSuccessful reception! There were %lu bytes read\n", bytesRead);
    return bytesRead;
}


// Sub functions called by above functions
/**************************************************************************************/
// Set the hCom HANDLE to point to a COM port, initialize for reading and writing, open the port and set securities
void createPortFile(HANDLE* hCom, wchar_t* COMPORT) {
	// Call the CreateFile() function 
	*hCom = CreateFile(
		COMPORT,									// COM port number  --> If COM# is larger than 9 then use the following syntax--> "\\\\.\\COM10"
		GENERIC_READ | GENERIC_WRITE,				// Open for read and write
		NULL,										// No sharing allowed
		NULL,										// No security
		OPEN_EXISTING,								// Opens the existing com port
		FILE_ATTRIBUTE_NORMAL,						// Do not set any file attributes --> Use synchronous operation
		NULL										// No template
	);
	
	if (*hCom == INVALID_HANDLE_VALUE) {
		printf("\nFatal Error 0x%x: Unable to open\n", GetLastError());
	}
	else {
		printf("\nCOM is now open\n");
	}
}

static int SetComParms(HANDLE* hCom, int nComRate, int nComBits, COMMTIMEOUTS timeout) {
	DCB dcb;										// Windows device control block
	// Clear DCB to start out clean, then get current settings
	memset(&dcb, 0, sizeof(dcb));
	dcb.DCBlength = sizeof(dcb);
	if (!GetCommState(*hCom, &dcb))
		return(0);

	// Set our own parameters from Globals
	dcb.BaudRate = nComRate;						// Baud (bit) rate
	dcb.ByteSize = (BYTE)nComBits;					// Number of bits(8)
	dcb.Parity = 0;									// No parity	
	dcb.StopBits = ONESTOPBIT;						// One stop bit
	if (!SetCommState(*hCom, &dcb))
		return(0);

	// Set communication timeouts (SEE COMMTIMEOUTS structure in MSDN) - want a fairly long timeout
	memset((void *)&timeout, 0, sizeof(timeout));
	timeout.ReadIntervalTimeout = 500;				// Maximum time allowed to elapse before arival of next byte in milliseconds. If the interval between the arrival of any two bytes exceeds this amount, the ReadFile operation is completed and buffered data is returned
	timeout.ReadTotalTimeoutMultiplier = 1;			// The multiplier used to calculate the total time-out period for read operations in milliseconds. For each read operation this value is multiplied by the requested number of bytes to be read
	timeout.ReadTotalTimeoutConstant = 5000;		// A constant added to the calculation of the total time-out period. This constant is added to the resulting product of the ReadTotalTimeoutMultiplier and the number of bytes (above).
	timeout.WriteTotalTimeoutConstant = 5000;
	return SetCommTimeouts(*hCom, &timeout) != 0;
}

