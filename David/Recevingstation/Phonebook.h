#pragma once

#include <cstdint>
#include <cstddef>

enum class PhonebookMode {
    Received,
    Sent
};

// Record a station ID in either the Received or Sent phonebook
void phonebookRecord(std::uint16_t stationID, PhonebookMode mode = PhonebookMode::Received);

// Return number of distinct stations recorded in the selected phonebook
std::size_t phonebookSenderCount(PhonebookMode mode = PhonebookMode::Received);

// Display the phonebook formatted for either Received or Sent logs
void phonebookDisplay(PhonebookMode mode = PhonebookMode::Received);

// Clear nodes from a specific phonebook or both
void phonebookClear(PhonebookMode mode = PhonebookMode::Received);
void phonebookClearAll();

// Save/load phonebook records to/from a file
bool phonebookSave(const char* filename, PhonebookMode mode = PhonebookMode::Received);
bool phonebookLoad(const char* filename, PhonebookMode mode = PhonebookMode::Received);