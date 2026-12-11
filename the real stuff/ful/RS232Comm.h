/* RS232Comm.h - Interface for the RS232 communications module
 * By: Michael A. Galle
 *
 */
#pragma once

// Prototype the functions to be used
void initPort(HANDLE* hCom, wchar_t* COMPORT, int nComRate, int nComBits, COMMTIMEOUTS timeout); // This function initializes the COM port for RS232 communications
void purgePort(HANDLE* hCom); // This function pyrges the COM port of any data that may be in the buffer 
void outputToPort(HANDLE* hCom, LPCVOID buf, DWORD szBuf);// This function outputs data to the COM port
DWORD inputFromPort(HANDLE* hCom, LPVOID buf, DWORD szBuf); // This function inputs data from the COM port

// Sub functions
void createPortFile(HANDLE* hCom, wchar_t* COMPORT);
static int SetComParms(HANDLE* hCom, int nComRate, int nComBits, COMMTIMEOUTS timeout);