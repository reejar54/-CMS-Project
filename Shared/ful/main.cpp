/* CMS text prototype - one program for both stations.
 * Select the local COM port, then send or receive text messages.
 * Text protocol: up to 139 characters followed by a null byte.
 */
#include <Windows.h>
#include <mmsystem.h> //This ensures the Windows audio types are available.
#include <iostream>
#include <string>
#include "RS232Comm.h"
#include <cstring>
#include "sound.h"
// This allows our C++ program to correctly link to functions written in C. 
extern "C" { 
#include"message.h"
#include "queue.h"
}

const DWORD BUFSIZE = 140;

// Audio variables
extern short iBigBuf[]; // Accesses the audio buffer already created in sound.cpp.
extern long lBigBufSize; //Accesses the total number of audio samples.

bool audioRecorded = false;//Keeps track of whether we have successfully recorded audio.

long recordedSamples = 0;

void sendText(HANDLE* hCom)
{
    std::string message;
    std::cout << "Enter message to send: ";
    if (!std::getline(std::cin, message)) return;

    if (message.empty() || message.size() >= BUFSIZE) {
        std::cout << "Enter between 1 and 139 characters.\n";
        return;
    }

    // Include the null terminator, just like the original sender.
    outputToPort(hCom, message.c_str(), static_cast<DWORD>(message.size() + 1));
}

void receiveText(HANDLE* hCom, std::string& pending, bool& overflow,
    MsgQueue& inbox)

{
    char msgIn[BUFSIZE];
    std::cout << "Waiting for a message...\n"; // the use of std::cout is to replace printf that would be used in C
    DWORD bytesRead = inputFromPort(hCom, msgIn, BUFSIZE);
    bool complete = false;

    // RS232 is a byte stream: a read may contain partial or multiple messages.
    for (DWORD i = 0; i < bytesRead; ++i) {
        if (msgIn[i] == '\0') {
            if (overflow)
            {
                std::cout << "Discarded an oversized message.\n";
            }
            else
            {
                Message received = {};

                received.hasHeader = 0;
                received.textLen = static_cast<uint8_t>(pending.size());

                std::memcpy(received.text, pending.c_str(),
                    pending.size() + 1);

                if (q_enqueue(&inbox, &received) == Q_OK)
                {
                    std::cout << "Message Received: " << pending << '\n';
                    std::cout << "Message added to queue. \n";
                    std::cout << "Message waiting: "
                        << q_count(&inbox) << '\n';
                }
                else
                {
                    std::cout << "Failed to store message. \n ";
                }
            }
            pending.clear();
            overflow = false;
            complete = true;
        } else if (!overflow) {
            if (pending.size() < BUFSIZE - 1)
                pending += msgIn[i];
            else
                overflow = true;
        }
    }

    if (!complete) {
        if (!pending.empty() || overflow)
            std::cout << "Partial message saved. Select Receive again.\n";
        else
            std::cout << "No complete message received.\n";
    }
}
void viewMessages(const MsgQueue& inbox)
{
    if (q_is_empty(&inbox))
    {
        std::cout << "Queue is empty.\n";
        return;
    }

    std::cout << "\n===== RECEIVED MESSAGES =====\n";

    for (size_t i = 0; i < q_count(&inbox); i++)
    {
        const Message* m = q_at(&inbox, i);

        std::cout << i + 1 << ". "
            << m->text << '\n';
    }
}

void readNextMessage(MsgQueue& inbox)
{
    Message m = {};

    if (q_dequeue(&inbox, &m) == Q_OK)
    {
        std::cout << "Message: " << m.text << '\n';
        std::cout << "Messages waiting: "
            << q_count(&inbox) << '\n';
    }
    else
    {
        std::cout << "Queue is empty.\n";
    }
}
void recordAudio()
{
    std::string duration;
    int seconds;

    std::cout << "How many seconds do you want to record (1-10)? ";

    if (!std::getline(std::cin, duration))
        return;

    try
    {
        size_t used;
        seconds = std::stoi(duration, &used);

        if (used != duration.size() ||
            seconds < 1 || seconds > RECORD_TIME)
        {
            std::cout << "Invalid recording duration.\n";
            return;
        }
    }
    catch (...)
    {
        std::cout << "Please enter a valid number.\n";
        return;
    }

    audioRecorded = false;
    recordedSamples = 0;

    if (InitializeRecording() == 0)
    {
        std::cout << "Unable to initialize recording.\n";
        return;
    }

    long samples = seconds * SAMPLES_SEC;

    std::cout << "Recording audio for "
        << seconds << " seconds...\n";

    std::cout << "Speak into your microphone.\n";

    int result = RecordBuffer(iBigBuf, samples);

    CloseRecording();

    if (result == 1)
    {
        recordedSamples = samples;
        audioRecorded = true;

        std::cout << "\nRecording completed.\n";
    }
    else
    {
        std::cout << "\nRecording failed.\n";
    }
}
bool sendBytes(HANDLE* hCom, const void* data, DWORD total)
{
    const unsigned char* bytes =
        static_cast<const unsigned char*>(data);

    DWORD sent = 0;

    while (sent < total)
    {
        DWORD remaining = total - sent;
        DWORD chunk = remaining > 256 ? 256 : remaining;
        DWORD written = 0;

        if (!WriteFile(*hCom, bytes + sent,
            chunk, &written, NULL)
            || written == 0)
        {
            return false;
        }

        sent += written;
    }

    return true;
}

