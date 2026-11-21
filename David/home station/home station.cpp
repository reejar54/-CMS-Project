#include <Windows.h>
#include <stdio.h>
#include <string.h>
#include "RS232Comm.h"

wchar_t COMPORT_Tx[] = L"COM8";
HANDLE hComTx;
int nComRate = 9600;
int nComBits = 8;
COMMTIMEOUTS timeout;

int main() {
	initPort(&hComTx, COMPORT_Tx, nComRate, nComBits, timeout);
	Sleep(500);

	char msgOut[140];
	printf("Enter message to send: ");
	fgets(msgOut, sizeof(msgOut), stdin);
	msgOut[strcspn(msgOut, "\n")] = '\0';        // strip the newline

	outputToPort(&hComTx, msgOut, strlen(msgOut) + 1);
	Sleep(500);

	purgePort(&hComTx);
	CloseHandle(hComTx);
	system("pause");
}