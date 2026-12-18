#include "Phonebook.h"
#include <Windows.h>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <ctime>

struct PhonebookNode {
    std::uint16_t stationID;
    std::size_t messageCount;
    std::time_t lastTimestamp;

    PhonebookNode* left;
    PhonebookNode* right;

    PhonebookNode(std::uint16_t id) {
        stationID = id;
        messageCount = 0;
        lastTimestamp = 0;
        left = nullptr;
        right = nullptr;
    }
};

namespace {
    struct PhonebookTree {
        PhonebookNode* root = nullptr;
        std::size_t count = 0;
    };

    PhonebookTree receivedBook;
    PhonebookTree sentBook;

    PhonebookTree& getBook(PhonebookMode mode) {
        return (mode == PhonebookMode::Sent) ? sentBook : receivedBook;
    }

    void printCentered(const std::string& text) {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        int width = 80;

        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            width = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        }

        int padding = (width - static_cast<int>(text.length())) / 2;
        if (padding > 0) {
            std::cout << std::string(padding, ' ');
        }
        std::cout << text << '\n';
    }

    PhonebookNode* insertStation(PhonebookNode* node, std::uint16_t stationID, std::size_t& count) {
        if (node == nullptr) {
            ++count;
            return new PhonebookNode(stationID);
        }

        if (stationID < node->stationID) {
            node->left = insertStation(node->left, stationID, count);
        }
        else if (stationID > node->stationID) {
            node->right = insertStation(node->right, stationID, count);
        }

        return node;
    }

    PhonebookNode* searchStation(PhonebookNode* node, std::uint16_t stationID) {
        if (node == nullptr || node->stationID == stationID) {
            return node;
        }

        if (stationID < node->stationID) {
            return searchStation(node->left, stationID);
        }

        return searchStation(node->right, stationID);
    }

    void displayInOrder(PhonebookNode* node) {
        if (node == nullptr) {
            return;
        }

        displayInOrder(node->left);

        std::string timeText = "Unknown";
        if (node->lastTimestamp != 0) {
            char timeStr[26];
            if (ctime_s(timeStr, sizeof(timeStr), &node->lastTimestamp) == 0) {
                timeText = timeStr;
                if (!timeText.empty() && timeText.back() == '\n') {
                    timeText.pop_back();
                }
            }
        }

        std::ostringstream row;
        row << std::left
            << std::setw(15) << node->stationID
            << std::setw(15) << node->messageCount
            << std::setw(24) << timeText;

        printCentered(row.str());

        displayInOrder(node->right);
    }

    void saveInOrder(PhonebookNode* node, std::ofstream& file) {
        if (node == nullptr) {
            return;
        }

        saveInOrder(node->left, file);

        file << node->stationID << " "
            << node->messageCount << " "
            << static_cast<long long>(node->lastTimestamp) << "\n";

        saveInOrder(node->right, file);
    }

    void destroyTree(PhonebookNode* node) {
        if (node == nullptr) {
            return;
        }

        destroyTree(node->left);
        destroyTree(node->right);

        delete node;
    }
}

void phonebookRecord(std::uint16_t stationID, PhonebookMode mode) {
    PhonebookTree& book = getBook(mode);
    book.root = insertStation(book.root, stationID, book.count);

    PhonebookNode* entry = searchStation(book.root, stationID);
    if (entry != nullptr) {
        ++entry->messageCount;
        entry->lastTimestamp = std::time(nullptr);
    }
}

std::size_t phonebookSenderCount(PhonebookMode mode) {
    return getBook(mode).count;
}

void phonebookDisplay(PhonebookMode mode) {
    const bool isSent = (mode == PhonebookMode::Sent);
    PhonebookTree& book = getBook(mode);

    std::cout << '\n';
    printCentered(std::string("=== PHONEBOOK (") +
        (isSent ? "SENT MESSAGES" : "RECEIVED MESSAGES") +
        ") ===");

    if (book.root == nullptr) {
        printCentered(isSent ? "No receivers contacted yet."
            : "No identified senders yet.");
        return;
    }

    std::ostringstream headerRow;
    headerRow << std::left
        << std::setw(15) << (isSent ? "Receiver ID" : "Sender ID")
        << std::setw(15) << "Messages"
        << std::setw(24) << (isSent ? "Last Sent" : "Last Received");

    printCentered(headerRow.str());
    printCentered("------------------------------------------------------");

    displayInOrder(book.root);

    printCentered("------------------------------------------------------");
    printCentered((isSent ? "Distinct receivers: " : "Distinct senders: ") +
        std::to_string(book.count));
}

void phonebookClear(PhonebookMode mode) {
    PhonebookTree& book = getBook(mode);
    destroyTree(book.root);
    book.root = nullptr;
    book.count = 0;
}

void phonebookClearAll() {
    phonebookClear(PhonebookMode::Received);
    phonebookClear(PhonebookMode::Sent);
}

bool phonebookSave(const char* filename, PhonebookMode mode) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        return false;
    }

    saveInOrder(getBook(mode).root, file);
    return file.good();
}

bool phonebookLoad(const char* filename, PhonebookMode mode) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        return false;
    }

    phonebookClear(mode);
    PhonebookTree& book = getBook(mode);

    unsigned int id;
    std::size_t count;
    long long timestamp;

    while (file >> id >> count >> timestamp) {
        if (id > 65535 || count == 0 || timestamp < 0) {
            phonebookClear(mode);
            return false;
        }

        std::uint16_t stationID = static_cast<std::uint16_t>(id);
        book.root = insertStation(book.root, stationID, book.count);

        PhonebookNode* entry = searchStation(book.root, stationID);
        entry->messageCount = count;
        entry->lastTimestamp = static_cast<std::time_t>(timestamp);
    }

    bool success = file.eof();
    file.close();

    if (!success) {
        phonebookClear(mode);
    }

    return success;
}
namespace {
void collectInOrder(PhonebookNode* node, std::vector<PhonebookEntry>& out) {
    if (node == nullptr) return;
    collectInOrder(node->left, out);
    out.push_back({ node->stationID, node->messageCount, node->lastTimestamp });
    collectInOrder(node->right, out);
}
}

std::vector<PhonebookEntry> phonebookEntries(PhonebookMode mode) {
    std::vector<PhonebookEntry> entries;
    collectInOrder(getBook(mode).root, entries);
    return entries;
}