bool receiveBytes(HANDLE* hCom, void* data, DWORD total)
{
    unsigned char* bytes =
        static_cast<unsigned char*>(data);

    DWORD received = 0;

    while (received < total)
    {
        DWORD remaining = total - received;
        DWORD chunk = remaining > 256 ? 256 : remaining;
        DWORD bytesRead = 0;

        if (!ReadFile(*hCom, bytes + received,
            chunk, &bytesRead, NULL)
            || bytesRead == 0)
        {
            return false;
        }

        received += bytesRead;
    }

    return true;
}

void playAudio()
{
    if (!audioRecorded)
    {
        std::cout << "No audio has been recorded yet.\n";
        return;
    }

    if (InitializePlayback() == 0)
    {
        std::cout << "Unable to initialize playback.\n";
        return;
    }

    std::cout << "Playing recorded audio...\n";

    int result = PlayBuffer(iBigBuf, recordedSamples);

    ClosePlayback();

    if (result == 1)
        std::cout << "Playback completed.\n";
    else
        std::cout << "Playback failed.\n";
}
void sendAudio(HANDLE* hCom)
{
    if (!audioRecorded || recordedSamples <= 0)
    {
        std::cout << "No audio has been recorded.\n";
        return;
    }

    DWORD samples = static_cast<DWORD>(recordedSamples);
    DWORD audioSize = samples * sizeof(short);

    // Audio identification and sample count
    unsigned char header[8] = {
        'A', 'U', 'D', '1',
        static_cast<unsigned char>(samples),
        static_cast<unsigned char>(samples >> 8),
        static_cast<unsigned char>(samples >> 16),
        static_cast<unsigned char>(samples >> 24)
    };

    std::cout << "Sending audio...\n";
    std::cout << "Audio size: " << audioSize << " bytes\n";

    if (sendBytes(hCom, header, sizeof(header)) &&
        sendBytes(hCom, iBigBuf, audioSize))
    {
        std::cout << "Audio transmission completed.\n";
    }
    else
    {
        std::cout << "Audio transmission failed.\n";
    }
}
void receiveAudio(HANDLE* hCom)
{
    unsigned char header[8];

    std::cout << "Waiting for incoming audio...\n";

    if (!receiveBytes(hCom, header, sizeof(header)))
    {
        std::cout << "Audio header not received.\n";
        return;
    }

    if (std::memcmp(header, "AUD1", 4) != 0)
    {
        std::cout << "Invalid audio header.\n";
        return;
    }

    DWORD samples =
        static_cast<DWORD>(header[4]) |
        (static_cast<DWORD>(header[5]) << 8) |
        (static_cast<DWORD>(header[6]) << 16) |
        (static_cast<DWORD>(header[7]) << 24);

    if (samples == 0 ||
        samples > static_cast<DWORD>(lBigBufSize))
    {
        std::cout << "Invalid audio size.\n";
        return;
    }

    DWORD audioSize = samples * sizeof(short);

    audioRecorded = false;
    recordedSamples = 0;

    std::cout << "Receiving audio...\n";
    std::cout << "Expected bytes: " << audioSize << '\n';

    if (receiveBytes(hCom, iBigBuf, audioSize))
    {
        recordedSamples = samples;
        audioRecorded = true;

        std::cout << "Audio received successfully.\n";
        std::cout << "Select option 6 to play audio.\n";
    }
    else
    {
        std::cout << "Audio reception failed.\n";
    }
}
int main()
{
    std::string portNumber;
    std::cout << "Enter your local COM port number (e.g. 5 or 7): ";
    if (!std::getline(std::cin, portNumber)) return 1;
    if (portNumber.empty() || portNumber.find_first_not_of("0123456789") != std::string::npos) {
        std::cerr << "Invalid COM port number.\n";
        return 1;
    }

    // Extended device name works for COM5, COM7, and COM10 or higher.
    std::wstring port = L"\\\\.\\COM";
    port.append(portNumber.begin(), portNumber.end());
    HANDLE hCom = INVALID_HANDLE_VALUE;
    COMMTIMEOUTS timeout = {};
    initPort(&hCom, &port[0], 9600, 8, timeout);
    if (hCom == INVALID_HANDLE_VALUE) return 1;

    std::string choice, pending;
    bool overflow = false;
    // Initialize message queue
    MsgQueue inbox;
    q_init(&inbox, 0);
    while (true) {
        std::cout << "\n========== CMS STATION ==========\n"
            << "Messages waiting: " << q_count(&inbox) << '\n'
            << "1. Send a message\n"
            << "2. Receive a message\n"
            << "3. View queued messages\n"
            << "4. Read and remove oldest message\n"
            << "5. Record audio\n"
            << "6. Play recorded audio\n"
            << "7. Send audio\n"
            << "8. Receive audio\n"
            << "0. Exit\n"
            << "Enter your choice: ";
        if (!std::getline(std::cin, choice) || choice == "0") break;

        if (choice == "1")
            sendText(&hCom);

        else if (choice == "2")
            receiveText(&hCom, pending, overflow, inbox);

        else if (choice == "3")
            viewMessages(inbox);

        else if (choice == "4")
            readNextMessage(inbox);

        else if (choice == "5")
            recordAudio();

        else if (choice == "6")
            playAudio();

        else if (choice == "7")
            sendAudio(&hCom);

        else if (choice == "8")
            receiveAudio(&hCom);



        else
            std::cout << "Invalid choice.\n";
    }
    // Do not purge on exit: that could discard data still being transmitted.
        q_clear(&inbox);
    CloseHandle(hCom);
    return 0;
}
