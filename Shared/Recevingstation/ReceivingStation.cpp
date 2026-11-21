#include <Windows.h>
#include <stdio.h>
#include <string.h>
#include "RS232Comm.h"

const int BUFSIZE = 140;
wchar_t COMPORT_Rx[] = L"COM7";
HANDLE hComRx;
int nComRate = 9600;
int nComBits = 8;
COMMTIMEOUTS timeout;

int main() {
	initPort(&hComRx, COMPORT_Rx, nComRate, nComBits, timeout);
	Sleep(500);

	int choice = -1;
	while (choice != 0) {
		printf("\n========== CMS RECEIVER ==========\n");
		printf("1. Receive a message\n");
		printf("0. Exit\n");
		printf("Enter your choice: ");
		scanf_s("%d", &choice);

		if (choice == 1) {
			char msgIn[BUFSIZE];
			DWORD bytesRead = inputFromPort(&hComRx, msgIn, BUFSIZE - 1);
			if (bytesRead == 0) {
				printf("\nNo message received (timed out).\n");
			} else {
				msgIn[bytesRead] = '\0';
				printf("\nMessage Received: %s\n", msgIn);
			}
		}
	}

	purgePort(&hComRx);
	CloseHandle(hComRx);
}