#include "Diagnostics.h"
#include "Comms.h"
#include <iostream>
#include <random>
#include <string>

void diagnosticsMenu(std::uint16_t localSenderID) {
    static const char* fortuneCookies[] = {
        "Keep going; small steps build reliable systems.",
        "Test one component at a time.",
        "A good engineer checks both ends of the cable.",
        "Your next successful build starts with clear interfaces."
    };
    for (;;) {
        std::cout << "\n=== DIAGNOSTICS ===\n"
                  << "Port: " << (commsIsOpen() ? commsPortName() : "CLOSED") << "\n"
                  << "Serial settings: 9600 baud, 8N1 (unless changed in code)\n"
                  << "Headers: " << (commsHeadersEnabled() ? "ON" : "OFF") << "\n"
                  << "1. Toggle headers ON/OFF\n"
                  << "2. Send Fortune Cookie message\n"
                  << "3. Show integration status\n"
                  << "0. Back\nChoice: ";
        std::string choice;
        if (!std::getline(std::cin, choice)) return;
        if (choice == "0") return;
        if (choice == "1") {
            commsSetHeadersEnabled(!commsHeadersEnabled());
            std::cout << "Headers are now " << (commsHeadersEnabled() ? "ON" : "OFF") << ".\n";
        } else if (choice == "2") {
            std::cout << "Receiver ID (0..65535): ";
            std::string entry;
            if (!std::getline(std::cin, entry)) return;
            std::uint16_t receiver = 0;
            try {
                auto v = std::stoul(entry);
                if (v > 65535) throw std::out_of_range("receiver id");
                receiver = static_cast<std::uint16_t>(v);
            } catch (...) { std::cout << "Invalid receiver ID.\n"; continue; }
            static std::mt19937 generator{std::random_device{}()};
            std::uniform_int_distribution<int> dist(0, 3);
            const std::string fortune = fortuneCookies[dist(generator)];
            if (commsSendText(localSenderID, receiver, 0, fortune)) {
                std::cout << "Fortune Cookie sent: " << fortune << "\n";
            } else {
                std::cout << "Send failed: " << commsLastError() << "\n";
            }
        } else if (choice == "3") {
            std::cout << "WORKING IN THIS DEMO: serial text transport, demo framing, "
                         "receive buffer, phonebook, header toggle, fortune cookie.\n"
                         "NOT INTEGRATED: Juan's frame/queue, Melvince's audio, "
                         "compression, checksum/error checking, final menu.\n";
        } else {
            std::cout << "Unknown option.\n";
        }
    }
}
